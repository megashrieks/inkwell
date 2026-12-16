// File system backend: macOS (Objective-C++, ARC). Included at the end of fs.cpp, after
// fs_posix.cpp.
//
// Listing: getattrlistbulk, which hands over names, kinds, sizes, times, flags and ids of many
// entries per call (an 8 KB first call, so the first batch comes at once, then 256 KB); a stat only
// for links (is the target a folder?).
// Watching: FSEvents with file events (CoreServices is loaded on first use), one serial dispatch
// queue for every stream; NoDefer delivers the first change of a quiet folder at once. FSEvents
// reports a rename as two paths without pairing them: changes come as Removed and Added. Recursive:
// the same stream (it covers the tree anyway), paths below the folder kept instead of dropped.
// Operations: renamex_np (RENAME_EXCL), clonefile on APFS (copies share their blocks until
// written) else read and write, NSFileManager trashItemAtURL (Finder's Put Back works).
// Volumes: getmntinfo without the volumes Finder hides (MNT_DONTBROWSE), names from getattrlist;
// changes from kqueue EVFILT_FS.
#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <dlfcn.h>
#include <sys/attr.h>
#include <sys/acl.h>
#include <sys/clonefile.h>
#include <sys/event.h>
#include <sys/mount.h>
#include <sys/param.h>
#include <sys/vnode.h>
#include <sys/xattr.h>
#include <copyfile.h>
#include <stdio.h>

