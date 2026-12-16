// File system backend: what Linux and macOS share (errno, single-item operations, the copy loop,
// deleting walks that go down by name from each folder's descriptor: openat with O_NOFOLLOW and
// unlinkat, so a link swapped in for a folder is refused, never followed).
// Included at the end of fs.cpp, before fs_linux.cpp or fs_macos.mm.
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>

#include "platform/platform_util.h"

namespace iw::fs {

static DirectoryIdentity px_dir_identity(int fd) {
  struct stat st;
  if (fstat(fd, &st) != 0) return {};
  DirectoryIdentity id{.volume = (u64)st.st_dev, .object_low = (u64)st.st_ino};
  return id.available() ? id : DirectoryIdentity{};
}

static Error px_error(int e) {
  switch (e) {
    case 0: return Error::None;
    case ENOENT: return Error::NotFound;
    case ENOTDIR: return Error::NotDir;
    case EACCES:
    case EPERM: return Error::AccessDenied;
    case EEXIST: return Error::Exists;
    case ENOTEMPTY: return Error::NotEmpty;
    case EBUSY:
    case ETXTBSY: return Error::Busy;
    case ENOSPC:
    case EDQUOT: return Error::NoSpace;
    case EROFS: return Error::ReadOnly;
    case ENAMETOOLONG:
    case EILSEQ: return Error::InvalidName;
    case EINVAL:
    case ELOOP: return Error::Invalid;
    case ENOTSUP:
#if EOPNOTSUPP != ENOTSUP
    case EOPNOTSUPP:
#endif
    case ENOSYS: return Error::Unsupported;
    case ECANCELED: return Error::Cancelled;
  }
  return Error::Io;
}

static bool px_fail(OsResult* res, int e = errno) {
  res->error = px_error(e);
  res->code = (u32)e;
  res->cross_device = e == EXDEV;
  return false;
}

// A null-terminated copy of path (system calls want one).
static const char* px_path(Arena& a, Str path) { return fs_dup(a, path); }

static i64 px_time(struct timespec t) { return fs_time_ns((i64)t.tv_sec, (i64)t.tv_nsec); }

// Nanoseconds since 1970 as a timespec (rounded down: tv_nsec stays in 0..999999999 before 1970).
static struct timespec px_timespec(i64 ns) {
  i64 sec = ns / 1000000000, rem = ns % 1000000000;
  if (rem < 0) sec--, rem += 1000000000;
  return {(time_t)sec, (long)rem};
}

// Flags from a mode (and the name, for hidden).
static u32 px_flags(Str name, mode_t mode) {
  u32 f = 0;
  if (S_ISDIR(mode)) f |= EntryDir;
  else if (S_ISLNK(mode)) f |= EntryLink;
  else if (!S_ISREG(mode)) f |= EntrySpecial;
  if (name.len() && name[0] == '.') f |= EntryHidden;
  if (!S_ISLNK(mode) && !(mode & 0222)) f |= EntryReadonly;
  if (S_ISREG(mode) && (mode & 0111)) f |= EntryExec;
  return f;
}

static bool os_create_dir(Str path, OsResult* res) {
  ArenaScope scope(scratch());
  if (mkdir(px_path(scratch(), path), 0777) != 0) return px_fail(res);
  return true;
}

static bool os_remove(Str path, const Entry& e, OsResult* res) {
  ArenaScope scope(scratch());
  const char* p = px_path(scratch(), path);
  bool dir = e.is_dir() && !(e.flags & EntryLink);
  if ((dir ? rmdir(p) : unlink(p)) != 0) {
    if (errno == EEXIST) errno = ENOTEMPTY;  // some systems say EEXIST for a folder with entries
    return px_fail(res);
  }
  return true;
}

// The descriptor of an open folder: both backends keep it first in DirReader::os.
static int px_dir_fd(const DirReader* r) {
  int fd;
  memcpy(&fd, r->os, sizeof fd);
  return fd;
}

// A folder a deleting walk opened (dir_open_at), in DirReader::os: the descriptor first, as the
// backends keep it, then what finds the folder again once the walk let go of the descriptor.
struct PxWalkDir {
  int fd;
  bool parked;  // fd closed (dir_park); dev and ino say which folder dir_unpark must find
  dev_t dev;
  ino_t ino;
};
static_assert(sizeof(PxWalkDir) <= sizeof(DirReader::os), "PxWalkDir fits the reader");

static bool dir_open_at(DirReader* r, DirReader* parent, Str name, Str path, OsResult* res) {
  ArenaScope scope(scratch());
  constexpr int kFlags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
  int at = parent ? px_dir_fd(parent) : AT_FDCWD;
  const char* p = parent ? px_path(scratch(), name) : px_path(scratch(), path);
  int fd = openat(at, p, kFlags);
  int e = errno;
  PxWalkDir d = {.fd = fd};
  memcpy(r->os, &d, sizeof d);
  if (fd >= 0) return true;
  // A link says ENOTDIR (Linux) or ELOOP: either way it is a link, refused.
  struct stat st;
  if ((e == ENOTDIR || e == ELOOP) && fstatat(at, p, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISLNK(st.st_mode)) e = ELOOP;
  return px_fail(res, e);
}

// A process has a few hundred descriptors (macOS: 256 by default): deep in a tree the walk lets go
// of a folder's descriptor while it works below it, remembering the folder by device and inode.
static DirPark dir_park(DirReader* r, OsResult* res) {
  PxWalkDir* d = (PxWalkDir*)r->os;
  struct stat st;
  if (d->parked || d->fd < 0) {
    if (res) res->error = Error::Io;
    return DirPark::Failed;
  }
  if (fstat(d->fd, &st) != 0) {
    if (res) px_fail(res);
    return DirPark::Failed;
  }
  d->dev = st.st_dev;
  d->ino = st.st_ino;
  close(d->fd);
  d->fd = -1;
  d->parked = true;
  return DirPark::Parked;
}

static bool dir_parked(const DirReader* r) { return ((const PxWalkDir*)r->os)->parked; }

// The parked folder again, as the folder above child (its ".."), if that is still the same folder
// (as fts and rm do it): a folder moved elsewhere meanwhile fails with Busy, nothing found through
// a path.
static bool dir_unpark(DirReader* parent, DirReader* child, OsResult* res) {
  PxWalkDir* d = (PxWalkDir*)parent->os;
  if (!d->parked) return true;
  int fd = openat(px_dir_fd(child), "..", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return px_fail(res);
  struct stat st;
  if (fstat(fd, &st) != 0 || st.st_dev != d->dev || st.st_ino != d->ino) {
    close(fd);
    return px_fail(res, EBUSY);
  }
  d->fd = fd;
  d->parked = false;
  return true;
}

static bool os_remove_at(DirReader* parent, Str name, Str path, const Entry& e, OsResult* res) {
  if (!parent) return os_remove(path, e, res);
  ArenaScope scope(scratch());
  bool dir = e.is_dir() && !(e.flags & EntryLink);
  if (unlinkat(px_dir_fd(parent), px_path(scratch(), name), dir ? AT_REMOVEDIR : 0) != 0) {
    if (errno == EEXIST) errno = ENOTEMPTY;
    return px_fail(res);
  }
  return true;
}

// The walk's listing is the file's own record here (the inode), current when the folder was read:
// fs_unchanged already compared it.
static bool os_remove_unchanged(DirReader* parent, Str name, Str path, const Entry&, const Entry& e, OsResult* res) {
  return os_remove_at(parent, name, path, e, res);
}

static u64 os_file_id(Str path) {
  ArenaScope scope(scratch());
  struct stat st;
  return lstat(px_path(scratch(), path), &st) == 0 ? (u64)st.st_ino : 0;
}

static bool os_same_file(Str a, Str b, bool follow_a, bool follow_b) {
  ArenaScope scope(scratch());
  const char* pa = px_path(scratch(), a);
  struct stat x, y;
  const char* pb = px_path(scratch(), b);
  return (follow_a ? stat(pa, &x) : lstat(pa, &x)) == 0 && (follow_b ? stat(pb, &y) : lstat(pb, &y)) == 0 &&
         x.st_dev == y.st_dev && x.st_ino == y.st_ino;
}

static Str os_real_path(Arena& a, Str path) {
  char* real = realpath(px_path(a, path), nullptr);  // not scratch with a scope: a may be scratch
  if (!real) return {};
  Str r = fs_copy(a, cstr(real));
  free(real);
  return r;
}

static bool px_readlink(Arena& a, int dirfd, const char* name, Str* out, OsResult* res) {
  usize cap = 256;
  for (;;) {
    char* buf = (char*)arena_alloc(a, cap + 1, 1);
    ssize_t n = readlinkat(dirfd, name, buf, cap);
    if (n < 0) return px_fail(res);
    if ((usize)n < cap) {
      buf[n] = 0;
      *out = Str(buf, (usize)n);
      return true;
    }
    if (cap >= (1u << 20)) {
      res->error = Error::InvalidName;
      return false;
    }
    cap *= 2;
  }
}

static bool os_copy_link(Str from, Str to, const Entry&, OsResult* res, u64* stamp) {
  ArenaScope scope(scratch());
  Str target;
  if (!px_readlink(scratch(), AT_FDCWD, px_path(scratch(), from), &target, res)) return false;
  if (symlink(target.ptr, px_path(scratch(), to)) != 0) return px_fail(res);
  if (stamp) *stamp = hash_of(target);
  return true;
}

static bool os_link_stamp(DirReader* parent, Str name, Str path, u64* stamp, OsResult* res) {
  ArenaScope scope(scratch());
  int at = parent ? px_dir_fd(parent) : AT_FDCWD;
  const char* p = parent ? px_path(scratch(), name) : px_path(scratch(), path);
  Str target;
  if (!px_readlink(scratch(), at, p, &target, res)) return false;
  *stamp = hash_of(target);
  return true;
}

static void os_copy_dir_times(Str to, const Entry& e) {
  ArenaScope scope(scratch());
  struct timespec t[2] = {px_timespec(e.accessed), px_timespec(e.modified)};
  if (!e.accessed) t[0].tv_nsec = UTIME_OMIT;
  if (!e.modified) t[1].tv_nsec = UTIME_OMIT;
  utimensat(AT_FDCWD, px_path(scratch(), to), t, AT_SYMLINK_NOFOLLOW);
}

// Copies the rest of src to dst with read and write, chunk by chunk, reporting progress and
// stopping when the operation is cancelled. copied: bytes already in dst.
static bool px_copy_loop(Op* op, int src, int dst, u64 copied, OsResult* res) {
  constexpr usize kChunk = 1 << 20;
  ArenaScope scope(scratch());
  u8* buf = (u8*)arena_alloc(scratch(), kChunk, 4096);
  for (;;) {
    if (op_cancelled(op)) {
      res->error = Error::Cancelled;
      return false;
    }
    ssize_t n = read(src, buf, kChunk);
    if (n < 0) {
      if (errno == EINTR) continue;
      return px_fail(res);
    }
    if (n == 0) return true;
    for (ssize_t done = 0; done < n;) {
      ssize_t w = write(dst, buf + done, (usize)(n - done));
      if (w < 0) {
        if (errno == EINTR) continue;
        return px_fail(res);
      }
      done += w;
    }
    copied += (u64)n;
    op_copied(op, copied);
  }
}

// After the data: the source's permission bits and times.
static void px_copy_meta(int dst, const struct stat& st) {
  fchmod(dst, st.st_mode & 07777);
#if IW_OS_MACOS
  struct timespec t[2] = {st.st_atimespec, st.st_mtimespec};
#else
  struct timespec t[2] = {st.st_atim, st.st_mtim};
#endif
  futimens(dst, t);
}

// Opens the copy's source, a regular file (a pipe would block the open, a device never end: both
// fail with Unsupported; O_NONBLOCK keeps the open itself from waiting on a pipe), and creates its
// target, which must not exist (O_EXCL: a link there is never followed).
static bool px_copy_open(Str from, Str to, int* src, int* dst, struct stat* st, OsResult* res) {
  ArenaScope scope(scratch());
  *src = open(px_path(scratch(), from), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (*src < 0) return px_fail(res);
  int bad = fstat(*src, st) != 0 ? errno : !S_ISREG(st->st_mode) ? ENOTSUP : 0;
  if (bad) {
    close(*src);
    return px_fail(res, bad);
  }
  *dst = open(px_path(scratch(), to), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, (st->st_mode & 0777) | 0200);
  if (*dst < 0) {
    int e = errno;
    close(*src);
    return px_fail(res, e);
  }
  return true;
}

// Closes a copy: on failure the partial target goes (created by px_copy_open: ours).
static bool px_copy_close(Str to, int src, int dst, const struct stat& st, bool ok, OsResult* res) {
  if (ok) px_copy_meta(dst, st);
  close(src);
  if (close(dst) != 0 && ok) ok = px_fail(res);
  if (!ok) {
    ArenaScope scope(scratch());
    unlink(px_path(scratch(), to));
  }
  return ok;
}

// The extended attributes of the file dst onto the file fd has open (fs_linux.cpp, fs_macos.mm).
static void px_keep_xattrs(const char* dst, int fd);

// What the file dst carries beyond its data goes onto the copy first, as cp onto an existing file
// keeps it: permissions, owner and group (where the user may give them), extended attributes and
// ACLs (px_keep_xattrs). macOS: clonefile copies Finder's Locked flag, and a locked file is neither
// renamed nor removed: the copy is unlocked for the swap (and for its removal when that fails), and
// locked again once in place.
static bool os_replace_copy(Str tmp, Str dst, bool, OsResult* r) {
  ArenaScope scope(scratch());
  const char* t = px_path(scratch(), tmp);
  const char* d = px_path(scratch(), dst);
  struct stat ts, ds;
  if (lstat(t, &ts) != 0 || !S_ISREG(ts.st_mode)) return op_replace(tmp, dst, r);
#if IW_OS_MACOS
  bool locked = (ts.st_flags & UF_IMMUTABLE) && lchflags(t, ts.st_flags & ~UF_IMMUTABLE) == 0;
#endif
  int fd = open(t, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
  if (fd >= 0 && lstat(d, &ds) == 0 && S_ISREG(ds.st_mode)) {
    fchmod(fd, (ts.st_mode & 07777) | 0600);  // writable by its owner (us) for the attributes
    px_keep_xattrs(d, fd);
    if ((ts.st_uid != ds.st_uid || ts.st_gid != ds.st_gid) && fchown(fd, ds.st_uid, ds.st_gid) != 0 &&
        fchown(fd, (uid_t)-1, ds.st_gid) != 0) {
      // Neither: the copy stays the user's.
    }
    fchmod(fd, ds.st_mode & 07777);  // after the owner, which clears set-id bits
  }
  bool ok = op_replace(tmp, dst, r);
#if IW_OS_MACOS
  if (ok && locked && fd >= 0) fchflags(fd, ts.st_flags);
#endif
  if (fd >= 0) close(fd);
  return ok;
}

// The folder a trashed item came from may be gone: make it again (and its parents).
static void px_make_parents(Str path) {
  ArenaScope scope(scratch());
  Str dirs[64];
  u32 n = 0;
  struct stat st;
  for (Str p = path_parent(path); p.len() && n < IW_COUNT(dirs); p = path_parent(p)) {
    if (stat(px_path(scratch(), p), &st) == 0) break;
    dirs[n++] = p;
  }
  while (n) mkdir(px_path(scratch(), dirs[--n]), 0777);
}

// ---------------------------------------------------------------------------------------------
// Whole files (save_file, read_file)

#if IW_OS_MACOS
static void mac_fill(Entry* e, Str name, const struct stat& st);  // fs_macos.mm
#endif

// The entry of the item st describes (no name: name only decides hidden).
static void px_entry(Entry* e, Str name, const struct stat& st) {
  *e = Entry{};
#if IW_OS_MACOS
  mac_fill(e, name, st);
#else
  e->flags = px_flags(name, st.st_mode);
  e->size = S_ISREG(st.st_mode) ? (u64)st.st_size : 0;
  e->modified = px_time(st.st_mtim);
  e->accessed = px_time(st.st_atim);
  e->id = st.st_ino;
#endif
}

// All of data at the start of the file fd has open: 0, or the errno that stopped it.
static int px_write_all(int fd, Slice<const u8> data) {
  for (usize at = 0; at < data.len;) {
    ssize_t n = pwrite(fd, data.data + at, min<usize>(data.len - at, 1u << 30), (off_t)at);
    if (n < 0) {
      if (errno == EINTR) continue;
      return errno;
    }
    if (n == 0) return ENOSPC;
    at += (usize)n;
  }
  return 0;
}

static bool os_file_entry(Str path, Entry* e, u32* names, OsResult* res) {
  ArenaScope scope(scratch());
  struct stat st;
  if (lstat(px_path(scratch(), path), &st) != 0) return px_fail(res);
  px_entry(e, path_name(path), st);
  *names = (u32)st.st_nlink;
  return true;
}

static bool os_write_new(Str tmp, Slice<const u8> data, bool existed, OsResult* res) {
  ArenaScope scope(scratch());
  const char* t = px_path(scratch(), tmp);
  int fd = open(t, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, existed ? 0600 : 0666);
  if (fd < 0) return px_fail(res);
  int err = px_write_all(fd, data);
  if (!err && fsync(fd) != 0) err = errno;
  if (close(fd) != 0 && !err) err = errno;
  if (err) unlink(t);
  return err ? px_fail(res, err) : true;
}

static bool os_write_in_place(Str path, Slice<const u8> data, const Entry* expect, bool* changed, OsResult* res) {
  ArenaScope scope(scratch());
  int fd = open(px_path(scratch(), path), O_WRONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0) return px_fail(res);
  struct stat st;
  int err = fstat(fd, &st) != 0 ? errno : 0;
  Entry now;
  if (!err) px_entry(&now, path_name(path), st);
  if (!err && (!S_ISREG(st.st_mode) || (expect && !fs_unchanged(*expect, now)))) {
    close(fd);
    *changed = true;
    return file_fail(res, Error::Busy);
  }
  if (!err) err = px_write_all(fd, data);
  if (!err && ftruncate(fd, (off_t)data.len) != 0) err = errno;
  if (!err && fsync(fd) != 0) err = errno;
  if (close(fd) != 0 && !err) err = errno;
  return err ? px_fail(res, err) : true;
}

// faccessat with the effective ids, never an open for writing: a watcher would see its close as a
// write. Its EPERM may come from a seccomp profile older than faccessat2, which the C library tries
// first: access() never does, and answers the same where the real ids are the effective ones.
static bool os_may_write(Str path, OsResult* res) {
  ArenaScope scope(scratch());
  const char* p = px_path(scratch(), path);
  int e = faccessat(AT_FDCWD, p, W_OK, AT_EACCESS) == 0 ? 0 : errno;
#ifdef IW_TEST_FS_FACCESSAT_EPERM
  if (fs_load(&IW_TEST_FS_FACCESSAT_EPERM)) e = EPERM;
#endif
  if (e == EPERM && getuid() == geteuid() && getgid() == getegid()) e = access(p, W_OK) == 0 ? 0 : errno;
  if (e == EACCES || e == EPERM || e == EROFS) return px_fail(res, e);
  return true;  // EINVAL, ENOSYS: no such check here; anything else the save's own steps meet
}

static bool os_save_swap(Str tmp, Str dst, bool existed, OsResult* res) {
  if (!(existed ? os_replace_copy(tmp, dst, true, res) : os_rename(tmp, dst, false, res))) return false;
  ArenaScope scope(scratch());
  int fd = open(px_path(scratch(), path_parent(dst)), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (fd >= 0) {
    fsync(fd);  // the rename on the disk too: after a crash the folder has the new file
    close(fd);
  }
  return true;
}

// O_NONBLOCK: a pipe at path fails (Unsupported) instead of waiting for a writer.
static bool os_read_file(Arena& a, Str path, Entry* e, Slice<const u8>* data, OsResult* res) {
  int fd;
  {
    ArenaScope scope(scratch());
    fd = open(px_path(scratch(), path), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  }
  if (fd < 0) return px_fail(res);
  struct stat st;
  bool ok = false;
  if (fstat(fd, &st) != 0) {
    px_fail(res);
  } else if (S_ISDIR(st.st_mode)) {
    file_fail(res, Error::Invalid);
  } else if (!S_ISREG(st.st_mode) || (u64)st.st_size >= kFsWholeFileMax) {
    file_fail(res, Error::Unsupported);
  } else {
    px_entry(e, path_name(path), st);
    usize size = (usize)st.st_size, got = 0;
    u8* buf = (u8*)arena_alloc(a, size + 1, 1);
    ok = true;
    while (got < size) {
      ssize_t n = read(fd, buf + got, min<usize>(size - got, 1u << 30));
      if (n < 0 && errno == EINTR) continue;
      if (n < 0) ok = px_fail(res);
      if (n <= 0) break;  // shorter since the entry was taken
      got += (usize)n;
    }
    if (ok) *data = {buf, got};
  }
  close(fd);
  return ok;
}

bool write_file(Str path, Slice<const u8> data) { return file_write(path, data.data, data.len); }

}  // namespace iw::fs
