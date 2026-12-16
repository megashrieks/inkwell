// File system backend: Linux. Included at the end of fs.cpp, after fs_posix.cpp.
//
// Listing: getdents64 into the buffer (an 8 KB first read, so the first batch comes at once, then
// 256 KB), kinds from d_type. With details, one statx per entry relative to the folder's
// descriptor (no path walk), the entries of each read at a time; without, statx only where d_type
// is unknown and for links (is the target a folder?).
// Watching: one inotify instance and one thread for every watch, waiting in poll() on it and on an
// eventfd that brings stop requests. A rename's two halves pair up by cookie; a queue overflow
// becomes Rescan for every watch. Recursive: an inotify watch per folder (each knows its path below
// the watched one), added as folders appear (with Added for what they hold already), moved with
// renames, dropped with removals; past g_lx_watch_limit or ENOSPC, Limited once.
// Operations: renameat2 (RENAME_NOREPLACE: no race between the check and the rename),
// copy_file_range (reflinks on btrfs and XFS, in-kernel copies elsewhere; read and write across
// file systems that refuse it), the freedesktop.org trash ($XDG_DATA_HOME/Trash, or a .Trash-uid
// folder on other volumes).
// Volumes: /proc/self/mountinfo without pseudo file systems, statvfs, labels from
// /dev/disk/by-label; changes from poll() on mountinfo.
#include <linux/fs.h>
#include <linux/magic.h>
#include <stdio.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/vfs.h>
#include <sys/xattr.h>
#ifndef FS_CASEFOLD_FL
#define FS_CASEFOLD_FL 0x40000000
#endif