namespace iw::fs {

// nil for bytes that are not UTF-8 (never an empty string: a URL made of one names the working
// directory).
static NSString* mac_ns(Str s) { return [[NSString alloc] initWithBytes:s.ptr length:s.len() encoding:NSUTF8StringEncoding]; }

// A file URL of the path's bytes as they are (whatever their encoding); nil when there is none.
static NSURL* mac_url(Str path, bool dir) {
  ArenaScope scope(scratch());
  return [NSURL fileURLWithFileSystemRepresentation:px_path(scratch(), path) isDirectory:dir relativeToURL:nil];
}

static Str mac_utf8(Arena& a, NSString* s) {
  const char* c = s.UTF8String;
  return c ? fs_copy(a, cstr(c)) : Str();
}

// Flags beyond the mode: hidden, locked, evicted to iCloud.
static u32 mac_flags(u32 flags, Str name, mode_t mode) {
  u32 f = px_flags(name, mode);
  if (flags & UF_HIDDEN) f |= EntryHidden;
  if (flags & (UF_IMMUTABLE | SF_IMMUTABLE)) f |= EntryReadonly;
#ifdef SF_DATALESS
  if (flags & SF_DATALESS) f |= EntryOffline;
#endif
  return f;
}

static void mac_link_target(int dirfd, const char* name, Entry* e) {
  struct stat st;
  if (fstatat(dirfd, name, &st, 0) == 0 && S_ISDIR(st.st_mode)) e->flags |= EntryDir;
}

// ---------------------------------------------------------------------------------------------
// Listing

struct MacDir {
  int fd;
};
static_assert(sizeof(MacDir) <= sizeof(DirReader::os), "MacDir fits the reader");

static DirectoryIdentity dir_identity(const DirReader* r) { return px_dir_identity(((const MacDir*)r->os)->fd); }

static bool dir_open(DirReader* r, Str path, OsResult* res) {
  MacDir* d = (MacDir*)r->os;
  ArenaScope scope(scratch());
  d->fd = open(px_path(scratch(), path), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (d->fd < 0) return px_fail(res);
  return true;
}

static bool dir_read(DirReader* r, EntrySink& sink, OsResult* res) {
  MacDir* d = (MacDir*)r->os;
  if (d->fd < 0) return false;
  struct attrlist al = {};
  al.bitmapcount = ATTR_BIT_MAP_COUNT;
  al.commonattr = ATTR_CMN_RETURNED_ATTRS | ATTR_CMN_NAME | ATTR_CMN_ERROR | ATTR_CMN_OBJTYPE | ATTR_CMN_CRTIME | ATTR_CMN_MODTIME |
                  ATTR_CMN_ACCTIME | ATTR_CMN_ACCESSMASK | ATTR_CMN_FLAGS | ATTR_CMN_FILEID;
  al.fileattr = ATTR_FILE_DATALENGTH;
  u32 size = (r->reads == 0 && r->first) ? r->first : r->cap;
  int n = getattrlistbulk(d->fd, &al, r->buf, size, 0);
  if (n < 0) return px_fail(res);
  if (n == 0) return false;
  r->reads++;
  // Each record: its length, the attributes returned, then those attributes in bit order (the
  // error right after the set), 4-byte aligned; the name lies after them, by offset.
  const u8* p = r->buf;
  for (int i = 0; i < n; i++) {
    u32 len;
    memcpy(&len, p, 4);
    const u8* f = p + 4;
    attribute_set_t got;
    memcpy(&got, f, sizeof got);
    f += sizeof got;
    u32 err = 0;
    if (got.commonattr & ATTR_CMN_ERROR) {
      memcpy(&err, f, 4);
      f += 4;
    }
    Str name;
    if (got.commonattr & ATTR_CMN_NAME) {
      attrreference_t ref;
      memcpy(&ref, f, sizeof ref);
      name = cstr((const char*)f + ref.attr_dataoffset);
      f += sizeof ref;
    }
    fsobj_type_t type = VNON;
    if (got.commonattr & ATTR_CMN_OBJTYPE) {
      memcpy(&type, f, 4);
      f += 4;
    }
    struct timespec created = {}, modified = {}, accessed = {};
    if (got.commonattr & ATTR_CMN_CRTIME) {
      memcpy(&created, f, sizeof created);
      f += sizeof created;
    }
    if (got.commonattr & ATTR_CMN_MODTIME) {
      memcpy(&modified, f, sizeof modified);
      f += sizeof modified;
    }
    if (got.commonattr & ATTR_CMN_ACCTIME) {
      memcpy(&accessed, f, sizeof accessed);
      f += sizeof accessed;
    }
    u32 access = 0, flags = 0;
    if (got.commonattr & ATTR_CMN_ACCESSMASK) {
      memcpy(&access, f, 4);
      f += 4;
    }
    if (got.commonattr & ATTR_CMN_FLAGS) {
      memcpy(&flags, f, 4);
      f += 4;
    }
    u64 id = 0;
    if (got.commonattr & ATTR_CMN_FILEID) {
      memcpy(&id, f, 8);
      f += 8;
    }
    off_t length = 0;
    if (got.fileattr & ATTR_FILE_DATALENGTH) {
      memcpy(&length, f, 8);
      f += 8;
    }
    p += len;
    if (!name.len()) continue;
    Entry* e = sink.add(name.ptr, name.len());
    mode_t mode = (mode_t)(access & 07777);
    switch (type) {
      case VDIR: mode |= S_IFDIR; break;
      case VREG: mode |= S_IFREG; break;
      case VLNK: mode |= S_IFLNK; break;
      default: mode |= S_IFIFO; break;  // devices, sockets, pipes: special
    }
    e->flags = mac_flags(flags, name, mode);
    e->size = type == VREG ? (u64)length : 0;
    e->modified = px_time(modified);
    e->created = px_time(created);
    e->accessed = px_time(accessed);
    e->id = id;
    if (type == VLNK && r->follow_links) mac_link_target(d->fd, e->name_ptr, e);
    (void)err;  // an entry whose attributes failed keeps what came (its name at least)
  }
  return true;
}

static void dir_close(DirReader* r) {
  MacDir* d = (MacDir*)r->os;
  if (d->fd >= 0) close(d->fd);
  d->fd = -1;
}

static void mac_fill(Entry* e, Str name, const struct stat& st) {
  e->flags = mac_flags(st.st_flags, name, st.st_mode);
  e->size = S_ISREG(st.st_mode) ? (u64)st.st_size : 0;
  e->modified = px_time(st.st_mtimespec);
  e->created = px_time(st.st_birthtimespec);
  e->accessed = px_time(st.st_atimespec);
  e->id = st.st_ino;
}

static bool os_stat_identity(Arena& a, Str path, Entry* e, ObjectIdentity* oid, OsResult* res) {
  *e = Entry{};
  if (oid) *oid = {};
  path = fs_trim_end(path);
  Str name = path_name(path);
  {
    ArenaScope scope(scratch());
    const char* p = px_path(scratch(), path);
    struct stat st;
    if (lstat(p, &st) != 0) return px_fail(res);
    mac_fill(e, name, st);
    if (oid) {
      oid->volume = (u64)st.st_dev;
      oid->object_low = (u64)st.st_ino;
      oid->valid = st.st_ino != 0;
    }
    if (S_ISLNK(st.st_mode)) mac_link_target(AT_FDCWD, p, e);
  }
  Str n = fs_copy(a, name);
  e->name_ptr = n.ptr;
  e->name_len = (u32)n.len();
  return true;
}

static bool os_stat(Arena& a, Str path, Entry* e, OsResult* res) {
  return os_stat_identity(a, path, e, nullptr, res);
}

// The name the folder stores for the item at path, which a case-insensitive volume also finds
// under other cases of it (os_stat keeps the name asked for); empty when unknown.
static Str os_stored_leaf(Arena& a, Str path, const Entry&) {
  struct {
    u32 length;
    attrreference_t name;
    char bytes[NAME_MAX * 3 + 1];
  } out;
  struct attrlist al = {};
  al.bitmapcount = ATTR_BIT_MAP_COUNT;
  al.commonattr = ATTR_CMN_NAME;
  int got;
  {
    ArenaScope scope(scratch());
    got = getattrlist(px_path(scratch(), path), &al, &out, sizeof out, FSOPT_NOFOLLOW);
  }
  if (got != 0) return {};  // not scratch with a scope from here: a may be scratch
  const char* name = (const char*)&out.name + out.name.attr_dataoffset;
  const char* end = (const char*)&out + min<usize>(out.length, sizeof out);
  if (name < out.bytes || name >= end) return {};
  return fs_copy(a, Str(name, strnlen(name, (usize)(end - name))));
}

static bool os_exact_name(Str path, const Entry& stat) {
  ArenaScope scope(scratch());
  return os_stored_leaf(scratch(), path, stat) == path_name(path);
}

// The same file, under its stored name: another case of the name finds the entry itself, a hard
// link of src has a stored name of its own. Unknown names leave it to the file id (renamex_np's
// RENAME_EXCL then refuses anything but the entry itself).
static bool os_same_entry(Str src, const Entry& se, Str dst, const Entry& de) {
  if (!os_same_file(src, dst, false)) return false;
  ArenaScope scope(scratch());
  Str a = os_stored_leaf(scratch(), src, se), b = os_stored_leaf(scratch(), dst, de);
  return !a.len() || !b.len() || a == b;
}

// ---------------------------------------------------------------------------------------------
// Watching: FSEvents, one serial queue for every stream.

struct MacFsEvents {
  bool tried;
  decltype(&FSEventStreamCreate) create;
  decltype(&FSEventStreamSetDispatchQueue) set_queue;
  decltype(&FSEventStreamStart) start;
  decltype(&FSEventStreamStop) stop;
  decltype(&FSEventStreamInvalidate) invalidate;
  decltype(&FSEventStreamRelease) release;
};

static struct {
  FsMutex lock;
  MacFsEvents api;
  dispatch_queue_t queue;
} g_mac_watch;

struct MacWatch {
  FSEventStreamRef stream = nullptr;
  String real;  // the folder's real path: FSEvents reports resolved paths (/private/var/...)
  // Names reported as there (by hash). FSEvents flags pile up per path, so a file written after
  // its creation still says "created": known names are Modified however their flags read.
  HashMap<u64, u8> known;
};

template<typename T> static bool mac_sym(void* lib, const char* name, T* out) {
  *out = lib ? (T)dlsym(lib, name) : nullptr;
  return *out != nullptr;
}

static bool mac_watch_init() {
  fs_lock(g_mac_watch.lock);
  MacFsEvents& f = g_mac_watch.api;
  if (!f.tried) {
    f.tried = true;
    void* lib = dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_LAZY | RTLD_LOCAL);
    bool ok = mac_sym(lib, "FSEventStreamCreate", &f.create) && mac_sym(lib, "FSEventStreamSetDispatchQueue", &f.set_queue) &&
              mac_sym(lib, "FSEventStreamStart", &f.start) && mac_sym(lib, "FSEventStreamStop", &f.stop) &&
              mac_sym(lib, "FSEventStreamInvalidate", &f.invalidate) && mac_sym(lib, "FSEventStreamRelease", &f.release);
    if (!ok) f.create = nullptr;
    else g_mac_watch.queue = dispatch_queue_create("iw.fs.watch", DISPATCH_QUEUE_SERIAL);
  }
  bool ok = f.create != nullptr;
  fs_unlock(g_mac_watch.lock);
  return ok;
}

// On the queue: the stream goes, and w with it.
static void mac_watch_finish(Watch* w) {
  MacWatch* mw = (MacWatch*)w->os;
  if (mw) {
    if (mw->stream) {
      g_mac_watch.api.stop(mw->stream);
      g_mac_watch.api.invalidate(mw->stream);
      g_mac_watch.api.release(mw->stream);
    }
    heap_delete(mw);
    w->os = nullptr;
  }
  watch_post_released(w);
}

static void mac_watch_event(Watch* w, const char* path, FSEventStreamEventFlags flags) {
  MacWatch* mw = (MacWatch*)w->os;
  if (flags & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagUserDropped | kFSEventStreamEventFlagKernelDropped)) {
    watch_push(w, ChangeKind::Rescan, {});
    return;
  }
  Str p = cstr(path);
  if (flags & kFSEventStreamEventFlagRootChanged) {
    // The folder itself was deleted or moved.
    while (fs_load(&w->state) == kWatchStarting) sched_yield();
    if (fs_cas(&w->state, (u32)kWatchRunning, (u32)kWatchStopped)) {
      watch_push(w, ChangeKind::Gone, {});
      mac_watch_finish(w);
    }
    return;
  }
  // FSEvents reports the whole tree below the folder: a flat watch takes its own entries only, a
  // recursive one names the rest by their path below it.
  Str real = mw->real.str();
  Str name;
  if (!w->recursive) {
    if (!fs_same_path(path_parent(p), real)) return;
    name = path_name(p);
  } else {
    if (!fs_inside(p, real)) return;
    name = Str(p.ptr + real.len(), p.len() - real.len());
    while (name.len() && name[0] == '/') name = Str(name.ptr + 1, name.len() - 1);
    if (!name.len()) return;  // the folder itself
  }
  u64 h = hash_of(name);
  ArenaScope scope(scratch());
  struct stat st;
  if (lstat(path, &st) != 0) {
    mw->known.remove(h);
    watch_push(w, ChangeKind::Removed, name);
    return;
  }
  Entry e;
  mac_fill(&e, name, st);
  if (S_ISLNK(st.st_mode)) mac_link_target(AT_FDCWD, path, &e);
  bool fresh = (flags & (kFSEventStreamEventFlagItemCreated | kFSEventStreamEventFlagItemRenamed)) && !mw->known.contains(h);
  if (mw->known.len > 100000) mw->known.clear();  // bounded; at worst a later write reads as Added
  mw->known.set(h, 1);
  watch_push(w, fresh ? ChangeKind::Added : ChangeKind::Modified, name, &e);
}

