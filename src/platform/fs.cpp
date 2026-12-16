// File system layer, the OS-independent part: the worker pool, listing batches and their delivery
// to the UI thread, change coalescing, the operation engine (conflicts, progress, cancellation,
// tree walks), file types, name order and paths. The OS backend comes at the end: it reads
// folders, watches them and performs operations on single items (fs_win32.cpp, fs_linux.cpp,
// fs_macos.mm, with fs_posix.cpp shared by the last two).
//
// Unity builds include this after the code that must not see OS headers (windows.h comes in
// here) and before the platform backend (whose Xlib macros would reach it).
//
// Threads: list(), watch(), op_start() and volumes() hand a task to the pool; a worker runs it and
// posts its results. Objects are freed on the UI thread only, by the last task their worker posts
// (tasks run in posting order, so nothing posted earlier can run after it).
#include "platform/fs.h"
#include "platform/platform_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#if IW_OS_WINDOWS
#include <windows.h>
#include "base/win_file_path.h"
#else
#include <pthread.h>
#endif

namespace iw::fs {

#if IW_OS_WINDOWS
static constexpr bool kFsWindows = true;
#else
static constexpr bool kFsWindows = false;
#endif

// ---------------------------------------------------------------------------------------------
// Threads

#if IW_OS_WINDOWS
struct FsMutex {
  SRWLOCK srw = SRWLOCK_INIT;
};
struct FsCond {
  CONDITION_VARIABLE cv = CONDITION_VARIABLE_INIT;
};
static void fs_lock(FsMutex& m) { AcquireSRWLockExclusive(&m.srw); }
static void fs_unlock(FsMutex& m) { ReleaseSRWLockExclusive(&m.srw); }
static void fs_wait(FsCond& c, FsMutex& m) { SleepConditionVariableSRW(&c.cv, &m.srw, INFINITE, 0); }
static void fs_wake_one(FsCond& c) { WakeConditionVariable(&c.cv); }
static void fs_wake_all(FsCond& c) { WakeAllConditionVariable(&c.cv); }
#else
// Statically initialized and never destroyed: these hold no kernel resources.
struct FsMutex {
  pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
};
struct FsCond {
  pthread_cond_t c = PTHREAD_COND_INITIALIZER;
};
static void fs_lock(FsMutex& m) { pthread_mutex_lock(&m.m); }
static void fs_unlock(FsMutex& m) { pthread_mutex_unlock(&m.m); }
static void fs_wait(FsCond& c, FsMutex& m) { pthread_cond_wait(&c.c, &m.m); }
static void fs_wake_one(FsCond& c) { pthread_cond_signal(&c.c); }
static void fs_wake_all(FsCond& c) { pthread_cond_broadcast(&c.c); }
#endif

// Sequentially consistent: flags handed between a worker and the UI thread.
template<typename T> static IW_INLINE T fs_load(const T* p) { return __atomic_load_n(p, __ATOMIC_SEQ_CST); }
template<typename T> static IW_INLINE void fs_store(T* p, T v) { __atomic_store_n(p, v, __ATOMIC_SEQ_CST); }
template<typename T> static IW_INLINE T fs_swap(T* p, T v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
template<typename T> static IW_INLINE bool fs_cas(T* p, T expected, T v) {
  return __atomic_compare_exchange_n(p, &expected, v, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}

static void (*g_fs_test_post)(Fn<void()>);
static u32 g_fs_live;  // listings, watches, operations and volume queries not freed yet (UI thread)

void test_set_post(void (*post)(Fn<void()>)) { fs_store(&g_fs_test_post, post); }
bool idle() { return g_fs_live == 0; }

// Tests: while held, watcher threads stop at fs_test_watch_gate before handling what the OS hands
// them, so the OS buffers fill up and overflow. One atomic load otherwise.
static bool g_fs_test_watch_held;
static FsMutex g_fs_test_gate_lock;
static FsCond g_fs_test_gate;

static void fs_test_watch_gate() {
  if (!fs_load(&g_fs_test_watch_held)) return;
  fs_lock(g_fs_test_gate_lock);
  while (fs_load(&g_fs_test_watch_held)) fs_wait(g_fs_test_gate, g_fs_test_gate_lock);
  fs_unlock(g_fs_test_gate_lock);
}

[[maybe_unused]] static void fs_test_watch_hold(bool held) {
  fs_lock(g_fs_test_gate_lock);
  fs_store(&g_fs_test_watch_held, held);
  fs_wake_all(g_fs_test_gate);
  fs_unlock(g_fs_test_gate_lock);
}

// Tests: called on an operation's worker at points where the disk may change under it, so tests
// can change it there (kFsTestCopied: an item arrived, path its source; kFsTestWalk: a deleting
// walk is about to open the folder path; kFsTestStamp: a fingerprint walk opened path, and parked
// its parent past kOpHeldDirs). One atomic load otherwise.
enum : u32 { kFsTestCopied, kFsTestWalk, kFsTestStamp };
static void (*g_fs_test_op_hook)(u32 where, Str path);

static void fs_test_op(u32 where, Str path) {
  if (void (*hook)(u32, Str) = fs_load(&g_fs_test_op_hook)) hook(where, path);
}

// Hands a task to the UI thread.
static void fs_post(Fn<void()> task) {
  if (void (*p)(Fn<void()>) = fs_load(&g_fs_test_post)) p(task);
  else platform::post(task);
}

// The worker pool: tasks run in submission order on the first free worker. A task that finds
// every worker busy (a listing stuck on a dead network share, a long copy) gets a new worker, up
// to kFsMaxWorkers. Workers never exit; idle ones sleep on a condition variable.
struct FsTask {
  void (*run)(void* arg) = nullptr;
  void* arg = nullptr;
  FsTask* next = nullptr;
};

static constexpr u32 kFsMaxWorkers = 32;

static struct {
  FsMutex lock;
  FsCond wake;
  FsTask* head;
  FsTask* tail;
  u32 queued;   // tasks in the queue
  u32 idle;     // workers waiting for one
  u32 workers;  // started
  Thread* threads[kFsMaxWorkers];
} g_fs_pool;

static void fs_worker_main() {
  for (;;) {
    fs_lock(g_fs_pool.lock);
    while (!g_fs_pool.head) {
      g_fs_pool.idle++;
      fs_wait(g_fs_pool.wake, g_fs_pool.lock);
      g_fs_pool.idle--;
    }
    FsTask* t = g_fs_pool.head;
    g_fs_pool.head = t->next;
    if (!g_fs_pool.head) g_fs_pool.tail = nullptr;
    g_fs_pool.queued--;
    fs_unlock(g_fs_pool.lock);
    t->run(t->arg);
  }
}

static void fs_submit(FsTask* t) {
  bool spawn = false;
  fs_lock(g_fs_pool.lock);
  t->next = nullptr;
  if (g_fs_pool.tail) g_fs_pool.tail->next = t;
  else g_fs_pool.head = t;
  g_fs_pool.tail = t;
  g_fs_pool.queued++;
  if (g_fs_pool.idle >= g_fs_pool.queued) fs_wake_one(g_fs_pool.wake);
  else if (g_fs_pool.workers < kFsMaxWorkers) spawn = true;
  u32 slot = spawn ? g_fs_pool.workers++ : 0;
  fs_unlock(g_fs_pool.lock);
  if (spawn) g_fs_pool.threads[slot] = thread_start([] { fs_worker_main(); }, "fs worker");
}

// ---------------------------------------------------------------------------------------------
// Paths and errors

Str error_text(Error e) {
  switch (e) {
    case Error::None: return "no error";
    case Error::NotFound: return "not found";
    case Error::AccessDenied: return "access denied";
    case Error::Exists: return "already exists";
    case Error::NotEmpty: return "folder not empty";
    case Error::NotDir: return "not a folder";
    case Error::Busy: return "in use";
    case Error::OpenBelow: return "a file or folder in it is open in another program";
    case Error::NoSpace: return "not enough space";
    case Error::ReadOnly: return "read-only volume";
    case Error::InvalidName: return "invalid name";
    case Error::Invalid: return "not possible";
    case Error::Unsupported: return "not supported here";
    case Error::Cancelled: return "cancelled";
    case Error::Io: return "input/output error";
  }
  return "unknown error";
}

#if IW_OS_WINDOWS
static IW_INLINE bool fs_is_sep(char c) { return win_path_detail::is_sep(c); }
static usize fs_root_len(Str p) { return win_path_detail::root_len(p); }
#else
static IW_INLINE bool fs_is_sep(char c) { return c == '/'; }
static usize fs_root_len(Str p) { return p.len() && p[0] == '/' ? 1 : 0; }
#endif

// path without separators at the end (a root keeps its own).
static Str fs_trim_end(Str p) {
  usize root = fs_root_len(p);
  while (p.len() > root && fs_is_sep(p[p.len() - 1])) p = {p.ptr, p.len() - 1};
  return p;
}

static char* fs_dup(Arena& a, Str s) {
  char* p = (char*)arena_alloc(a, s.len() + 1, 1);
  if (s.len()) memcpy(p, s.ptr, s.len());
  p[s.len()] = 0;
  return p;
}

static Str fs_copy(Arena& a, Str s) { return {fs_dup(a, s), s.len()}; }

Str path_join(Arena& a, Str dir, Str name) {
  bool sep = dir.len() && !fs_is_sep(dir[dir.len() - 1]) && name.len();
  usize n = dir.len() + (sep ? 1 : 0) + name.len();
  char* p = (char*)arena_alloc(a, n + 1, 1);
  if (dir.len()) memcpy(p, dir.ptr, dir.len());
  if (sep) p[dir.len()] = kSeparator;
  if (name.len()) memcpy(p + n - name.len(), name.ptr, name.len());
  p[n] = 0;
  return {p, n};
}

Str path_name(Str path) {
  Str p = fs_trim_end(path);
  usize root = fs_root_len(p);
  if (p.len() <= root) return p;
  usize i = p.len();
  while (i > root && !fs_is_sep(p[i - 1])) i--;
  return sub(p, i);
}

Str path_parent(Str path) {
  Str p = fs_trim_end(path);
  usize root = fs_root_len(p);
  if (p.len() <= root) return {};
  usize i = p.len();
  while (i > root && !fs_is_sep(p[i - 1])) i--;
  if (i == 0) return {};  // a relative name
  Str parent = Str(p.ptr, i);
  return parent.len() > root ? fs_trim_end(parent) : parent;
}

// ASCII and the Latin, Greek and Cyrillic letters folded to lower case (what file managers order
// by; full Unicode case folding is the text module's).
static IW_INLINE u32 fs_fold(u32 c) {
  if (c < 0x80) return c - 'A' < 26u ? c + 32 : c;
  if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
  if (c >= 0x100 && c <= 0x17F) {
    if (c == 0x130 || c == 0x131 || c == 0x138 || c == 0x149) return c;
    if (c == 0x178) return 0xFF;
    bool odd_upper = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E);
    return (c & 1) == (odd_upper ? 1u : 0u) ? c + 1 : c;
  }
  if (c >= 0x391 && c <= 0x3A9 && c != 0x3A2) return c + 32;
  if (c == 0x386) return 0x3AC;
  if (c >= 0x388 && c <= 0x38A) return c + 37;
  if (c == 0x38C) return 0x3CC;
  if (c == 0x38E || c == 0x38F) return c + 63;
  if (c >= 0x410 && c <= 0x42F) return c + 32;
  if (c >= 0x400 && c <= 0x40F) return c + 80;
  return c;
}

// Whether two paths name the same place, as the file system compares names (case-insensitive on
// Windows and macOS; '/' and '\' alike on Windows).
static bool fs_same_path(Str a, Str b) {
  a = fs_trim_end(a);
  b = fs_trim_end(b);
#if IW_OS_LINUX
  return a == b;
#else
  usize i = 0, j = 0;
  while (i < a.len() && j < b.len()) {
    char ca = a[i], cb = b[j];
    if (fs_is_sep(ca) && fs_is_sep(cb)) {
      i++, j++;
      continue;
    }
    u32 x, y;
    i += utf8_decode(a.ptr + i, a.len() - i, &x);
    j += utf8_decode(b.ptr + j, b.len() - j, &y);
    if (fs_fold(x) != fs_fold(y)) return false;
  }
  return i == a.len() && j == b.len();
#endif
}

// Whether path is inside dir (or is dir).
static bool fs_inside(Str path, Str dir) {
  path = fs_trim_end(path);
  dir = fs_trim_end(dir);
  if (path.len() < dir.len()) return false;
  if (!fs_same_path(Str(path.ptr, dir.len()), dir)) return false;
  return path.len() == dir.len() || fs_is_sep(path[dir.len()]) || fs_is_sep(dir[dir.len() - 1]);
}

// Minimum validity for a single path component: non-empty, not "." or "..", no separator or NUL.
static bool fs_basic_name(Str name) {
  if (!name.len() || name == "." || name == "..") return false;
  for (char c : name)
    if (fs_is_sep(c) || c == 0) return false;
  return true;
}

// A name a file system can hold: not empty, no separators, not "." or "..", and on Windows not a
// trailing dot/space or DOS device name (which \\?\ would create even though plain paths cannot reach it).
bool valid_name(Str name) {
  if (!fs_basic_name(name)) return false;
#if IW_OS_WINDOWS
  char last = name[name.len() - 1];
  if (last == '.' || last == ' ') return false;
  usize stem = 0;
  while (stem < name.len() && name[stem] != '.') stem++;
  while (stem > 0 && name[stem - 1] == ' ') stem--;
  if (stem >= 3 && stem <= 5) {
    auto lo = [](char c) -> char { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; };
    auto eq3 = [&](const char s[4]) { return lo(name[0]) == s[0] && lo(name[1]) == s[1] && lo(name[2]) == s[2]; };
    if (stem == 3 && (eq3("con") || eq3("prn") || eq3("aux") || eq3("nul"))) return false;
    if (stem == 4 && (eq3("com") || eq3("lpt")) && name[3] >= '0' && name[3] <= '9') return false;
    if (stem == 5 && (eq3("com") || eq3("lpt")) && (u8)name[3] == 0xC2 &&
        ((u8)name[4] == 0xB9 || (u8)name[4] == 0xB2 || (u8)name[4] == 0xB3))
      return false;
  }
#endif
  return true;
}

// Whether path can name an item of an operation: absolute and fully qualified (Windows: a drive or
// a share, plain or \\?\, not "\x" or "C:x"), no "." or ".." components. A path with ".." names
// another item than its text says ("/tmp/.." is the root), and operations decide by the text (the
// root check before deleting, the name a copy gets), so they refuse such paths rather than resolve
// them (the system's ".." follows links, a lexical one does not).
static bool fs_op_path(Str path) {
  usize root = fs_root_len(path);
  if (!root || memchr(path.ptr, 0, path.len())) return false;
  usize from = root;
  if (kFsWindows) {
    bool verbatim = path.len() >= 4 && path[2] == '?' && fs_is_sep(path[0]) && fs_is_sep(path[1]) && fs_is_sep(path[3]);
    bool unc = root > 2 && fs_is_sep(path[0]) && fs_is_sep(path[1]) && !verbatim && path[2] != '.';
    bool drive = !verbatim && root == 3 && path[1] == ':';
    bool verbatim_drive = verbatim && root == 7 && path[5] == ':';
    bool verbatim_unc = verbatim && root > 8 && (path[4] == 'U' || path[4] == 'u');
    if (!drive && !unc && !verbatim_drive && !verbatim_unc) return false;  // devices, volume GUIDs, "\x", "C:x"
    if (unc || verbatim_unc) from = unc ? 2 : 8;  // the server and share names count as components
  }
  for (usize i = from; i < path.len();) {
    usize j = i;
    while (j < path.len() && !fs_is_sep(path[j])) j++;
    Str c = Str(path.ptr + i, j - i);
    if (c == "." || c == "..") return false;
    i = j + 1;
  }
  return true;
}

// sec seconds and nsec nanoseconds since 1970 as nanoseconds, clamped to what i64 holds: file times
// before 1678 or after 2262 (a FAT date, a bogus one) come back as the nearest end, not overflowed.
static i64 fs_time_ns(i64 sec, i64 nsec) {
  i64 ns;
  if (__builtin_mul_overflow(sec, (i64)1000000000, &ns) || __builtin_add_overflow(ns, nsec, &ns))
    return sec < 0 ? INT64_MIN : INT64_MAX;
  return ns;
}

// ---------------------------------------------------------------------------------------------
// The backend's interface (each backend defines these)

struct OsResult {
  Error error = Error::None;
  u32 code = 0;               // GetLastError, errno
  bool cross_device = false;  // a rename failed because source and target are on different volumes
};

// Appends entries to a listing's arenas (or a tree walk's scratch): Entry structs contiguous in
// one arena, their names in another.
struct EntrySink {
  Arena* entries = nullptr;
  Arena* names = nullptr;
  u32 count = 0;
  // A new entry named name (copied); the backend fills in the rest.
  Entry* add(const char* name, usize len) {
    char* p = (char*)arena_alloc(*names, len + 1, 1);
    memcpy(p, name, len);
    p[len] = 0;
    Entry* e = (Entry*)arena_alloc(*entries, sizeof(Entry), alignof(Entry));
    *e = Entry{};
    e->name_ptr = p;
    e->name_len = (u32)len;
    count++;
    return e;
  }
};
static_assert(sizeof(Entry) == 56 && alignof(Entry) == 8, "entries are packed back to back");

// Reads a folder in chunks into a caller-provided buffer.
struct DirReader {
  u8* buf = nullptr;
  u32 cap = 0;    // bytes of buf
  u32 first = 0;  // bytes for the first read (a fast first batch); 0: all of buf
  bool details = true;
  bool follow_links = true;  // false: do not stat link targets for EntryDir (fingerprinting)
  u32 reads = 0;
  alignas(8) u8 os[64];  // the backend's state
};

enum class ObjectDevice : u8 { None, Local, Remote };

// Volume-qualified identity of a single file-system object (no link following).
struct ObjectIdentity {
  u64 volume = 0;       // st_dev on POSIX; VolumeSerialNumber on Windows
  u64 device = 0;       // 0 on POSIX or network shares; hashed local NT volume device on Windows
  u64 object_low = 0;   // st_ino on POSIX; low 64 bits of FileId on Windows
  u64 object_high = 0;  // 0 on POSIX; high 64 bits of FileId on Windows
  ObjectDevice device_kind = ObjectDevice::None;
  bool valid = false;
};

static bool same_object_identity(const ObjectIdentity& a, const ObjectIdentity& b) {
  if (!a.valid || !b.valid) return false;
  if (a.volume != b.volume || a.object_low != b.object_low || a.object_high != b.object_high) return false;
  return a.device_kind == b.device_kind && a.device == b.device;
}

struct Watch;
struct Listing;
struct Op;
struct FsSortState;
static void listing_sort_step(Listing* l);
static void fs_sort_state_free(FsSortState* s);

static bool dir_open(DirReader* r, Str path, OsResult* res);
static DirectoryIdentity dir_identity(const DirReader* r);
// Opens a folder for a walk that deletes in it: name inside the folder parent has open (null: the
// folder path), never through a link (a link there fails with Invalid). POSIX: relative to the
// parent's descriptor. Windows: links refused, and the folder cannot be renamed or deleted while
// the walk holds it open, so a path below it keeps naming what the walk listed.
static bool dir_open_at(DirReader* r, DirReader* parent, Str name, Str path, OsResult* res);
enum class DirPark : u8 { Parked, NotNeeded, Failed };
// Deep walks: lets go of what keeps the folder r (opened with dir_open_at) open, remembering which
// folder it is; NotNeeded where walks hold every folder (Windows), Failed if POSIX parking fails.
static DirPark dir_park(DirReader* r, OsResult* res = nullptr);
// Whether r is parked (a dir_unpark failed below it: it cannot be found again).
static bool dir_parked(const DirReader* r);
// Gives the parked folder parent its descriptor back through child, a folder inside it, if parent is
// still the folder above child; true when parent was not parked.
static bool dir_unpark(DirReader* parent, DirReader* child, OsResult* res);
// Appends the next chunk of entries ("." and ".." skipped). false: at the end, or failed (res).
static bool dir_read(DirReader* r, EntrySink& sink, OsResult* res);
static void dir_close(DirReader* r);
// The entry at path as its folder lists it (links not followed), its name copied into a.
static bool os_stat(Arena& a, Str path, Entry* e, OsResult* res);
// Same as os_stat, also filling the volume-qualified object identity when oid is non-null.
static bool os_stat_identity(Arena& a, Str path, Entry* e, ObjectIdentity* oid, OsResult* res);
static bool os_exact_name(Str path, const Entry& stat);
#if IW_OS_LINUX
struct RootCheck {
  Str path;
  Entry entry;
  Str resolved;
  bool ok = false;
  bool pinned = false;
};
static void lx_check_roots(Arena& a, Slice<RootCheck> roots, bool capture);
static bool lx_verify_pinned_root(Str path, const Entry& entry);
static void lx_unpin_root_name(Str path, u64 id);
static void lx_prune_dead_pin(Str path, u64 id);
#endif
// Whether a and b are the same file. Each follow flag resolves the final link of that path.
static bool os_same_file(Str a, Str b, bool follow_a, bool follow_b = false);
// The leaf name actually found, without following a final link. Empty if not available.
static Str os_stored_leaf(Arena& a, Str path, const Entry& e);
// Whether dst, another name in the folder of src (entries se and de, from os_stat), finds src's own
// entry: another case of its name on a case-insensitive file system, not another item, nor another
// hard link of src.
static bool os_same_entry(Str src, const Entry& se, Str dst, const Entry& de);
// path with every link on the way resolved, allocated from a; empty when it cannot be resolved.
static Str os_real_path(Arena& a, Str path);
// Starts watching w->path on the calling worker. The backend moves w from kWatchStarting on with
// watch_started (running: stops come through watch_os_stop) or watch_start_failed.
static void watch_os_start(Watch* w);
// Stops a running watch (any thread). The backend posts watch_released once it lets go of w.
static void watch_os_stop(Watch* w);
static bool os_create_dir(Str path, OsResult* res);
// Renames or moves on one volume, the item itself (a link, not what it points to). replace: an
// existing file or link at to is replaced in the same step (to never missing); otherwise Exists.
static bool os_rename(Str from, Str to, bool replace, OsResult* res);
// op_replace for a finished copy of a file at tmp (Replace): the copy also takes what the file at
// dst carries beyond its data, where the system lets it (Windows: security descriptor, attributes,
// creation time, alternate data streams, object id; POSIX: permissions, owner, extended attributes
// and ACLs), still in one step. A failure leaves dst as it was, and tmp removable. Windows: a link
// at dst is replaced as it is, and so is any other reparse point unless links_only (a save, whose
// dst a link at its path led to: a cloud placeholder or a deduplicated file is a file to it).
static bool os_replace_copy(Str tmp, Str dst, bool links_only, OsResult* res);
// Copies a regular file's data, times and attributes to to, which it creates (Exists when there is
// something there; a link at to is never followed), reporting progress through op_copied. Anything
// but a regular file at from fails with Unsupported. A failure or a cancel removes the partial copy.
static bool os_copy_file(Op* op, Str from, Str to, OsResult* res);
// Recreates the link (symlink or junction) e at to, pointing where from points (Exists when taken).
// When stamp is non-null, writes the link target fingerprint matching os_link_stamp.
static bool os_copy_link(Str from, Str to, const Entry& e, OsResult* res, u64* stamp = nullptr);
// Fingerprints a link's own target data without following the link (zero extra descriptors on POSIX).
static bool os_link_stamp(DirReader* parent, Str name, Str path, u64* stamp, OsResult* res);
// Gives a copied folder the times of the original (after its contents are in).
static void os_copy_dir_times(Str to, const Entry& e);
// Removes a file, a link, a junction or an empty folder.
static bool os_remove(Str path, const Entry& e, OsResult* res);
// os_remove for the entry name of the folder parent has open (dir_open_at; null: path itself).
static bool os_remove_at(DirReader* parent, Str name, Str path, const Entry& e, OsResult* res);
// os_remove_at for a file or link a move across volumes copied: e, as the walk listed it, passed
// fs_unchanged against was (as the copy found it); the backend checks again where a listing can be
// stale, on the item itself right before it goes (Busy when it changed or is being written to).
static bool os_remove_unchanged(DirReader* parent, Str name, Str path, const Entry& was, const Entry& e, OsResult* res);
// The file id of the item at path itself (Entry::id: 0 when unknown; Windows' os_stat leaves it 0).
static u64 os_file_id(Str path);
// Moves every source of op to the trash (op_trashed and op_failed for each).
static void os_trash(Op* op);
// Moves a trashed item back to original (and removes the trash's record of it).
static bool os_restore(Str trashed, Str original, bool replace, OsResult* res);
static Slice<const Volume> os_volumes(Arena& a);
// Starts the system's volume notifications: they call volumes_changed, from any thread.
static bool os_watch_volumes();
#if IW_OS_WINDOWS
static void win_pause_volume_watch();
// Waits until no stopped watch keeps a folder at or below one of paths open (fs_win32.cpp).
static void win_watch_wait_closed(Slice<const Str> paths);
// Listing worker: registered (on its stack) from before it opens its folder until its end is
// posted. An operation on a folder above waits for that, so the listing's end comes first.
struct WinReading {
  u64 seq = 0;  // its registration (a node's address comes back, its number does not)
  Str path;     // the worker's copy: the listing may go once its end is posted
  // Under g_fs_win_reading.lock: the identity of its folder, once open on a local volume
  // (win_reading_opened). Unavailable (opening, on a share): operations go by its path only.
  DirectoryIdentity id;
  WinReading *prev = nullptr, *next = nullptr;
};
static void win_reading_add(WinReading* r);
static void win_reading_remove(WinReading* r);
// Listing worker, its folder open (r): records the folder's identity in n unless it is on a share
// (known: the identity the listing already took, or null).
static void win_reading_opened(WinReading* n, const DirReader* r, const DirectoryIdentity* known);
// Rename, Move, Trash and Delete: pauses our running watches at or below the folders op takes and
// waits (bounded) for our listings there to close them and post their end; null: nothing paused.
struct WinPause;
static WinPause* win_op_pause(Op* op);
// After the operation: the paused watches go on where their folders went (or where they were).
static void win_op_resume(Op* op, WinPause* p);
// An operation refused (access denied) on a folder it may take: Error::OpenBelow when the folder's
// permissions allow it (so something below it is open).
static void win_op_explain(Op* op);
// Operation worker: after the rename of src to dst was refused with r, whether to try it again: the
// folder src would go but something below it is open. Waits a little first (bounded per operation);
// a cancel ends the wait (*cancelled).
static bool win_op_refused_below(Op* op, Str src, Str dst, const OsResult& r, bool* cancelled);
#endif
static Str os_place(Arena& a, PlaceKind k);
static Str os_type_name(Arena& a, Str ext);

// ---------------------------------------------------------------------------------------------
// Watching

enum : u32 { kWatchIdle, kWatchStarting, kWatchRunning, kWatchStopped };

struct Watch {
  FsTask start;  // watch(): the worker task that starts it
  String path;
  Fn<void(Watch*, Slice<const Change>)> on_change;
  Listing* owner = nullptr;  // list(.watch = true): changes go to the listing's on_change
  bool recursive = false;
  void* os = nullptr;        // the backend's state
  u32 state = kWatchIdle;    // atomic: kWatch*
  FsMutex lock;
  // Filled by the backend's thread, under lock.
  Array<Change> pending;
  Arena pending_names;
  HashMap<u64, u32> pending_index;  // name hash: index of the name's last change in pending
  bool posted = false;              // a delivery is on its way
  bool hold = false;                // the owner listing has not finished: keep changes for later
  // UI thread.
  Array<Change> out;
  Arena out_names;
  bool closed = false;    // unwatch was called: no more callbacks
  bool released = false;  // the backend let go of it
  u32 busy = 0;           // inside on_change
};

struct Listing {
  FsTask task;
  String path;
  ListOptions opts;
  Arena entries, names;
  u64 interval_ns = 0;
  // Worker.
  u32 produced = 0;
  u64 last_post = 0;
  u32 posts = 0;
  ListResult result;
  DirectoryIdentity directory;  // worker writes once, before publishing any entries or the final post
  // Shared.
  u32 published = 0;     // atomic: entries the UI may deliver
  bool pending = false;  // atomic: a delivery task is on its way
  bool cancel = false;   // atomic
  // UI thread.
  u32 delivered = 0;
  bool exited = false;  // the worker's last task ran
  bool closed = false;  // list_close was called
  u32 busy = 0;         // inside a callback
  Watch* watch = nullptr;
  // Sorted listings (opts.sorted): the worker merges each batch into its order (sort_state) and
  // hands the order over in sorted_next; the UI swaps it into sorted before on_batch.
  FsSortState* sort_state = nullptr;  // worker
  FsMutex sort_lock;
  Array<const Entry*> sorted_next;  // under sort_lock
  bool sorted_fresh = false;        // under sort_lock: sorted_next is newer than sorted
  Array<const Entry*> sorted;       // UI thread
  // list_sort (UI thread).
  u32 sorts = 0;     // sort jobs not back yet: they read the entries
  u32 sort_gen = 0;  // atomic: the newest list_sort (older ones skip the work, their results are dropped)
};

static void watch_free(Watch* w) {
  arena_destroy(w->pending_names);
  arena_destroy(w->out_names);
  heap_delete(w);
  g_fs_live--;
}

static void watch_maybe_free(Watch* w) {
  if (!w->closed || !w->released || w->busy) return;
  fs_lock(w->lock);
  bool posted = w->posted;
  fs_unlock(w->lock);
  if (!posted) watch_free(w);
}

static void listing_maybe_free(Listing* l);

// UI thread: hands the pending changes to the app.
static void watch_deliver(Watch* w) {
  fs_lock(w->lock);
  w->posted = false;
  if (!w->hold) {
    swap(w->pending, w->out);
    swap(w->pending_names, w->out_names);
    w->pending_index.clear();
  }
  fs_unlock(w->lock);
  if (!w->closed && w->out.len) {
    Slice<const Change> s = {w->out.data, w->out.len};
    w->busy++;
    if (Listing* l = w->owner) {
      l->busy++;
      if (l->opts.on_change) l->opts.on_change(l, s);
      l->busy--;
      listing_maybe_free(l);
    } else if (w->on_change) {
      w->on_change(w, s);
    }
    w->busy--;
  }
  w->out.clear();
  arena_reset(w->out_names);
  watch_maybe_free(w);
}

// Backend thread: queues a change, coalescing it with the pending ones (see Change), and posts a
// delivery unless one is on its way. info: the entry's metadata (Added, Modified, Renamed). Moved:
// name is the folder's new path.
static void watch_push(Watch* w, ChangeKind kind, Str name, const Entry* info = nullptr, Str old_name = {}) {
  fs_lock(w->lock);
  bool relist = kind == ChangeKind::Rescan || w->pending.len >= 100000;
  bool supersedes = kind == ChangeKind::Gone || kind == ChangeKind::Moved;
  if (relist && !supersedes && w->pending.len && w->pending[0].kind == ChangeKind::Moved) {
    // The move relists the folder already: what came after it goes.
    w->pending.resize(1);
    w->pending_index.clear();
  } else if (relist || supersedes) {
    // A rescan supersedes what came before it (so does a flood the app would rather relist), and
    // so do a move and the end.
    if (kind != ChangeKind::Gone && kind != ChangeKind::Moved) kind = ChangeKind::Rescan;
    w->pending.clear();
    w->pending_index.clear();
    arena_reset(w->pending_names);
    Change c = {.kind = kind};
    if (kind == ChangeKind::Moved) {
      c.entry.name_ptr = fs_dup(w->pending_names, name);
      c.entry.name_len = (u32)name.len();
    }
    w->pending.push(c);
  } else {
    u64 h = hash_of(name);
    u32* last = w->pending_index.find(h);
    Change* prev = last && w->pending[*last].entry.name() == name ? &w->pending[*last] : nullptr;
    Entry e = info ? *info : Entry{};
    bool merged = false;
    if (prev && kind == ChangeKind::Modified && prev->kind != ChangeKind::Removed) {
      // A write after the create (or after an earlier write, or the rename): only the newest info.
      if (info) {
        e.name_ptr = prev->entry.name_ptr;
        e.name_len = prev->entry.name_len;
        prev->entry = e;
      }
      merged = true;
    } else if (prev && kind == ChangeKind::Removed && (prev->kind == ChangeKind::Added || prev->kind == ChangeKind::Modified)) {
      Entry gone;
      gone.name_ptr = prev->entry.name_ptr;
      gone.name_len = prev->entry.name_len;
      prev->kind = ChangeKind::Removed;
      prev->entry = gone;
      merged = true;
    } else if (prev && kind == ChangeKind::Added && prev->kind == ChangeKind::Removed) {
      e.name_ptr = prev->entry.name_ptr;
      e.name_len = prev->entry.name_len;
      prev->kind = ChangeKind::Added;
      prev->entry = e;
      merged = true;
    }
    if (!merged) {
      Change c = {.kind = kind, .entry = e};
      c.entry.name_ptr = fs_dup(w->pending_names, name);
      c.entry.name_len = (u32)name.len();
      if (old_name.len()) c.old_name = fs_copy(w->pending_names, old_name);
      w->pending_index.set(h, w->pending.len);
      w->pending.push(c);
    }
  }
  bool post = !w->posted && !w->hold;
  if (post) w->posted = true;
  fs_unlock(w->lock);
  if (post) fs_post([w] { watch_deliver(w); });
}

// Backend: it no longer touches w. The last task the backend posts for w.
static void watch_post_released(Watch* w) {
  fs_post([w] {
    w->released = true;
    watch_maybe_free(w);
  });
}

// Backend: the OS watch could not start. Tells the app (unless it stopped watching meanwhile) and
// lets go.
static void watch_start_failed(Watch* w) {
  if (fs_cas(&w->state, (u32)kWatchStarting, (u32)kWatchStopped)) watch_push(w, ChangeKind::Gone, {});
  watch_post_released(w);
}

// Backend: the OS watch is set up. true: it runs, and stops come through watch_os_stop. false: the
// app stopped watching meanwhile (no stop request comes): the backend undoes the start and lets go.
static bool watch_started(Watch* w) { return fs_cas(&w->state, (u32)kWatchStarting, (u32)kWatchRunning); }

// Worker: starts the OS watch unless the UI stopped it before this ran.
static void watch_start(Watch* w) {
  if (!fs_cas(&w->state, (u32)kWatchIdle, (u32)kWatchStarting)) {
    watch_post_released(w);
    return;
  }
  watch_os_start(w);
}

// UI thread.
static void watch_stop(Watch* w) {
  u32 old = fs_swap(&w->state, (u32)kWatchStopped);
  if (old == kWatchRunning) watch_os_stop(w);
  // Idle: the start task finds it stopped and lets go. Starting: the backend sees it in
  // watch_started (or watch_start_failed) and lets go.
}

// UI thread, at the owner listing's end (after its on_done): the changes kept meanwhile go to
// on_change at once, in the same task. An operation's Moved or Gone among them so comes before that
// operation's on_done, which waited for this end to be posted first (win_op_wait_listings).
static void watch_release_hold(Watch* w) {
  fs_lock(w->lock);
  w->hold = false;
  bool deliver = w->pending.len && !w->posted;
  if (deliver) w->posted = true;  // the backend posts no other delivery before this one takes the changes
  fs_unlock(w->lock);
  if (deliver) watch_deliver(w);
}

static Watch* watch_new(Str path) {
  Watch* w = heap_new<Watch>();
  w->path.append(fs_trim_end(path));
  g_fs_live++;
  return w;
}

Watch* watch(const WatchOptions& o) {
  Watch* w = watch_new(o.path);
  w->on_change = o.on_change;
  w->recursive = o.recursive;
  w->start.arg = w;
  w->start.run = [](void* arg) { watch_start((Watch*)arg); };
  fs_submit(&w->start);
  return w;
}

void unwatch(Watch* w) {
  if (!w || w->closed) return;
  w->closed = true;
  watch_stop(w);
  watch_maybe_free(w);
}

// ---------------------------------------------------------------------------------------------
// Listing

static constexpr u32 kListFirstRead = 8 << 10;  // bytes of the first read: a screenful of entries, fast
static constexpr u32 kListBuffer = 256 << 10;   // the most a later read asks for (Windows asks 32 KB)

static void listing_free(Listing* l) {
  arena_destroy(l->entries);
  arena_destroy(l->names);
  heap_delete(l);
  g_fs_live--;
}

static void listing_maybe_free(Listing* l) {
  if (l->closed && l->exited && !l->busy && !l->sorts) listing_free(l);
}

// UI thread: hands what the worker published to on_batch; final: the worker is done, on_done too.
static void listing_deliver(Listing* l, bool final) {
  if (!final) fs_swap(&l->pending, false);
  if (!l->closed) {
    u32 n = fs_load(&l->published);
    if (l->opts.sorted) {  // what the order holds: the worker hands it over before publishing more
      fs_lock(l->sort_lock);
      if (l->sorted_fresh) swap(l->sorted, l->sorted_next);
      l->sorted_fresh = false;
      fs_unlock(l->sort_lock);
      n = l->sorted.len;
    }
    if (n > l->delivered) {
      u32 from = l->delivered;
      l->delivered = n;
      if (l->opts.on_batch) {
        l->busy++;
        l->opts.on_batch(l, {(const Entry*)l->entries.base + from, n - from});
        l->busy--;
      }
    }
    if (final && !l->closed) {
      ListResult r = l->result;
      r.count = l->delivered;
      if (l->opts.on_done) {
        l->busy++;
        l->opts.on_done(l, r);
        l->busy--;
      }
      if (l->watch && !l->closed) {
        l->busy++;  // on_change may close l: it stays until this task is done with it
        watch_release_hold(l->watch);
        l->busy--;
      }
    }
  }
  listing_maybe_free(l);
}

// Worker: publishes what was read (the first batch at once, later ones at most every interval).
static void listing_publish(Listing* l) {
  u64 now = time_ns();
  if (l->posts && now - l->last_post < l->interval_ns) return;
  if (l->produced == fs_load(&l->published)) return;
  l->last_post = now;
  l->posts++;
  listing_sort_step(l);
  fs_store(&l->published, l->produced);
  if (!fs_swap(&l->pending, true)) fs_post([l] { listing_deliver(l, false); });
}

static void listing_run(void* arg) {
  Listing* l = (Listing*)arg;
#ifdef IW_TEST_FS_LIST_GATE
  IW_TEST_FS_LIST_GATE(open);
#endif
  if (l->watch) watch_start(l->watch);  // before reading: no change goes unseen
  ArenaScope scope(scratch());
  DirReader r;
  r.cap = kListBuffer;
  r.first = kListFirstRead;
  r.buf = (u8*)arena_alloc(scratch(), r.cap, 16);
  r.details = l->opts.details;
  OsResult res;
#if IW_OS_WINDOWS
  // Until its end is posted: an operation on a folder above waits for that (its folder closed is not
  // enough), so this end comes before the operation's on_done, and with it what the watch kept.
  WinReading reading = {.path = fs_copy(scratch(), l->path.str())};
  win_reading_add(&reading);
#endif
  if (!fs_load(&l->cancel) && dir_open(&r, l->path.str(), &res)) {
    if (l->opts.directory_identity) l->directory = dir_identity(&r);
#if IW_OS_WINDOWS
    win_reading_opened(&reading, &r, l->opts.directory_identity ? &l->directory : nullptr);
#endif
    EntrySink sink = {.entries = &l->entries, .names = &l->names};
    while (!fs_load(&l->cancel)) {
      bool more = dir_read(&r, sink, &res);
      l->produced = sink.count;
#ifdef IW_TEST_FS_LIST_GATE
      IW_TEST_FS_LIST_GATE(read);
#endif
      if (!more) break;
      listing_publish(l);
    }
    dir_close(&r);
  }
  l->result.error = res.error;
  l->result.os_error = res.code;
  listing_sort_step(l);
  fs_sort_state_free(l->sort_state);  // no more batches
  l->sort_state = nullptr;
  fs_store(&l->published, l->produced);
#ifdef IW_TEST_FS_LIST_GATE
  IW_TEST_FS_LIST_GATE(done);
#endif
  fs_post([l] {
    l->exited = true;
    listing_deliver(l, true);
  });
#if IW_OS_WINDOWS
  win_reading_remove(&reading);  // l may be gone already
#endif
}

Listing* list(const ListOptions& o) {
  Listing* l = heap_new<Listing>();
  g_fs_live++;
  l->path.append(o.path);
  l->opts = o;
  l->opts.path = l->path.str();
  l->interval_ns = (u64)o.interval_ms * 1000000ull;
  if (o.watch) {
    l->watch = watch_new(o.path);
    l->watch->owner = l;
    l->watch->hold = true;
  }
  l->task.run = listing_run;
  l->task.arg = l;
  fs_submit(&l->task);
  return l;
}

void list_close(Listing* l) {
  if (!l || l->closed) return;
  l->closed = true;
  fs_store(&l->cancel, true);
  if (l->watch) unwatch(l->watch);
  listing_maybe_free(l);
}

Slice<const Entry> list_entries(const Listing* l) { return {(const Entry*)l->entries.base, l->delivered}; }

DirectoryIdentity list_directory_identity(const Listing* l) {
  if (l->exited && l->result.error != Error::None) return {};
  return l->delivered || l->exited ? l->directory : DirectoryIdentity{};
}

Slice<const Entry* const> list_sorted(const Listing* l) { return {l->sorted.data, l->sorted.len}; }

usize list_memory(const Listing* l) { return l->entries.pos + l->names.pos; }

// ---------------------------------------------------------------------------------------------
// Operations

// An item a move across volumes copied: deleted from the source once all of it arrived, if it is
// still as the copy found it (op_delete_tree).
struct OpMoved {
  u32 parent;  // the record of its folder; kOpTopParent for the item moved
  bool retired = false;  // opt-in transfer view: cleanup confirmed removal of this exact record
  Entry e;     // as the copy found it, its name in Op::moved_names
};

static constexpr u32 kOpNoRecord = ~0u;       // not recording (a copy), or not recorded
static constexpr u32 kOpTopParent = ~0u - 1;  // the parent of the item moved

struct JournalNode {
  Str path;
  Entry entry;
  JournalNode *first = nullptr, *last = nullptr, *next = nullptr;
  bool done = false;
};

struct MergeFrame {
  MergeFrame* parent;
  Str dst;
  ObjectIdentity dst_oid;
};

#if IW_OS_LINUX
struct MovePlan;
#endif

struct Op {
  FsTask task;
  OpOptions opts;  // strings and slices point into arena
  Arena arena;     // the options' strings, conflicts, errors (written by the worker once it runs)
  u64 interval_ns = 0;
  bool cancel = false;  // atomic
  FsMutex lock;
  FsCond cond;
  // Conflicts (under lock).
  bool answered = false;
  Resolution answer = Resolution::Ask;
  Resolution all = Resolution::Ask;  // the answer for every conflict from now on (Ask: none)
  OpConflict conflict;
  // Progress (under lock).
  OpProgress progress;
  String current;
  bool progress_posted = false;
  // Worker.
  u64 progress_at = 0;
  u64 file_done = 0;  // bytes of the file being copied, as last reported
  bool stopped = false;  // a cancel stopped some of the work
#if IW_OS_WINDOWS
  u64 refused_ns = 0;  // waited so far for something open below a folder to let go, and checked again after (op_rename_again)
  Str held_in;         // with result.held: the folder of the operation it is in or below (win_op_pause)
#endif
  OpResult result;
  Array<Str> trashed;
  const u32* trash_index = nullptr;  // guarded trash batches map back to the original sources
  Array<OpPlaced> placed;
  Array<OpChildPlacement> renamed_children;
  Array<OpTransfer> transfers;
  Array<Str> copied_links;  // opt-in only: barriers collected during the current copy, never a second walk
  Array<Str> completed_sources;
  Array<OpRemaining> remaining;
  MergeFrame* merge = nullptr;  // worker stack of guarded folder merges
  JournalNode* journal = nullptr;  // full pending source tree, independent of the call stack
  bool stale = false;
#if IW_OS_LINUX
  MovePlan* plans = nullptr;
  usize plan_count = 0;
  usize plan_index = 0;
  bool root_batch_stale = false;
#endif
  u8* read_buf = nullptr;  // folder reads of tree walks
  Arena walk;              // the entries of the folder being read (copied to scratch after)
  // A move across volumes: what it copied of the current item.
  Array<OpMoved> moved;
  HashMap<u64, u32> moved_index;  // record by hash of folder record and name
  Arena moved_names;
  // UI thread.
  String current_ui;
};

static constexpr u32 kOpReadBuffer = 64 << 10;

// Whether to stop: true once op_cancel was called. Remembers that it stopped something, so an
// operation cancelled after its last item reports done, not cancelled.
static bool op_cancelled(Op* op) {
  if (!fs_load(&op->cancel)) return false;
  op->stopped = true;
  return true;
}

// UI thread.
static void op_progress_deliver(Op* op) {
  fs_lock(op->lock);
  OpProgress p = op->progress;
  op->current_ui.clear();
  op->current_ui.append(op->current.str());
  op->progress_posted = false;
  fs_unlock(op->lock);
  p.current = op->current_ui.str();
  if (op->opts.on_progress) op->opts.on_progress(op, p);
}

// Worker: posts the progress unless it was posted less than an interval ago (or is on its way).
static void op_progress_post(Op* op, bool force = false) {
  if (!op->opts.on_progress) return;
  u64 now = time_ns();
  if (!force && now - op->progress_at < op->interval_ns) return;
  op->progress_at = now;
  fs_lock(op->lock);
  bool post = !op->progress_posted;
  op->progress_posted = true;
  fs_unlock(op->lock);
  if (post) fs_post([op] { op_progress_deliver(op); });
}

static void op_set_current(Op* op, Str path) {
  fs_lock(op->lock);
  op->current.clear();
  op->current.append(path);
  fs_unlock(op->lock);
}

// Worker: an item finished (done or skipped), with bytes of file data.
static void op_advance(Op* op, u32 items, u64 bytes) {
  fs_lock(op->lock);
  op->progress.items_done += items;
  op->progress.bytes_done += bytes;
  // Moves count what they meet as they go: the totals never trail what is done.
  if (op->progress.items_done > op->progress.items_total) op->progress.items_total = op->progress.items_done;
  if (op->progress.bytes_done > op->progress.bytes_total) op->progress.bytes_total = op->progress.bytes_done;
  fs_unlock(op->lock);
  op_progress_post(op);
}

// Worker (os_copy_file): total bytes of the current file copied so far.
static void op_copied(Op* op, u64 file_bytes) {
  u64 delta = file_bytes > op->file_done ? file_bytes - op->file_done : 0;
  op->file_done = file_bytes;
  if (!delta) return;
  fs_lock(op->lock);
  op->progress.bytes_done += delta;
  fs_unlock(op->lock);
  op_progress_post(op);
}

static void op_failed(Op* op, const OsResult& r, Str path) {
  op->result.failed++;
  if (op->result.error == Error::None) {
    op->result.error = r.error == Error::None ? Error::Io : r.error;
    op->result.os_error = r.code;
    op->result.error_path = fs_copy(op->arena, path);
  }
}

static void op_failed(Op* op, Error e, Str path) {
  OsResult r;
  r.error = e;
  op_failed(op, r, path);
}

static void op_trashed(Op* op, u32 index, Str where) {
  // A non-null empty string means trashed successfully without a known restore location.
  if (op->trash_index) {
    if (index >= op->opts.sources.len) return;
    index = op->trash_index[index];
  }
  if (index < op->trashed.len) op->trashed[index] = fs_copy(op->arena, where);
}

static bool op_read_dir(Op* op, Str path, bool details, Slice<Entry>* out, OsResult* res);
static bool fs_walks_into(const Entry& e);

// Worker: the item at path as OpPlaced::entry and OpOptions::expect see it (no name, the file id
// filled in where stat has none, a folder's size is how many entries it holds directly: its time
// moves in coarse ticks, an entry made right after it was placed may not move it).
template<bool exact_name = false>
static bool op_identity(Op* op, Str path, Entry* e, OsResult* r, bool count = true, ObjectIdentity* oid = nullptr) {
  if (!os_stat_identity(scratch(), path, e, oid, r)) return false;
  if (exact_name && !os_exact_name(path, *e)) {
    r->error = Error::Busy;
    return false;
  }
  e->name_ptr = nullptr;
  e->name_len = 0;
  if (count && fs_walks_into(*e)) {
    ArenaScope scope(scratch());
    Slice<Entry> all;
    if (!op_read_dir(op, path, false, &all, r)) return false;
    e->size = all.len;
  }
  return true;
}

template<auto identity = op_identity<>>
static void op_placed(Op* op, Str source, Str path, bool existing, const u64* tree = nullptr) {
  if (op->opts.expect.len && source.len())
    op->completed_sources.push(op->opts.kind == OpKind::Rename ? op->opts.sources[0] : source);
  OpPlaced p;
  OsResult r;
  if (!identity(op, path, &p.entry, &r, !tree, nullptr)) return;  // gone already: nothing to point at
  if (tree) {
    if (!fs_walks_into(p.entry)) return;
    p.entry.flags |= EntryCopiedTree;
    p.entry.size = *tree;
  }
  p.source = fs_copy(op->arena, source);
  p.path = fs_copy(op->arena, path);
  p.existing = existing;
  op->placed.push(p);
}

// Worker: whether source i (at src) is as OpOptions::expect says (no expectation: yes); fails it
// otherwise, unless the operation was cancelled meanwhile: a cancel cuts short the listing that
// counts a folder's entries, which then looks changed (callers check op_cancelled).
static bool op_expected_tree(Op* op, Str src, const Entry& want);

template<auto identity = op_identity<>>
static bool op_expected(Op* op, usize i, Str src) {
  if (i >= op->opts.expect.len) return true;
  const Entry& want = op->opts.expect[i];
  if (want.flags & EntryCopiedTree) return op_expected_tree(op, src, want);
  Entry now;
  OsResult r;
  if (!identity(op, src, &now, &r, true, nullptr)) {
    op_failed(op, r, src);
    return false;
  }
  bool same = now.is_dir() == want.is_dir() && now.modified == want.modified && now.size == want.size &&
              (!want.id || now.id == want.id);
  if (!same && !op_cancelled(op)) op_failed(op, Error::Busy, src);
  return same;
}

// UI thread.
static void op_conflict_deliver(Op* op) {
  fs_lock(op->lock);
  OpConflict c = op->conflict;
  fs_unlock(op->lock);
  if (op->opts.on_conflict) op->opts.on_conflict(op, c);
}

static Entry fs_entry_copy(Arena& a, const Entry& e) {
  Entry c = e;
  c.name_ptr = fs_dup(a, e.name());
  return c;
}

template<bool root = true> static Str journal_changed(Op*, JournalNode&);
#if IW_OS_LINUX
static bool op_verify_plan_root(Op* op, Slice<MovePlan> plans, usize idx);
#endif
static bool fs_replaceable(const Entry& s, const Entry& d);
static bool op_inside(Str dir, Str src, const Entry& se);

// Worker, after a wait (a conflict prompt, a rename refused for a moment) with an undo's journal or
// a guarded merge under way: the first path no longer as checked before it (empty: none). A cancel
// meanwhile cuts short the listings it reads, which then look changed: callers check op_cancelled
// before they go by what it found.
template<auto identity = op_identity<>>
static Str op_changed_meanwhile(Op* op) {
#ifdef IW_TEST_FS_OP_RECHECK
  IW_TEST_FS_OP_RECHECK(op);
#endif
  Str changed;
  if (op->journal) {
#if IW_OS_LINUX
    if (op->plans && op->plan_index < op->plan_count) {
      changed = op_verify_plan_root(op, {op->plans, op->plan_count}, op->plan_index) ? journal_changed<false>(op, *op->journal)
                                                                                     : op->journal->path;
    } else {
      changed = journal_changed(op, *op->journal);
    }
#else
    changed = journal_changed(op, *op->journal);
#endif
  }
  for (MergeFrame* m = op->merge; !changed.len() && m; m = m->parent) {
    Entry me;
    ObjectIdentity now_oid;
    OsResult r;
    if (!identity(op, m->dst, &me, &r, false, &now_oid) || !same_object_identity(now_oid, m->dst_oid)) changed = m->dst;
  }
  return changed;
}

// Worker: what to do about target being in the way of source. Cancel (preset, answered, or the
// operation cancelled while it waited or checked again after) stops the operation here: the caller
// returns, the loops above see op_cancelled, the result says cancelled.
template<auto identity = op_identity<>, auto stat = os_stat, auto same = os_same_file>
static Resolution op_conflict(Op* op, Str source, Str target, const Entry& se, const Entry& te, bool changed_copy = false,
                              Entry* refreshed_source = nullptr, Entry* refreshed_target = nullptr,
                              bool* prompted = nullptr) {
  if (prompted) *prompted = false;
  Resolution r = changed_copy ? Resolution::Ask : op->opts.conflicts;
  if (!changed_copy && r == Resolution::Ask) {
    fs_lock(op->lock);
    r = op->all;
    fs_unlock(op->lock);
  }
  if (r == Resolution::Ask && !op->opts.on_conflict) r = Resolution::Skip;
  if (r == Resolution::Ask) {
    // The conflict dialog grants permission for these entries, not for their names.
    // Restore is itself undo. Ordinary copy/move/rename prompts refresh kinds and replacement
    // guards below, and revalidate volume-qualified presented identities before Replace.
    bool guard = op->opts.kind == OpKind::Restore ||
                 (op->opts.expect.len && (op->opts.kind == OpKind::Move || op->opts.kind == OpKind::Rename));
    bool replace_guard = !guard && !changed_copy &&
                         (op->opts.kind == OpKind::Move || op->opts.kind == OpKind::Copy || op->opts.kind == OpKind::Rename);
    bool count_children = guard;
    Entry shown_source, shown_target;
    ObjectIdentity shown_source_oid, shown_target_oid;
    OsResult sr;
    auto capture = [&](Str path, Entry* entry, ObjectIdentity* oid, bool report) {
      if (!identity(op, path, entry, &sr, count_children, oid)) {
        if (report) op_failed(op, sr, path);
        return false;
      }
      if (guard && !oid->valid) {
        if (report) op_failed(op, Error::Busy, path);
        return false;
      }
      return true;
    };
    auto snapshot = [&](Str path, const Entry& listed, Entry* shown, ObjectIdentity* oid, bool report) {
      if (!capture(path, shown, oid, report)) return false;
      if ((!listed.id || listed.id == shown->id) && listed.flags == shown->flags && listed.modified == shown->modified &&
          (listed.is_dir() || listed.size == shown->size)) return true;
      if (report) op_failed(op, Error::Busy, path);
      return false;
    };
    auto entry_same = [&](const Entry& now, const ObjectIdentity& now_oid, const Entry& shown,
                          const ObjectIdentity& shown_oid) {
      bool same_oid = (!guard && !now_oid.valid && !shown_oid.valid) || same_object_identity(now_oid, shown_oid);
      return same_oid && now.id == shown.id && now.flags == shown.flags &&
             now.size == shown.size && now.modified == shown.modified;
    };
    if (guard && (!snapshot(source, se, &shown_source, &shown_source_oid, true) ||
                  !snapshot(target, te, &shown_target, &shown_target_oid, true)))
      return Resolution::Ask;
    // Ordinary prompts capture what they are about to present (flushing NTFS's cached folder
    // entry mtime before presenting it) and revalidate that exact identity before Replace.
    bool replace_shown = replace_guard && capture(source, &shown_source, &shown_source_oid, false) &&
                         capture(target, &shown_target, &shown_target_oid, false);
    Entry shown_se = se, shown_te = te;
    if (replace_shown) {
      shown_se = shown_source;
      shown_se.name_ptr = se.name_ptr;
      shown_se.name_len = se.name_len;
      shown_te = shown_target;
      shown_te.name_ptr = te.name_ptr;
      shown_te.name_len = te.name_len;
    }
    constexpr u32 kMaxReprompts = 2;
    for (u32 attempt = 0;; attempt++) {
      if (prompted) *prompted = true;
      OpConflict c = {.source = fs_copy(op->arena, source),
                      .target = fs_copy(op->arena, target),
                      .source_entry = fs_entry_copy(op->arena, shown_se),
                      .target_entry = fs_entry_copy(op->arena, shown_te),
                      .changed_copy = changed_copy};
      fs_lock(op->lock);
      op->conflict = c;
      op->answered = false;
      fs_unlock(op->lock);
      // Nothing advances while waiting for an answer. Flush even a throttled partial count.
      op_progress_post(op, true);
      fs_post([op] { op_conflict_deliver(op); });
      fs_lock(op->lock);
      while (!op->answered && !op_cancelled(op)) fs_wait(op->cond, op->lock);
      r = op->answered ? op->answer : Resolution::Cancel;
      fs_unlock(op->lock);
      if (r == Resolution::Ask) r = Resolution::Skip;
#if IW_OS_LINUX
      op->root_batch_stale = true;
#endif
      if ((op->journal || op->merge) && r != Resolution::Cancel) {
        Str changed = op_changed_meanwhile<identity>(op);
        if (op_cancelled(op)) {  // as cancelled during the prompt
          r = Resolution::Cancel;
          break;
        }
        if (changed.len()) {
          op_failed(op, Error::Busy, changed);
          op->stale = true;
          return r == Resolution::Skip ? r : Resolution::Ask;
        }
      }
      Entry now_stat, dest_stat;
      bool have_now = false, have_dest = false;
      if (!guard && refreshed_source && (r == Resolution::Replace || r == Resolution::KeepBoth)) {
        if (!stat(scratch(), source, &now_stat, &sr)) {
          op_failed(op, sr, source);
          return Resolution::Ask;
        }
        if (!fs_walks_into(se) && fs_walks_into(now_stat) && op_inside(path_parent(target), source, now_stat)) {
          op_failed(op, Error::Invalid, source);
          return Resolution::Ask;
        }
        have_now = true;
        if (r == Resolution::Replace) {
          if (!stat(scratch(), target, &dest_stat, &sr)) {
            op_failed(op, sr, target);
            return Resolution::Ask;
          }
          // Byte-exact spelling catches identical paths; differently spelled paths (including
          // case-distinct siblings on case-sensitive macOS/Windows volumes) rely on object identity.
          if (fs_trim_end(source) == fs_trim_end(target) || same(source, target, false, false) ||
              ((now_stat.flags & (EntryLink | EntryJunction)) && same(source, target, true, false)) ||
              (!(fs_walks_into(now_stat) && fs_walks_into(dest_stat)) && !fs_replaceable(now_stat, dest_stat))) {
            op_failed(op, Error::Busy, target);
            return Resolution::Ask;
          }
          have_dest = true;
        }
      }
      if (guard && (r == Resolution::Replace || r == Resolution::KeepBoth)) {
        Entry now_src, now_dst;
        ObjectIdentity now_src_oid, now_dst_oid;
        if (!capture(source, &now_src, &now_src_oid, true)) return Resolution::Ask;
        if (!entry_same(now_src, now_src_oid, shown_source, shown_source_oid)) {
          op_failed(op, Error::Busy, source);
          return Resolution::Ask;
        }
        if (r == Resolution::Replace) {
          if (!capture(target, &now_dst, &now_dst_oid, true)) return Resolution::Ask;
          if (!entry_same(now_dst, now_dst_oid, shown_target, shown_target_oid)) {
            op_failed(op, Error::Busy, target);
            return Resolution::Ask;
          }
        }
      } else if (replace_guard && r == Resolution::Replace) {
        if (!replace_shown) {
          op_failed(op, Error::Busy, target);
          return Resolution::Ask;
        }
        Entry now_src, now_dst;
        ObjectIdentity now_src_oid, now_dst_oid;
        if (!capture(source, &now_src, &now_src_oid, true)) return Resolution::Ask;
        if (!entry_same(now_src, now_src_oid, shown_source, shown_source_oid)) {
          op_failed(op, Error::Busy, source);
          return Resolution::Ask;
        }
        if (!capture(target, &now_dst, &now_dst_oid, true)) return Resolution::Ask;
        if (!entry_same(now_dst, now_dst_oid, shown_target, shown_target_oid)) {
          // Source is still valid, but the Replace target changed (for example switched volume or
          // was rewritten): do not replace it; prompt again (up to 3 dialogs), resetting Replace
          // all only before re-prompting.
          if (attempt >= kMaxReprompts) {
            op_failed(op, Error::Busy, target);
            return Resolution::Ask;
          }
          fs_lock(op->lock);
          op->all = Resolution::Ask;
          fs_unlock(op->lock);
          shown_target = now_dst;
          shown_target_oid = now_dst_oid;
          shown_te = now_dst;
          shown_te.name_ptr = te.name_ptr;
          shown_te.name_len = te.name_len;
          continue;
        }
      }
      if (have_now) *refreshed_source = now_stat;
      if (have_dest && refreshed_target) *refreshed_target = dest_stat;
      break;
    }
  }
  if (r == Resolution::Cancel) {
    fs_store(&op->cancel, true);
    op->stopped = true;
  }
  return r;
}

// A free name next to name in dir: "name (2).ext", "name (3).ext"... (a "name (4)" continues
// at 5). dir: no extension split.
static Str op_unique_path(Str dir, Str name, bool folder) {
  Str stem = name, ext;
  if (!folder) {
    isize dot = -1;
    for (usize i = name.len(); i > 1; i--)
      if (name[i - 1] == '.') {
        dot = (isize)i - 1;
        break;
      }
    if (dot > 0) {
      stem = Str(name.ptr, (usize)dot);
      ext = sub(name, (usize)dot);
    }
  }
  u32 n = 2;
  if (stem.len() > 4 && stem[stem.len() - 1] == ')') {
    usize i = stem.len() - 1, digits = 0;
    while (i > 0 && stem[i - 1] >= '0' && stem[i - 1] <= '9') i--, digits++;
    if (digits && digits < 9 && i >= 2 && stem[i - 1] == '(' && stem[i - 2] == ' ') {
      n = (u32)strtoul(stem.ptr + i, nullptr, 10) + 1;
      stem = {stem.ptr, i - 2};
    }
  }
  for (;; n++) {
    char num[16];
    int k = snprintf(num, sizeof num, " (%u)", n);
    String candidate;
    candidate.append(stem);
    candidate.append(Str(num, (usize)k));
    candidate.append(ext);
    Str p = path_join(scratch(), dir, candidate.str());
    Entry e;
    OsResult r;
    if (!os_stat(scratch(), p, &e, &r) && r.error == Error::NotFound) return p;
    if (n > 100000) return {};
  }
}

static void op_reader(Op* op, DirReader* r, bool details) {
  r->buf = op->read_buf;
  r->cap = kOpReadBuffer;
  r->details = details;
}

// Reads every entry of the folder r has open into scratch (the caller's scope keeps them).
static bool op_read_open(Op* op, DirReader* r, Slice<Entry>* out, OsResult* res) {
  *out = {};
  arena_reset(op->walk);
  EntrySink sink = {.entries = &op->walk, .names = &scratch()};
  while (!op_cancelled(op) && dir_read(r, sink, res)) {
  }
  bool ok = res->error == Error::None;
  if (ok && sink.count) {
    Entry* copy = arena_array<Entry>(scratch(), sink.count);
    memcpy((void*)copy, op->walk.base, (usize)sink.count * sizeof(Entry));
    *out = {copy, sink.count};
  }
  return ok;
}

// Reads every entry of the folder path into scratch.
static bool op_read_dir(Op* op, Str path, bool details, Slice<Entry>* out, OsResult* res) {
  DirReader r;
  op_reader(op, &r, details);
  *out = {};
  if (!dir_open(&r, path, res)) return false;
  bool ok = op_read_open(op, &r, out, res);
  dir_close(&r);
  return ok;
}

static bool fs_is_link(const Entry& e) { return e.flags & (EntryLink | EntryJunction); }
static bool fs_walks_into(const Entry& e) { return e.is_dir() && !fs_is_link(e); }

// Whether the item s may take the place of the item d (Replace): files and links of the same kind
// (a link to a folder replaces a link to a folder). Folders merge instead, and are never replaced
// by a file or a link nor replace one: that would drop their contents, or write through the link.
static bool fs_replaceable(const Entry& s, const Entry& d) {
  return s.is_dir() == d.is_dir() && !fs_walks_into(s) && !fs_walks_into(d);
}

// Whether src (entry se) is a link that leads to the existing item dst itself: put in dst's place,
// it would lead to itself, and dst's data would be gone.
static bool op_link_to(Str src, const Entry& se, Str dst) { return fs_is_link(se) && os_same_file(src, dst, true); }

// Whether the item now (as its folder lists it now) is still the item was (as a move copied it):
// the same kind, the same id where both are known, and for anything but a folder the same size and
// modification time.
static bool fs_unchanged(const Entry& was, const Entry& now) {
  constexpr u32 kKind = EntryDir | EntryLink | EntryJunction | EntrySpecial;
  if ((was.flags & kKind) != (now.flags & kKind)) return false;
  if (was.id && now.id && was.id != now.id) return false;
  return fs_walks_into(was) || (was.size == now.size && was.modified == now.modified);
}

// Counts the items and bytes under path into the progress totals.
static void op_scan(Op* op, Str path, const Entry& e) {
  if (op_cancelled(op)) return;
  fs_lock(op->lock);
  op->progress.items_total++;
  if (!e.is_dir()) op->progress.bytes_total += e.size;
  fs_unlock(op->lock);
  op_progress_post(op);
  if (!fs_walks_into(e)) return;
  ArenaScope scope(scratch());
  Slice<Entry> children;
  OsResult r;
  bool details = op->opts.kind != OpKind::Delete;
  if (!op_read_dir(op, path, details, &children, &r)) return;  // the walk that follows reports it
  for (const Entry& c : children) op_scan(op, path_join(scratch(), path, c.name()), c);
}

static void op_scan_sources(Op* op) {
  fs_lock(op->lock);
  op->progress.scanning = true;
  fs_unlock(op->lock);
  for (Str s : op->opts.sources) {
    if (op_cancelled(op)) break;
    ArenaScope scope(scratch());
    Entry e;
    OsResult r;
    op_set_current(op, s);
    if (os_stat(scratch(), s, &e, &r)) op_scan(op, s, e);
  }
  fs_lock(op->lock);
  op->progress.scanning = false;
  fs_unlock(op->lock);
  op_progress_post(op, true);
}

// A temporary name in dir for work in progress: ".iw-1f3a9c27b4d5e601.tmp". Made up, not checked:
// the caller creates it exclusively, and makes up another when that fails with Exists.
static Str op_temp_path(Str dir) {
  static u64 counter;
  u64 n = hash_u64(time_ns() ^ (__atomic_add_fetch(&counter, 1, __ATOMIC_SEQ_CST) * 0x9E3779B97F4A7C15ull));
  char name[32];
  int k = snprintf(name, sizeof name, ".iw-%016llx.tmp", (unsigned long long)n);
  return path_join(scratch(), dir, Str(name, (usize)k));
}

// Puts the item at from (a finished copy under a temporary name, or a source moved on its volume)
// in the place of the item at dst, in one rename: dst is never missing or half written, and a link
// at dst is replaced, not written through. Windows renames over files and file links only: a link
// to a folder or a junction at dst goes aside first, and comes back if the rename fails.
static bool op_replace(Str from, Str dst, OsResult* r) {
  if (os_rename(from, dst, true, r)) return true;
  Entry de;
  OsResult sr;
  if (!kFsWindows || r->cross_device || !os_stat(scratch(), dst, &de, &sr) || !fs_is_link(de) || !de.is_dir()) return false;
  Str aside;
  for (u32 attempt = 0;; attempt++) {
    aside = op_temp_path(path_parent(dst));
    OsResult ar;
    if (os_rename(dst, aside, false, &ar)) break;
    if (ar.error != Error::Exists || attempt == 8) return false;
  }
  if (!os_rename(from, dst, false, r)) {
    OsResult back;
    os_rename(aside, dst, false, &back);
    return false;
  }
  OsResult gone;
  os_remove(aside, de, &gone);  // the old link itself, never what it points to
  *r = {};
  return true;
}

// Worker: whether to try the rename of src to dst, a free name, again after the refusal r. Windows
// refuses to rename a folder while another program has a file or folder below it open, and programs
// that read what was just written (a file indexer, a real-time scanner) open it for a moment: the
// operation waits for that a little (win_op_refused_below). What the rename was checked against (an
// undo's journal and the folders its merge goes into, the item an undone rename expects) may change
// meanwhile: checked again after the wait, and the item fails if it did. That check takes its time
// from the waits' bound too: an undo of a large tree reads all of it again after each wait. *stop:
// the item ends there and the caller records nothing (failed so, or the operation cancelled during
// the wait or the check). A replacement is not tried again: what it replaces was checked just before,
// and may be another item after a wait. Elsewhere a folder renames with handles open below it.
#if IW_OS_WINDOWS
static bool op_rename_again(Op* op, Str src, Str dst, const OsResult& r, bool* stop) {
  if (!win_op_refused_below(op, src, dst, r, stop)) return false;
  u64 start = time_ns();
  Str changed = op_changed_meanwhile(op);
  bool expected = changed.len() || op->opts.kind != OpKind::Rename || op_expected(op, 0, src);  // which fails it
  op->refused_ns += time_ns() - start;
  if (op_cancelled(op)) {
    *stop = true;
    return false;
  }
  if (changed.len()) {
    op_failed(op, Error::Busy, changed);
    op->stale = true;
    *stop = true;
  } else {
    *stop = !expected;
  }
  return !*stop;
}
#else
static bool op_rename_again(Op*, Str, Str, const OsResult&, bool*) { return false; }
#endif

// Copies the file or link src to dst, which must not exist (Exists otherwise; nothing followed).
static bool op_copy_item(Op* op, Str src, const Entry& se, Str dst, OsResult* r, u64* stamp = nullptr) {
  return fs_is_link(se) ? os_copy_link(src, dst, se, r, stamp) : os_copy_file(op, src, dst, r);
}

// Replace: the copy goes to a new temporary name next to dst, then takes dst's place (a file's copy
// with what dst carries beyond its data: os_replace_copy). Until the copy is whole dst stays as it
// was; a failure or a cancel removes the copy.
static bool op_copy_replace(Op* op, Str src, const Entry& se, Str dst, OsResult* r, u64* stamp = nullptr) {
  for (u32 attempt = 0;; attempt++) {
    Str tmp = op_temp_path(path_parent(dst));
    if (op_copy_item(op, src, se, tmp, r, stamp)) {
      if (fs_is_link(se) ? op_replace(tmp, dst, r) : os_replace_copy(tmp, dst, false, r)) return true;
      Entry te = se;
      te.flags |= EntryReadonly;  // the copy may have taken dst's read-only attribute
      OsResult gone;
      os_remove(tmp, te, &gone);
      return false;
    }
    if (r->error != Error::Exists || attempt == 8) return false;
    *r = {};
  }
}

static u64 op_moved_key(u32 parent, Str name) { return hash_combine(hash_of(parent), hash_of(name)); }

// Records that a move across volumes copied e, an entry of the folder of record parent.
static u32 op_record(Op* op, u32 parent, const Entry& e) {
  u32 index = op->moved.len;
  OpMoved& m = op->moved.emplace();
  m.parent = parent;
  m.e = e;
  m.e.name_ptr = fs_dup(op->moved_names, e.name());
  op->moved_index.set(op_moved_key(parent, e.name()), index);
  return index;
}

// The record of the entry name of the folder of record parent; kOpNoRecord when the move did not
// copy it (it came in later).
static u32 op_recorded(Op* op, u32 parent, Str name) {
  u32* i = op->moved_index.find(op_moved_key(parent, name));
  if (!i || op->moved[*i].parent != parent || op->moved[*i].e.name() != name) return kOpNoRecord;
  return *i;
}

static void op_records_clear(Op* op) {
  op->moved.clear();
  op->moved_index.clear();
  arena_reset(op->moved_names);
}

// Cleanup matched each retired record by parent, name and identity before removing it. Export
// maximal retired roots only on partial cleanup; a fully retired source needs no child paths.
static const OpPartialMove* op_partial_move(Op* op, Str source) {
  auto* partial = arena_new<OpPartialMove>(op->arena);
  auto retired_root = [&](u32 i) { return op->moved[i].retired && !op->moved[op->moved[i].parent].retired; };
  u32 count = 0;
  for (u32 i = 1; i < op->moved.len; i++) count += retired_root(i);
  if (!count) return partial;
  Str* roots = arena_array<Str>(op->arena, count);
  Array<u32> chain;
  String path;
  u32 at = 0;
  for (u32 i = 1; i < op->moved.len; i++) {
    if (!retired_root(i)) continue;
    chain.clear();
    for (u32 j = i; j; j = op->moved[j].parent) chain.push(j);
    path.clear();
    path.append(source);
    for (u32 j = chain.len; j-- > 0;) {
      if (!fs_is_sep(path.c_str()[path.len() - 1])) path.append(kSeparator);
      path.append(op->moved[chain[j]].e.name());
    }
    roots[at++] = fs_copy(op->arena, path.str());
  }
  partial->retired_roots = {roots, count};
  return partial;
}

// Folder levels a deleting walk keeps open at most; below them each folder lets go of its parent
// while it is worked on (dir_park) and finds it again before it goes (dir_unpark).
static constexpr u32 kOpHeldDirs = 32;

// Deletes path (entry e, as its folder lists it now; name: its last component) and everything
// inside: links and junctions themselves, never what they point to. The walk holds each folder
// open while it works inside, and goes down by name from there without following links
// (dir_open_at), so a folder swapped for a link midway cannot lead it elsewhere; below kOpHeldDirs
// levels a folder finds the one above it again through its "..", checked to be the same folder.
// parent: the folder holding path, open (null: path is the top); depth: path's level below the top.
// rec: kOpNoRecord deletes everything (Delete); a move across volumes passes the record of path,
// and only what it copied and is still as the copy found it goes: what came in or changed
// meanwhile stays, and so do the folders holding it.
template<auto remove_unchanged = os_remove_unchanged>
static bool op_delete_tree(Op* op, DirReader* parent, Str path, Str name, const Entry& e, u32 rec, u32 depth = 0,
                           const HashMap<Str, JournalNode*>* journal = nullptr) {
  if (op_cancelled(op)) return false;
  op_set_current(op, path);
  bool moved = rec != kOpNoRecord;
  JournalNode* leaf = nullptr;
  if (journal) {
    auto p = journal->find(path);
    if (!p || (*p)->entry.id != (e.id ? e.id : os_file_id(path)) || !fs_unchanged((*p)->entry, e)) {
      op_failed(op, Error::Busy, path);
      return false;
    }
    leaf = *p;
  }
  if (moved && !fs_unchanged(op->moved[rec].e, e)) {
    op_failed(op, Error::Busy, path);  // changed while it was copied: the copy is of what it was
    return false;
  }
  bool ok = true;
  if (fs_walks_into(e)) {
    ArenaScope scope(scratch());
    fs_test_op(kFsTestWalk, path);
    DirReader r;
    op_reader(op, &r, moved);
    Slice<Entry> children;
    OsResult res;
    if (!dir_open_at(&r, parent, name, path, &res) || !op_read_open(op, &r, &children, &res)) {
      dir_close(&r);
      op_failed(op, res, path);
      return false;
    }
    bool parked = depth > kOpHeldDirs && dir_park(parent) == DirPark::Parked;
    bool lost = false;  // a folder below could not find this one again: nothing more here
    for (const Entry& c : children) {
      if (op_cancelled(op)) break;
      u32 crec = moved ? op_recorded(op, rec, c.name()) : kOpNoRecord;
      if (moved && crec == kOpNoRecord) {
        ok = false;  // came in while the move copied: it stays, and so does this folder
        continue;
      }
      ok &= op_delete_tree<remove_unchanged>(op, &r, path_join(scratch(), path, c.name()), c.name(), c, crec, depth + 1, journal);
      if ((lost = dir_parked(&r))) break;
    }
    bool back = !parked || (!lost && dir_unpark(parent, &r, &res));
    dir_close(&r);
    if (!back) {
      if (!lost) op_failed(op, res, path);  // moved elsewhere meanwhile: its folder is another now
      return false;
    }
    if (op_cancelled(op) || lost) return false;
  }
  if (!ok) return false;  // keep the folder: something inside stayed
  OsResult res;
  bool removed = moved && !fs_walks_into(e) ? remove_unchanged(parent, name, path, op->moved[rec].e, e, &res)
                                            : os_remove_at(parent, name, path, e, &res);
  if (!removed) {
    if (!moved || res.error != Error::NotEmpty) op_failed(op, res, path);  // a move keeps what came in meanwhile
    return false;
  }
  if (leaf) leaf->done = true;
  if (moved && fs_load(&op->opts.record_transfers)) op->moved[rec].retired = true;
  if (!moved) {
    op->result.done++;
    op_advance(op, 1, 0);
  }
  return true;
}

enum class CopyMode : u8 { New, Replace, Merge };

// Sum sibling hashes so enumeration order is irrelevant. Mixing the name into each subtree
// keeps files in distinct folders distinct even when they have the same name.
//
// Intentional limit: regular files are fingerprinted by name, kind, size, and modification time
// only. Re-reading every copied file to hash its contents would double copy I/O (a 2 GB copy
// would read 2 GB again), so an equal-length rewrite that restores the original mtime is outside
// what this check detects. Links are never followed and are compared by their own target text
// (not their timestamps, because link copy creates a new link without preserving link times).
static u64 op_child_stamp(const Entry& e, u64 children) {
  u32 flags = e.flags & (EntryDir | EntryLink | EntryJunction | EntrySpecial);
#if !IW_OS_WINDOWS
  // POSIX symlinks have no independent file/folder flag; EntryDir reflects the target at listing
  // time, so drop it to keep the fingerprint independent of target changes.
  if (fs_is_link(e)) flags &= ~(u32)EntryDir;
#endif
  u64 stamp = hash_combine(hash_of(e.name()), flags);
  if (fs_walks_into(e) || fs_is_link(e)) return hash_combine(stamp, children);
  return hash_combine(stamp, hash_combine(e.size, (u64)e.modified));
}

template<auto park = dir_park>
static bool op_tree_stamp(Op* op, DirReader* parent, Str path, u64* stamp, OsResult* res, u32 depth = 0) {
  ArenaScope scope(scratch());
  DirReader reader;
  op_reader(op, &reader, true);
  reader.follow_links = false;
  if (!dir_open_at(&reader, parent, path_name(path), path, res)) return false;
  // Hold up to kOpHeldDirs + 1 ancestors open on shallow walks (no park/unpark syscalls), and park
  // past kOpHeldDirs like op_delete_tree so deep walks hold at most kOpHeldDirs + 2 descriptors
  // simultaneously on POSIX (kOpHeldDirs + 1 steady-state, briefly +2 across openat descent and
  // openat("..") ascent). If parking fails on POSIX, stop cleanly so the bound is never exceeded.
  bool parked = false;
  if (parent && depth > kOpHeldDirs) {
    DirPark state = park(parent, res);
    if (state == DirPark::Failed) {
      if (res->error == Error::None) res->error = Error::Io;
      dir_close(&reader);
      return false;
    }
    parked = state == DirPark::Parked;
  }
  fs_test_op(kFsTestStamp, path);
  Slice<Entry> entries;
  bool ok = op_read_open(op, &reader, &entries, res);
  bool lost = false;
  for (const Entry& e : entries) {
    if (op_cancelled(op)) break;
    if (!fs_walks_into(e) && !fs_is_link(e) && !e.modified) {
      res->error = Error::Busy;  // no timestamp to verify
      ok = false;
      break;
    }
    ArenaScope child_scope(scratch());
    u64 children = 0;
    if (fs_walks_into(e)) {
      if (!op_tree_stamp<park>(op, &reader, path_join(scratch(), path, e.name()), &children, res, depth + 1)) {
        ok = false;
        lost = dir_parked(&reader);
        break;
      }
    } else if (fs_is_link(e)) {
      if (!os_link_stamp(&reader, e.name(), path_join(scratch(), path, e.name()), &children, res)) {
        ok = false;
        break;
      }
    }
    *stamp += op_child_stamp(e, children);
  }
  bool back = !parked || !ok || op_cancelled(op) || (!lost && dir_unpark(parent, &reader, res));
  dir_close(&reader);
  if (!back) ok = false;
  return ok && !op_cancelled(op);
}

static bool op_expected_tree(Op* op, Str src, const Entry& want) {
  Entry expected = want;
  for (u32 pass = 0; pass < 2; pass++) {
    Entry now;
    OsResult r;
    if (!op_identity(op, src, &now, &r, false)) {
      op_failed(op, r, src);
      return false;
    }
    if (!fs_walks_into(now) || (expected.id && now.id != expected.id)) break;
    u64 stamp = 0;
    if (!op_tree_stamp(op, nullptr, src, &stamp, &r)) {
      if (!op_cancelled(op)) op_failed(op, r, src);
      return false;
    }
    if (stamp == expected.size && now.modified == expected.modified) return true;
    if (pass || op->opts.kind != OpKind::Trash) break;
    now.name_ptr = path_name(src).ptr;
    now.name_len = (u32)path_name(src).len();
    Resolution answer = op_conflict(op, src, src, want, now, true);
    if (answer != Resolution::Replace) {
      if (answer != Resolution::Cancel) op->result.skipped++;
      return false;
    }
    // The decision covers only the tree just shown, not another edit while the prompt was open.
    expected = now;
    expected.size = stamp;
  }
  op_failed(op, Error::Busy, src);
  return false;
}

static void op_renamed_child(Op* op, Str src, Str dst) {
  op->renamed_children.push({fs_copy(op->arena, src), fs_copy(op->arena, dst)});
}

void op_record_transfers(Op* op) { fs_store(&op->opts.record_transfers, true); }

static void op_transfer(Op* op, Str src, Str dst, const Entry& entry, bool merged_dir = false, bool copied = false) {
  if (!fs_load(&op->opts.record_transfers)) return;
  OpTransfer& t = op->transfers.emplace();
  t = {fs_copy(op->arena, src), fs_copy(op->arena, dst), entry.flags, merged_dir, op->transfers.len};
  if (!copied || merged_dir || !op->copied_links.len) return;
  // Normally the pending links all belong to this whole subtree. An interrupted sibling
  // may publish fragments first: consume only links covered by this particular receipt.
  u32 kept = 0;
  Array<Str> links;
  for (Str link : op->copied_links) {
    if (!fs_inside(link, src)) op->copied_links[kept++] = link;
    else if (!fs_same_path(link, src)) links.push(link);
  }
  if (links.len) {
    Str* roots = arena_array<Str>(op->arena, links.len);
    memcpy(roots, links.data, links.len * sizeof(Str));
    t.link_roots = {roots, links.len};
  }
  op->copied_links.resize(kept);
}

static constexpr OpPartialMove kOpSourceRetained{};  // interrupted copy/delete never began source cleanup

static void op_copy_child_transfer(Op* op, Str src, Str dst, const Entry& entry, bool merged, bool retained) {
  op_transfer(op, src, dst, entry, merged, true);
  if (retained) op->transfers.last().partial_move = &kOpSourceRetained;
}

// Before the first interruption all earlier siblings in a new directory arrived whole under
// their listed names. Publish that prefix only on failure, before the failing child's fragments.
static void op_copy_fragments(Op* op, Str src, Str dst, const Entry& dir, Slice<Entry> children, u32 count, u32 before) {
  auto placed = [&](Str from, Str to, const Entry& e, bool directory_only) {
    op_transfer(op, from, to, e, false, !directory_only);
    op->transfers.last().incomplete_dir = directory_only;
    if (op->opts.kind == OpKind::Move) op->transfers.last().partial_move = &kOpSourceRetained;
  };
  u32 end = op->transfers.len;
  placed(src, dst, dir, true);
  for (u32 i = 0; i < count; i++) {
    ArenaScope scope(scratch());
    placed(path_join(scratch(), src, children[i].name()), path_join(scratch(), dst, children[i].name()), children[i], false);
  }
  auto& rows = op->transfers;
  if (end != before) {
    // The failed recursive call already emitted its own fragments. Rotate the prefix in front.
    auto reverse = [&](u32 a, u32 b) { while (a < b && a < --b) swap(rows[a++], rows[b]); };
    reverse(before, end);
    reverse(end, rows.len);
    reverse(before, rows.len);
    for (u32 i = before; i < rows.len; i++) rows[i].sequence = i + 1;
  }
}

// Copies the item at src (entry se) to dst, the conflict already settled. Returns false when
// anything inside failed or was skipped (a move then keeps the source). rec: a move across volumes
// records what arrived, as entries of the folder of record rec (kOpNoRecord: a copy, no records).
template<auto read_dir = op_read_dir>
static bool op_copy_to(Op* op, Str src, const Entry& se, Str dst, CopyMode mode, u32 rec, u64* tree = nullptr,
                       bool* covered = nullptr) {
  if (op_cancelled(op)) return false;
  op_set_current(op, src);
  OsResult r;
  if (!fs_walks_into(se)) {
    // A file or a link: it arrives whole or not at all, and replaces an existing one only then.
    op->file_done = 0;
    u64 link_stamp = 0;
    u64* stamp_out = tree && fs_is_link(se) ? &link_stamp : nullptr;
    bool ok;
    if (se.flags & EntrySpecial) {
      r.error = Error::Unsupported;  // a device, a pipe or a socket: no data to copy (a pipe's open would wait for a writer)
      ok = false;
    } else {
      ok = mode == CopyMode::Replace ? op_copy_replace(op, src, se, dst, &r, stamp_out)
                                     : op_copy_item(op, src, se, dst, &r, stamp_out);
    }
    op_copied(op, se.is_dir() ? 0 : se.size);  // the rest of its bytes, so the totals add up either way
    if (!ok) {
      if (r.error != Error::Cancelled) op_failed(op, r, src);
      return false;
    }
    if (stamp_out) *tree = link_stamp;
    if (rec != kOpNoRecord) op_record(op, rec, se);
    bool observed = fs_load(&op->opts.record_transfers);
    if (covered) *covered = observed;
    if (fs_is_link(se) && observed) op->copied_links.push(fs_copy(op->arena, src));
    op->result.done++;
    op_advance(op, 1, 0);
    fs_test_op(kFsTestCopied, src);
    return true;
  }
  if (mode != CopyMode::Merge && !os_create_dir(dst, &r)) {
    op_failed(op, r, dst);
    return false;
  }
  // Only a directory observed from its creation can stand for every descendant. After
  // late opt-in, children beginning under observation still earn their own receipts.
  bool observed = fs_load(&op->opts.record_transfers);
  if (covered) *covered = observed;
  u32 me = rec != kOpNoRecord ? op_record(op, rec, se) : kOpNoRecord;
  op->result.done++;
  op_advance(op, 1, 0);
  ArenaScope scope(scratch());
  Slice<Entry> children;
  if (!read_dir(op, src, true, &children, &r)) {
    op_failed(op, r, src);
    if (observed && mode == CopyMode::New) op_copy_fragments(op, src, dst, se, {}, 0, op->transfers.len);
    return false;
  }
  bool ok = true;
  bool fragments = !observed;
  for (u32 i = 0; i < children.len; i++) {
    Entry& c = children[i];
    if (op_cancelled(op)) {
      if (mode == CopyMode::New && !fragments)
        op_copy_fragments(op, src, dst, se, children, i, op->transfers.len);
      return false;
    }
    ArenaScope child_scope(scratch());
    Str cs = path_join(scratch(), src, c.name());
    Str cd = path_join(scratch(), dst, c.name());
    bool renamed = false;
    CopyMode m = CopyMode::New;
    Entry de;
    OsResult dr;
    if (mode == CopyMode::Merge && os_stat(scratch(), cd, &de, &dr)) {
      if (op_link_to(cs, c, cd)) {
        // A link to the item it meets: its copy goes next to that item (in its place it would lead
        // to itself); a move across volumes leaves it at the source (unrecorded: never deleted).
        if (rec != kOpNoRecord) {
          op->result.done++;
          op_advance(op, 1, c.size);
          continue;
        }
        renamed = true;
      } else {
        Resolution res = op_conflict(op, cs, cd, c, de, false, &c, &de);
        if (res == Resolution::Cancel || res == Resolution::Ask) return false;
        if (res == Resolution::Skip) {
          op->result.skipped++;
          op_advance(op, 1, c.is_dir() ? 0 : c.size);
          ok = false;
          continue;
        }
        if (res == Resolution::KeepBoth) {
          renamed = true;
        } else if (fs_walks_into(c) && fs_walks_into(de)) {
          m = CopyMode::Merge;
        } else if (!fs_replaceable(c, de)) {
          op_failed(op, Error::Exists, cd);
          ok = false;
          continue;
        } else {
          m = CopyMode::Replace;
        }
      }
    }
    u64 children_stamp = 0;
    if (renamed) cd = op_unique_path(dst, c.name(), c.is_dir());
    u32 before = op->transfers.len;
    bool child_covered = false;
    bool copied = op_copy_to<read_dir>(op, cs, c, cd, m, me,
                                       tree && (fs_walks_into(c) || fs_is_link(c)) ? &children_stamp : nullptr, &child_covered);
    if (renamed && copied) op_renamed_child(op, cs, cd);
    if (!copied && mode == CopyMode::New && !fragments) {
      op_copy_fragments(op, src, dst, se, children, i, before);
      fragments = true;
    } else if (copied && child_covered && (mode == CopyMode::Merge || fragments)) {
      op_copy_child_transfer(op, cs, cd, c, m == CopyMode::Merge, rec != kOpNoRecord);
    }
    ok &= copied;
    if (tree) *tree += op_child_stamp(c, children_stamp);
  }
  os_copy_dir_times(dst, se);
  if (!ok) return false;
  if (!op_cancelled(op)) return true;
  if (observed && mode == CopyMode::New)
    op_copy_fragments(op, src, dst, se, children, (u32)children.len, op->transfers.len);
  return false;
}

// Two names already known to reach the same object. Only the same directory entry counts as
// a self-move; distinct hard links stay put. Parent links resolve, but leaf links do not.
static bool op_same_move_entry(Str src, const Entry& se, Str dst, const Entry& de) {
  Str a = path_parent(src), b = path_parent(dst);
  if (a != b && !os_same_file(a, b, true, true)) return false;
  if (path_name(src) == path_name(dst)) return true;
  Str leaf = os_stored_leaf(scratch(), src, se);
  return leaf.len() && leaf == os_stored_leaf(scratch(), dst, de);
}

static bool op_move_noop(Op* op, Str src, const Entry& se, Str dst, const Entry& de) {
  bool count = true;
  if (src != dst) {
    if (os_same_file(src, dst, false)) count = op_same_move_entry(src, se, dst, de);
    else if (!op_link_to(src, se, dst)) return false;
  }
  if (count) op->result.done++;
  else op->result.skipped++;
  op_advance(op, 1, 0);
  return true;
}

// Settles a conflict for src going to dir/name. Returns false to skip (or cancel); otherwise dst
// and mode say where and how.
template<auto move_noop = op_move_noop>
static bool op_settle(Op* op, Str src, Entry& se, Str dir, Str name, bool moving, Str* dst, CopyMode* mode,
                      bool* kept_both = nullptr) {
  *dst = path_join(scratch(), dir, name);
  *mode = CopyMode::New;
  Entry de;
  OsResult r;
  if (!os_stat(scratch(), *dst, &de, &r)) return true;
  // The item itself under another path (written differently, through a link to a folder on the
  // way, a hard link, another case of the name), or a link to it: a copy goes next to it (replacing
  // would write the source over itself, or leave a link to itself), a move has nothing to do.
  if (moving) {
    if (move_noop(op, src, se, *dst, de)) return false;
  } else if (fs_trim_end(src) == fs_trim_end(*dst) || os_same_file(src, *dst, false) || op_link_to(src, se, *dst)) {
    *dst = op_unique_path(dir, name, se.is_dir());
    return dst->len() != 0;
  }
  bool prompted = false;
  Resolution res = op_conflict(op, src, *dst, se, de, false, &se, &de, &prompted);
  switch (res) {
    case Resolution::Ask: return false;
    case Resolution::Skip:
      op->result.skipped++;
      op_advance(op, 1, se.is_dir() ? 0 : se.size);
      return false;
    case Resolution::Cancel: return false;
    case Resolution::KeepBoth:
      if (kept_both) *kept_both = true;
      *dst = op_unique_path(dir, name, se.is_dir());
      return dst->len() != 0;
    case Resolution::Replace:
      if (moving && prompted && move_noop(op, src, se, *dst, de)) return false;
      if (fs_walks_into(se) && fs_walks_into(de)) {
        *mode = CopyMode::Merge;
      } else if (!fs_replaceable(se, de)) {
        op_failed(op, Error::Exists, *dst);
        return false;
      } else {
        *mode = CopyMode::Replace;
      }
      return true;
  }
  return false;
}

static JournalNode* journal_child(Op* op, JournalNode& parent, Str path) {
  JournalNode* child = arena_new<JournalNode>(op->arena);
  child->path = path;
  if (parent.last) parent.last->next = child;
  else parent.first = child;
  parent.last = child;
  return child;
}

static bool journal_capture(Op* op, JournalNode& n, Str path, const Entry& listed) {
  ArenaScope scope(scratch());
  OsResult r;
  n.path = path;
  if (!op_identity(op, path, &n.entry, &r, false) || !n.entry.id || !fs_unchanged(listed, n.entry)) return false;
  if (!fs_walks_into(n.entry)) return true;
  Slice<Entry> entries;
  if (!op_read_dir(op, path, true, &entries, &r) || op_cancelled(op)) return false;
  for (const Entry& child : entries) {
    Str p = path_join(op->arena, path, child.name());
    if (!journal_capture(op, *journal_child(op, n, p), p, child)) return false;
  }
  return true;
}

// The caller checked the count. Lookup by the saved path may accept a different spelling.
static Str journal_changed_names(const JournalNode* c, Slice<const Entry> entries) {
  usize i = 0;
  for (; c; c = c->next) {
    if (c->done) continue;
    if (entries[i].name() == path_name(c->path)) {
      i++;
      continue;
    }
    HashMap<Str, bool> rest;
    rest.reserve((u32)(entries.len - i));
    for (; i < entries.len; i++) rest.set(entries[i].name(), true);
    for (; c; c = c->next)
      if (!c->done && !rest.remove(path_name(c->path))) return c->path;
    break;
  }
  return {};
}

// One resumption invariant for the whole root: each pending name denotes the recorded item
// and each directory contains exactly the pending children. Completed subtrees are not read.
template<bool root> static Str journal_changed(Op* op, JournalNode& n) {
  if (n.done) return {};
  ArenaScope scope(scratch());
  Entry now;
  OsResult r;
  // Children get their spelling checked by their parent's listing; a root has no such witness.
  if (!op_identity<root>(op, n.path, &now, &r, false) || now.id != n.entry.id || !fs_unchanged(n.entry, now)) return n.path;
  if (!fs_walks_into(now)) return {};
  usize count = 0;
  for (JournalNode* c = n.first; c; c = c->next) {
    if (c->done) continue;
    count++;
    Str changed = journal_changed<false>(op, *c);
    if (changed.len()) return changed;
  }
  Slice<Entry> entries;
  if (!op_read_dir(op, n.path, false, &entries, &r) || entries.len != count) return n.path;
  Str changed = journal_changed_names(n.first, entries);
  if (changed.len()) return changed;
  n.entry = now;  // the dialog's current folder metadata, after proving its ID and membership
  return {};
}

template<typename Visit>
static void journal_leaves(Str root, const JournalNode& n, Array<u64>& folders, Visit& visit) {
  if (n.done) return;
  folders.push(n.entry.id);
  bool leaf = true;
  for (const JournalNode* child = n.first; child; child = child->next) {
    if (child->done) continue;
    leaf = false;
    journal_leaves(root, *child, folders, visit);
  }
  folders.pop();
  if (leaf) visit(OpRemaining{root, n.path, n.entry, folders.slice()});
}

static void journal_export(Op* op, const JournalNode& n, Array<OpRemaining>& out) {
  Array<u64> folders;
  auto append = [&](OpRemaining leaf) {
    u64* ids = arena_array<u64>(op->arena, leaf.folders.len);
    if (leaf.folders.len) memcpy(ids, leaf.folders.data, leaf.folders.len * sizeof(u64));
    leaf.folders = {ids, leaf.folders.len};
    out.push(leaf);
  };
  journal_leaves(n.path, n, folders, append);
}

#if IW_OS_LINUX
static void journal_rebase_root(Op* op, JournalNode& n, Str new_path) {
  n.path = new_path;
  for (JournalNode* c = n.first; c; c = c->next) {
    journal_rebase_root(op, *c, path_join(op->arena, new_path, path_name(c->path)));
  }
}
#endif

struct MovePlan {
  JournalNode root;
  HashMap<Str, JournalNode*> paths;
  bool ready = false;
#if IW_OS_LINUX
  bool root_verified = false;
  bool root_ok = false;
#endif
};

#if IW_OS_LINUX
static bool op_verify_plan_root(Op* op, Slice<MovePlan> plans, usize idx) {
  if (!plans[idx].root_verified || op->root_batch_stale) {
    if (op->root_batch_stale) {
      for (MovePlan& p : plans) p.root_verified = false;
      op->root_batch_stale = false;
    }
    Str parent = path_parent(fs_trim_end(plans[idx].root.path));
    ArenaScope scope(scratch());
    Array<u32> indices;
    Array<RootCheck> checks;
    for (usize j = idx; j < plans.len; j++) {
      if (!plans[j].ready || plans[j].root_verified) continue;
      if (path_parent(fs_trim_end(plans[j].root.path)) != parent) continue;
      indices.push((u32)j);
      checks.push({.path = plans[j].root.path, .entry = plans[j].root.entry});
    }
    lx_check_roots(scratch(), checks.slice(), false);
    for (u32 k = 0; k < indices.len; k++) {
      MovePlan& mp = plans[indices[k]];
      mp.root_verified = true;
      mp.root_ok = checks[k].ok;
    }
  }
  return plans[idx].root_ok;
}
#endif

// Rehydrate only the recorded paths, never a new listing. An unknown ID, duplicate leaf, or
// inconsistent ancestor is not a journal. No disk reads are needed to reconstruct it.
static bool journal_insert(Op* op, MovePlan& plan, const OpRemaining& leaf) {
  if (!leaf.entry.id || !fs_op_path(leaf.source) || !fs_inside(leaf.source, leaf.root)) return false;
  Array<Str> edges;
  for (Str p = leaf.source; p != leaf.root; p = path_parent(p)) {
    if (p.len() <= leaf.root.len()) return false;
    edges.push(p);
  }
  if (edges.len != leaf.folders.len) return false;
  JournalNode* n = &plan.root;
  for (u32 i = 0; i < edges.len; i++) {
    u64 id = leaf.folders[i];
    if (!id || (n->entry.id && (!n->first || n->entry.id != id))) return false;
    n->entry.flags = EntryDir;
    n->entry.id = id;
    Str p = edges[edges.len - i - 1];
    auto& child = plan.paths.get_or_add(p);
    if (!child) child = journal_child(op, *n, p);
    n = child;
  }
  if (n->entry.id) return false;
  n->entry = leaf.entry;
  return true;
}

static void journal_index(JournalNode& n, HashMap<Str, JournalNode*>& index) {
  index.set(n.path, &n);
  for (JournalNode* c = n.first; c; c = c->next) journal_index(*c, index);
}

// Moves src into dir/name: a rename on one volume, else copy and delete. *placed (top level): where
// it went, set once it is there (*existing: into or over an item that was there). Returns true
// only if the source name was removed; a parent counts its own changes from that, not result.done.
template<auto rename_new = os_rename, auto remove_unchanged = os_remove_unchanged>
static bool op_move_item(Op* op, Str src, Entry se, Str dir, Str name, Str* placed = nullptr,
                         bool* existing = nullptr, JournalNode* journal = nullptr) {
  ArenaScope scope(scratch());
  Str dst;
  CopyMode mode;
  bool kept_both = false;
  if (!op_settle(op, src, se, dir, name, true, &dst, &mode, placed ? nullptr : &kept_both)) return false;
  op_set_current(op, src);
  OsResult r;
  if (mode == CopyMode::Merge) {
    // Into an existing folder: each entry moves on its own, then the emptied source goes.
    MergeFrame frame{op->merge, dst, {}};
    if (journal) {
      Entry de;
      if (!op_identity(op, dst, &de, &r, false, &frame.dst_oid) || !frame.dst_oid.valid) {
        op_failed(op, Error::Busy, dst);
        return false;
      }
      op->merge = &frame;
      for (JournalNode* c = journal->first; c; c = c->next) {
        if (op_cancelled(op) || op->stale) break;
        Str child_name = path_name(c->path);
        Entry entry = c->entry;
        entry.name_ptr = child_name.ptr;
        entry.name_len = (u32)child_name.len();
        c->done = op_move_item<rename_new, remove_unchanged>(op, c->path, entry, dst, child_name, nullptr, nullptr, c);
      }
      op->merge = frame.parent;
    } else {
      Slice<Entry> children;
      if (!op_read_dir(op, src, true, &children, &r)) {
        op_failed(op, r, src);
        return false;
      }
      for (const Entry& c : children) {
        if (op_cancelled(op)) break;
        op_move_item<rename_new, remove_unchanged>(op, path_join(scratch(), src, c.name()), c, dst, c.name());
      }
    }
    if (op_cancelled(op) || op->stale) return false;
    bool removed = os_remove(src, se, &r);
    if (removed) {
      op_transfer(op, src, dst, se, true);
      op->result.done++;
      op_advance(op, 1, 0);
    } else if (r.error != Error::NotEmpty) {
      op_failed(op, r, src);
    }
    op->result.path = fs_copy(op->arena, dst);
    if (placed && (!journal || removed)) *placed = op->result.path, *existing = true;
    return removed;
  }
  bool replace = mode == CopyMode::Replace, stop = false, renamed;
  do {
    renamed = replace ? op_replace(src, dst, &r) : rename_new(src, dst, false, &r);
  } while (!renamed && !replace && op_rename_again(op, src, dst, r, &stop));
  if (renamed) {
    op->result.done++;
    op_advance(op, 1, se.is_dir() ? 0 : se.size);
    op->result.path = fs_copy(op->arena, dst);
    if (placed) *placed = op->result.path, *existing = replace;
    if (kept_both) op_renamed_child(op, src, dst);
    op_transfer(op, src, dst, se);
    return true;
  }
  if (stop) return false;  // ended by op_rename_again
  if (!r.cross_device) {
    op_failed(op, r, src);
    return false;
  }
  // Another volume: copy everything, recording what arrived. Only if all of it did, delete from the
  // source what was copied and is still as it was: what came in or changed meanwhile stays. The
  // item itself is recorded with its file id (os_stat may not have it), so another item put in its
  // place never goes for it.
  fs_lock(op->lock);
  if (op->progress.items_total) op->progress.items_total--;  // the scan counts this item again
  fs_unlock(op->lock);
  op_scan(op, src, se);
  op_records_clear(op);
  u32 failed = op->result.failed, skipped = op->result.skipped;
  Entry top = se;
  if (!top.id) top.id = os_file_id(src);
  bool covered = false;
  u32 first_fragment = op->transfers.len;
  bool ok = op_copy_to(op, src, top, dst, mode, kOpTopParent, nullptr, &covered);
  bool placed_whole = ok && op->result.failed == failed && op->result.skipped == skipped;
  bool removed = false;
  op->result.path = fs_copy(op->arena, dst);
  if (placed && ok && !journal) *placed = op->result.path, *existing = mode != CopyMode::New;
  if (placed_whole && !op_cancelled(op) && op->moved.len) {
    Entry now;
    OsResult sr;
    if (os_stat(scratch(), src, &now, &sr)) {
      if (!now.id) now.id = os_file_id(src);
      HashMap<Str, JournalNode*> index;
      if (journal) journal_index(*journal, index);
      removed = op_delete_tree<remove_unchanged>(op, nullptr, src, path_name(src), now, 0, 0, journal ? &index : nullptr);
      if (placed && journal && removed) *placed = op->result.path, *existing = mode != CopyMode::New;
    } else {
      op_failed(op, sr, src);
    }
  }
  if (kept_both && removed) op_renamed_child(op, src, dst);
  if (placed_whole && covered) {
    op_transfer(op, src, dst, se, false, true);
    if (!removed) op->transfers.last().partial_move = op_partial_move(op, src);
  } else if (placed_whole && first_fragment < op->transfers.len) {
    // A late-observed copy cannot speak for its whole source. Promote only confirmed
    // fragments to moves, and only if cleanup removed that source subtree.
    const OpPartialMove* partial = removed ? nullptr : op_partial_move(op, src);
    for (u32 i = first_fragment; i < op->transfers.len; i++) {
      auto& t = op->transfers[i];
      if (removed) t.partial_move = nullptr;
      else if (partial) {
        Array<Str> within;
        for (Str retired : partial->retired_roots) {
          if (fs_inside(t.source, retired)) {
            t.partial_move = nullptr;
            break;
          }
          if (fs_inside(retired, t.source)) within.push(retired);
        }
        if (t.partial_move && within.len) {
          Str* roots = arena_array<Str>(op->arena, within.len);
          memcpy(roots, within.data, within.len * sizeof(Str));
          auto* part = arena_new<OpPartialMove>(op->arena);
          part->retired_roots = {roots, within.len};
          t.partial_move = part;
        }
      }
    }
  }
  op_records_clear(op);
  return removed;
}

// Whether the folder dir is src or inside it, links on the way resolved: a copy of src into it
// would copy its own copy, endlessly.
static bool op_inside(Str dir, Str src, const Entry& se) {
  if (fs_inside(dir, src)) return true;
  if (!fs_walks_into(se)) return false;
  Str real_dir = os_real_path(scratch(), dir);
  Str real_src = os_real_path(scratch(), src);
  return real_dir.len() && real_src.len() && fs_inside(real_dir, real_src);
}

// Whether a move takes a destination per source (OpOptions::targets) rather than one folder.
static bool op_per_item(const OpOptions& o) { return o.kind == OpKind::Move && o.targets.len && o.targets.len == o.sources.len; }

static void op_copy_move(Op* op, bool moving) {
  Array<MovePlan> plans;
  if (moving && op->opts.expect.len) {
    plans.resize((u32)op->opts.sources.len);
    HashMap<Str, u32> roots;
    for (u32 i = 0; i < plans.len; i++) {
      plans[i].root.path = op->opts.sources[i];
      roots.set(plans[i].root.path, i);
    }
    for (const OpRemaining& leaf : op->opts.pending) {
      u32* i = roots.find(leaf.root);
      if (!i || !journal_insert(op, plans[*i], leaf)) {
        op_failed(op, Error::Invalid, leaf.source);
        return;
      }
    }
    for (u32 i = 0; i < plans.len; i++) {
      MovePlan& plan = plans[i];
      const Entry& placed = op->opts.expect[i];
      if (plan.root.entry.id) {
        if (placed.id && placed.id != plan.root.entry.id) {
          op_failed(op, Error::Invalid, plan.root.path);
          return;
        }
        plan.ready = true;
      } else if (op->opts.pending.len) {
        op_failed(op, Error::Invalid, plan.root.path);  // never fill a hole in saved evidence from disk
        return;
      } else if (op_expected(op, i, plan.root.path)) {
        plan.ready = journal_capture(op, plan.root, plan.root.path, placed);
        if (!plan.ready) op_failed(op, Error::Busy, plan.root.path);
      }
    }
  }
  bool per_item = op_per_item(op->opts);
  auto finish_journal = [&] {
    for (const MovePlan& plan : plans)
      if (plan.ready) journal_export(op, plan.root, op->remaining);
  };
  Str dir = op->opts.target;
  Entry de;
  OsResult r;
  if (!per_item && (!os_stat(scratch(), dir, &de, &r) || !de.is_dir())) {
    op_failed(op, r.error != Error::None ? r.error : Error::NotDir, dir);
    finish_journal();
    return;
  }
  if (!moving) op_scan_sources(op);
  else {
    fs_lock(op->lock);
    op->progress.items_total = (u32)op->opts.sources.len;
    fs_unlock(op->lock);
  }
#if IW_OS_LINUX
  struct PendingCapture {
    u32 placed_idx;
    JournalNode journal;
  };
  Array<PendingCapture> capture_placed;
#endif
  for (usize i = 0; i < op->opts.sources.len; i++) {
    if (op_cancelled(op)) break;
    if (plans.len && !plans[i].ready) continue;
    ArenaScope scope(scratch());
    Str src = op->opts.sources[i];
    Str name = path_name(src);
    if (per_item) {
      dir = path_parent(op->opts.targets[i]);
      name = path_name(op->opts.targets[i]);
      if (!os_stat(scratch(), dir, &de, &r) || !de.is_dir()) {
        op_failed(op, r.error != Error::None ? r.error : Error::NotDir, dir);
        continue;
      }
    }
    Entry se;
    if (!os_stat(scratch(), src, &se, &r)) {
      if (plans.len && op->opts.pending.len && r.error == Error::NotFound) {
#if IW_OS_LINUX
        lx_prune_dead_pin(src, plans[i].root.entry.id);
#endif
        op_failed(op, Error::Busy, src);
      } else {
        op_failed(op, r, src);
      }
      continue;
    }
    if (op_inside(dir, src, se)) {  // a folder into itself: endless
      op_failed(op, Error::Invalid, src);
      continue;
    }
    if (!plans.len && !op_expected(op, i, src)) continue;
    u32 failed = op->result.failed, skipped = op->result.skipped;
    Str placed;
    bool existing = false;
    bool removed = false;
    u64 stamp = 0;
    u64* tree = nullptr;
    if (plans.len) {
      JournalNode& journal = plans[i].root;
#if IW_OS_LINUX
      Str changed = op_verify_plan_root(op, plans.slice(), i) ? journal_changed<false>(op, journal) : journal.path;
#else
      Str changed = journal_changed(op, journal);
#endif
      if (changed.len()) {
        op_failed(op, Error::Busy, changed);
        continue;
      }
      op->journal = &journal;
#if IW_OS_LINUX
      op->plans = plans.data;
      op->plan_count = plans.len;
      op->plan_index = i;
#endif
      op->stale = false;
      Entry shown = journal.entry;
      shown.name_ptr = se.name_ptr;
      shown.name_len = se.name_len;
      removed = journal.done = op_move_item(op, src, shown, dir, name, &placed, &existing, &journal);
      op->journal = nullptr;
#if IW_OS_LINUX
      op->plans = nullptr;
      op->plan_count = 0;
      op->plan_index = 0;
      if (journal.done) lx_unpin_root_name(journal.path, journal.entry.id);
#endif
      op->stale = false;
    } else if (moving) {
      removed = op_move_item(op, src, se, dir, name, &placed, &existing);
    } else {
      Str dst;
      CopyMode mode;
      if (!op_settle(op, src, se, dir, name, false, &dst, &mode)) continue;
      if (mode == CopyMode::New && fs_walks_into(se)) tree = &stamp;
      bool covered = false;
      if (op_copy_to(op, src, se, dst, mode, kOpNoRecord, tree, &covered)) {
        placed = dst;
        existing = mode != CopyMode::New;
        if (covered) op_transfer(op, src, dst, se, mode == CopyMode::Merge, true);
      }
      op->result.path = fs_copy(op->arena, dst);
    }
    if (!op->stopped && op->result.failed == failed && op->result.skipped == skipped) {
      if (removed && !op->opts.expect.len) op->completed_sources.push(src);
      if (placed.len()) {
        u32 before = op->placed.len;
        op_placed(op, src, placed, existing, tree);
        if (moving && op->opts.record_move && !existing && op->placed.len > before) {
          OpPlaced& p = op->placed.last();
          JournalNode journal;
#if IW_OS_LINUX
          if (p.entry.id && journal_capture(op, journal, p.path, p.entry) && !journal_changed<false>(op, journal).len()) {
            capture_placed.push({op->placed.len - 1, journal});
          }
#else
          if (p.entry.id && journal_capture(op, journal, p.path, p.entry) && !journal_changed(op, journal).len()) {
            Array<OpRemaining> leaves;
            journal_export(op, journal, leaves);
            OpRemaining* out = arena_array<OpRemaining>(op->arena, leaves.len);
            memcpy(out, leaves.data, leaves.len * sizeof(*out));
            p.leaves = {out, leaves.len};
          }
#endif
        }
      }
    }
  }
#if IW_OS_LINUX
  if (capture_placed.len) {
    ArenaScope scope(scratch());
    Array<RootCheck> checks;
    checks.reserve(capture_placed.len);
    for (const PendingCapture& pc : capture_placed) {
      const OpPlaced& p = op->placed[pc.placed_idx];
      checks.push({.path = p.path, .entry = p.entry});
    }
    lx_check_roots(op->arena, checks.slice(), true);
    for (u32 k = 0; k < capture_placed.len; k++) {
      PendingCapture& pc = capture_placed[k];
      OpPlaced& p = op->placed[pc.placed_idx];
      if (!checks[k].ok) continue;
      if (checks[k].resolved.len()) {
        Str old_path = p.path;
        Str parent = path_parent(fs_trim_end(old_path));
        p.path = path_join(op->arena, parent, checks[k].resolved);
        if (op->result.path == old_path) op->result.path = p.path;
        journal_rebase_root(op, pc.journal, p.path);
      }
      if (!checks[k].pinned || lx_verify_pinned_root(p.path, p.entry)) {
        Array<OpRemaining> leaves;
        journal_export(op, pc.journal, leaves);
        OpRemaining* out = arena_array<OpRemaining>(op->arena, leaves.len);
        memcpy(out, leaves.data, leaves.len * sizeof(*out));
        p.leaves = {out, leaves.len};
      } else {
        lx_unpin_root_name(p.path, p.entry.id);
      }
    }
  }
#endif
  finish_journal();
}

static void op_create_folder(Op* op) {
  Str path = fs_trim_end(op->opts.target);
  Str dir = path_parent(path), name = path_name(path);
  OsResult r;
  if (!valid_name(name) || !dir.len()) {
    op_failed(op, Error::InvalidName, path);
    return;
  }
  if (os_create_dir(path, &r)) {
    op->result.done++;
    op->result.path = fs_copy(op->arena, path);
    op_placed(op, {}, path, false);
    return;
  }
  if (r.error != Error::Exists) {
    op_failed(op, r, path);
    return;
  }
  Entry existing, wanted;
  wanted.flags = EntryDir;
  wanted.name_ptr = name.ptr;
  wanted.name_len = (u32)name.len();
  if (!os_stat(scratch(), path, &existing, &r)) existing = wanted;
  Resolution res = op_conflict(op, path, path, wanted, existing);
  if (res == Resolution::Cancel) return;
  if (res == Resolution::KeepBoth) {
    Str unique = op_unique_path(dir, name, true);
    if (unique.len() && os_create_dir(unique, &r)) {
      op->result.done++;
      op->result.path = fs_copy(op->arena, unique);
      op_placed(op, {}, unique, false);
    } else {
      op_failed(op, r, unique.len() ? unique : path);
    }
    return;
  }
  op->result.skipped++;
  op->result.path = fs_copy(op->arena, path);
}

// Renames src to dst, another case of its name, which a case-insensitive file system finds as src
// itself. Linux renames nothing over itself (RENAME_NOREPLACE says it exists, a plain rename does
// nothing on ext4 casefold and vfat): it goes through a temporary name, and back if the second
// rename fails.
static bool op_rename_case(Str src, Str dst, OsResult* r) {
#if IW_OS_LINUX
  Str tmp;
  for (u32 attempt = 0;; attempt++) {
    tmp = op_temp_path(path_parent(src));
    if (os_rename(src, tmp, false, r)) break;
    if (r->error != Error::Exists || attempt == 8) return false;
  }
  if (os_rename(tmp, dst, false, r)) return true;
  OsResult back;
  os_rename(tmp, src, false, &back);
  return false;
#else
  return os_rename(src, dst, false, r);
#endif
}

static void op_rename(Op* op) {
  if (op->opts.sources.len != 1) {
    op_failed(op, Error::Invalid, op->opts.target);
    return;
  }
  Str src = fs_trim_end(op->opts.sources[0]);
  Str name = op->opts.target;
  OsResult r;
  if (!(op->opts.restore_name ? fs_basic_name(name) : valid_name(name))) {
    op_failed(op, Error::InvalidName, name);
    return;
  }
  Entry se;
  if (!os_stat(scratch(), src, &se, &r)) {
    op_failed(op, r, src);
    return;
  }
  if (!op_expected(op, 0, src)) return;
  Str dir = path_parent(src);
  Str dst = path_join(scratch(), dir, name);
  if (path_name(src) == name) {
    op->result.done++;
    op->result.path = fs_copy(op->arena, src);
    op_placed(op, src, src, false);
    return;
  }
  bool replace = false, itself = false;
  Entry de;
  OsResult dr;
  if (os_stat(scratch(), dst, &de, &dr)) {
    // Another case of the name finds the item itself on case-insensitive file systems.
    itself = os_same_entry(src, se, dst, de);
    if (!itself) {
      // Refreshed: after a prompt the checks below see the entries as they are now, not as listed.
      Resolution res = op_conflict(op, src, dst, se, de, false, &se, &de);
      if (res == Resolution::Cancel || res == Resolution::Ask) return;
      if (res == Resolution::Skip) {
        op->result.skipped++;
        return;
      }
      if (res == Resolution::KeepBoth) {
        dst = op_unique_path(dir, name, se.is_dir());
      } else if (!fs_replaceable(se, de) || op_link_to(src, se, dst)) {
        op_failed(op, Error::Exists, dst);  // a folder's contents would go; a link to dst would lead to itself
        return;
      } else {
        replace = true;
      }
    }
  }
  bool ok, stop = false;
  do {
    ok = itself ? op_rename_case(src, dst, &r) : replace ? op_replace(src, dst, &r) : os_rename(src, dst, false, &r);
  } while (!ok && !replace && op_rename_again(op, src, dst, r, &stop));
  if (!ok) {
    if (!stop) op_failed(op, r, src);
    return;
  }
  op->result.done++;
  op->result.path = fs_copy(op->arena, dst);
  op_placed(op, src, dst, replace);
}

// Whether path is a volume root ("C:\", "/", "\\server\share"). Exact for the paths operations take
// (fs_op_path: no ".." to climb to a root another way).
static bool fs_is_root(Str path) {
  Str p = fs_trim_end(path);
  return p.len() <= fs_root_len(p);
}

static void op_delete(Op* op) {
  // Roots are refused before the scan (which would walk the whole volume to count it).
  Str* kept = arena_array<Str>(op->arena, op->opts.sources.len);
  usize n = 0;
  for (Str src : op->opts.sources) {
    if (fs_is_root(src)) op_failed(op, Error::Invalid, src);
    else kept[n++] = src;
  }
  op->opts.sources = {kept, n};
  op_scan_sources(op);
  for (Str src : op->opts.sources) {
    if (op_cancelled(op)) break;
    ArenaScope scope(scratch());
    Entry e;
    OsResult r;
    if (!os_stat(scratch(), src, &e, &r)) {
      op_failed(op, r, src);
      continue;
    }
    op_delete_tree(op, nullptr, src, path_name(src), e, kOpNoRecord);
  }
}

static void op_trash_batch(Op* op) {
#ifdef IW_TEST_FS_TRASH_BATCH
  if (IW_TEST_FS_TRASH_BATCH(op)) return;
#endif
  os_trash(op);
}

static void op_trash(Op* op) {
  fs_lock(op->lock);
  op->progress.items_total = (u32)op->opts.sources.len;
  fs_unlock(op->lock);
  for (Str src : op->opts.sources)
    if (fs_is_root(src)) {
      op_failed(op, Error::Invalid, src);
      return;
    }
  if (!op->opts.expect.len) {
    op_trash_batch(op);
    return;
  }
  // Only the sources still as expected; trashed back in the caller's order after.
  Slice<const Str> all = op->opts.sources;
  Str* kept = arena_array<Str>(op->arena, all.len);
  u32* index = arena_array<u32>(op->arena, all.len);
  // Never hold a validated path across another folder's confirmation dialog. Other items batch
  // as before; each copied folder gets submitted immediately after its own check.
  for (usize i = 0; i < all.len && !op_cancelled(op);) {
    usize n = 0;
    do {
      if (op_expected(op, i, all[i])) index[n] = (u32)i, kept[n++] = all[i];
      bool tree = (op->opts.expect[i++].flags & EntryCopiedTree) != 0;
      if (tree) break;
    } while (i < all.len && !(op->opts.expect[i].flags & EntryCopiedTree) && !op_cancelled(op));
    if (!n || op_cancelled(op)) continue;
    op->opts.sources = {kept, n};
    op->trash_index = index;
    op_trash_batch(op);
    op->trash_index = nullptr;
    op->opts.sources = all;
  }
  for (usize i = 0; i < all.len; i++)
    if (op->trashed[(u32)i].ptr) op->completed_sources.push(all[i]);
}

template<auto restore = os_restore>
static void op_restore(Op* op) {
  if (op->opts.targets.len != op->opts.sources.len) {
    op_failed(op, Error::Invalid, {});
    return;
  }
  for (usize i = 0; i < op->opts.sources.len; i++) {
    if (op_cancelled(op)) break;
    ArenaScope scope(scratch());
    Str src = op->opts.sources[i], dst = op->opts.targets[i];
    op_set_current(op, src);
    Entry se, de;
    OsResult r;
    if (!os_stat(scratch(), src, &se, &r)) {
      op_failed(op, r, src);
      continue;
    }
    bool replace = false;
    if (os_stat(scratch(), dst, &de, &r)) {
      Resolution res = op_conflict(op, src, dst, se, de);
      if (res == Resolution::Cancel) break;
      if (res == Resolution::Ask) continue;
      if (res == Resolution::Skip) {
        op->result.skipped++;
        continue;
      }
      if (res == Resolution::KeepBoth) dst = op_unique_path(path_parent(dst), path_name(dst), se.is_dir());
      else if (se.is_dir() || de.is_dir() || op_link_to(src, se, dst)) {  // as op_rename: contents gone, a self link
        op_failed(op, Error::Exists, dst);
        continue;
      } else {
        replace = true;
      }
    }
    if (!restore(src, dst, replace, &r)) {
      op_failed(op, r, src);
      continue;
    }
    op->completed_sources.push(src);
    op_transfer(op, src, dst, se);
    op->result.done++;
    op->result.path = fs_copy(op->arena, dst);
    op_advance(op, 1, 0);
  }
}

static void op_done(Op* op) {
  OpResult r = op->result;
  r.trashed = {op->trashed.data, op->trashed.len};
  r.placed = {op->placed.data, op->placed.len};
  r.renamed_children = {op->renamed_children.data, op->renamed_children.len};
  r.transfers = {op->transfers.data, op->transfers.len};
  r.completed_sources = {op->completed_sources.data, op->completed_sources.len};
  r.remaining = {op->remaining.data, op->remaining.len};
  if (op->opts.on_done) op->opts.on_done(op, r);
  arena_destroy(op->arena);
  arena_destroy(op->walk);
  arena_destroy(op->moved_names);
  heap_free(op->read_buf);
  heap_delete(op);
  g_fs_live--;
}

// Refuses the paths an operation cannot take (fs_op_path) before it starts. A bad target fails the
// operation, and so does a bad source of Rename or Trash (whose results are per source); other bad
// sources fail on their own (Restore: with their targets) and the rest go on.
static bool op_check_paths(Op* op) {
  OpOptions& o = op->opts;
  bool per_item = op_per_item(o);
  bool has_target = o.kind == OpKind::CreateFolder || o.kind == OpKind::Copy || (o.kind == OpKind::Move && !per_item);
  if (has_target && !fs_op_path(o.target)) {
    op_failed(op, Error::Invalid, o.target);
    return false;
  }
  if (o.expect.len && o.expect.len != o.sources.len) {
    op_failed(op, Error::Invalid, {});
    return false;
  }
  if (o.pending.len && (o.kind != OpKind::Move || !o.expect.len)) {
    op_failed(op, Error::Invalid, {});
    return false;
  }
  bool pairs = (o.kind == OpKind::Restore && o.targets.len == o.sources.len) || per_item;
  bool expects = o.expect.len != 0;
  Str* sources = arena_array<Str>(op->arena, o.sources.len);
  Str* targets = arena_array<Str>(op->arena, o.sources.len);
  Entry* expect = arena_array<Entry>(op->arena, expects ? o.sources.len : 0);
  usize n = 0;
  for (usize i = 0; i < o.sources.len; i++) {
    bool source_ok = fs_op_path(o.sources[i]);
    bool target_ok = !pairs || fs_op_path(o.targets[i]);
    if (source_ok && target_ok) {
      sources[n] = o.sources[i];
      if (pairs) targets[n] = o.targets[i];
      if (expects) expect[n] = o.expect[i];
      n++;
      continue;
    }
    op_failed(op, Error::Invalid, source_ok ? o.targets[i] : o.sources[i]);
    if (o.kind == OpKind::Rename || o.kind == OpKind::Trash) return false;
  }
  o.sources = {sources, n};
  if (pairs) o.targets = {targets, n};
  if (expects) o.expect = {expect, n};
  return true;
}

static void op_run(void* arg) {
  Op* op = (Op*)arg;
#ifdef IW_TEST_FS_OP_STARTED
  IW_TEST_FS_OP_STARTED(op);
#endif
  ArenaScope scope(scratch());
  op->read_buf = (u8*)heap_alloc(kOpReadBuffer);
  if (op->opts.kind == OpKind::Trash) op->trashed.resize((u32)op->opts.sources.len);
#if IW_OS_WINDOWS
  win_watch_wait_closed(op->opts.sources);  // a watch stopped below a source may hold it a moment longer
  WinPause* paused = nullptr;
#endif
  if (op_check_paths(op)) {
#if IW_OS_WINDOWS
    paused = win_op_pause(op);
#endif
    switch (op->opts.kind) {
      case OpKind::CreateFolder: op_create_folder(op); break;
      case OpKind::Rename: op_rename(op); break;
      case OpKind::Copy: op_copy_move(op, false); break;
      case OpKind::Move: op_copy_move(op, true); break;
      case OpKind::Trash: op_trash(op); break;
      case OpKind::Restore: op_restore(op); break;
      case OpKind::Delete: op_delete(op); break;
    }
#if IW_OS_WINDOWS
    win_op_explain(op);
#endif
  }
  if (op->stopped) {
    op->result.cancelled = true;
    if (op->result.error == Error::None) op->result.error = Error::Cancelled;
  }
#if IW_OS_WINDOWS
  win_op_resume(op, paused);  // before on_done: by then the paused watches run again
#endif
  op_progress_post(op, true);
  fs_post([op] { op_done(op); });
}

Op* op_start(const OpOptions& o) {
  Op* op = heap_new<Op>();
  g_fs_live++;
  op->opts = o;
  arena_init(op->arena, (usize)1 << 32);
  Str* sources = arena_array<Str>(op->arena, o.sources.len);
  for (usize i = 0; i < o.sources.len; i++) sources[i] = fs_copy(op->arena, o.sources[i]);
  op->opts.sources = {sources, o.sources.len};
  Str* targets = arena_array<Str>(op->arena, o.targets.len);
  for (usize i = 0; i < o.targets.len; i++) targets[i] = fs_copy(op->arena, o.targets[i]);
  op->opts.targets = {targets, o.targets.len};
  Entry* expect = arena_array<Entry>(op->arena, o.expect.len);
  for (usize i = 0; i < o.expect.len; i++) {
    expect[i] = o.expect[i];
    expect[i].name_ptr = nullptr;
    expect[i].name_len = 0;
  }
  op->opts.expect = {expect, o.expect.len};
  if (o.pending.len) {
    OpRemaining* leaves = arena_array<OpRemaining>(op->arena, o.pending.len);
    for (usize i = 0; i < o.pending.len; i++) {
      leaves[i] = o.pending[i];
      leaves[i].root = fs_copy(op->arena, leaves[i].root);
      leaves[i].source = fs_copy(op->arena, leaves[i].source);
      leaves[i].entry.name_ptr = nullptr;
      leaves[i].entry.name_len = 0;
      auto chain = leaves[i].folders;
      u64* ids = arena_array<u64>(op->arena, chain.len);
      if (chain.len) memcpy(ids, chain.data, chain.len * sizeof(u64));
      leaves[i].folders = {ids, chain.len};
    }
    op->opts.pending = {leaves, o.pending.len};
  }
  op->opts.target = fs_copy(op->arena, o.target);
  op->interval_ns = (u64)o.interval_ms * 1000000ull;
  op->task.run = op_run;
  op->task.arg = op;
  fs_submit(&op->task);
  return op;
}

void op_cancel(Op* op) {
  if (!op) return;
  fs_store(&op->cancel, true);
  fs_lock(op->lock);
  fs_wake_all(op->cond);
  fs_unlock(op->lock);
}

void op_resolve(Op* op, Resolution r, bool all) {
  if (!op) return;
  fs_lock(op->lock);
  op->answer = r;
  op->answered = true;
  if (all) op->all = r;
  fs_wake_all(op->cond);
  fs_unlock(op->lock);
}

// ---------------------------------------------------------------------------------------------
// Whole files

// The backend's part of save_file and read_file (declared here, defined with the others).
// The file at path itself (a link there is not followed: EntryLink) with its file id, and how many
// names it has (hard links). No name.
static bool os_file_entry(Str path, Entry* e, u32* names, OsResult* res);
// Creates the file tmp (Exists when something is there) holding data, flushed to the disk. Windows:
// hidden until os_save_swap. existed: it is to replace a file (POSIX: readable by its owner alone
// until os_save_swap gives it that file's mode). A failure removes it.
static bool os_write_new(Str tmp, Slice<const u8> data, bool existed, OsResult* res);
// Writes data over the file at path from its start, in place (its names, id and attributes stay),
// flushed to the disk. First, on the handle it writes through: Busy and changed when it is not
// fs_unchanged from expect (null: no check), or (POSIX) no longer a regular file. A failed write
// can leave it partial.
static bool os_write_in_place(Str path, Slice<const u8> data, const Entry* expect, bool* changed, OsResult* res);
// Whether this process may write the file at path (no link there), as the system decides for it:
// AccessDenied when not (POSIX: the mode bits that apply to this user, and ACLs; Windows: the DACL
// and the integrity label), ReadOnly on a read-only POSIX volume; true where the system cannot
// tell. Nothing is written, and no time changes.
static bool os_may_write(Str path, OsResult* res);
// Puts the finished temporary tmp in the place of dst in one rename. existed: tmp takes what the
// file at dst carries beyond its data (os_replace_copy); otherwise dst must still be free (Exists).
// Windows: tmp is no longer hidden (unless dst was). POSIX: then the folder is flushed to the disk.
// A failure leaves dst as it was, and tmp removable.
static bool os_save_swap(Str tmp, Str dst, bool existed, OsResult* res);
// Reads the file at path (links followed) into a, with its entry from the open handle taken before
// the bytes (no name). A folder fails with Invalid; anything else but a regular file, and a file of
// kFsWholeFileMax bytes or more, with Unsupported.
static bool os_read_file(Arena& a, Str path, Entry* e, Slice<const u8>* data, OsResult* res);

static constexpr u64 kFsWholeFileMax = 4ull << 30;

struct FileJob {
  FsTask task;
  Arena arena;  // the path, the data to save, the bytes read
  Str path;
  Slice<const u8> data;
  Entry expect;  // without its name
  bool check = false;  // expect was given
  Fn<void(const FileResult&)> on_done;
  FileResult result;
};

static FileJob* file_job(Str path, Fn<void(const FileResult&)> on_done) {
  FileJob* j = heap_new<FileJob>();
  g_fs_live++;
  j->path = fs_copy(j->arena, path);
  j->on_done = on_done;
  j->task.arg = j;
  return j;
}

// Worker: hands the result to the UI thread, which frees the job after on_done.
static void file_job_finish(FileJob* job, const OsResult& r) {
  job->result.error = r.error;
  job->result.os_error = r.code;
  if (r.error != Error::None) {
    job->result.entry = {};
    job->result.data = {};
  }
  fs_post([job] {
    if (job->on_done) job->on_done(job->result);
    arena_destroy(job->arena);
    heap_delete(job);
    g_fs_live--;
  });
}

static bool file_fail(OsResult* r, Error e) {
  r->error = e;
  r->code = 0;
  return false;
}

// The file is not as expect says: nothing is written.
static bool file_changed(FileJob* job, OsResult* r) {
  job->result.changed = true;
  return file_fail(r, Error::Busy);
}

// save_file's steps, on a worker.
static bool save_run(FileJob* job, OsResult* r) {
  if (!fs_op_path(job->path)) return file_fail(r, Error::Invalid);
  ArenaScope scope(scratch());
  // dst: the file that gets the bytes (a link at path leads to it, and stays).
  Str dst = job->path;
  Entry now;
  u32 names = 1;
  bool existed = os_file_entry(dst, &now, &names, r);
  if (existed && fs_is_link(now)) {
    dst = os_real_path(scratch(), job->path);
    // Leads nowhere: with expect, the file read is gone.
    if (!dst.len()) return job->check ? file_changed(job, r) : file_fail(r, Error::NotFound);
    existed = os_file_entry(dst, &now, &names, r);
  }
  if (!existed) {
    if (r->error != Error::NotFound) return false;
    if (job->check) return file_changed(job, r);  // gone since it was read
    *r = {};
  } else if (job->check && !fs_unchanged(job->expect, now)) {
    return file_changed(job, r);  // another file now: a folder or a pipe as well
  } else if (now.is_dir()) {
    return file_fail(r, Error::Invalid);
  } else if (now.flags & EntrySpecial) {
    return file_fail(r, Error::Unsupported);
  } else if (now.flags & EntryReadonly) {
    return file_fail(r, Error::AccessDenied);  // renames would replace it all the same
  }
  if (existed && names > 1) {
    // A rename would give this name a new file and leave the others the old one.
    bool changed = false;
    if (!os_write_in_place(dst, job->data, job->check ? &job->expect : nullptr, &changed, r)) {
      job->result.changed = changed;
      return false;
    }
  } else {
    // The rename needs rights on the folder only: a file this process may not write is refused
    // here, as a write to it would be.
    if (existed && !os_may_write(dst, r)) return false;
    Str tmp;
    for (u32 attempt = 0;; attempt++) {
      tmp = op_temp_path(path_parent(dst));
      if (os_write_new(tmp, job->data, existed, r)) break;
      if (r->error != Error::Exists || attempt == 8) return false;
      *r = {};
    }
    bool ok = true;
#ifdef IW_TEST_FS_SAVE_WRITTEN
    if (IW_TEST_FS_SAVE_WRITTEN()) ok = file_fail(r, Error::NoSpace);
#endif
    if (ok && job->check) {
      // Again right before the swap: a write while the temporary was written fails the save.
      OsResult cr;
      u32 n;
      if (!os_file_entry(dst, &now, &n, &cr) || !fs_unchanged(job->expect, now)) ok = file_changed(job, r);
    }
    if (ok) ok = os_save_swap(tmp, dst, existed, r);
    if (!ok) {
      Entry te;
      te.flags = EntryReadonly;  // as op_copy_replace: the swap may have left it read-only
      OsResult gone;
      os_remove(tmp, te, &gone);
      return false;
    }
  }
  OsResult er;
  if (!os_file_entry(dst, &job->result.entry, &names, &er)) job->result.entry = {};  // saved all the same
  return true;
}

void save_file(const SaveOptions& o) {
  FileJob* j = file_job(o.path, o.on_done);
  u8* d = (u8*)arena_alloc(j->arena, o.data.len, 1);
  if (o.data.len) memcpy(d, o.data.data, o.data.len);
  j->data = {d, o.data.len};
  if (o.expect) {
    j->expect = *o.expect;
    j->expect.name_ptr = nullptr;
    j->expect.name_len = 0;
    j->check = true;
  }
  j->task.run = [](void* arg) {
    FileJob* job = (FileJob*)arg;
    OsResult r;
    save_run(job, &r);
    file_job_finish(job, r);
  };
  fs_submit(&j->task);
}

void read_file(Str path, Fn<void(const FileResult&)> on_done) {
  FileJob* j = file_job(path, on_done);
  j->task.run = [](void* arg) {
    FileJob* job = (FileJob*)arg;
    OsResult r;
    if (!fs_op_path(job->path)) file_fail(&r, Error::Invalid);
    else os_read_file(job->arena, job->path, &job->result.entry, &job->result.data, &r);
    file_job_finish(job, r);
  };
  fs_submit(&j->task);
}

// ---------------------------------------------------------------------------------------------
// Volumes and places

struct VolumesJob {
  FsTask task;
  Fn<void(Slice<const Volume>)> done;
  Arena arena;
  Slice<const Volume> result;
};

void volumes(Fn<void(Slice<const Volume>)> done) {
  VolumesJob* j = heap_new<VolumesJob>();
  g_fs_live++;
  j->done = done;
  j->task.arg = j;
  j->task.run = [](void* arg) {
    VolumesJob* job = (VolumesJob*)arg;
#ifdef IW_TEST_FS_EMPTY_VOLUMES
    if (!fs_load(&IW_TEST_FS_EMPTY_VOLUMES))
#endif
      job->result = os_volumes(job->arena);
    fs_post([job] {
      if (job->done) job->done(job->result);
      arena_destroy(job->arena);
      heap_delete(job);
      g_fs_live--;
    });
  };
  fs_submit(&j->task);
}

Slice<const Volume> query_volumes(Arena& a) { return os_volumes(a); }

struct VolumeWatch {
  Fn<void()> changed;
  VolumeWatch* next = nullptr;
  bool closed = false;  // unwatched while changed calls were running: freed after them
};

static struct {
  VolumeWatch* first;  // UI thread
  u32 delivering;      // UI thread: inside changed calls
#if !IW_OS_WINDOWS
  bool started;        // process-lifetime backend
#endif
  u32 posted;          // atomic: a delivery is on its way
} g_volume_watch;

static void volumes_sweep() {
#if IW_OS_WINDOWS
  bool had_watches = g_volume_watch.first != nullptr;
#endif
  for (VolumeWatch** at = &g_volume_watch.first; *at;) {
    VolumeWatch* v = *at;
    if (!v->closed) {
      at = &v->next;
      continue;
    }
    *at = v->next;
    heap_delete(v);
    g_fs_live--;
  }
#if IW_OS_WINDOWS
  if (had_watches && !g_volume_watch.first) win_pause_volume_watch();
#endif
}

static void volumes_assert_owner() {
#if IW_DEBUG
  IW_ASSERT(platform::util::on_loop_thread_if_initialized() && "volume watches must run on the owning UI thread");
  // Headless clients have no platform loop: subscriptions and delivery must still share a thread.
  static const u8* const owner = &platform::util::loop_thread_token;
  IW_ASSERT(owner == &platform::util::loop_thread_token && "volume watches must run on the owning UI thread");
#endif
}

// UI thread: one call for every change since the last.
static void volumes_deliver() {
  volumes_assert_owner();
  fs_store(&g_volume_watch.posted, 0u);
  g_volume_watch.delivering++;
  for (VolumeWatch* v = g_volume_watch.first; v; v = v->next)
    if (!v->closed) {
      Fn<void()> changed = v->changed;  // the call may unwatch v
      changed();
    }
  if (!--g_volume_watch.delivering) volumes_sweep();
}

// Backend, any thread: volumes came or went.
static void volumes_changed() {
  if (fs_cas(&g_volume_watch.posted, 0u, 1u)) fs_post([] { volumes_deliver(); });
}

VolumeWatch* watch_volumes(Fn<void()> changed) {
  volumes_assert_owner();
  VolumeWatch* v = heap_new<VolumeWatch>();
  v->changed = changed;
  v->next = g_volume_watch.first;
  g_volume_watch.first = v;
  g_fs_live++;
#if IW_OS_WINDOWS
  os_watch_volumes();  // the next subscriber retries a failed registration
#else
  if (!g_volume_watch.started) {
    g_volume_watch.started = true;
    os_watch_volumes();
  }
#endif
  return v;
}

void unwatch_volumes(VolumeWatch* vw) {
  volumes_assert_owner();
  if (!vw || vw->closed) return;
  vw->closed = true;
  if (!g_volume_watch.delivering) volumes_sweep();
}

Slice<const Place> places(Arena& a) {
  static const Str names[] = {"Home", "Desktop", "Documents", "Downloads", "Pictures", "Music", "Videos"};
  Place* out = arena_array<Place>(a, IW_COUNT(names));
  usize n = 0;
  for (u32 k = 0; k < IW_COUNT(names); k++) {
    Str p = os_place(a, (PlaceKind)k);
    if (!p.len()) continue;
    ArenaScope scope(scratch());
    Entry e;
    OsResult r;
    if (!os_stat(scratch(), p, &e, &r) || !e.is_dir()) continue;
    out[n++] = {.kind = (PlaceKind)k, .name = names[k], .path = p};
  }
  return {out, n};
}

// ---------------------------------------------------------------------------------------------
// Types

struct FsTypeRow {
  const char* ext;
  FileKind kind;
  const char* name;
};

// Sorted by extension (bytes): file_type searches it.
static const FsTypeRow kFsTypes[] = {
    {"3gp", FileKind::Video, "3GP video"},
    {"7z", FileKind::Archive, "7-Zip archive"},
    {"aac", FileKind::Audio, "AAC audio"},
    {"ai", FileKind::Image, "Illustrator file"},
    {"aif", FileKind::Audio, "AIFF audio"},
    {"aiff", FileKind::Audio, "AIFF audio"},
    {"apk", FileKind::Archive, "Android package"},
    {"app", FileKind::Executable, "Application"},
    {"asm", FileKind::Code, "Assembly source"},
    {"avi", FileKind::Video, "AVI video"},
    {"avif", FileKind::Image, "AVIF image"},
    {"azw3", FileKind::Ebook, "Kindle book"},
    {"bak", FileKind::File, "Backup file"},
    {"bash", FileKind::Code, "Shell script"},
    {"bat", FileKind::Executable, "Batch file"},
    {"bin", FileKind::File, "Binary file"},
    {"bmp", FileKind::Image, "Bitmap image"},
    {"bz2", FileKind::Archive, "Bzip2 archive"},
    {"c", FileKind::Code, "C source"},
    {"cab", FileKind::Archive, "Cabinet file"},
    {"cc", FileKind::Code, "C++ source"},
    {"cfg", FileKind::Text, "Configuration file"},
    {"cmd", FileKind::Executable, "Command script"},
    {"conf", FileKind::Text, "Configuration file"},
    {"cpp", FileKind::Code, "C++ source"},
    {"crt", FileKind::File, "Certificate"},
    {"cs", FileKind::Code, "C# source"},
    {"css", FileKind::Code, "CSS stylesheet"},
    {"csv", FileKind::Spreadsheet, "CSV file"},
    {"cxx", FileKind::Code, "C++ source"},
    {"dart", FileKind::Code, "Dart source"},
    {"db", FileKind::File, "Database"},
    {"deb", FileKind::Archive, "Debian package"},
    {"dll", FileKind::Library, "Library"},
    {"dmg", FileKind::DiskImage, "Disk image"},
    {"doc", FileKind::Document, "Word document"},
    {"docx", FileKind::Document, "Word document"},
    {"dylib", FileKind::Library, "Dynamic library"},
    {"eml", FileKind::Document, "Email message"},
    {"eot", FileKind::Font, "Web font"},
    {"epub", FileKind::Ebook, "EPUB book"},
    {"exe", FileKind::Executable, "Application"},
    {"flac", FileKind::Audio, "FLAC audio"},
    {"flv", FileKind::Video, "Flash video"},
    {"fon", FileKind::Font, "Font"},
    {"gif", FileKind::Image, "GIF image"},
    {"go", FileKind::Code, "Go source"},
    {"gz", FileKind::Archive, "Gzip archive"},
    {"h", FileKind::Code, "C header"},
    {"heic", FileKind::Image, "HEIC image"},
    {"hpp", FileKind::Code, "C++ header"},
    {"htm", FileKind::Code, "HTML document"},
    {"html", FileKind::Code, "HTML document"},
    {"hxx", FileKind::Code, "C++ header"},
    {"ico", FileKind::Image, "Icon"},
    {"ics", FileKind::Document, "Calendar file"},
    {"img", FileKind::DiskImage, "Disk image"},
    {"ini", FileKind::Text, "Configuration file"},
    {"ipynb", FileKind::Code, "Jupyter notebook"},
    {"iso", FileKind::DiskImage, "Disc image"},
    {"jar", FileKind::Archive, "Java archive"},
    {"java", FileKind::Code, "Java source"},
    {"jpeg", FileKind::Image, "JPEG image"},
    {"jpg", FileKind::Image, "JPEG image"},
    {"js", FileKind::Code, "JavaScript file"},
    {"json", FileKind::Code, "JSON file"},
    {"jsx", FileKind::Code, "JavaScript file"},
    {"key", FileKind::Presentation, "Keynote presentation"},
    {"kt", FileKind::Code, "Kotlin source"},
    {"lnk", FileKind::Shortcut, "Shortcut"},
    {"log", FileKind::Text, "Log file"},
    {"lua", FileKind::Code, "Lua source"},
    {"m", FileKind::Code, "Objective-C source"},
    {"m4a", FileKind::Audio, "MPEG-4 audio"},
    {"m4v", FileKind::Video, "MPEG-4 video"},
    {"md", FileKind::Text, "Markdown document"},
    {"mid", FileKind::Audio, "MIDI file"},
    {"midi", FileKind::Audio, "MIDI file"},
    {"mjs", FileKind::Code, "JavaScript file"},
    {"mkv", FileKind::Video, "Matroska video"},
    {"mm", FileKind::Code, "Objective-C++ source"},
    {"mobi", FileKind::Ebook, "Mobipocket book"},
    {"mov", FileKind::Video, "QuickTime video"},
    {"mp3", FileKind::Audio, "MP3 audio"},
    {"mp4", FileKind::Video, "MPEG-4 video"},
    {"mpeg", FileKind::Video, "MPEG video"},
    {"mpg", FileKind::Video, "MPEG video"},
    {"msi", FileKind::Executable, "Windows installer"},
    {"numbers", FileKind::Spreadsheet, "Numbers spreadsheet"},
    {"o", FileKind::File, "Object file"},
    {"odp", FileKind::Presentation, "OpenDocument presentation"},
    {"ods", FileKind::Spreadsheet, "OpenDocument spreadsheet"},
    {"odt", FileKind::Document, "OpenDocument text"},
    {"oga", FileKind::Audio, "Ogg audio"},
    {"ogg", FileKind::Audio, "Ogg audio"},
    {"ogv", FileKind::Video, "Ogg video"},
    {"opus", FileKind::Audio, "Opus audio"},
    {"otf", FileKind::Font, "OpenType font"},
    {"pages", FileKind::Document, "Pages document"},
    {"pdf", FileKind::Pdf, "PDF document"},
    {"php", FileKind::Code, "PHP source"},
    {"pkg", FileKind::Archive, "Installer package"},
    {"pl", FileKind::Code, "Perl script"},
    {"png", FileKind::Image, "PNG image"},
    {"ppt", FileKind::Presentation, "PowerPoint presentation"},
    {"pptx", FileKind::Presentation, "PowerPoint presentation"},
    {"ps1", FileKind::Code, "PowerShell script"},
    {"psd", FileKind::Image, "Photoshop image"},
    {"py", FileKind::Code, "Python source"},
    {"rar", FileKind::Archive, "RAR archive"},
    {"raw", FileKind::Image, "Raw image"},
    {"rb", FileKind::Code, "Ruby source"},
    {"rpm", FileKind::Archive, "RPM package"},
    {"rs", FileKind::Code, "Rust source"},
    {"rtf", FileKind::Document, "Rich text document"},
    {"sh", FileKind::Code, "Shell script"},
    {"so", FileKind::Library, "Shared library"},
    {"sql", FileKind::Code, "SQL file"},
    {"svg", FileKind::Image, "SVG image"},
    {"swift", FileKind::Code, "Swift source"},
    {"sys", FileKind::Library, "System file"},
    {"tar", FileKind::Archive, "Tar archive"},
    {"tgz", FileKind::Archive, "Gzip archive"},
    {"tif", FileKind::Image, "TIFF image"},
    {"tiff", FileKind::Image, "TIFF image"},
    {"toml", FileKind::Text, "TOML file"},
    {"torrent", FileKind::File, "Torrent"},
    {"ts", FileKind::Code, "TypeScript file"},
    {"tsx", FileKind::Code, "TypeScript file"},
    {"ttc", FileKind::Font, "TrueType collection"},
    {"ttf", FileKind::Font, "TrueType font"},
    {"txt", FileKind::Text, "Text document"},
    {"url", FileKind::Shortcut, "Internet shortcut"},
    {"vhd", FileKind::DiskImage, "Virtual hard disk"},
    {"vhdx", FileKind::DiskImage, "Virtual hard disk"},
    {"vmdk", FileKind::DiskImage, "Virtual disk"},
    {"vue", FileKind::Code, "Vue component"},
    {"wav", FileKind::Audio, "WAV audio"},
    {"webm", FileKind::Video, "WebM video"},
    {"webp", FileKind::Image, "WebP image"},
    {"wma", FileKind::Audio, "Windows Media audio"},
    {"wmv", FileKind::Video, "Windows Media video"},
    {"woff", FileKind::Font, "Web font"},
    {"woff2", FileKind::Font, "Web font"},
    {"xls", FileKind::Spreadsheet, "Excel spreadsheet"},
    {"xlsx", FileKind::Spreadsheet, "Excel spreadsheet"},
    {"xml", FileKind::Code, "XML document"},
    {"xz", FileKind::Archive, "XZ archive"},
    {"yaml", FileKind::Text, "YAML file"},
    {"yml", FileKind::Text, "YAML file"},
    {"zip", FileKind::Archive, "ZIP archive"},
    {"zst", FileKind::Archive, "Zstandard archive"},
};

Str extension(Str name) {
  for (usize i = name.len(); i > 1; i--) {
    char c = name[i - 1];
    if (fs_is_sep(c)) return {};
    if (c == '.') return sub(name, i);
  }
  return {};
}

// The table row of an extension (ASCII case-insensitive), or null.
static const FsTypeRow* fs_type_row(Str ext) {
  char lower[16];
  if (!ext.len() || ext.len() >= sizeof lower) return nullptr;
  for (usize i = 0; i < ext.len(); i++) {
    char c = ext[i];
    lower[i] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
  }
  lower[ext.len()] = 0;
  usize lo = 0, hi = IW_COUNT(kFsTypes);
  while (lo < hi) {
    usize mid = (lo + hi) / 2;
    int c = strcmp(kFsTypes[mid].ext, lower);
    if (c == 0) return &kFsTypes[mid];
    if (c < 0) lo = mid + 1;
    else hi = mid;
  }
  return nullptr;
}

FileType file_type(Arena& a, Str name, bool dir) {
  if (dir) return {FileKind::Folder, "Folder"};
  Str ext = extension(name);
  if (!ext.len()) return {FileKind::File, "File"};
  if (const FsTypeRow* row = fs_type_row(ext)) return {row->kind, cstr(row->name)};
  // "XYZ file", the way Explorer names types it does not know.
  char* p = (char*)arena_alloc(a, ext.len() + 6, 1);
  for (usize i = 0; i < ext.len(); i++) {
    char c = ext[i];
    p[i] = c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
  }
  memcpy(p + ext.len(), " file", 6);
  return {FileKind::File, Str(p, ext.len() + 5)};
}

static struct {
  Arena arena;
  HashMap<u64, Str> names;  // lower case extension: the system's name for its type
} g_fs_types;

Str system_type_name(Str name, bool dir) {
  if (dir) return "Folder";
  Str ext = extension(name);
  if (!ext.len()) return "File";
  char lower[64];
  if (ext.len() >= sizeof lower) return file_type(g_fs_types.arena, name, false).name;
  for (usize i = 0; i < ext.len(); i++) {
    char c = ext[i];
    lower[i] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
  }
  Str key = Str(lower, ext.len());
  u64 h = hash_of(key);
  if (Str* s = g_fs_types.names.find(h)) return *s;
  Str s = os_type_name(g_fs_types.arena, key);
  if (!s.len()) s = file_type(g_fs_types.arena, name, false).name;
  g_fs_types.names.set(h, s);
  return s;
}

// ---------------------------------------------------------------------------------------------
// Name order, sorting and local time

static IW_INLINE bool fs_digit(char c) { return c >= '0' && c <= '9'; }

// compare_names, with or without its tie breaks (case, zero padding, bytes): without, names that
// differ only in those compare equal.
static i32 fs_compare_names(Str a, Str b, bool ties) {
  usize i = 0, j = 0;
  i32 tie = 0;  // the first difference in case or zero padding, for names otherwise equal
  while (i < a.len() && j < b.len()) {
    u8 ca = (u8)a[i], cb = (u8)b[j];
    if (fs_digit((char)ca) && fs_digit((char)cb)) {
      usize za = i, zb = j;
      while (za < a.len() && a[za] == '0') za++;
      while (zb < b.len() && b[zb] == '0') zb++;
      usize ea = za, eb = zb;
      while (ea < a.len() && fs_digit(a[ea])) ea++;
      while (eb < b.len() && fs_digit(b[eb])) eb++;
      if (ea - za != eb - zb) return ea - za < eb - zb ? -1 : 1;
      if (int c = memcmp(a.ptr + za, b.ptr + zb, ea - za)) return c < 0 ? -1 : 1;
      if (!tie && ea - i != eb - j) tie = ea - i < eb - j ? -1 : 1;  // fewer leading zeros first
      i = ea;
      j = eb;
      continue;
    }
    u32 x, y;
    usize nx = 1, ny = 1;
    if (ca < 0x80) x = ca;
    else nx = utf8_decode(a.ptr + i, a.len() - i, &x);
    if (cb < 0x80) y = cb;
    else ny = utf8_decode(b.ptr + j, b.len() - j, &y);
    u32 fx = fs_fold(x), fy = fs_fold(y);
    if (fx != fy) return fx < fy ? -1 : 1;
    if (!tie && x != y) tie = x < y ? -1 : 1;
    i += nx;
    j += ny;
  }
  if (i < a.len() || j < b.len()) return i < a.len() ? 1 : -1;
  if (!ties) return 0;
  if (tie) return tie;
  usize n = min(a.len(), b.len());
  if (int c = n ? memcmp(a.ptr, b.ptr, n) : 0) return c < 0 ? -1 : 1;
  return a.len() == b.len() ? 0 : (a.len() < b.len() ? -1 : 1);
}

i32 compare_names(Str a, Str b) { return fs_compare_names(a, b, true); }

static i32 fs_sort_cmp(const Entry* a, const Entry* b, const SortOptions& o) {
  if (o.folders_first) {
    bool da = a->is_dir(), db = b->is_dir();
    if (da != db) return da ? -1 : 1;
  }
  i32 c = 0;
  switch (o.by) {
    case SortBy::Name: break;
    case SortBy::Size: c = a->size < b->size ? -1 : a->size > b->size ? 1 : 0; break;
    case SortBy::Modified: c = a->modified < b->modified ? -1 : a->modified > b->modified ? 1 : 0; break;
    case SortBy::Created: c = a->created < b->created ? -1 : a->created > b->created ? 1 : 0; break;
    case SortBy::Type: {  // extensions that differ only in case are one type: by name within it
      Str ea = a->is_dir() ? Str() : extension(a->name()), eb = b->is_dir() ? Str() : extension(b->name());
      c = fs_compare_names(ea, eb, false);
      break;
    }
  }
  if (c == 0) c = compare_names(a->name(), b->name());
  return o.descending ? -c : c;
}

// The sort form of a name: bytes whose memcmp order is compare_names' order (names equal but for
// its tie breaks get equal forms). Letters folded to lower case, characters beyond ASCII as the
// UTF-8 of their folded code point (UTF-8 keeps code point order, and sorts after ASCII), a digit
// run as its count of significant digits then those digits: the count byte is 0x30 + count (0x39
// and a second byte from 9 digits on), so it stays among the digits' own byte values and orders
// against other characters as a digit would. out: room for 3 bytes per byte of name, plus 2.
static u32 fs_sort_form(Str s, u8* out) {
  u32 n = 0;
  for (usize i = 0; i < s.len();) {
    u8 c = (u8)s[i];
    if (c >= 0x80) {
      u32 cp;
      i += utf8_decode(s.ptr + i, s.len() - i, &cp);
      n += utf8_encode(fs_fold(cp), (char*)out + n);
      continue;
    }
    if (!fs_digit((char)c)) {
      out[n++] = (u8)(c - 'A' < 26u ? c + 32 : c);
      i++;
      continue;
    }
    usize z = i, e;
    while (z < s.len() && s[z] == '0') z++;
    for (e = z; e < s.len() && fs_digit(s[e]);) e++;
    usize digits = e - z;
    if (digits < 9) {
      out[n++] = (u8)(0x30 + digits);
    } else {
      out[n++] = 0x39;
      out[n++] = (u8)min<usize>(digits - 9, 255);
    }
    memcpy(out + n, s.ptr + z, digits);
    n += (u32)digits;
    i = e;
  }
  return n;
}

// The first 8 bytes of a sort form as a big-endian number (zeros after a short one).
static u64 fs_form_prefix(const u8* form, u32 len) {
  u64 key = 0;
  for (u32 i = 0; i < 8; i++) key = key << 8 | (i < len ? form[i] : 0);
  return key;
}

struct FsSortItem {
  u64 key;          // the order's value (Name: the form's prefix); orders as fs_sort_cmp where keys differ
  const u8* form;   // the name's sort form
  u32 form_len;
  u16 dir;
  u16 whole;  // key holds all of the order's value: equal keys go on to the name
  const Entry* e;
};

static IW_INLINE bool fs_sort_less(const FsSortItem& a, const FsSortItem& b, const SortOptions& o) {
  if (o.folders_first && a.dir != b.dir) return a.dir > b.dir;
  if (a.key != b.key) return o.descending ? a.key > b.key : a.key < b.key;
  if (a.whole && b.whole) {
    u32 n = min(a.form_len, b.form_len);
    int c = memcmp(a.form, b.form, n);
    if (!c && a.form_len != b.form_len) c = a.form_len < b.form_len ? -1 : 1;
    if (c) return o.descending ? c > 0 : c < 0;
  }
  return fs_sort_cmp(a.e, b.e, o) < 0;  // equal forms: compare_names' tie breaks
}

// Fills it for e: the key of the order and the name's form (written at form, which has room for
// name_len * 3 + 2 bytes).
static void fs_sort_fill(FsSortItem& it, const Entry* e, u8* form, const SortOptions& o) {
  it = {0, form, fs_sort_form(e->name(), form), e->is_dir() ? (u16)1 : (u16)0, 1, e};
  switch (o.by) {
    case SortBy::Name: it.key = fs_form_prefix(it.form, it.form_len); break;
    case SortBy::Size: it.key = e->size; break;
    case SortBy::Modified: it.key = (u64)e->modified ^ (1ull << 63); break;
    case SortBy::Created: it.key = (u64)e->created ^ (1ull << 63); break;
    case SortBy::Type: {
      // The extension's form: equal keys mean one type only when the key holds all of it.
      Str ext = e->is_dir() ? Str() : extension(e->name());
      u8 ef[1024 * 3 + 2];  // names have at most 765 bytes (255 UTF-16 units)
      u32 el = fs_sort_form(sub(ext, 0, 1024), ef);
      it.key = fs_form_prefix(ef, el);
      it.whole = el <= 8;
      break;
    }
  }
}

// Merge sort of a[0, n) with tmp as room for n more: returns the sorted array (a or tmp).
static FsSortItem* fs_sort_items(FsSortItem* a, FsSortItem* tmp, usize n, const SortOptions& o) {
  constexpr usize kRun = 24;
  for (usize lo = 0; lo < n; lo += kRun) {  // insertion sort of short runs
    usize hi = min(lo + kRun, n);
    for (usize i = lo + 1; i < hi; i++) {
      FsSortItem x = a[i];
      usize k = i;
      while (k > lo && fs_sort_less(x, a[k - 1], o)) {
        a[k] = a[k - 1];
        k--;
      }
      a[k] = x;
    }
  }
  FsSortItem* src = a;
  FsSortItem* dst = tmp;
  for (usize width = kRun; width < n; width *= 2) {
    for (usize lo = 0; lo < n; lo += 2 * width) {
      usize mid = min(lo + width, n), hi = min(lo + 2 * width, n);
      usize i = lo, j = mid, k = lo;
      if (mid >= hi || !fs_sort_less(src[mid], src[mid - 1], o)) {  // already in order
        memcpy((void*)(dst + lo), (const void*)(src + lo), (hi - lo) * sizeof(*src));
        continue;
      }
      while (i < mid && j < hi) dst[k++] = fs_sort_less(src[j], src[i], o) ? src[j++] : src[i++];
      while (i < mid) dst[k++] = src[i++];
      while (j < hi) dst[k++] = src[j++];
    }
    swap(src, dst);
  }
  return src;
}

void sort(Slice<const Entry*> items, const SortOptions& o) {
  usize n = items.len;
  if (n < 2) return;
  // Keys and name forms first: comparisons are then an integer compare, else a memcmp. One heap
  // block, freed after: a big sort leaves nothing resident behind (an arena would keep its peak).
  usize form_room = 0;
  for (const Entry* e : items) form_room += (usize)e->name_len * 3 + 2;
  u8* mem = (u8*)heap_alloc(2 * n * sizeof(FsSortItem) + form_room);
  FsSortItem* a = (FsSortItem*)mem;
  u8* form = (u8*)(a + 2 * n);
  for (usize i = 0; i < n; i++) {
    fs_sort_fill(a[i], items[i], form, o);
    form += a[i].form_len;
  }
  FsSortItem* sorted = fs_sort_items(a, a + n, n, o);
  for (usize i = 0; i < n; i++) items[i] = sorted[i].e;
  heap_free(mem);
}

// ---------------------------------------------------------------------------------------------
// Sorting on workers

// A sorted listing's order, on its worker: the items of every entry so far, in order, and their
// name forms.
struct FsSortState {
  Array<FsSortItem> items, next, batch, tmp;
  Arena forms;
  u32 upto = 0;  // entries in items
};

static void fs_sort_state_free(FsSortState* s) {
  if (!s) return;
  arena_destroy(s->forms);
  heap_delete(s);
}

// Worker, before publishing: sorts the entries read since the last step, merges them into the
// order, and hands the order to the UI thread.
static void listing_sort_step(Listing* l) {
  if (!l->opts.sorted) return;
  if (!l->sort_state) l->sort_state = heap_new<FsSortState>();
  FsSortState* s = l->sort_state;
  u32 n = l->produced;
  if (n == s->upto) return;
  const SortOptions& o = l->opts.order;
  const Entry* base = (const Entry*)l->entries.base;
  u32 k = n - s->upto;
  s->batch.resize(k);
  s->tmp.resize(k);
  for (u32 i = 0; i < k; i++) {
    const Entry* e = base + s->upto + i;
    u8* form = (u8*)arena_alloc(s->forms, (usize)e->name_len * 3 + 2, 1);
    fs_sort_fill(s->batch[i], e, form, o);
  }
  const FsSortItem* add = fs_sort_items(s->batch.data, s->tmp.data, k, o);
  // Merge: earlier entries first among equals (the order is total anyway).
  u32 m = s->items.len;
  s->next.resize(m + k);
  u32 i = 0, j = 0, d = 0;
  while (i < m && j < k) s->next[d++] = fs_sort_less(add[j], s->items[i], o) ? add[j++] : s->items[i++];
  while (i < m) s->next[d++] = s->items[i++];
  while (j < k) s->next[d++] = add[j++];
  swap(s->items, s->next);
  s->upto = n;
  fs_lock(l->sort_lock);
  l->sorted_next.resize(n);
  for (u32 x = 0; x < n; x++) l->sorted_next[x] = s->items[x].e;
  l->sorted_fresh = true;
  fs_unlock(l->sort_lock);
}

struct FsSortJob {
  FsTask task;
  Listing* l = nullptr;
  u32 gen = 0;
  SortOptions o;
  Array<const Entry*> items;
  Fn<void(Listing*, Slice<const Entry*>)> done;
};

static void fs_sort_job_run(void* arg) {
  FsSortJob* job = (FsSortJob*)arg;
  if (fs_load(&job->l->sort_gen) == job->gen) sort(job->items.slice(), job->o);  // else superseded
  fs_post([job] {
    Listing* l = job->l;
    l->sorts--;
    if (!l->closed && job->gen == l->sort_gen && job->done) {
      l->busy++;
      job->done(l, job->items.slice());
      l->busy--;
    }
    heap_delete(job);
    listing_maybe_free(l);
  });
}

void list_sort(Listing* l, Slice<const Entry* const> items, const SortOptions& o, Fn<void(Listing*, Slice<const Entry*>)> done) {
  if (!l || l->closed) return;
  FsSortJob* job = heap_new<FsSortJob>();
  job->l = l;
  job->gen = l->sort_gen + 1;
  fs_store(&l->sort_gen, job->gen);
  job->o = o;
  job->items.append(items.data, (u32)items.len);
  job->done = done;
  job->task.run = fs_sort_job_run;
  job->task.arg = job;
  l->sorts++;
  fs_submit(&job->task);
}
LocalTime local_time(i64 unix_ns) {
  i64 secs = unix_ns / 1000000000 - (unix_ns % 1000000000 < 0 ? 1 : 0);  // rounded down, INT64_MIN too
  time_t t = (time_t)secs;
  struct tm tm = {};
#if IW_OS_WINDOWS
  if (localtime_s(&tm, &t) != 0) return {};
#else
  if (!localtime_r(&t, &tm)) return {};
#endif
  return {.year = tm.tm_year + 1900,
          .month = (u8)(tm.tm_mon + 1),
          .day = (u8)tm.tm_mday,
          .hour = (u8)tm.tm_hour,
          .minute = (u8)tm.tm_min,
          .second = (u8)tm.tm_sec,
          .weekday = (u8)tm.tm_wday};
}

}  // namespace iw::fs

#if IW_OS_WINDOWS
#include "platform/fs_win32.cpp"
#elif IW_OS_LINUX
#include "platform/fs_posix.cpp"
#include "platform/fs_linux.cpp"
#elif IW_OS_MACOS
#include "platform/fs_posix.cpp"
#include "platform/fs_macos.mm"
#endif