namespace iw::fs {

// ---------------------------------------------------------------------------------------------
// Entries

static bool g_lx_no_statx;  // statx missing (old kernels, some sandboxes): fstatat instead

// The entry's details by name relative to the folder dirfd (AT_FDCWD: name is a path).
// follow_links: for links, whether to stat the target for EntryDir.
static bool lx_stat(int dirfd, const char* name, Str display_name, Entry* e, bool details, bool follow_links = true,
                    ObjectIdentity* oid = nullptr) {
  mode_t mode;
  if (oid) *oid = {};
  if (!fs_load(&g_lx_no_statx)) {
    struct statx sx;
    unsigned mask = STATX_TYPE | STATX_MODE |
                    (details ? STATX_SIZE | STATX_MTIME | STATX_ATIME | STATX_BTIME | STATX_INO : (oid ? STATX_INO : 0u));
    if (statx(dirfd, name, AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT, mask, &sx) == 0) {
      mode = sx.stx_mode;
      if (details) {
        e->size = S_ISDIR(mode) ? 0 : sx.stx_size;
        e->modified = fs_time_ns(sx.stx_mtime.tv_sec, sx.stx_mtime.tv_nsec);
        e->accessed = fs_time_ns(sx.stx_atime.tv_sec, sx.stx_atime.tv_nsec);
        e->created = (sx.stx_mask & STATX_BTIME) ? fs_time_ns(sx.stx_btime.tv_sec, sx.stx_btime.tv_nsec) : 0;
        e->id = sx.stx_ino;
      }
      if (oid) {
        oid->volume = (u64)makedev(sx.stx_dev_major, sx.stx_dev_minor);
        oid->object_low = sx.stx_ino;
        oid->valid = sx.stx_ino != 0;
      }
    } else if (errno == ENOSYS) {
      fs_store(&g_lx_no_statx, true);
      return lx_stat(dirfd, name, display_name, e, details, follow_links, oid);
    } else {
      return false;
    }
  } else {
    struct stat st;
    if (fstatat(dirfd, name, &st, AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT) != 0) return false;
    mode = st.st_mode;
    if (details) {
      e->size = S_ISDIR(mode) ? 0 : (u64)st.st_size;
      e->modified = px_time(st.st_mtim);
      e->accessed = px_time(st.st_atim);
      e->id = st.st_ino;
    }
    if (oid) {
      oid->volume = (u64)st.st_dev;
      oid->object_low = (u64)st.st_ino;
      oid->valid = st.st_ino != 0;
    }
  }
  e->flags = px_flags(display_name, mode);
  if (S_ISLNK(mode) && follow_links) {
    struct stat target;
    if (fstatat(dirfd, name, &target, AT_NO_AUTOMOUNT) == 0 && S_ISDIR(target.st_mode)) e->flags |= EntryDir;
  }
  return true;
}

// ---------------------------------------------------------------------------------------------
// Listing

struct LxDir {
  int fd;
};
static_assert(sizeof(LxDir) <= sizeof(DirReader::os), "LxDir fits the reader");

static DirectoryIdentity dir_identity(const DirReader* r) { return px_dir_identity(((const LxDir*)r->os)->fd); }

static constexpr u32 kLxKindUnknown = 1u << 31;  // set while an entry waits for its statx

// statx for the entries of one read (below): in parallel when there are many.
static void lx_stat_parallel(int dirfd, Entry* entries, u32 count, bool details, bool follow_links);
static Str lx_test_vfat_lower(Arena& a, Str path);

static bool dir_open(DirReader* r, Str path, OsResult* res) {
  LxDir* d = (LxDir*)r->os;
  ArenaScope scope(scratch());
  Str lookup = lx_test_vfat_lower(scratch(), path);
  d->fd = open(px_path(scratch(), lookup), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (d->fd < 0) return px_fail(res);
  return true;
}

static bool dir_read(DirReader* r, EntrySink& sink, OsResult* res) {
  LxDir* d = (LxDir*)r->os;
  if (d->fd < 0) return false;
  u32 size = (r->reads == 0 && r->first) ? r->first : r->cap;
  long n = syscall(SYS_getdents64, d->fd, r->buf, size);
  if (n < 0) return px_fail(res);
  if (n == 0) return false;
  r->reads++;
  u32 start = sink.count;
  // linux_dirent64: inode (8 bytes), offset (8), record length (2), type (1), name.
  for (long at = 0; at < n;) {
    const u8* p = r->buf + at;
    u64 ino;
    u16 reclen;
    memcpy(&ino, p, 8);
    memcpy(&reclen, p + 16, 2);
    u8 type = p[18];
    const char* name = (const char*)p + 19;
    at += reclen;
    usize len = strlen(name);
    if ((len == 1 && name[0] == '.') || (len == 2 && name[0] == '.' && name[1] == '.')) continue;
    Entry* e = sink.add(name, len);
    e->id = ino;
    u32 f = name[0] == '.' ? (u32)EntryHidden : 0u;
    switch (type) {
      case DT_DIR: f |= EntryDir; break;
      case DT_REG: break;
      case DT_LNK: f |= EntryLink | (r->follow_links ? kLxKindUnknown : 0u); break;  // is it a folder?
      case DT_UNKNOWN: f |= kLxKindUnknown; break;
      default: f |= EntrySpecial; break;
    }
    e->flags = f;
  }
  lx_stat_parallel(d->fd, (Entry*)sink.entries->base + start, sink.count - start, r->details, r->follow_links);
  return true;
}

static void dir_close(DirReader* r) {
  LxDir* d = (LxDir*)r->os;
  if (d->fd >= 0) close(d->fd);
  d->fd = -1;
}

// statx of a big read's entries spread over pool workers: statx calls are independent, and
// several threads take 100k of them in a quarter to a fifth of the time one does (io_uring's
// IORING_OP_STATX was slower than one thread: the kernel hands each to a worker of its own). The
// reading thread takes chunks too, so it never waits on helpers that have no thread yet; helpers
// that start late find nothing left and let go of the job.
static constexpr u32 kLxStatGrain = 256;      // entries per chunk
static constexpr u32 kLxParallelMin = 1024;   // fewer: one thread
static constexpr u32 kLxMaxHelpers = 7;

struct LxStatJob {
  u32 refs;      // atomic: the reader and the helpers not done yet
  u32 next;      // atomic: the next chunk to take
  u32 finished;  // atomic: chunks done
  u32 chunks;
  int dirfd;
  Entry* entries;
  u32 count;
  bool details;
  bool follow_links;
  FsMutex lock;
  FsCond done;
  FsTask tasks[kLxMaxHelpers];
};

static void lx_stat_range(int dirfd, Entry* entries, u32 from, u32 to, bool details, bool follow_links) {
  for (u32 i = from; i < to; i++) {
    Entry& e = entries[i];
    if (details || (e.flags & kLxKindUnknown)) lx_stat(dirfd, e.name_ptr, e.name(), &e, details, follow_links);
    e.flags &= ~kLxKindUnknown;
  }
}

static void lx_stat_chunks(LxStatJob* j) {
  for (;;) {
    u32 c = __atomic_fetch_add(&j->next, 1u, __ATOMIC_SEQ_CST);
    if (c >= j->chunks) return;
    lx_stat_range(j->dirfd, j->entries, c * kLxStatGrain, min(c * kLxStatGrain + kLxStatGrain, j->count), j->details,
                  j->follow_links);
    if (__atomic_add_fetch(&j->finished, 1u, __ATOMIC_SEQ_CST) == j->chunks) {
      fs_lock(j->lock);
      fs_wake_all(j->done);
      fs_unlock(j->lock);
    }
  }
}

static void lx_stat_release(LxStatJob* j) {
  if (__atomic_sub_fetch(&j->refs, 1u, __ATOMIC_SEQ_CST) == 0) heap_delete(j);
}

static void lx_stat_parallel(int dirfd, Entry* entries, u32 count, bool details, bool follow_links) {
  static u32 cpus = 0;
  if (!cpus) {
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    fs_store(&cpus, (u32)(n > 0 ? n : 1));
  }
  u32 chunks = (count + kLxStatGrain - 1) / kLxStatGrain;
  u32 helpers = min(min(fs_load(&cpus) - 1, kLxMaxHelpers), chunks - 1);
  if (count < kLxParallelMin || !details || !helpers) {
    lx_stat_range(dirfd, entries, 0, count, details, follow_links);
    return;
  }
  LxStatJob* j = heap_new<LxStatJob>();
  *j = {.refs = 1 + helpers, .chunks = chunks, .dirfd = dirfd, .entries = entries, .count = count, .details = details,
        .follow_links = follow_links};
  for (u32 h = 0; h < helpers; h++) {
    j->tasks[h].arg = j;
    j->tasks[h].run = [](void* arg) {
      LxStatJob* job = (LxStatJob*)arg;
      lx_stat_chunks(job);
      lx_stat_release(job);
    };
    fs_submit(&j->tasks[h]);
  }
  lx_stat_chunks(j);
  fs_lock(j->lock);
  while (fs_load(&j->finished) < j->chunks) fs_wait(j->done, j->lock);
  fs_unlock(j->lock);
  lx_stat_release(j);
}

static u64 g_lx_exact_name_visits;
static bool g_lx_test_force_scan;
static const char* g_lx_test_vfat_dir;
static usize g_lx_test_vfat_dir_len;

static bool lx_test_is_vfat_dir(Str dir) {
  const char* p = fs_load(&g_lx_test_vfat_dir);
  if (!p) return false;
  return dir == Str(p, fs_load(&g_lx_test_vfat_dir_len));
}

static Str lx_test_vfat_lower(Arena& a, Str path) {
  const char* p = fs_load(&g_lx_test_vfat_dir);
  if (!p) return path;
  Str vdir(p, fs_load(&g_lx_test_vfat_dir_len));
  if (!vdir.len() || path.len() <= vdir.len() + 1) return path;
  if (memcmp(path.ptr, vdir.ptr, vdir.len()) != 0 || path[vdir.len()] != '/') return path;
  usize start = vdir.len() + 1;
  usize end = start;
  while (end < path.len() && path[end] != '/') end++;
  char* buf = (char*)arena_alloc(a, path.len());
  memcpy(buf, path.ptr, path.len());
  for (usize i = start; i < end; i++) {
    char c = buf[i];
    if (c >= 'A' && c <= 'Z') buf[i] = (char)(c + ('a' - 'A'));
  }
  return Str(buf, path.len());
}

static bool os_stat_identity(Arena& a, Str path, Entry* e, ObjectIdentity* oid, OsResult* res) {
  *e = Entry{};
  if (oid) *oid = {};
  path = fs_trim_end(path);
  Str name = path_name(path);
  {
    ArenaScope scope(scratch());
    Str lookup = lx_test_vfat_lower(scratch(), path);
    if (!lx_stat(AT_FDCWD, px_path(scratch(), lookup), name, e, true, true, oid)) return px_fail(res);
  }
  Str n = fs_copy(a, name);
  e->name_ptr = n.ptr;
  e->name_len = (u32)n.len();
  return true;
}

static bool os_stat(Arena& a, Str path, Entry* e, OsResult* res) {
  return os_stat_identity(a, path, e, nullptr, res);
}

// An unreadable (e.g. mode 0300) parent directory cannot be enumerated to check root spelling.
// Pin the actual placed directory entry with an O_PATH descriptor and verify its kernel d_path
// and inode identity on replay without accepting case-insensitive lookups as spelling proof.
struct RootNamePin {
  int fd = -1;
  u64 dev = 0;
  u64 id = 0;
  u64 batch = 0;
  String path;
  String expected_dpath;
};

static constexpr u32 kLxMaxRootPins = 256;

// Heap state: no destructors run at exit while detached workers may still use it.
struct LxRootPinStore {
  FsMutex lock;
  u64 next_batch = 0;
  Array<RootNamePin> pins;
};

static struct {
  FsMutex lock;
  LxRootPinStore* s;
} g_lx_root_pins;
static_assert(IW_TRIVIAL_DTOR(decltype(g_lx_root_pins)));

static LxRootPinStore* lx_root_pins(bool create = false) {
  if (LxRootPinStore* s = fs_load(&g_lx_root_pins.s)) return s;
  if (!create) return nullptr;
  fs_lock(g_lx_root_pins.lock);
  if (!g_lx_root_pins.s) fs_store(&g_lx_root_pins.s, heap_new<LxRootPinStore>());
  LxRootPinStore* s = g_lx_root_pins.s;
  fs_unlock(g_lx_root_pins.lock);
  return s;
}

static u64 lx_next_pin_batch() {
  LxRootPinStore* s = lx_root_pins(true);
  fs_lock(s->lock);
  if (!++s->next_batch) ++s->next_batch;
  u64 b = s->next_batch;
  fs_unlock(s->lock);
  return b;
}

static Str lx_fd_path(Arena& a, int fd) {
  char proc[64];
  int plen = snprintf(proc, sizeof(proc), "/proc/self/fd/%d", fd);
  if (plen <= 0 || (usize)plen >= sizeof(proc)) return {};
  char stack_buf[4096];
  ssize_t n = readlink(proc, stack_buf, sizeof(stack_buf));
  if (n > 0 && (usize)n < sizeof(stack_buf)) return fs_copy(a, Str(stack_buf, (usize)n));
  if (n < 0) return {};
  for (usize cap = 8192; cap <= 65536; cap *= 2) {
    char* buf = (char*)arena_alloc(a, cap);
    n = readlink(proc, buf, cap);
    if (n < 0) return {};
    if ((usize)n < cap) return Str(buf, (usize)n);
  }
  return {};
}

static Str lx_join_dpath(Arena& a, Str parent, Str leaf) {
  if (!parent.len() || !leaf.len()) return {};
  bool root = parent.len() == 1 && parent[0] == '/';
  usize n = (root ? 0 : parent.len()) + 1 + leaf.len();
  char* buf = (char*)arena_alloc(a, n);
  usize at = 0;
  if (!root) {
    memcpy(buf, parent.ptr, parent.len());
    at = parent.len();
  }
  buf[at++] = '/';
  memcpy(buf + at, leaf.ptr, leaf.len());
  return Str(buf, n);
}

static bool lx_pin_root_name(Str path, const Entry& entry, u64 batch = 0) {
  ArenaScope scope(scratch());
  path = fs_trim_end(path);
  Str parent = path_parent(path);
  Str leaf = path_name(path);
  if (!entry.id || !parent.len() || !leaf.len() || leaf == "." || leaf == "..") return false;
  LxRootPinStore* s = lx_root_pins(true);
  if (batch) {
    fs_lock(s->lock);
    bool full = s->pins.len >= kLxMaxRootPins;
    if (full) {
      for (const RootNamePin& p : s->pins) {
        if (p.batch != batch || p.path.str() == path) {
          full = false;
          break;
        }
      }
    }
    fs_unlock(s->lock);
    if (full) return false;
  }
  int pfd = open(px_path(scratch(), parent), O_PATH | O_DIRECTORY | O_CLOEXEC);
  if (pfd < 0) return false;
  Str parent_dpath = lx_fd_path(scratch(), pfd);
  if (!parent_dpath.len()) {
    close(pfd);
    return false;
  }
  const char* cleaf = px_path(scratch(), leaf);
  int fd = openat(pfd, cleaf, O_PATH | O_NOFOLLOW | O_CLOEXEC);
  struct stat st;
  Entry now;
  bool ok = fd >= 0 && fstat(fd, &st) == 0 && st.st_nlink > 0 && (u64)st.st_ino == entry.id &&
            lx_stat(pfd, cleaf, leaf, &now, true) && now.id == entry.id && fs_unchanged(entry, now);
  Str dpath = ok ? lx_fd_path(scratch(), fd) : Str{};
  Str want = ok ? lx_join_dpath(scratch(), parent_dpath, leaf) : Str{};
  close(pfd);
  if (!ok || !dpath.len() || dpath != want) {
    if (fd >= 0) close(fd);
    return false;
  }
  fs_lock(s->lock);
  for (RootNamePin& p : s->pins) {
    if (p.path.str() == path) {
      if (p.fd >= 0) close(p.fd);
      p.fd = fd;
      p.dev = (u64)st.st_dev;
      p.id = (u64)st.st_ino;
      p.batch = batch;
      p.expected_dpath.clear();
      p.expected_dpath.append(want);
      fs_unlock(s->lock);
      return true;
    }
  }
  if (s->pins.len >= kLxMaxRootPins) {
    u32 evict = ~0u;
    for (u32 i = 0; i < s->pins.len; i++) {
      if (!batch || s->pins[i].batch != batch) {
        evict = i;
        break;
      }
    }
    if (evict == ~0u) {
      fs_unlock(s->lock);
      close(fd);
      return false;
    }
    if (s->pins[evict].fd >= 0) close(s->pins[evict].fd);
    s->pins.remove(evict);
  }
  RootNamePin& pin = s->pins.emplace();
  pin.fd = fd;
  pin.dev = (u64)st.st_dev;
  pin.id = (u64)st.st_ino;
  pin.batch = batch;
  pin.path.append(path);
  pin.expected_dpath.append(want);
  fs_unlock(s->lock);
  return true;
}

static bool lx_verify_pinned_root(Str path, const Entry& entry) {
  LxRootPinStore* s = lx_root_pins();
  if (!s) return false;
  ArenaScope scope(scratch());
  path = fs_trim_end(path);
  Str parent = path_parent(path);
  Str leaf = path_name(path);
  if (!parent.len() || !leaf.len() || leaf == "." || leaf == "..") return false;
  fs_lock(s->lock);
  u32 idx = ~0u;
  for (u32 i = 0; i < s->pins.len; i++) {
    const RootNamePin& p = s->pins[i];
    if (p.path.str() == path && (!entry.id || p.id == entry.id)) {
      idx = i;
      break;
    }
  }
  if (idx == ~0u) {
    fs_unlock(s->lock);
    return false;
  }
  RootNamePin& pin = s->pins[idx];
  int pfd = open(px_path(scratch(), parent), O_PATH | O_DIRECTORY | O_CLOEXEC);
  struct stat pin_st;
  bool got_pin = fstat(pin.fd, &pin_st) == 0;
  Str cur_dpath = got_pin ? lx_fd_path(scratch(), pin.fd) : Str{};
  bool ok = false;
  if (pfd >= 0) {
    Str parent_dpath = lx_fd_path(scratch(), pfd);
    const char* cleaf = px_path(scratch(), leaf);
    struct stat cur_st;
    Entry now;
    Str want = lx_join_dpath(scratch(), parent_dpath, leaf);
    ok = got_pin && pin_st.st_nlink > 0 && (u64)pin_st.st_dev == pin.dev && (u64)pin_st.st_ino == pin.id &&
         fstatat(pfd, cleaf, &cur_st, AT_SYMLINK_NOFOLLOW) == 0 && cur_st.st_dev == pin_st.st_dev &&
         cur_st.st_ino == pin_st.st_ino && lx_stat(pfd, cleaf, leaf, &now, true) && now.id == pin.id &&
         fs_unchanged(entry, now) && cur_dpath.len() && cur_dpath == want &&
         cur_dpath == pin.expected_dpath.str();
    close(pfd);
  }
  if (!ok && (!got_pin || pin_st.st_nlink == 0 || (cur_dpath.len() && cur_dpath != pin.expected_dpath.str()))) {
    close(pin.fd);
    s->pins.remove(idx);
  }
  fs_unlock(s->lock);
  return ok;
}

static void lx_unpin_root_name(Str path, u64 id) {
  LxRootPinStore* s = lx_root_pins();
  if (!s) return;
  path = fs_trim_end(path);
  fs_lock(s->lock);
  for (u32 i = 0; i < s->pins.len;) {
    RootNamePin& p = s->pins[i];
    if (p.path.str() == path && (!id || p.id == id)) {
      if (p.fd >= 0) close(p.fd);
      s->pins.remove(i);
    } else {
      i++;
    }
  }
  fs_unlock(s->lock);
}

static void lx_prune_dead_pin(Str path, u64 id) {
  LxRootPinStore* s = lx_root_pins();
  if (!s) return;
  ArenaScope scope(scratch());
  path = fs_trim_end(path);
  fs_lock(s->lock);
  for (u32 i = 0; i < s->pins.len;) {
    RootNamePin& p = s->pins[i];
    if (p.path.str() == path && (!id || p.id == id)) {
      struct stat st;
      bool alive = fstat(p.fd, &st) == 0 && st.st_nlink > 0 &&
                   lx_fd_path(scratch(), p.fd) == p.expected_dpath.str();
      if (!alive) {
        if (p.fd >= 0) close(p.fd);
        s->pins.remove(i);
        continue;
      }
    }
    i++;
  }
  fs_unlock(s->lock);
}

[[maybe_unused]] static u32 lx_root_pin_count() {
  LxRootPinStore* s = lx_root_pins();
  if (!s) return 0;
  fs_lock(s->lock);
  u32 n = s->pins.len;
  fs_unlock(s->lock);
  return n;
}

// Readable non-casefold ext4/tmpfs/btrfs directories resolve lookups byte-for-byte, so statx
// relative to dirfd proves the stored spelling without enumerating unrelated siblings.
static bool lx_dir_byte_exact(int dirfd, Str dir) {
  if (fs_load(&g_lx_test_force_scan) || lx_test_is_vfat_dir(dir)) return false;
  struct statfs sfs;
  if (fstatfs(dirfd, &sfs) != 0) return false;
  u64 type = (u64)sfs.f_type;
  if (type == (u64)BTRFS_SUPER_MAGIC) return true;
  if (type == (u64)EXT4_SUPER_MAGIC) {
    int flags = 0;
    return ioctl(dirfd, FS_IOC_GETFLAGS, &flags) == 0 && (flags & FS_CASEFOLD_FL) == 0;
  }
  if (type == (u64)TMPFS_MAGIC) {
    int flags = 0;
    if (ioctl(dirfd, FS_IOC_GETFLAGS, &flags) == 0) return (flags & FS_CASEFOLD_FL) == 0;
    return errno == ENOTTY;
  }
  return false;
}

static Str lx_ascii_lower(Arena& a, Str s) {
  char* buf = (char*)arena_alloc(a, s.len());
  for (usize i = 0; i < s.len(); i++) {
    char c = s[i];
    buf[i] = (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
  }
  return Str(buf, s.len());
}

// Verifies (or, when capture is true, pins/resolves) a batch of journal roots with at most one
// directory scan per distinct readable parent.
static void lx_check_roots(Arena& a, Slice<RootCheck> roots, bool capture) {
  if (!roots.len) return;
  ArenaScope scope(scratch());
  struct ParentList {
    u32 head, tail;
  };
  HashMap<Str, ParentList> parent_lists;
  Array<u32> next_in_parent;
  Array<Str> parents;
  next_in_parent.resize((u32)roots.len);
  for (u32 i = 0; i < roots.len; i++) {
    roots[i].ok = false;
    roots[i].pinned = false;
    roots[i].resolved = {};
    next_in_parent[i] = ~0u;
    Str trimmed = fs_trim_end(roots[i].path);
    Str parent = path_parent(trimmed);
    Str leaf = path_name(trimmed);
    if (!parent.len() || !leaf.len() || leaf == "." || leaf == "..") continue;
    if (ParentList* pl = parent_lists.find(parent)) {
      next_in_parent[pl->tail] = i;
      pl->tail = i;
    } else {
      parent_lists.set(parent, {i, i});
      parents.push(parent);
    }
  }

  u64 pin_batch = 0;
  for (Str parent : parents) {
    ArenaScope pscope(scratch());
    u32 head = parent_lists.find(parent)->head;
    int dirfd = open(px_path(scratch(), parent), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd < 0) {
      if (errno == EACCES) {
        if (capture && !pin_batch) pin_batch = lx_next_pin_batch();
        for (u32 i = head; i != ~0u; i = next_in_parent[i]) {
          if (capture) {
            roots[i].ok = lx_pin_root_name(roots[i].path, roots[i].entry, pin_batch);
            roots[i].pinned = roots[i].ok;
          } else {
            roots[i].ok = lx_verify_pinned_root(roots[i].path, roots[i].entry);
          }
        }
      }
      continue;
    }

    if (lx_dir_byte_exact(dirfd, parent)) {
      for (u32 i = head; i != ~0u; i = next_in_parent[i]) {
        Str leaf = path_name(fs_trim_end(roots[i].path));
        Entry now;
        if (lx_stat(dirfd, px_path(scratch(), leaf), leaf, &now, true) &&
            (!roots[i].entry.id || now.id == roots[i].entry.id) && fs_unchanged(roots[i].entry, now)) {
          roots[i].ok = true;
        }
      }
      close(dirfd);
      continue;
    }

    DIR* dir = fdopendir(dirfd);
    if (!dir) {
      close(dirfd);
      continue;
    }
    struct PendingRoot {
      u32 root_idx;
      Str leaf;
      u64 dev = 0;
      bool exact = false;
      Str resolved;
      u32 resolved_matches = 0;
      u32 next_exact = ~0u;
      u32 next_id = ~0u;
      u32 next_ci = ~0u;
    };
    Array<PendingRoot> items;
    HashMap<Str, u32> exact_map;
    HashMap<u64, u32> id_map;
    HashMap<Str, u32> ci_map;

    for (u32 i = head; i != ~0u; i = next_in_parent[i]) {
      u32 slot = items.len;
      PendingRoot& pr = items.emplace();
      pr.root_idx = i;
      pr.leaf = path_name(fs_trim_end(roots[i].path));
      if (u32* h = exact_map.find(pr.leaf)) {
        pr.next_exact = *h;
        *h = slot;
      } else {
        exact_map.set(pr.leaf, slot);
      }
      if (capture) {
        {
          ArenaScope lscope(scratch());
          struct stat st;
          Str lookup = lx_test_is_vfat_dir(parent) ? lx_ascii_lower(scratch(), pr.leaf) : pr.leaf;
          if (fstatat(dirfd, px_path(scratch(), lookup), &st, AT_SYMLINK_NOFOLLOW) == 0 && roots[i].entry.id &&
              (u64)st.st_ino == roots[i].entry.id && (S_ISDIR(st.st_mode) || st.st_nlink == 1)) {
            pr.dev = (u64)st.st_dev;
          }
        }
        if (roots[i].entry.id) {
          if (u32* h = id_map.find(roots[i].entry.id)) {
            pr.next_id = *h;
            *h = slot;
          } else {
            id_map.set(roots[i].entry.id, slot);
          }
        }
        Str low = lx_ascii_lower(scratch(), pr.leaf);
        if (u32* h = ci_map.find(low)) {
          pr.next_ci = *h;
          *h = slot;
        } else {
          ci_map.set(low, slot);
        }
      }
    }

    u32 remaining_exact = items.len;
    while (dirent* de = readdir(dir)) {
      __atomic_fetch_add(&g_lx_exact_name_visits, 1, __ATOMIC_RELAXED);
      Str dname = cstr(de->d_name);
      if (dname == "." || dname == "..") continue;
      if (u32* h = exact_map.find(dname)) {
        for (u32 s = *h; s != ~0u; s = items[s].next_exact) {
          if (!items[s].exact) {
            items[s].exact = true;
            remaining_exact--;
          }
        }
        if (!remaining_exact) break;
      }
      if (!capture) continue;
      u32* hid = id_map.find((u64)de->d_ino);
      ArenaScope cscope(scratch());
      u32* hci = ci_map.find(lx_ascii_lower(scratch(), dname));
      if (!hid && !hci) continue;

      auto try_candidate = [&](u32 s) {
        PendingRoot& pr = items[s];
        if (pr.exact) return;
        const Entry& want = roots[pr.root_idx].entry;
        if (!want.id || !pr.dev) return;
        ArenaScope tscope(scratch());
        struct stat cst, lst;
        if (fstatat(dirfd, de->d_name, &cst, AT_SYMLINK_NOFOLLOW) != 0) return;
        if ((u64)cst.st_dev != pr.dev || (u64)cst.st_ino != want.id) return;
        if (!S_ISDIR(cst.st_mode) && cst.st_nlink > 1) return;
        Str lookup = lx_test_is_vfat_dir(parent) ? lx_ascii_lower(scratch(), pr.leaf) : pr.leaf;
        if (fstatat(dirfd, px_path(scratch(), lookup), &lst, AT_SYMLINK_NOFOLLOW) != 0) return;
        if (lst.st_dev != cst.st_dev || lst.st_ino != cst.st_ino) return;
        if (!S_ISDIR(lst.st_mode) && lst.st_nlink > 1) return;
        Entry cand;
        if (!lx_stat(dirfd, de->d_name, dname, &cand, true)) return;
        if (cand.id != want.id || !fs_unchanged(want, cand)) return;
        if (pr.resolved_matches == 0) pr.resolved = fs_copy(a, dname);
        pr.resolved_matches++;
      };

      u32 seen_buf[8];
      u32 seen_len = 0;
      Array<u32> seen_extra;
      auto visit_slot = [&](u32 s) {
        for (u32 k = 0; k < seen_len; k++)
          if (seen_buf[k] == s) return;
        for (u32 prev : seen_extra)
          if (prev == s) return;
        if (seen_len < IW_COUNT(seen_buf)) seen_buf[seen_len++] = s;
        else seen_extra.push(s);
        try_candidate(s);
      };
      if (hid) {
        for (u32 s = *hid; s != ~0u; s = items[s].next_id) visit_slot(s);
      }
      if (hci) {
        for (u32 s = *hci; s != ~0u; s = items[s].next_ci) visit_slot(s);
      }
    }
    if (capture) {
      for (PendingRoot& pr : items) {
        if (pr.exact || pr.resolved_matches != 1 || !pr.resolved.len()) continue;
        const Entry& want = roots[pr.root_idx].entry;
        ArenaScope vscope(scratch());
        struct stat lst, rst;
        Str lookup = lx_test_is_vfat_dir(parent) ? lx_ascii_lower(scratch(), pr.leaf) : pr.leaf;
        bool valid = want.id && pr.dev && fstatat(dirfd, px_path(scratch(), lookup), &lst, AT_SYMLINK_NOFOLLOW) == 0 &&
                     (u64)lst.st_dev == pr.dev && (u64)lst.st_ino == want.id && (S_ISDIR(lst.st_mode) || lst.st_nlink == 1) &&
                     fstatat(dirfd, px_path(scratch(), pr.resolved), &rst, AT_SYMLINK_NOFOLLOW) == 0 &&
                     rst.st_dev == lst.st_dev && rst.st_ino == lst.st_ino && (S_ISDIR(rst.st_mode) || rst.st_nlink == 1);
        if (valid) {
          Entry now;
          valid = lx_stat(dirfd, px_path(scratch(), pr.resolved), pr.resolved, &now, true) && now.id == want.id &&
                  fs_unchanged(want, now);
        }
        if (!valid) {
          pr.resolved = {};
          pr.resolved_matches = 0;
        }
      }
    }
    closedir(dir);

    for (const PendingRoot& pr : items) {
      RootCheck& rc = roots[pr.root_idx];
      if (pr.exact) {
        rc.ok = true;
      } else if (capture && pr.resolved_matches == 1 && pr.resolved.len()) {
        rc.ok = true;
        rc.resolved = pr.resolved;
      }
    }
  }
}

// statx echoes the lookup spelling even on casefold mounts. Only the journal root needs
// this lookup; don't stat or retain its unrelated siblings.
static bool os_exact_name(Str path, const Entry& e) {
  ArenaScope scope(scratch());
  path = fs_trim_end(path);
  Str parent = path_parent(path);
  Str name = path_name(path);
  if (!parent.len() || !name.len() || name == "." || name == "..") return false;
  int dirfd = open(px_path(scratch(), parent), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (dirfd < 0) {
    if (errno == EACCES) return lx_verify_pinned_root(path, e);
    return false;
  }
  if (lx_dir_byte_exact(dirfd, parent)) {
    Entry now;
    bool ok = lx_stat(dirfd, px_path(scratch(), name), name, &now, true) &&
              (!e.id || now.id == e.id) && fs_unchanged(e, now);
    close(dirfd);
    return ok;
  }
  DIR* dir = fdopendir(dirfd);
  if (!dir) {
    close(dirfd);
    return false;
  }
  bool found = false;
  while (dirent* entry = readdir(dir)) {
    __atomic_fetch_add(&g_lx_exact_name_visits, 1, __ATOMIC_RELAXED);
    if (name == cstr(entry->d_name)) {
      found = true;
      break;
    }
  }
  closedir(dir);
  return found;
}

static bool lx_ascii_case_alias(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++) {
    u8 x = (u8)a[i], y = (u8)b[i];
    if (x == y) continue;
    if (x >= 128 || y >= 128 || fs_fold(x) != fs_fold(y)) return false;
  }
  return true;
}

// Only names of the verified object are candidates. Prefer an exact directory entry, then a
// unique ASCII case match; for other filesystem folding rules require a single candidate.
static Str lx_listed_leaf(Arena& a, Str path, const struct stat& want) {
  DIR* dir = opendir(px_path(a, path_parent(path)));
  if (!dir) return {};
  Str requested = path_name(path), found, folded;
  bool ambiguous = false, ambiguous_fold = false, incomplete = false;
  for (;;) {
    errno = 0;
    struct dirent* ent = readdir(dir);
    if (!ent) {
      if (errno || incomplete) found = {};
      else if (ambiguous) found = ambiguous_fold ? Str{} : folded;
      break;
    }
    Str name = cstr(ent->d_name);
    if (name == "." || name == "..") continue;
    struct stat item;
    if (fstatat(dirfd(dir), ent->d_name, &item, AT_SYMLINK_NOFOLLOW)) {
      incomplete = true;
      continue;
    }
    if (want.st_dev != item.st_dev || want.st_ino != item.st_ino) continue;
    if (name == requested) {
      found = requested;
      break;
    }
    if (lx_ascii_case_alias(requested, name)) {
      if (folded.len()) ambiguous_fold = true;
      else folded = fs_copy(a, name);
    }
    if (found.len()) ambiguous = true;
    else found = fs_copy(a, name);
  }
  closedir(dir);
  return found;
}

// Read the leaf from the kernel's resolved dentry, not the caller's spelling. O_PATH works for
// unreadable files and O_NOFOLLOW keeps the identity of a final symbolic link.
static bool g_fs_test_no_proc_leaf;

static Str os_stored_leaf(Arena& a, Str path, const Entry&) {
  int fd = open(px_path(a, path), O_PATH | O_NOFOLLOW | O_CLOEXEC);
  if (fd < 0) return {};
  char proc[64], resolved[4096];
  snprintf(proc, sizeof proc, "/proc/self/fd/%d", fd);
  ssize_t n = -1;
  if (!fs_load(&g_fs_test_no_proc_leaf)) n = readlink(proc, resolved, sizeof resolved);
  Str leaf;
  if (n > 0 && (usize)n < sizeof resolved) leaf = fs_copy(a, path_name(Str(resolved, (usize)n)));
  else {
    struct stat item;
    if (!fstat(fd, &item)) leaf = lx_listed_leaf(a, path, item);
  }
  close(fd);
  return leaf;
}

// The file id alone: a case-insensitive folder (ext4 casefold, vfat) finds the entry under another
// case of its name; a hard link of src there is another entry, and op_rename_case's renames
// without replacing (RENAME_NOREPLACE) refuse it.
static bool os_same_entry(Str src, const Entry&, Str dst, const Entry&) { return os_same_file(src, dst, false); }

// ---------------------------------------------------------------------------------------------
// Watching: one inotify instance, one thread.

static constexpr u32 kLxWatchMask = IN_CREATE | IN_DELETE | IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE | IN_MOVED_FROM | IN_MOVED_TO |
                                    IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR;

struct LxPair {
  int wd;
  Watch* w;
  String rel;  // the folder below w->path, '/'-separated; empty: w->path itself
};

// A recursive watch's state (Watch::os), under LxWatcher::lock.
struct LxTree {
  u32 folders = 0;       // pairs
  bool limited = false;  // Limited went out
};

// The folders one recursive watch watches at most (a variable for the tests).
static u32 g_lx_watch_limit = kWatchFolders;

// How long an IN_MOVED_FROM waits for its matching IN_MOVED_TO before emitting Removed.
// Linux queues the two halves separately in fsnotify_move(), so poll()/read() can observe
// IN_MOVED_FROM + EAGAIN before IN_MOVED_TO is enqueued on another core (#282).
static constexpr u64 kLxMovePairNs = 50'000'000ull;
static constexpr u32 kLxMaxPendingFrom = 256;

struct LxPendingFrom {
  int wd = -1;
  u32 cookie = 0;
  bool dir = false;
  u64 deadline_ns = 0;
  String name;
};

// Heap state: no destructors run at exit while the thread may still use it.
struct LxWatcher {
  FsMutex lock;
  int fd = -1;    // inotify
  int wake = -1;  // eventfd: stop requests are waiting
  Array<LxPair> pairs;  // under lock: watches by descriptor (one folder watched twice shares one)
  Array<Watch*> stops;  // under lock
  u8* buf = nullptr;
  // Unpaired IN_MOVED_FROM events waiting for IN_MOVED_TO with the same cookie (watcher thread only).
  Array<LxPendingFrom> pending_from;
};

static struct {
  FsMutex lock;
  bool tried;
  LxWatcher* w;
} g_lx_watch;

static void lx_watch_main();

static LxWatcher* lx_watcher() {
  fs_lock(g_lx_watch.lock);
  if (!g_lx_watch.tried) {
    g_lx_watch.tried = true;
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    int wake = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (fd >= 0 && wake >= 0) {
      LxWatcher* x = heap_new<LxWatcher>();
      x->fd = fd;
      x->wake = wake;
      x->buf = (u8*)heap_alloc(64 << 10);
      g_lx_watch.w = x;
      thread_start([] { lx_watch_main(); }, "fs watcher");
    } else {
      if (fd >= 0) close(fd);
      if (wake >= 0) close(wake);
    }
  }
  LxWatcher* x = g_lx_watch.w;
  fs_unlock(g_lx_watch.lock);
  return x;
}

// Under x->lock (watcher thread): removes pair i, and (rm) its descriptor from inotify unless
// another pair uses it. Drops any unpaired IN_MOVED_FROM on wd once no pair references it.
static void lx_unpair_at(LxWatcher* x, u32 i, bool rm) {
  int wd = x->pairs[i].wd;
  LxTree* t = (LxTree*)x->pairs[i].w->os;
  if (t && t->folders) t->folders--;
  x->pairs.remove_swap(i);
  for (const LxPair& p : x->pairs)
    if (p.wd == wd) return;
  if (rm) inotify_rm_watch(x->fd, wd);
  for (u32 j = x->pending_from.len; j-- > 0;)
    if (x->pending_from[j].wd == wd) x->pending_from.remove(j);
}

// Under x->lock: removes every pair of w.
static void lx_unpair(LxWatcher* x, Watch* w) {
  for (u32 i = x->pairs.len; i-- > 0;)
    if (x->pairs[i].w == w) lx_unpair_at(x, i, true);
}

// Watcher thread, w's pairs gone: lets go of it.
static void lx_release(Watch* w) {
  heap_delete((LxTree*)w->os);
  w->os = nullptr;
  watch_post_released(w);
}

// A name below w->path from the folder it is in and its name there.
static Str lx_rel(Arena& a, Str rel, Str name) { return rel.len() ? path_join(a, rel, name) : name; }

// Whether rel is dir or below it.
static bool lx_under(Str rel, Str dir) {
  return rel.len() >= dir.len() && memcmp(rel.ptr, dir.ptr, dir.len()) == 0 && (rel.len() == dir.len() || rel[dir.len()] == '/');
}

// Watches the folder rel (below w->path) for w. Returns its descriptor; -1 if it cannot be watched
// (past the limits, a recursive watch says so with Limited, once).
static int lx_add(LxWatcher* x, Watch* w, Str rel) {
  ArenaScope scope(scratch());
  const char* path = px_path(scratch(), rel.len() ? path_join(scratch(), w->path.str(), rel) : w->path.str());
  LxTree* t = (LxTree*)w->os;
  bool limited = false;
  int wd = -1;
  fs_lock(x->lock);
  if (t && rel.len() && t->folders >= g_lx_watch_limit) {
    limited = true;
  } else {
    wd = inotify_add_watch(x->fd, path, kLxWatchMask | (rel.len() ? (u32)IN_DONT_FOLLOW : 0u));
    if (wd < 0) {
      limited = rel.len() && errno == ENOSPC;
    } else {
      LxPair* known = nullptr;
      for (LxPair& p : x->pairs)
        if (p.wd == wd && p.w == w) known = &p;
      if (!known) {
        known = &x->pairs.push({wd, w, {}});
        if (t) t->folders++;
      }
      known->rel.clear();  // a folder found again under another name (a move) takes the new one
      known->rel.append(rel);
    }
  }
  limited = limited && t && !t->limited;
  if (limited) t->limited = true;
  fs_unlock(x->lock);
  if (limited) watch_push(w, ChangeKind::Limited, {});
  return wd;
}

// Watches the folders below rel (itself watched already), depth first. report: Added for every
// entry found (rel just appeared: what was made in it before its watch has no event of its own).
static void lx_add_tree(LxWatcher* x, Watch* w, Str rel, bool report) {
  Array<String> todo;
  todo.push(String(rel));
  while (todo.len) {
    String at;
    swap(at.buf, todo.last().buf);
    todo.pop();
    ArenaScope scope(scratch());
    DIR* d = opendir(px_path(scratch(), at.len() ? path_join(scratch(), w->path.str(), at.str()) : w->path.str()));
    if (!d) continue;
    while (struct dirent* de = readdir(d)) {
      Str name = cstr(de->d_name);
      if (name == "." || name == "..") continue;
      Str sub = lx_rel(scratch(), at.str(), name);
      bool dir = de->d_type == DT_DIR;
      if (report || de->d_type == DT_UNKNOWN) {
        Entry info;
        if (!lx_stat(AT_FDCWD, px_path(scratch(), path_join(scratch(), w->path.str(), sub)), sub, &info, true)) continue;
        if (de->d_type == DT_UNKNOWN) dir = (info.flags & EntryDir) && !(info.flags & EntryLink);
        if (report) watch_push(w, ChangeKind::Added, sub, &info);
      }
      if (dir && lx_add(x, w, sub) >= 0) todo.push(String(sub));
    }
    closedir(d);
  }
}

// Forgets the folders of w at rel and below (removed, or moved out).
static void lx_drop(LxWatcher* x, Watch* w, Str rel) {
  fs_lock(x->lock);
  for (u32 i = x->pairs.len; i-- > 0;) {
    const LxPair& p = x->pairs[i];
    if (p.w == w && p.rel.len() && lx_under(p.rel.str(), rel)) lx_unpair_at(x, i, true);
  }
  fs_unlock(x->lock);
}

// The folders of w at from and below moved to to (their inotify watches go with them).
static void lx_retarget(LxWatcher* x, Watch* w, Str from, Str to) {
  fs_lock(x->lock);
  for (LxPair& p : x->pairs)
    if (p.w == w && p.rel.len() && lx_under(p.rel.str(), from)) {
      String r(to);
      r.append(Str(p.rel.str().ptr + from.len(), p.rel.len() - from.len()));
      swap(p.rel.buf, r.buf);
    }
  fs_unlock(x->lock);
}

static void watch_os_start(Watch* w) {
  LxWatcher* x = lx_watcher();
  if (!x) {
    watch_start_failed(w);
    return;
  }
  if (w->recursive) w->os = heap_new<LxTree>();
  if (lx_add(x, w, {}) < 0) {
    heap_delete((LxTree*)w->os);
    w->os = nullptr;
    watch_start_failed(w);
    return;
  }
  if (w->recursive) lx_add_tree(x, w, {}, false);
  if (!watch_started(w)) watch_os_stop(w);  // stopped while starting: the watcher thread undoes it
}

static void watch_os_stop(Watch* w) {
  LxWatcher* x = g_lx_watch.w;
  fs_lock(x->lock);
  x->stops.push(w);
  fs_unlock(x->lock);
  u64 one = 1;
  ssize_t n = write(x->wake, &one, sizeof one);
  (void)n;
}

// Watcher thread.
static void lx_watch_stops(LxWatcher* x) {
  for (;;) {
    fs_lock(x->lock);
    if (!x->stops.len) {
      fs_unlock(x->lock);
      return;
    }
    Watch* w = x->stops.last();
    x->stops.pop();
    lx_unpair(x, w);
    fs_unlock(x->lock);
    lx_release(w);
  }
}

// Watcher thread: the folder of wd went away (deleted, moved, unmounted). The watches of it are
// Gone; recursive ones with it below forget it once inotify does (ignored; its parent's events
// tell the app).
static void lx_watch_gone(LxWatcher* x, int wd, bool ignored) {
  if (ignored) {
    fs_lock(x->lock);
    for (u32 i = x->pairs.len; i-- > 0;)
      if (x->pairs[i].wd == wd && x->pairs[i].rel.len()) lx_unpair_at(x, i, false);
    fs_unlock(x->lock);
  }
  for (;;) {
    Watch* w = nullptr;
    fs_lock(x->lock);
    for (const LxPair& p : x->pairs)
      if (p.wd == wd && !p.rel.len()) w = p.w;
    fs_unlock(x->lock);
    if (!w) return;
    while (fs_load(&w->state) == kWatchStarting) sched_yield();  // the starter is a few instructions from done
    bool mine = fs_cas(&w->state, (u32)kWatchRunning, (u32)kWatchStopped);
    if (mine) watch_push(w, ChangeKind::Gone, {});
    fs_lock(x->lock);
    lx_unpair(x, w);
    fs_unlock(x->lock);
    if (mine) lx_release(w);
    // Otherwise its stop request is queued: lx_watch_stops releases it.
  }
}

// The watches of wd and where it is below them (copied out of the lock into scratch; only this
// thread removes them).
struct LxHit {
  Watch* w;
  Str rel;
};

static u32 lx_watches_of(LxWatcher* x, int wd, LxHit* out, u32 cap) {
  u32 n = 0;
  fs_lock(x->lock);
  for (const LxPair& p : x->pairs)
    if (p.wd == wd && n < cap) out[n++] = {p.w, fs_copy(scratch(), p.rel.str())};
  fs_unlock(x->lock);
  return n;
}

// One change for w; names relative to w->path. dir: the entry is a folder.
static void lx_watch_push_to(LxWatcher* x, Watch* w, ChangeKind kind, Str name, Str old_name, bool dir) {
  bool tree = dir && w->recursive;
  if (kind == ChangeKind::Removed) {
    watch_push(w, kind, name);
    if (tree) lx_drop(x, w, name);
    return;
  }
  Entry e;
  if (!lx_stat(AT_FDCWD, px_path(scratch(), path_join(scratch(), w->path.str(), name)), name, &e, true)) {
    // Gone again: its removal (or next rename) follows. A rename's old name is gone either way.
    if (kind == ChangeKind::Renamed) {
      watch_push(w, ChangeKind::Removed, old_name);
      if (tree) lx_drop(x, w, old_name);
    }
    return;
  }
  if (kind == ChangeKind::Renamed && tree) lx_retarget(x, w, old_name, name);
  watch_push(w, kind, name, &e, old_name);
  if (kind == ChangeKind::Added && tree && lx_add(x, w, name) >= 0) lx_add_tree(x, w, name, true);
}

static void lx_watch_push(LxWatcher* x, int wd, ChangeKind kind, Str name, bool dir) {
  ArenaScope scope(scratch());
  LxHit hits[16];
  u32 n = lx_watches_of(x, wd, hits, IW_COUNT(hits));
  for (u32 i = 0; i < n; i++) lx_watch_push_to(x, hits[i].w, kind, lx_rel(scratch(), hits[i].rel, name), {}, dir);
}

// A rename's two halves: Renamed for the watches that see both folders, Removed or Added for those
// that see one (a recursive watch sees moves between its folders as renames).
static void lx_watch_rename(LxWatcher* x, int from_wd, Str from_name, int to_wd, Str to_name, bool dir) {
  ArenaScope scope(scratch());
  LxHit from[16], to[16];
  u32 nf = lx_watches_of(x, from_wd, from, IW_COUNT(from));
  u32 nt = lx_watches_of(x, to_wd, to, IW_COUNT(to));
  for (u32 i = 0; i < nf; i++) {
    Str old_name = lx_rel(scratch(), from[i].rel, from_name);
    u32 j = 0;
    while (j < nt && to[j].w != from[i].w) j++;
    if (j < nt) {
      to[j].w = nullptr;
      lx_watch_push_to(x, from[i].w, ChangeKind::Renamed, lx_rel(scratch(), to[j].rel, to_name), old_name, dir);
    } else {
      lx_watch_push_to(x, from[i].w, ChangeKind::Removed, old_name, {}, dir);
    }
  }
  for (u32 j = 0; j < nt; j++)
    if (to[j].w) lx_watch_push_to(x, to[j].w, ChangeKind::Added, lx_rel(scratch(), to[j].rel, to_name), {}, dir);
}

static void lx_watch_flush_from_at(LxWatcher* x, u32 i) {
  int wd = x->pending_from[i].wd;
  bool dir = x->pending_from[i].dir;
  String name;
  swap(name.buf, x->pending_from[i].name.buf);
  x->pending_from.remove(i);
  lx_watch_push(x, wd, ChangeKind::Removed, name.str(), dir);
}

static void lx_watch_flush_from_name(LxWatcher* x, int wd, Str name) {
  for (;;) {
    u32 hit = x->pending_from.len;
    for (u32 i = 0; i < x->pending_from.len; i++) {
      if (x->pending_from[i].wd == wd && x->pending_from[i].name.str() == name) {
        hit = i;
        break;
      }
    }
    if (hit == x->pending_from.len) return;
    lx_watch_flush_from_at(x, hit);
  }
}

static void lx_watch_flush_expired(LxWatcher* x, u64 now) {
  for (;;) {
    u32 hit = x->pending_from.len;
    for (u32 i = 0; i < x->pending_from.len; i++) {
      if (x->pending_from[i].deadline_ns <= now) {
        hit = i;
        break;
      }
    }
    if (hit == x->pending_from.len) return;
    lx_watch_flush_from_at(x, hit);
  }
}

static int lx_watch_timeout_ms(const LxWatcher* x) {
  if (!x->pending_from.len) return -1;
  u64 earliest = x->pending_from[0].deadline_ns;
  for (u32 i = 1; i < x->pending_from.len; i++)
    if (x->pending_from[i].deadline_ns < earliest) earliest = x->pending_from[i].deadline_ns;
  u64 now = time_ns();
  if (now >= earliest) return 0;
  u64 ms = (earliest - now + 999'999ull) / 1'000'000ull;
  return ms > (u64)INT32_MAX ? (int)INT32_MAX : (int)ms;
}

static void lx_watch_events(LxWatcher* x) {
  for (;;) {
    ssize_t n = read(x->fd, x->buf, 64 << 10);
    if (n <= 0) break;
    for (ssize_t at = 0; at < n;) {
      const struct inotify_event* ev = (const struct inotify_event*)(x->buf + at);
      at += (ssize_t)(sizeof(struct inotify_event) + ev->len);
      Str name = ev->len ? cstr(ev->name) : Str();
      u32 m = ev->mask;
      bool dir = (m & IN_ISDIR) != 0;
      if (m & IN_Q_OVERFLOW) {
        lx_watch_flush_expired(x, UINT64_MAX);
        // Every watch relists; recursive ones also look for the folders they missed.
        fs_lock(x->lock);
        Array<Watch*> all;
        for (const LxPair& p : x->pairs)
          if (!p.rel.len()) all.push(p.w);
        fs_unlock(x->lock);
        for (Watch* w : all) {
          watch_push(w, ChangeKind::Rescan, {});
          if (w->recursive) lx_add_tree(x, w, {}, false);
        }
        continue;
      }
      if (m & (IN_DELETE_SELF | IN_MOVE_SELF | IN_UNMOUNT | IN_IGNORED)) {
        lx_watch_gone(x, ev->wd, (m & IN_IGNORED) != 0);
        continue;
      }
      if (m & IN_MOVED_FROM) {
        lx_watch_flush_from_name(x, ev->wd, name);
        if (!ev->cookie) {
          lx_watch_push(x, ev->wd, ChangeKind::Removed, name, dir);
          continue;
        }
        if (x->pending_from.len >= kLxMaxPendingFrom) lx_watch_flush_from_at(x, 0);
        LxPendingFrom p;
        p.wd = ev->wd;
        p.cookie = ev->cookie;
        p.dir = dir;
        p.deadline_ns = time_ns() + kLxMovePairNs;
        p.name.append(name);
        x->pending_from.push(move(p));
      } else if (m & IN_MOVED_TO) {
        u32 hit = x->pending_from.len;
        if (ev->cookie) {
          for (u32 i = x->pending_from.len; i-- > 0;) {
            if (x->pending_from[i].cookie == ev->cookie) {
              hit = i;
              break;
            }
          }
        }
        if (hit < x->pending_from.len) {
          int from_wd = x->pending_from[hit].wd;
          String from_name;
          swap(from_name.buf, x->pending_from[hit].name.buf);
          x->pending_from.remove(hit);
          lx_watch_flush_from_name(x, ev->wd, name);
          lx_watch_rename(x, from_wd, from_name.str(), ev->wd, name, dir);
        } else {
          lx_watch_flush_from_name(x, ev->wd, name);
          lx_watch_push(x, ev->wd, ChangeKind::Added, name, dir);
        }
      } else if (m & IN_CREATE) {
        lx_watch_flush_from_name(x, ev->wd, name);
        lx_watch_push(x, ev->wd, ChangeKind::Added, name, dir);
      } else if (m & IN_DELETE) {
        lx_watch_flush_from_name(x, ev->wd, name);
        lx_watch_push(x, ev->wd, ChangeKind::Removed, name, dir);
      } else if (m & (IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE)) {
        if (name.len()) lx_watch_push(x, ev->wd, ChangeKind::Modified, name, dir);
      }
    }
  }
}

// Drains x->fd when poll() reported POLLIN or any pending IN_MOVED_FROM reached its deadline,
// so an IN_MOVED_TO that arrived after poll() (during stops or a held watch gate) pairs before
// expired entries flush as Removed.
static void lx_watch_dispatch(LxWatcher* x, bool fd_ready, u64 now) {
  bool drain = fd_ready;
  if (!drain) {
    for (const LxPendingFrom& p : x->pending_from) {
      if (p.deadline_ns <= now) {
        drain = true;
        break;
      }
    }
  }
  if (drain) {
    fs_test_watch_gate();
    lx_watch_events(x);
  }
  if (x->pending_from.len) lx_watch_flush_expired(x, now);
}

static void lx_watch_main() {
  LxWatcher* x = g_lx_watch.w;
  for (;;) {
    struct pollfd fds[2] = {{x->fd, POLLIN, 0}, {x->wake, POLLIN, 0}};
    if (poll(fds, 2, lx_watch_timeout_ms(x)) < 0) continue;  // EINTR
    if (fds[1].revents & POLLIN) {
      u64 count;
      ssize_t n = read(x->wake, &count, sizeof count);
      (void)n;
      lx_watch_stops(x);
    }
    lx_watch_dispatch(x, (fds[0].revents & POLLIN) != 0, time_ns());
  }
}

// ---------------------------------------------------------------------------------------------
// Operations

static bool os_rename(Str from, Str to, bool replace, OsResult* res) {
  ArenaScope scope(scratch());
  to = lx_test_vfat_lower(scratch(), to);
  const char* f = px_path(scratch(), from);
  const char* t = px_path(scratch(), to);
  if (renameat2(AT_FDCWD, f, AT_FDCWD, t, replace ? 0u : (unsigned)RENAME_NOREPLACE) == 0) return true;
  if (errno != EINVAL && errno != ENOSYS) return px_fail(res);
  // A file system without RENAME_NOREPLACE: check, then rename.
  struct stat st;
  if (!replace && lstat(t, &st) == 0) return px_fail(res, EEXIST);
  if (rename(f, t) != 0) return px_fail(res);
  return true;
}

static bool os_copy_file(Op* op, Str from, Str to, OsResult* res) {
  int src, dst;
  struct stat st;
  if (!px_copy_open(from, to, &src, &dst, &st, res)) return false;
  bool ok = true;
  u64 copied = 0;
  for (;;) {
    if (op_cancelled(op)) {
      res->error = Error::Cancelled;
      ok = false;
      break;
    }
    ssize_t n = copy_file_range(src, nullptr, dst, nullptr, 8 << 20, 0);
    if (n < 0) {
      if (errno == EINTR) continue;
      if (copied == 0 && (errno == EXDEV || errno == EINVAL || errno == ENOSYS || errno == EOPNOTSUPP || errno == EBADF))
        ok = px_copy_loop(op, src, dst, 0, res);  // a file system that refuses it
      else
        ok = px_fail(res);
      break;
    }
    if (n == 0) break;
    copied += (u64)n;
    op_copied(op, copied);
  }
  return px_copy_close(to, src, dst, st, ok, res);
}

// The copy has none of its source's (only what its folder gives every new file: a default ACL,
// a security label), so the target's take their place: its ACL (system.posix_acl_access) too.
static void px_keep_xattrs(const char* dst, int fd) {
  ArenaScope scope(scratch());
  ssize_t n = llistxattr(dst, nullptr, 0);
  if (n <= 0) return;
  char* names = (char*)arena_alloc(scratch(), (usize)n, 1);
  n = llistxattr(dst, names, (usize)n);
  for (ssize_t i = 0; i < n;) {
    const char* name = names + i;
    i += (ssize_t)strnlen(name, (usize)(n - i)) + 1;
    ssize_t size = lgetxattr(dst, name, nullptr, 0);
    if (size < 0) continue;
    void* value = arena_alloc(scratch(), (usize)size + 1, 1);
    size = lgetxattr(dst, name, value, (usize)size);
    if (size >= 0) fsetxattr(fd, name, value, (usize)size, 0);  // where the user may (security.*: best effort)
  }
}

// ---------------------------------------------------------------------------------------------
// The freedesktop.org trash

// $XDG_DATA_HOME/Trash, else ~/.local/share/Trash.
static Str lx_home_trash(Arena& a) {
  Str data = platform::known_folder(a, platform::Folder::Data);
  return data.len() ? path_join(a, data, "Trash") : Str();
}

// Percent-encodes path for a .trashinfo Path= line ('/' stays).
static void lx_uri_path(String& out, Str path) {
  static const char hex[] = "0123456789ABCDEF";
  for (char c : path) {
    u8 b = (u8)c;
    bool keep = (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z') || (b >= '0' && b <= '9') || b == '-' || b == '_' || b == '.' ||
                b == '~' || b == '/';
    if (keep) {
      out.append(c);
    } else {
      out.append('%');
      out.append(hex[b >> 4]);
      out.append(hex[b & 15]);
    }
  }
}

static bool lx_mkdir_private(Str path) {
  ArenaScope scope(scratch());
  return mkdir(px_path(scratch(), path), 0700) == 0 || errno == EEXIST;
}

// path and the folders above it that are missing (private, as XDG asks for its data folder).
static bool lx_mkdir_all(Str path) {
  if (lx_mkdir_private(path)) return true;
  if (errno != ENOENT) return false;
  Str parent = path_parent(path);
  return parent.len() && parent.len() < path.len() && lx_mkdir_all(parent) && lx_mkdir_private(path);
}

// The trash for an item on device dev: the home trash on its volume, else the volume's own
// (top/.Trash/uid when the administrator made it sticky, else top/.Trash-uid). *top: the volume's
// mount point for paths relative to it; empty for the home trash (absolute paths).
static Str lx_trash_for(Arena& a, Str path, dev_t dev, Str* top) {
  *top = {};
  Str home = lx_home_trash(a);
  struct stat st;
  if (home.len()) {
    lx_mkdir_all(home);  // the spec asks to create it when it is needed
    ArenaScope scope(scratch());
    if (stat(px_path(scratch(), home), &st) == 0 && st.st_dev == dev) return home;
  }
  // The mount point: the highest folder above path still on dev.
  Str mount = path_parent(path);
  for (;;) {
    Str up = path_parent(mount);
    ArenaScope scope(scratch());
    if (!up.len() || stat(px_path(scratch(), up), &st) != 0 || st.st_dev != dev) break;
    mount = up;
  }
  *top = mount;
  char uid[16];
  snprintf(uid, sizeof uid, "%u", (unsigned)getuid());
  Str shared = path_join(a, mount, ".Trash");
  {
    ArenaScope scope(scratch());
    if (lstat(px_path(scratch(), shared), &st) == 0 && S_ISDIR(st.st_mode) && (st.st_mode & S_ISVTX)) {
      Str mine = path_join(a, shared, cstr(uid));
      if (lx_mkdir_private(mine)) return mine;
    }
  }
  String own;
  own.append(".Trash-");
  own.append(cstr(uid));
  Str t = path_join(a, mount, own.str());
  return lx_mkdir_private(t) ? t : Str();
}

static void os_trash(Op* op) {
  Slice<const Str> sources = op->opts.sources;
  for (u32 i = 0; i < sources.len; i++) {
    if (op_cancelled(op)) break;
    ArenaScope scope(scratch());
    Str src = fs_trim_end(sources[i]);
    op_set_current(op, src);
    struct stat st;
    if (lstat(px_path(scratch(), src), &st) != 0) {
      OsResult r;
      px_fail(&r);
      op_failed(op, r, src);
      continue;
    }
    Str top;
    Str trash = lx_trash_for(scratch(), src, st.st_dev, &top);
    Str files = trash.len() ? path_join(scratch(), trash, "files") : Str();
    Str info = trash.len() ? path_join(scratch(), trash, "info") : Str();
    if (!trash.len() || !lx_mkdir_private(files) || !lx_mkdir_private(info)) {
      op_failed(op, Error::Unsupported, src);
      continue;
    }
    // Reserve a name: the .trashinfo file, created exclusively. A files/NAME left without one (by
    // another tool, a crash, a cleanup) is not replaced: the move refuses it and the next name is tried.
    Str name = path_name(src);
    String text;
    text.append("[Trash Info]\nPath=");
    lx_uri_path(text, top.len() ? sub(src, top.len() + (top[top.len() - 1] == '/' ? 0 : 1)) : src);
    time_t now = time(nullptr);
    struct tm tm;
    localtime_r(&now, &tm);
    text.appendf("\nDeletionDate=%04d-%02d-%02dT%02d:%02d:%02d\n", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                 tm.tm_min, tm.tm_sec);
    String chosen, info_path;
    Str target;
    OsResult r;
    bool moved = false;
    for (u32 k = 1; k < 100000; k++) {
      chosen.clear();
      chosen.append(name);
      if (k > 1) chosen.appendf(".%u", k);
      info_path.clear();
      info_path.append(path_join(scratch(), info, chosen.str()));
      info_path.append(".trashinfo");
      int fd = open(info_path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
      if (fd < 0) {
        if (errno == EEXIST) continue;
        px_fail(&r);
        break;
      }
      bool wrote = write(fd, text.c_str(), text.len()) == (ssize_t)text.len();
      close(fd);
      if (!wrote) {
        px_fail(&r, EIO);
        unlink(info_path.c_str());
        break;
      }
      target = path_join(scratch(), files, chosen.str());
      r = OsResult{};
      moved = os_rename(src, target, false, &r);
      if (moved) break;
      unlink(info_path.c_str());
      if (r.error != Error::Exists) break;
    }
    if (!moved) {
      if (r.error == Error::None) r.error = Error::Exists;  // every name taken
      op_failed(op, r, src);
      continue;
    }
    op_trashed(op, i, target);
    op->result.done++;
    op_advance(op, 1, 0);
  }
}

static bool os_restore(Str trashed, Str original, bool replace, OsResult* res) {
  px_make_parents(original);
  if (!os_rename(trashed, original, replace, res)) return false;
  // The trash's record of it: info/NAME.trashinfo next to files/NAME.
  Str files = path_parent(trashed);
  if (path_name(files) == "files") {
    ArenaScope scope(scratch());
    String info;
    info.append(path_join(scratch(), path_join(scratch(), path_parent(files), "info"), path_name(trashed)));
    info.append(".trashinfo");
    unlink(info.c_str());
  }
  return true;
}

// ---------------------------------------------------------------------------------------------
// Volumes, places and type names

// mountinfo escapes spaces, tabs, newlines and backslashes as \ooo.
static Str lx_unescape(Arena& a, Str s) {
  char* out = (char*)arena_alloc(a, s.len() + 1, 1);
  usize n = 0;
  for (usize i = 0; i < s.len(); i++) {
    if (s[i] == '\\' && i + 3 < s.len() + 0 && s[i + 1] >= '0' && s[i + 1] <= '3') {
      out[n++] = (char)(((s[i + 1] - '0') << 6) | ((s[i + 2] - '0') << 3) | (s[i + 3] - '0'));
      i += 3;
    } else {
      out[n++] = s[i];
    }
  }
  out[n] = 0;
  return {out, n};
}

static bool lx_pseudo_fs(Str type) {
  static const Str pseudo[] = {"proc", "sysfs", "devtmpfs", "devpts", "tmpfs", "cgroup", "cgroup2", "pstore", "bpf", "securityfs",
                               "debugfs", "tracefs", "configfs", "fusectl", "mqueue", "hugetlbfs", "autofs", "binfmt_misc", "nsfs",
                               "squashfs", "efivarfs", "rpc_pipefs", "nfsd", "ramfs", "selinuxfs", "overlay", "fuse.portal",
                               "fuse.gvfsd-fuse", "none"};
  for (Str p : pseudo)
    if (type == p) return true;
  return false;
}

static bool lx_hidden_mount(Str at) {
  if (at == "/") return false;
  static const Str hidden[] = {"/proc", "/sys", "/dev", "/run", "/snap", "/boot", "/var/lib", "/usr/lib/wsl", "/mnt/wsl", "/mnt/wslg",
                               "/init", "/tmp"};
  if (starts_with(at, "/run/media/")) return false;
  for (Str h : hidden)
    if (at == h || (starts_with(at, h) && at.len() > h.len() && at[h.len()] == '/')) return true;
  return false;
}

static VolumeKind lx_kind(Str type, Str at) {
  static const Str network[] = {"nfs", "nfs4", "cifs", "smb3", "smbfs", "fuse.sshfs", "afs", "ceph", "glusterfs", "fuse.rclone"};
  for (Str n : network)
    if (type == n) return VolumeKind::Network;
  if (type == "iso9660" || type == "udf") return VolumeKind::Optical;
  if (type == "9p" || type == "virtiofs" || type == "drvfs" || type == "vboxsf") return VolumeKind::Virtual;
  if (starts_with(at, "/media/") || starts_with(at, "/run/media/")) return VolumeKind::Removable;
  return VolumeKind::Fixed;
}

// The whole of a file read with read() (/proc files say their size is 0, so mapping them fails).
static bool lx_read_all(const char* path, Array<u8>* out) {
  out->clear();
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  for (;;) {
    out->reserve(out->len + 65536);
    ssize_t n = read(fd, out->data + out->len, out->cap - out->len);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) break;
    out->len += (u32)n;
  }
  close(fd);
  return true;
}

// Volume notifications: a thread in poll() on /proc/self/mountinfo, which reports POLLPRI (and
// POLLERR) when the mount table changed since the last poll.
static bool os_watch_volumes() {
  int fd = open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  thread_start(
      [fd] {
        for (;;) {
          struct pollfd p = {fd, POLLPRI, 0};
          if (poll(&p, 1, -1) <= 0) continue;  // EINTR
          if (p.revents & (POLLPRI | POLLERR)) volumes_changed();
        }
      },
      "fs volumes");
  return true;
}

static Slice<const Volume> lx_mountinfo_volumes(Arena& a, Str all, auto&& inspect) {
  Array<Volume> out;
  for (usize pos = 0; pos < all.len();) {
    isize nl = find(all, '\n', pos);
    Str line = sub(all, pos, nl < 0 ? all.len() - pos : (usize)nl - pos);
    pos = nl < 0 ? all.len() : (usize)nl + 1;
    // id parent major:minor root mount-point options [optional...] - type source super-options
    Str fields[16];
    u32 nf = 0;
    for (usize i = 0; i < line.len() && nf < IW_COUNT(fields);) {
      while (i < line.len() && line[i] == ' ') i++;
      usize j = i;
      while (j < line.len() && line[j] != ' ') j++;
      if (j > i) fields[nf++] = sub(line, i, j - i);
      i = j;
    }
    u32 dash = 0;
    for (u32 i = 6; i < nf; i++)
      if (fields[i] == "-") {
        dash = i;
        break;
      }
    if (!dash || dash + 2 >= nf) continue;
    Str at = lx_unescape(a, fields[4]);
    Str type = fields[dash + 1], source = lx_unescape(a, fields[dash + 2]);
    if (lx_pseudo_fs(type) || lx_hidden_mount(at)) continue;
    if (fields[3] != "/" && type != "btrfs") continue;  // a folder bound somewhere else (btrfs: a subvolume)
    // A later mount at the same place hides the earlier one.
    for (u32 i = 0; i < out.len; i++)
      if (out[i].path == at) {
        out.remove(i);
        break;
      }
    Volume v;
    v.path = at;
    v.fs = fs_copy(a, type);
    v.device = source;
    v.kind = lx_kind(type, at);
    if (at == "/") v.flags |= VolumeSystem;
    Str opts = fields[5];
    if (opts == "ro" || starts_with(opts, "ro,")) v.flags |= VolumeReadonly;
    inspect(v);
    out.push(v);
  }
  Volume* vs = arena_array<Volume>(a, out.len);
  for (u32 i = 0; i < out.len; i++) vs[i] = out[i];
  return {vs, out.len};
}

static Slice<const Volume> os_volumes(Arena& a) {
  Array<u8> text;
  if (!lx_read_all("/proc/self/mountinfo", &text)) return {};
  // Labels: /dev/disk/by-label/NAME links to the device.
  struct Label {
    Str device, label;
  };
  Array<Label> labels;
  if (DIR* d = opendir("/dev/disk/by-label")) {
    while (struct dirent* de = readdir(d)) {
      if (de->d_name[0] == '.') continue;
      char link[512], real[4096];
      snprintf(link, sizeof link, "/dev/disk/by-label/%s", de->d_name);
      if (!realpath(link, real)) continue;
      // udev escapes spaces and other bytes as \xHH.
      Str raw = cstr(de->d_name);
      char* lab = (char*)arena_alloc(a, raw.len() + 1, 1);
      usize n = 0;
      for (usize i = 0; i < raw.len(); i++) {
        if (raw[i] == '\\' && i + 3 < raw.len() && raw[i + 1] == 'x') {
          lab[n++] = (char)strtol(String(sub(raw, i + 2, 2)).c_str(), nullptr, 16);
          i += 3;
        } else {
          lab[n++] = raw[i];
        }
      }
      lab[n] = 0;
      labels.push({fs_copy(a, cstr(real)), Str(lab, n)});
    }
    closedir(d);
  }
  return lx_mountinfo_volumes(a, Str((const char*)text.data, text.len), [&](Volume& v) {
    {
      ArenaScope scope(scratch());
      char real[4096];
      Str dev = realpath(px_path(scratch(), v.device), real) ? cstr(real) : v.device;
      for (const Label& l : labels)
        if (l.device == dev) v.label = l.label;
    }
    struct statvfs sv;
    ArenaScope scope(scratch());
    if (statvfs(px_path(scratch(), v.path), &sv) == 0) {
      v.flags |= VolumeReady;
      v.total = (u64)sv.f_blocks * sv.f_frsize;
      v.free = (u64)sv.f_bfree * sv.f_frsize;
      v.available = (u64)sv.f_bavail * sv.f_frsize;
      if (sv.f_flag & ST_RDONLY) v.flags |= VolumeReadonly;
    }
  });
}

static Str os_place(Arena& a, PlaceKind k) {
  switch (k) {
    case PlaceKind::Home: return platform::known_folder(a, platform::Folder::Home);
    case PlaceKind::Desktop: return platform::known_folder(a, platform::Folder::Desktop);
    case PlaceKind::Documents: return platform::known_folder(a, platform::Folder::Documents);
    case PlaceKind::Downloads: return platform::known_folder(a, platform::Folder::Downloads);
    case PlaceKind::Pictures:
    case PlaceKind::Music:
    case PlaceKind::Videos: break;
  }
  Str home = platform::known_folder(a, platform::Folder::Home);
  if (!home.len()) return {};
  Str key = k == PlaceKind::Pictures ? Str("XDG_PICTURES_DIR") : k == PlaceKind::Music ? Str("XDG_MUSIC_DIR") : Str("XDG_VIDEOS_DIR");
  Str fallback = k == PlaceKind::Pictures ? Str("Pictures") : k == PlaceKind::Music ? Str("Music") : Str("Videos");
  Str config = platform::known_folder(a, platform::Folder::Config);
  Array<u8> file;
  if (config.len() && file_read(path_join(a, config, "user-dirs.dirs"), &file)) {
    Str v = platform::util::xdg_user_dir(a, Str((const char*)file.data, file.len), key, home);
    if (v.len()) return v;
  }
  return path_join(a, home, fallback);
}

static Str os_type_name(Arena&, Str) { return {}; }

}  // namespace iw::fs