static void mac_watch_callback(ConstFSEventStreamRef, void* info, size_t count, void* paths, const FSEventStreamEventFlags flags[],
                               const FSEventStreamEventId[]) {
  Watch* w = (Watch*)info;
  if (!w->os) return;
  fs_test_watch_gate();
  char** list = (char**)paths;
  for (size_t i = 0; i < count && w->os; i++) mac_watch_event(w, list[i], flags[i]);
}

static void watch_os_start(Watch* w) {
  if (!mac_watch_init()) {
    watch_start_failed(w);
    return;
  }
  ArenaScope scope(scratch());
  char real[PATH_MAX];
  struct stat st;
  const char* path = px_path(scratch(), w->path.str());
  if (!realpath(path, real) || stat(real, &st) != 0 || !S_ISDIR(st.st_mode)) {
    watch_start_failed(w);
    return;
  }
  MacWatch* mw = heap_new<MacWatch>();
  mw->real.append(cstr(real));
  FSEventStreamRef stream = nullptr;
  @autoreleasepool {
    NSString* real_ns = mac_ns(mw->real.str());
    if (real_ns) {
      NSArray* list = @[ real_ns ];
      FSEventStreamContext ctx = {0, w, nullptr, nullptr, nullptr};
      stream = g_mac_watch.api.create(nullptr, mac_watch_callback, &ctx, (__bridge CFArrayRef)list, kFSEventStreamEventIdSinceNow, 0.03,
                                      kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer |
                                          kFSEventStreamCreateFlagWatchRoot);
    }
  }
  if (!stream) {
    heap_delete(mw);
    watch_start_failed(w);
    return;
  }
  mw->stream = stream;
  w->os = mw;
  g_mac_watch.api.set_queue(stream, g_mac_watch.queue);
  if (!g_mac_watch.api.start(stream)) {
    dispatch_sync(g_mac_watch.queue, ^{
      g_mac_watch.api.invalidate(stream);
      g_mac_watch.api.release(stream);
    });
    w->os = nullptr;
    heap_delete(mw);
    watch_start_failed(w);
    return;
  }
  if (!watch_started(w)) watch_os_stop(w);  // stopped while starting
}

static void watch_os_stop(Watch* w) {
  dispatch_async(g_mac_watch.queue, ^{
    mac_watch_finish(w);
  });
}

// ---------------------------------------------------------------------------------------------
// Operations

static bool os_rename(Str from, Str to, bool replace, OsResult* res) {
  ArenaScope scope(scratch());
  const char* f = px_path(scratch(), from);
  const char* t = px_path(scratch(), to);
  if (renamex_np(f, t, replace ? 0 : RENAME_EXCL) == 0) return true;
  if (errno != ENOTSUP && errno != EINVAL) return px_fail(res);
  // A file system without RENAME_EXCL: check, then rename.
  struct stat st;
  if (!replace && lstat(t, &st) == 0) return px_fail(res, EEXIST);
  if (rename(f, t) != 0) return px_fail(res);
  return true;
}

static bool os_copy_file(Op* op, Str from, Str to, OsResult* res) {
  {
    // APFS: a clone, done at once (data shared until written; metadata copied). Like the copy
    // below, never over something: clonefile fails with EEXIST when to exists.
    ArenaScope scope(scratch());
    const char* f = px_path(scratch(), from);
    const char* t = px_path(scratch(), to);
    if (clonefile(f, t, CLONE_NOFOLLOW) == 0) return true;
    if (errno != ENOTSUP && errno != EXDEV && errno != EINVAL) return px_fail(res);
  }
  int src, dst;
  struct stat st;
  if (!px_copy_open(from, to, &src, &dst, &st, res)) return false;
  bool ok = px_copy_loop(op, src, dst, 0, res);
  if (ok) fcopyfile(src, dst, nullptr, COPYFILE_XATTR | COPYFILE_ACL);  // extended attributes, resource forks, ACLs
  return px_copy_close(to, src, dst, st, ok, res);
}

// The copy's own extended attributes win (its resource fork, tags, quarantine); the target's others
// join them, all but a resource fork (it goes with the data it was written for). The ACL is the
// target's.
static void px_keep_xattrs(const char* dst, int fd) {
  ArenaScope scope(scratch());
  ssize_t n = listxattr(dst, nullptr, 0, XATTR_NOFOLLOW);
  if (n > 0) {
    char* names = (char*)arena_alloc(scratch(), (usize)n, 1);
    n = listxattr(dst, names, (usize)n, XATTR_NOFOLLOW);
    for (ssize_t i = 0; i < n;) {
      const char* name = names + i;
      i += (ssize_t)strnlen(name, (usize)(n - i)) + 1;
      if (strcmp(name, XATTR_RESOURCEFORK_NAME) == 0) continue;
      ssize_t size = getxattr(dst, name, nullptr, 0, 0, XATTR_NOFOLLOW);
      if (size < 0) continue;
      void* value = arena_alloc(scratch(), (usize)size + 1, 1);
      size = getxattr(dst, name, value, (usize)size, 0, XATTR_NOFOLLOW);
      if (size >= 0) fsetxattr(fd, name, value, (usize)size, 0, XATTR_CREATE);
    }
  }
  acl_t want = acl_get_link_np(dst, ACL_TYPE_EXTENDED);
  bool none = !want && errno == ENOENT;
  acl_t have = acl_get_fd_np(fd, ACL_TYPE_EXTENDED);
  if (!want && none && have) want = acl_init(0);  // none: the copy keeps none either
  if (want) acl_set_fd_np(fd, want, ACL_TYPE_EXTENDED);
  if (want) acl_free(want);
  if (have) acl_free(have);
}

static Error mac_ns_error(NSError* e) {
  if (!e) return Error::Io;
  if ([e.domain isEqualToString:NSCocoaErrorDomain]) {
    switch (e.code) {
      case NSFileNoSuchFileError:
      case NSFileReadNoSuchFileError: return Error::NotFound;
      case NSFileWriteNoPermissionError:
      case NSFileReadNoPermissionError: return Error::AccessDenied;
      case NSFileWriteOutOfSpaceError: return Error::NoSpace;
      case NSFileWriteVolumeReadOnlyError: return Error::ReadOnly;
      case NSFeatureUnsupportedError: return Error::Unsupported;
      case NSUserCancelledError: return Error::Cancelled;
    }
  }
  if ([e.domain isEqualToString:NSPOSIXErrorDomain]) return px_error((int)e.code);
  return Error::Io;
}

static void os_trash(Op* op) {
  Slice<const Str> sources = op->opts.sources;
  for (u32 i = 0; i < sources.len; i++) {
    if (op_cancelled(op)) break;
    op_set_current(op, sources[i]);
    @autoreleasepool {
      // From the path's bytes (fs_op_path made sure it is absolute): nothing to misread as the
      // working directory.
      Str path = fs_trim_end(sources[i]);
      struct stat st;
      bool dir;
      {
        ArenaScope scope(scratch());
        dir = lstat(px_path(scratch(), path), &st) == 0 && S_ISDIR(st.st_mode);
      }
      NSURL* url = mac_url(path, dir);
      NSURL* result = nil;
      NSError* error = nil;
      if (!url) {
        op_failed(op, Error::InvalidName, sources[i]);
      } else if ([[NSFileManager defaultManager] trashItemAtURL:url resultingItemURL:&result error:&error]) {
        ArenaScope scope(scratch());
        op_trashed(op, i, result.path ? mac_utf8(scratch(), result.path) : Str());
        op->result.done++;
        op_advance(op, 1, 0);
      } else {
        OsResult r;
        r.error = mac_ns_error(error);
        r.code = error ? (u32)error.code : 0;
        op_failed(op, r, sources[i]);
      }
    }
  }
}

static bool os_restore(Str trashed, Str original, bool replace, OsResult* res) {
  px_make_parents(original);
  return os_rename(trashed, original, replace, res);
}

// ---------------------------------------------------------------------------------------------
// Volumes, places and type names

// A volume's name, as Finder shows it ("Macintosh HD").
static Str mac_volume_name(Arena& a, const char* mount) {
  struct attrlist al = {};
  al.bitmapcount = ATTR_BIT_MAP_COUNT;
  al.commonattr = ATTR_CMN_NAME;
  struct {
    u32 length;
    attrreference_t name;
    char data[MAXPATHLEN];
  } __attribute__((aligned(4), packed)) buf;
  if (getattrlist(mount, &al, &buf, sizeof buf, 0) != 0) return {};
  return fs_copy(a, cstr((const char*)&buf.name + buf.name.attr_dataoffset));
}

// Volume notifications: a thread in kevent() on EVFILT_FS (mounts, unmounts, volume updates).
static bool os_watch_volumes() {
  int kq = kqueue();
  if (kq < 0) return false;
  struct kevent ev;
  EV_SET(&ev, 0, EVFILT_FS, EV_ADD | EV_CLEAR, 0, 0, nullptr);
  if (kevent(kq, &ev, 1, nullptr, 0, nullptr) < 0) {
    close(kq);
    return false;
  }
  thread_start(
      [kq] {
        for (;;) {
          struct kevent out;
          if (kevent(kq, nullptr, 0, &out, 1, nullptr) > 0) volumes_changed();
        }
      },
      "fs volumes");
  return true;
}

static Slice<const Volume> os_volumes(Arena& a) {
  struct statfs* mounts = nullptr;
  int n = getmntinfo(&mounts, MNT_NOWAIT);
  Volume* out = arena_array<Volume>(a, (usize)(n > 0 ? n : 0));
  usize count = 0;
  for (int i = 0; i < n; i++) {
    const struct statfs& m = mounts[i];
    Str type = cstr(m.f_fstypename);
    if ((m.f_flags & MNT_DONTBROWSE) || type == "devfs" || type == "autofs" || type == "nullfs") continue;
    Volume& v = out[count++];
    v = Volume{};
    v.path = fs_copy(a, cstr(m.f_mntonname));
    v.fs = fs_copy(a, type);
    v.device = fs_copy(a, cstr(m.f_mntfromname));
    v.label = mac_volume_name(a, m.f_mntonname);
    v.total = (u64)m.f_blocks * m.f_bsize;
    v.free = (u64)m.f_bfree * m.f_bsize;
    v.available = (u64)m.f_bavail * m.f_bsize;
    v.flags = VolumeReady;
    if (m.f_flags & MNT_RDONLY) v.flags |= VolumeReadonly;
    if ((m.f_flags & MNT_ROOTFS) || v.path == "/") v.flags |= VolumeSystem;
    v.kind = !(m.f_flags & MNT_LOCAL) ? VolumeKind::Network : (type == "cd9660" || type == "udf") ? VolumeKind::Optical : VolumeKind::Fixed;
    if (v.kind == VolumeKind::Fixed) {
      @autoreleasepool {
        NSURL* url = mac_url(v.path, true);
        NSNumber* removable = nil;
        NSNumber* internal = nil;
        [url getResourceValue:&removable forKey:NSURLVolumeIsRemovableKey error:nil];
        [url getResourceValue:&internal forKey:NSURLVolumeIsInternalKey error:nil];
        if (removable.boolValue || (internal && !internal.boolValue)) v.kind = VolumeKind::Removable;
      }
    }
  }
  return {out, count};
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
  @autoreleasepool {
    NSSearchPathDirectory dir = k == PlaceKind::Pictures ? NSPicturesDirectory : k == PlaceKind::Music ? NSMusicDirectory : NSMoviesDirectory;
    NSString* path = [[NSFileManager defaultManager] URLsForDirectory:dir inDomains:NSUserDomainMask].firstObject.path;
    return path ? mac_utf8(a, path) : Str();
  }
}

// The system's description of the type ("PNG image"); empty for extensions it does not know.
static Str os_type_name(Arena& a, Str ext) {
  @autoreleasepool {
    NSString* ext_ns = mac_ns(ext);
    UTType* type = ext_ns ? [UTType typeWithFilenameExtension:ext_ns] : nil;
    if (!type || [type isDynamic] || !type.localizedDescription) return {};
    return mac_utf8(a, type.localizedDescription);
  }
}

}  // namespace iw::fs
