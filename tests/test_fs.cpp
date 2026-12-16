// fs: listings (batches, flags, unicode and long names, links and junctions, errors, cancellation),
// watchers (each kind of change, coalescing, overflow, names renamed away), operations (copy, move,
// conflicts, progress, cancellation, rename, create, delete, trash and restore), data safety
// (Replace keeps the target until the copy is whole, links at the target replaced not followed,
// moves across volumes keep what came in, pipes and devices, case-only renames, Cancel answers,
// far dates, paths with "..", deleting walks and swapped-in links), volumes, places, types, order,
// whole files (save_file keeps the old file on failure, writes through links and hard links, and
// refuses a file changed since it was read; read_file).
// Benchmarks print with -v (fs_bench_*): listing System32 (or the OS's analog) cold and warm, a
// 100k-entry folder (time to first batch, total, memory per entry), watcher latency.
//
// Included after fs.cpp (same translation unit: the tests reach its internals). Everything a test
// creates lives in a temporary folder of its own (moves across volumes: one in /dev/shm too, on
// Linux); recursive deletion here never follows links, and refuses paths outside those folders.
#include "test.h"

#include <stdio.h>
#include <stdlib.h>
#if IW_OS_WINDOWS
#include <windows.h>
#include "win32_test_drive.h"
#include <aclapi.h>
#include <sddl.h>
#pragma comment(lib, "advapi32")
#else
#include <fcntl.h>
#include <sched.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#endif

namespace iw::test_fs {

// ---------------------------------------------------------------------------------------------
// The UI loop: the platform's where it runs, else a queue of our own (Linux without a display).

static struct {
  bool ready;
  bool platform;
  fs::FsMutex lock;
  Array<Fn<void()>> tasks;
  Array<Fn<void()>> running;
} g_loop;

static void queue_post(Fn<void()> task) {
  fs::fs_lock(g_loop.lock);
  g_loop.tasks.push(task);
  fs::fs_unlock(g_loop.lock);
}

static void loop_init() {
  if (g_loop.ready) return;
  g_loop.ready = true;
  g_loop.platform = iw::test_platform::platform_ready(false);  // the headless queue exercises the same checks
  if (!g_loop.platform) fs::test_set_post(queue_post);
}

static void pump() {
  if (g_loop.platform) {
    platform::pump();
    return;
  }
  fs::fs_lock(g_loop.lock);
  swap(g_loop.tasks, g_loop.running);
  fs::fs_unlock(g_loop.lock);
  for (Fn<void()>& t : g_loop.running) t();
  g_loop.running.clear();
}

static void yield() {
#if IW_OS_WINDOWS
  SwitchToThread();
#else
  sched_yield();
#endif
}

// Runs the loop until done() or the timeout.
template<typename F> static bool wait_for(F&& done, u64 timeout_ns = test::kWatchdogNs) {
  u64 end = time_ns() + timeout_ns;
  for (;;) {
    pump();
    if (done()) return true;
    if (time_ns() > end) return false;
    yield();
  }
}

static bool settle() { return wait_for([] { return fs::idle(); }); }

// Keep file operation controls on a private dispatch queue, including callbacks from the
// model's free-space refresh. No system window, clipboard or mounted-volume query is needed.
struct PrivateOpLoop {
  bool ready = g_loop.ready, platform = g_loop.platform;
  decltype(fs::g_fs_test_post) post = fs::fs_load(&fs::g_fs_test_post);
  PrivateOpLoop() {
    g_loop.ready = true;
    g_loop.platform = false;
    fs::test_set_post(queue_post);
    fs::fs_store(&iw_test_empty_volumes, true);
  }
  ~PrivateOpLoop() {
    IW_CHECK(settle());
    fs::fs_store(&iw_test_empty_volumes, false);
    fs::test_set_post(post);
    g_loop.ready = ready;
    g_loop.platform = platform;
  }
};

// ---------------------------------------------------------------------------------------------
// Files

// Every entry of a folder, read synchronously with the backend's reader.
struct DirList {
  Arena entries{}, names{};
  Slice<const fs::Entry> all;
  fs::OsResult res;
  explicit DirList(Str path, bool details = true) {
    ArenaScope scope(scratch());
    fs::DirReader r;
    r.cap = 64 << 10;
    r.buf = (u8*)arena_alloc(scratch(), r.cap, 16);
    r.details = details;
    fs::EntrySink sink = {.entries = &entries, .names = &names};
    if (fs::dir_open(&r, path, &res)) {
      while (fs::dir_read(&r, sink, &res)) {
      }
      fs::dir_close(&r);
    }
    all = {(const fs::Entry*)entries.base, sink.count};
  }
  ~DirList() {
    arena_destroy(entries);
    arena_destroy(names);
  }
  const fs::Entry* find(Str name) const {
    for (const fs::Entry& e : all)
      if (e.name() == name) return &e;
    return nullptr;
  }
};

static Str join(Str a, Str b) { return fs::path_join(scratch(), a, b); }

static bool exists(Str path) {
  fs::Entry e;
  fs::OsResult r;
  ArenaScope scope(scratch());
  return fs::os_stat(scratch(), path, &e, &r);
}

static fs::Entry stat_of(Str path) {
  fs::Entry e;
  fs::OsResult r;
  fs::os_stat(scratch(), path, &e, &r);
  return e;
}

static bool make_dir(Str path) {
  fs::OsResult r;
  return fs::os_create_dir(path, &r);
}

// Acquire a new root exclusively, then remove only the fixture's named entries, leaf first.
struct OwnedOpFolder {
  Str root;
  Slice<const Str> entries;
  OwnedOpFolder(const char* tag, Slice<const Str> names) : entries(names) {
    Str base = platform::known_folder(scratch(), platform::Folder::Temp);
    if (!base.len()) return;
    String name;
    name.appendf("iw-op-%s-%llu", tag, (unsigned long long)time_ns());
    Str path = join(base, name.str());
    if (make_dir(path)) root = path;
  }
  Str at(Str name) const { return join(root, name); }
  ~OwnedOpFolder() {
    if (!root.len()) return;
    fs::Entry entry;
    fs::OsResult res;
    for (Str name : entries) {
      Str path = at(name);
      if (fs::os_stat(scratch(), path, &entry, &res)) fs::os_remove(path, entry, &res);
    }
    if (fs::os_stat(scratch(), root, &entry, &res)) fs::os_remove(root, entry, &res);
  }
};

static bool write_file(Str path, Str data, bool append = false) {
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  HANDLE h = CreateFileW(fs::win_path(scratch(), path), append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE,
                         nullptr, append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD put = 0;
  bool ok = !data.len() || (WriteFile(h, data.ptr, (DWORD)data.len(), &put, nullptr) && put == data.len());
  CloseHandle(h);
  return ok;
#else
  int fd = open(fs::fs_dup(scratch(), path), O_WRONLY | O_CREAT | O_CLOEXEC | (append ? O_APPEND : O_TRUNC), 0644);
  if (fd < 0) return false;
  bool ok = !data.len() || write(fd, data.ptr, data.len()) == (ssize_t)data.len();
  close(fd);
  return ok;
#endif
}

static bool write_size(Str path, usize size) {
  ArenaScope scope(scratch());
  char* buf = (char*)arena_alloc(scratch(), size + 1, 16);
  for (usize i = 0; i < size; i++) buf[i] = (char)('a' + i % 26);
  return write_file(path, Str(buf, size));
}

static bool read_file(Str path, String* out) {
  out->clear();
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  HANDLE h = CreateFileW(fs::win_path(scratch(), path), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  char buf[4096];
  DWORD got = 0;
  while (ReadFile(h, buf, sizeof buf, &got, nullptr) && got) out->append(Str(buf, got));
  CloseHandle(h);
#else
  int fd = open(fs::fs_dup(scratch(), path), O_RDONLY | O_CLOEXEC);
  if (fd < 0) return false;
  char buf[4096];
  ssize_t got;
  while ((got = read(fd, buf, sizeof buf)) > 0) out->append(Str(buf, (usize)got));
  close(fd);
#endif
  return true;
}

// Deletes path and everything inside, never following links or junctions. Only test folders.
static void remove_tree(Str path, const fs::Entry& e) {
  IW_CHECK(find(path, "iw-fs-") >= 0);
  if (e.is_dir() && !(e.flags & (fs::EntryLink | fs::EntryJunction))) {
    ArenaScope scope(scratch());
    DirList d(path, false);
    for (const fs::Entry& c : d.all) remove_tree(join(path, c.name()), c);
  }
  fs::OsResult r;
#if IW_OS_WINDOWS
  if (e.flags & fs::EntryReadonly) SetFileAttributesW(fs::win_path(scratch(), path), FILE_ATTRIBUTE_NORMAL);
#endif
  fs::os_remove(path, e, &r);
}

static void remove_tree(Str path) {
  ArenaScope scope(scratch());
  fs::Entry e;
  fs::OsResult r;
  if (fs::os_stat(scratch(), path, &e, &r)) remove_tree(path, e);
}

// A fresh folder in the temporary folder, removed with everything inside at the end of the test.
// base: another place for it (a folder on another volume); ok says whether it could be made there.
struct TempDir {
  String path;
  bool ok = false;
  static u32 next_suffix() {
    static u32 counter = 0;
    return ++counter;
  }
  explicit TempDir(const char* tag, Str base = {}, u32 suffix = next_suffix()) {
    ArenaScope scope(scratch());
    bool system = !base.len();
    if (system) base = platform::known_folder(scratch(), platform::Folder::Temp);
    IW_CHECK(base.len());
#if IW_OS_WINDOWS
    u32 pid = GetCurrentProcessId();
#else
    u32 pid = (u32)getpid();
#endif
    path.appendf("%.*s%ciw-fs-%s-%u-%u", (int)base.len(), base.ptr, fs::kSeparator, tag, pid, suffix);
    ok = make_dir(path.str());
    if (system) IW_CHECK(ok);
  }
  ~TempDir() {
    if (ok) remove_tree(path.str());
  }
  Str str() const { return path.str(); }
  Str at(Str name) const { return join(path.str(), name); }
};

#if IW_OS_WINDOWS
static void set_attrs(Str path, DWORD add) {
  ArenaScope scope(scratch());
  wchar_t* w = fs::win_path(scratch(), path);
  SetFileAttributesW(w, (GetFileAttributesW(w) & ~(DWORD)FILE_ATTRIBUTE_NORMAL) | add);
}

// A junction at link to the folder target (no privileges needed, unlike symbolic links).
static bool make_junction(Str link, Str target) {
  ArenaScope scope(scratch());
  if (!make_dir(link)) return false;
  wchar_t* t = fs::win_path(scratch(), target);  // \\?\C:\...
  usize n = wcslen(t) - 4;
  const wchar_t* plain = t + 4;
  // Mount point reparse data: tag, data length, reserved, substitute name offset and length, print
  // name offset and length, then "\??\C:\target" and "C:\target", each null-terminated.
  usize sub_bytes = (n + 4) * 2, print_bytes = n * 2;
  usize data_len = 8 + sub_bytes + 2 + print_bytes + 2;
  u8* buf = (u8*)arena_alloc_zero(scratch(), 8 + data_len, 8);
  u32 tag = IO_REPARSE_TAG_MOUNT_POINT;
  u16 dl = (u16)data_len, so = 0, sl = (u16)sub_bytes, po = (u16)(sub_bytes + 2), pl = (u16)print_bytes;
  memcpy(buf, &tag, 4);
  memcpy(buf + 4, &dl, 2);
  memcpy(buf + 8, &so, 2);
  memcpy(buf + 10, &sl, 2);
  memcpy(buf + 12, &po, 2);
  memcpy(buf + 14, &pl, 2);
  wchar_t* names = (wchar_t*)(buf + 16);
  memcpy(names, L"\\??\\", 8);
  memcpy(names + 4, plain, n * 2);
  memcpy(names + n + 5, plain, n * 2);
  fs::OsResult r;
  return fs::win_set_reparse(fs::win_path(scratch(), link), buf, (DWORD)(8 + data_len), &r);
}

// A symbolic link (developer mode or an elevated token); false where the system refuses.
static bool make_symlink(Str link, Str target, bool dir) {
  ArenaScope scope(scratch());
  wchar_t* t = fs::win_path(scratch(), target);
  return CreateSymbolicLinkW(fs::win_path(scratch(), link), t + 4,
                             SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE | (dir ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0));
}
#else
static bool make_symlink(Str link, Str target, bool) {
  ArenaScope scope(scratch());
  return symlink(fs::fs_dup(scratch(), target), fs::fs_dup(scratch(), link)) == 0;
}
#endif

// ---------------------------------------------------------------------------------------------
// Paths, types, order

TEST(fs_paths) {
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  EXPECT_EQ(fs::path_join(scratch(), "C:\\a", "b.txt"), "C:\\a\\b.txt");
  EXPECT_EQ(fs::path_join(scratch(), "C:\\", "b"), "C:\\b");
  EXPECT_EQ(fs::path_name("C:\\a\\b.txt"), "b.txt");
  EXPECT_EQ(fs::path_name("C:\\a\\b\\"), "b");
  EXPECT_EQ(fs::path_name("C:\\"), "C:\\");
  EXPECT_EQ(fs::path_parent("C:\\a\\b.txt"), "C:\\a");
  EXPECT_EQ(fs::path_parent("C:/a/b"), "C:/a");
  EXPECT_EQ(fs::path_parent("C:\\a"), "C:\\");
  EXPECT_EQ(fs::path_parent("C:\\"), "");
  EXPECT_EQ(fs::path_parent("\\\\server\\share\\x"), "\\\\server\\share\\");
  auto wide = [](Str p) {
    wchar_t* w = fs::win_path(scratch(), p);
    return fs::win_utf8(scratch(), w, wcslen(w));
  };
  EXPECT_EQ(wide("C:/a/./b/../c/"), "\\\\?\\C:\\a\\c");
  EXPECT_EQ(wide("C:\\"), "\\\\?\\C:\\");
  EXPECT_EQ(wide("c:\\a\\..\\..\\b"), "\\\\?\\c:\\b");
  EXPECT_EQ(wide("\\\\srv\\share\\dir\\f"), "\\\\?\\UNC\\srv\\share\\dir\\f");
  EXPECT_EQ(wide("C:\\dots. \\x"), "\\\\?\\C:\\dots. \\x");  // Win32 would trim the dot and the space
  EXPECT_EQ(wide("\\\\?\\C:\\x"), "\\\\?\\C:\\x");
  EXPECT_EQ(wide("\\\\.\\pipe\\my_pipe"), "\\\\.\\pipe\\my_pipe");
  EXPECT_EQ(wide("\\\\.\\COM1"), "\\\\.\\COM1");
  EXPECT_EQ(wide("//./pipe/my_pipe"), "\\\\.\\pipe\\my_pipe");
  EXPECT_EQ(wide("\\\\.\\C:\\x"), "\\\\.\\C:\\x");
  // WTF-8: an unpaired surrogate survives the round trip.
  const wchar_t lone[] = {L'a', (wchar_t)0xD800, L'b'};
  char utf8[16];
  usize n = fs::win_to_utf8(lone, 3, utf8);
  EXPECT_EQ(Str(utf8, n), "a\xED\xA0\x80" "b");
  wchar_t back[8];
  EXPECT_EQ(fs::win_to_utf16(utf8, n, back), 3);
  EXPECT(back[0] == L'a' && back[1] == 0xD800 && back[2] == L'b');
  EXPECT(fs::fs_same_path("C:\\Users\\A", "c:/users/a/"));
#else
  EXPECT_EQ(fs::path_join(scratch(), "/a", "b"), "/a/b");
  EXPECT_EQ(fs::path_join(scratch(), "/", "b"), "/b");
  EXPECT_EQ(fs::path_name("/a/b"), "b");
  EXPECT_EQ(fs::path_name("/a/b/"), "b");
  EXPECT_EQ(fs::path_name("/"), "/");
  EXPECT_EQ(fs::path_parent("/a/b"), "/a");
  EXPECT_EQ(fs::path_parent("/a"), "/");
  EXPECT_EQ(fs::path_parent("/"), "");
#endif
  EXPECT_EQ(fs::extension("a.tar.gz"), "gz");
  EXPECT_EQ(fs::extension(".bashrc"), "");
  EXPECT_EQ(fs::extension("noext"), "");
  EXPECT_EQ(fs::extension("a."), "");
  EXPECT(fs::fs_inside(join(join("x", "a"), "b"), join("x", "a")));
  EXPECT(!fs::fs_inside(join("x", "ab"), join("x", "a")));
}

TEST(fs_types) {
  for (usize i = 1; i < IW_COUNT(fs::kFsTypes); i++)
    EXPECTF(strcmp(fs::kFsTypes[i - 1].ext, fs::kFsTypes[i].ext) < 0, "type table out of order at %s", fs::kFsTypes[i].ext);
  ArenaScope scope(scratch());
  fs::FileType t = fs::file_type(scratch(), "Photo.JPG");
  EXPECT(t.kind == fs::FileKind::Image && t.name == "JPEG image");
  EXPECT(fs::file_type(scratch(), "x.tar.gz").kind == fs::FileKind::Archive);
  t = fs::file_type(scratch(), "data.qqq");
  EXPECT(t.kind == fs::FileKind::File && t.name == "QQQ file");
  EXPECT_EQ(fs::file_type(scratch(), "README").name, "File");
  EXPECT(fs::file_type(scratch(), "src", true).kind == fs::FileKind::Folder);
  Str name = fs::system_type_name("notes.txt");
  EXPECT(name.len() > 0);
  EXPECT(fs::system_type_name("notes.txt").ptr == name.ptr);  // looked up once
  EXPECT(starts_with(fs::system_type_name("a.zzzqqq"), "ZZZQQQ "));  // Windows: "ZZZQQQ File", its own
  if (test::verbose()) printf("  system type name of .txt: %.*s\n", (int)name.len(), name.ptr);
}

TEST(fs_compare_names) {
  // Each name sorts before the next.
  Str order[] = {"1", "01", "2", "10", "_x", "a", "A1", "a2", "a10", "a010", "B", "b", "file", "File2", "file10", "Z",
                 "\xC3\xA9t\xC3\xA9",  // été
                 "\xCE\xA9mega",       // Ωmega
                 "\xD0\xAF",           // Я
                 "\xD1\x8F"};          // я
  for (usize i = 0; i + 1 < IW_COUNT(order); i++) {
    EXPECTF(fs::compare_names(order[i], order[i + 1]) < 0, "%.*s < %.*s", (int)order[i].len(), order[i].ptr, (int)order[i + 1].len(),
            order[i + 1].ptr);
    EXPECTF(fs::compare_names(order[i + 1], order[i]) > 0, "%.*s > %.*s", (int)order[i + 1].len(), order[i + 1].ptr, (int)order[i].len(),
            order[i].ptr);
  }
  EXPECT_EQ(fs::compare_names("same", "same"), 0);
  EXPECT(fs::compare_names("file2.txt", "file10.txt") < 0);
  EXPECT(fs::compare_names("x", "x1") < 0);
  EXPECT(fs::compare_names("\xC3\x89" "clair", "\xC3\xA9" "clair") < 0);  // É before é, both after e
}

TEST(fs_sort) {
  ArenaScope scope(scratch());
  struct Spec {
    Str name;
    bool dir;
    u64 size;
    i64 modified;
  };
  Spec specs[] = {{"b.txt", false, 30, 3}, {"a10.txt", false, 10, 5}, {"docs", true, 0, 9}, {"a2.txt", false, 10, 1},
                  {"Apps", true, 0, 2},    {"c.md", false, 20, 4},   {"a1.txt", false, 40, 7}};
  const usize n = IW_COUNT(specs);
  fs::Entry entries[n];
  const fs::Entry* items[n];
  for (usize i = 0; i < n; i++) {
    entries[i] = {.name_ptr = specs[i].name.ptr, .name_len = (u32)specs[i].name.len(), .flags = specs[i].dir ? (u32)fs::EntryDir : 0u,
                  .size = specs[i].size, .modified = specs[i].modified};
    items[i] = &entries[i];
  }
  auto names = [&](const fs::Entry** it) {
    String s;
    for (usize i = 0; i < n; i++) {
      if (i) s.append(' ');
      s.append(it[i]->name());
    }
    return s;
  };
  fs::sort({items, n});
  EXPECT_EQ(names(items).str(), "Apps docs a1.txt a2.txt a10.txt b.txt c.md");
  fs::sort({items, n}, {.by = fs::SortBy::Size});
  EXPECT_EQ(names(items).str(), "Apps docs a2.txt a10.txt c.md b.txt a1.txt");  // equal sizes in name order
  fs::sort({items, n}, {.by = fs::SortBy::Size, .descending = true});
  EXPECT_EQ(names(items).str(), "docs Apps a1.txt b.txt c.md a10.txt a2.txt");
  fs::sort({items, n}, {.by = fs::SortBy::Modified, .folders_first = false});
  EXPECT_EQ(names(items).str(), "a2.txt Apps b.txt c.md a10.txt a1.txt docs");
  fs::sort({items, n}, {.by = fs::SortBy::Type});
  EXPECT_EQ(names(items).str(), "Apps docs c.md a1.txt a2.txt a10.txt b.txt");

  // A large shuffled set comes out ordered (the merge passes, not just the insertion runs).
  const u32 big = 5000;
  fs::Entry* many = arena_array<fs::Entry>(scratch(), big);
  const fs::Entry** ptrs = arena_array<const fs::Entry*>(scratch(), big);
  Rng rng;
  for (u32 i = 0; i < big; i++) {
    String s;
    s.appendf("item%u", rng.below(100000));
    Str name = fs::fs_copy(scratch(), s.str());
    many[i] = {.name_ptr = name.ptr, .name_len = (u32)name.len(), .size = rng.below(1000)};
    ptrs[i] = &many[i];
  }
  fs::sort({ptrs, big}, {.by = fs::SortBy::Size});
  bool ordered = true;
  for (u32 i = 1; i < big; i++) {
    const fs::Entry *a = ptrs[i - 1], *b = ptrs[i];
    ordered &= a->size < b->size || (a->size == b->size && fs::compare_names(a->name(), b->name()) <= 0);
  }
  EXPECT(ordered);

  // Names that stress the sort keys: digit runs (leading zeros, 9 digits and more), case,
  // characters beyond ASCII, punctuation around the digits; extensions in both cases, few sizes.
  // Every order must be fs_sort_cmp's.
  static const Str parts[] = {"a", "A", "b", "_", ".", ":", "0", "00", "1", "01", "9", "10", "123456789", "1234567890",
                              "\xC3\xA9", "\xD0\xAF", "z", "Z", " ", "-"};
  static const Str exts[] = {"", ".txt", ".TXT", ".jpg", ".Jpg", ".mp3", ".mp03", ".verylongext1", ".verylongext2", ".\xC3\xA9"};
  for (u32 i = 0; i < big; i++) {
    String s;
    u32 len = 1 + rng.below(6);
    for (u32 k = 0; k < len; k++) s.append(parts[rng.below(IW_COUNT(parts))]);
    s.append(exts[rng.below(IW_COUNT(exts))]);
    Str name = fs::fs_copy(scratch(), s.str());
    many[i] = {.name_ptr = name.ptr, .name_len = (u32)name.len(), .flags = rng.below(8) == 0 ? (u32)fs::EntryDir : 0u,
               .size = rng.below(4), .modified = (i64)rng.below(3) - 1};
    ptrs[i] = &many[i];
  }
  fs::SortBy bys[] = {fs::SortBy::Name, fs::SortBy::Size, fs::SortBy::Modified, fs::SortBy::Type};
  for (fs::SortBy by : bys)
    for (int desc = 0; desc < 2; desc++)
      for (int folders = 0; folders < 2; folders++) {
        fs::SortOptions o = {.by = by, .descending = desc == 1, .folders_first = folders == 1};
        fs::sort({ptrs, big}, o);
        u32 bad = 0;
        for (u32 i = 1; i < big; i++) bad += fs::fs_sort_cmp(ptrs[i - 1], ptrs[i], o) > 0;
        EXPECTF(bad == 0, "%u out of order (by %d, descending %d, folders first %d)", bad, (int)by, desc, folders);
      }
  // One type whatever the extension's case: by name within it.
  fs::Entry jpgs[2] = {{.name_ptr = "b.JPG", .name_len = 5}, {.name_ptr = "a.jpg", .name_len = 5}};
  const fs::Entry* two[2] = {&jpgs[0], &jpgs[1]};
  fs::sort({two, 2}, {.by = fs::SortBy::Type});
  EXPECT(two[0]->name() == "a.jpg");
}

TEST(fs_local_time) {
  i64 secs = 1700000000;  // 2023-11-14 22:13:20 UTC
  fs::LocalTime t = fs::local_time(secs * 1000000000ll + 999999999);
  time_t tt = (time_t)secs;
  struct tm tm;
#if IW_OS_WINDOWS
  localtime_s(&tm, &tt);
#else
  localtime_r(&tt, &tm);
#endif
  EXPECT_EQ(t.year, tm.tm_year + 1900);
  EXPECT_EQ(t.month, tm.tm_mon + 1);
  EXPECT_EQ(t.day, tm.tm_mday);
  EXPECT_EQ(t.hour, tm.tm_hour);
  EXPECT_EQ(t.minute, tm.tm_min);  // not always 13: some zones are off by half an hour
  EXPECT_EQ(t.second, 20);
  EXPECT_EQ(t.weekday, tm.tm_wday);
}

// ---------------------------------------------------------------------------------------------
// Listing

struct ListState {
  u32 batches = 0;
  u32 entries = 0;
  u32 first_batch = 0;
  bool done = false;
  bool contiguous = true;
  const fs::Entry* next = nullptr;
  fs::ListResult result;
  u64 started = 0, first_ns = 0, done_ns = 0;
  fs::Listing* listing = nullptr;
  bool close_in_batch = false;
};

static fs::Listing* start_list(ListState* st, Str path, bool details = true) {
  st->started = time_ns();
  st->listing = fs::list({.path = path,
                          .details = details,
                          .on_batch =
                              [st](fs::Listing* l, Slice<const fs::Entry> b) {
                                if (!st->batches) {
                                  st->first_ns = time_ns();
                                  st->first_batch = (u32)b.len;
                                }
                                if (st->next && b.data != st->next) st->contiguous = false;
                                st->next = b.data + b.len;
                                st->batches++;
                                st->entries += (u32)b.len;
                                if (st->close_in_batch) fs::list_close(l);
                              },
                          .on_done =
                              [st](fs::Listing*, const fs::ListResult& r) {
                                st->done = true;
                                st->done_ns = time_ns();
                                st->result = r;
                              }});
  return st->listing;
}

static const fs::Entry* find_entry(fs::Listing* l, Str name) {
  for (const fs::Entry& e : fs::list_entries(l))
    if (e.name() == name) return &e;
  return nullptr;
}

TEST(fs_list_basic) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("list");
  REQUIRE(write_file(dir.at("a.txt"), "hello"));
  constexpr i64 mtime = 1600000000;  // whole UTC seconds, also representable on coarse filesystems
#if IW_OS_WINDOWS
  HANDLE stamp = CreateFileW(fs::win_path(scratch(), dir.at("a.txt")), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ,
                             nullptr, OPEN_EXISTING, 0, nullptr);
  REQUIRE(stamp != INVALID_HANDLE_VALUE);
  constexpr u64 ticks = 116444736000000000ull + mtime * 10000000ull;
  FILETIME ft = {(DWORD)ticks, (DWORD)(ticks >> 32)};
  bool dated = SetFileTime(stamp, nullptr, nullptr, &ft);
  CloseHandle(stamp);
  REQUIRE(dated);
#else
  timespec times[] = {{0, UTIME_OMIT}, {(time_t)mtime, 0}};
  REQUIRE(utimensat(AT_FDCWD, fs::fs_dup(scratch(), dir.at("a.txt")), times, 0) == 0);
#endif
  REQUIRE(write_size(dir.at("b.bin"), 1000));
  REQUIRE(write_file(dir.at("empty"), ""));
  REQUIRE(make_dir(dir.at("sub")));
#if IW_OS_WINDOWS
  REQUIRE(write_file(dir.at("h.txt"), "h"));
  REQUIRE(write_file(dir.at("s.txt"), "s"));
  REQUIRE(write_file(dir.at("r.txt"), "r"));
  set_attrs(dir.at("h.txt"), FILE_ATTRIBUTE_HIDDEN);
  set_attrs(dir.at("s.txt"), FILE_ATTRIBUTE_SYSTEM);
  set_attrs(dir.at("r.txt"), FILE_ATTRIBUTE_READONLY);
  const u32 expected = 7;
#else
  REQUIRE(write_file(dir.at(".h.txt"), "h"));
  REQUIRE(write_file(dir.at("r.txt"), "r"));
  REQUIRE(write_file(dir.at("x.sh"), "#!/bin/sh\n"));
  chmod(fs::fs_dup(scratch(), dir.at("r.txt")), 0444);
  chmod(fs::fs_dup(scratch(), dir.at("x.sh")), 0755);
  const u32 expected = 7;
#endif
  ListState st;
  fs::Listing* l = start_list(&st, dir.str());
  REQUIRE(wait_for([&] { return st.done; }));
  EXPECT_EQ(st.result.error, fs::Error::None);
  EXPECT_EQ(st.result.count, expected);
  EXPECT_EQ(st.entries, expected);
  EXPECT_EQ(fs::list_entries(l).len, expected);
  EXPECT(st.contiguous);
  const fs::Entry* a = find_entry(l, "a.txt");
  REQUIRE(a);
  EXPECT_EQ(a->size, 5);
  EXPECT_EQ(a->flags, 0u);
  EXPECT_EQ(a->modified, mtime * 1000000000ll);
  EXPECT(a->accessed > 0);
#if !IW_OS_LINUX
  EXPECT(a->created > 0);
#endif
  EXPECT(a->id != 0);
  EXPECT_EQ(a->name_ptr[a->name_len], 0);
  const fs::Entry* b = find_entry(l, "b.bin");
  EXPECT(b && b->size == 1000);
  const fs::Entry* e = find_entry(l, "empty");
  EXPECT(e && e->size == 0 && !e->is_dir());
  const fs::Entry* sub = find_entry(l, "sub");
  EXPECT(sub && sub->is_dir() && sub->size == 0);
#if IW_OS_WINDOWS
  const fs::Entry* h = find_entry(l, "h.txt");
  const fs::Entry* s = find_entry(l, "s.txt");
  const fs::Entry* r = find_entry(l, "r.txt");
  EXPECT(h && h->flags == fs::EntryHidden);
  EXPECT(s && s->flags == fs::EntrySystem);
  EXPECT(r && r->flags == fs::EntryReadonly);
  set_attrs(dir.at("r.txt"), FILE_ATTRIBUTE_NORMAL);
#else
  const fs::Entry* h = find_entry(l, ".h.txt");
  const fs::Entry* r = find_entry(l, "r.txt");
  const fs::Entry* x = find_entry(l, "x.sh");
  EXPECT(h && h->flags == fs::EntryHidden);
  EXPECT(r && r->flags == fs::EntryReadonly);
  EXPECT(x && x->flags == fs::EntryExec);
#endif
  fs::list_close(l);
  EXPECT(settle());

  // Names and kinds only (Linux skips statx; the others have it all anyway).
  ListState quick;
  l = start_list(&quick, dir.str(), false);
  REQUIRE(wait_for([&] { return quick.done; }));
  EXPECT_EQ(quick.entries, expected);
  const fs::Entry* q = find_entry(l, "sub");
  EXPECT(q && q->is_dir());
  fs::list_close(l);
  EXPECT(settle());
}

static bool sorted_by(Slice<const fs::Entry* const> s, const fs::SortOptions& o) {
  for (usize i = 1; i < s.len; i++)
    if (fs::fs_sort_cmp(s[i - 1], s[i], o) > 0) return false;
  return true;
}

TEST(fs_list_directory_identity) {
  PrivateOpLoop private_loop;
  ArenaScope scope(scratch());
  Str entries[] = {"empty", "file.txt"};
  OwnedOpFolder d("list-identity", {entries, IW_COUNT(entries)});
  REQUIRE(d.root.len());
  REQUIRE(make_dir(d.at("empty")));
  REQUIRE(write_file(d.at("file.txt"), "not a directory"));
  struct Seen {
    fs::DirectoryIdentity batch, final;
    bool batched = false, done = false;
    fs::Error error = fs::Error::None;
  };
  auto capture = [&](Str path, bool request, Seen* s) {
    fs::Listing* l = fs::list({.path = path, .directory_identity = request,
                              .on_batch = [s](fs::Listing* l, Slice<const fs::Entry>) {
                                s->batched = true;
                                s->batch = fs::list_directory_identity(l);
                              },
                              .on_done = [s](fs::Listing* l, const fs::ListResult& r) {
                                s->final = fs::list_directory_identity(l);
                                s->error = r.error;
                                s->done = true;
                              }});
    EXPECT(!fs::list_directory_identity(l).available());  // no delivery has been pumped
    bool finished = wait_for([&] { return s->done; });
    fs::list_close(l);
    return finished && settle();
  };
  Seen root, empty, unrequested, missing, file;
  REQUIRE(capture(d.root, true, &root));
  REQUIRE(capture(d.at("empty"), true, &empty));
  REQUIRE(capture(d.root, false, &unrequested));
  REQUIRE(capture(d.at("missing"), true, &missing));
  REQUIRE(capture(d.at("file.txt"), true, &file));
  EXPECT_EQ(file.error, fs::Error::NotDir);
  EXPECT(!file.batched);
  EXPECT(!file.final.available());
  EXPECT(root.batched && !empty.batched && empty.error == fs::Error::None);
  EXPECT(root.batch == root.final);
  EXPECT(!unrequested.final.available() && !unrequested.batch.available());
  EXPECT(!missing.final.available() && missing.error == fs::Error::NotFound);
  if (!root.final.available() && !empty.final.available()) return test::skip("test volume has no directory IDs");
  EXPECT(root.final.available() && empty.final.available() && root.final != empty.final);
}

// The worker keeps the order as batches come (each merged in), and sorts on request.
TEST(fs_list_sorted) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("sorted");
  const u32 files = 1500, dirs = 20;  // the first read takes 8 KB: several batches
  for (u32 i = 0; i < files; i++) {
    char name[48];
    snprintf(name, sizeof name, "%s-%u.%s", i % 3 ? "File" : "file", (i * 7919) % files, i % 2 ? "txt" : "PNG");
    REQUIRE(write_file(dir.at(cstr(name)), ""));
  }
  for (u32 i = 0; i < dirs; i++) {
    char name[32];
    snprintf(name, sizeof name, "dir%u", i);
    REQUIRE(make_dir(dir.at(cstr(name))));
  }
  struct State {
    u32 batches = 0, delivered = 0;
    bool consistent = true, ordered = true, done = false;
    fs::SortOptions order = {.by = fs::SortBy::Name};
  } st;
  fs::Listing* l = fs::list({.path = dir.str(),
                             .interval_ms = 0,
                             .on_batch =
                                 [&st](fs::Listing* l, Slice<const fs::Entry> b) {
                                   st.batches++;
                                   st.delivered += (u32)b.len;
                                   Slice<const fs::Entry* const> s = fs::list_sorted(l);
                                   st.consistent &= s.len == st.delivered && fs::list_entries(l).len == s.len;
                                   st.ordered &= sorted_by(s, st.order);
                                 },
                             .on_done = [&st](fs::Listing*, const fs::ListResult&) { st.done = true; },
                             .sorted = true,
                             .order = st.order});
  REQUIRE(wait_for([&] { return st.done; }));
  EXPECT_EQ(st.delivered, files + dirs);
  // Not st.batches >= 2: the worker sorts each read in, but a busy UI thread gets them as one.
  EXPECT(st.consistent);
  EXPECT(st.ordered);
  Slice<const fs::Entry* const> s = fs::list_sorted(l);
  REQUIRE(s.len == files + dirs);
  for (u32 i = 0; i < dirs; i++) EXPECT(s[i]->is_dir());  // folders first
  // The same as sorting it all at once.
  Slice<const fs::Entry> all = fs::list_entries(l);
  const fs::Entry** rows = arena_array<const fs::Entry*>(scratch(), all.len);
  for (usize i = 0; i < all.len; i++) rows[i] = &all[i];
  fs::sort({rows, all.len}, st.order);
  bool same = true;
  for (usize i = 0; i < all.len; i++) same &= rows[i] == s[i];
  EXPECT(same);

  // list_sort: the newest request wins; the older one's done never runs.
  struct Sorted {
    u32 calls = 0, len = 0;
    bool ordered = false;
  } first, second;
  fs::SortOptions by_type = {.by = fs::SortBy::Type, .descending = true};
  fs::list_sort(l, s, {.by = fs::SortBy::Size}, [&first](fs::Listing*, Slice<const fs::Entry*>) { first.calls++; });
  fs::list_sort(l, s, by_type, [&second, by_type](fs::Listing*, Slice<const fs::Entry*> r) {
    second.calls++;
    second.len = (u32)r.len;
    second.ordered = sorted_by(r, by_type);
  });
  REQUIRE(wait_for([&] { return second.calls > 0; }));
  EXPECT(wait_for([&] { return l->sorts == 0; }));  // both back
  EXPECT_EQ(first.calls, 0u);
  EXPECT_EQ(second.calls, 1u);
  EXPECT_EQ(second.len, files + dirs);
  EXPECT(second.ordered);
  EXPECT(sorted_by(fs::list_sorted(l), st.order));  // the listing's own order stays

  // list_close cancels a sort on its way, and the listing waits for it before freeing.
  u32 late = 0;
  fs::list_sort(l, s, by_type, [&late](fs::Listing*, Slice<const fs::Entry*>) { late++; });
  fs::list_close(l);
  EXPECT(settle());
  EXPECT_EQ(late, 0u);
}

TEST(fs_list_unicode) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("unicode");
  Str names[] = {"\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E.txt",  // 日本語.txt
                 "caf\xC3\xA9.md",                           // café, precomposed
                 "cafe\xCC\x81 2.md",                        // café, a combining accent
                 "\xCE\xA9mega",                             // Ωmega
                 "\xF0\x9F\x98\x80 smile.txt",               // an emoji outside the BMP
                 "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 dir"};  // Привет dir
  for (Str n : names) REQUIRE(write_file(dir.at(n), n));
#if IW_OS_WINDOWS
  // NTFS takes any UTF-16 units, unpaired surrogates included: WTF-8 brings them back.
  Str lone = "a\xED\xA0\x80" "b.txt";
  REQUIRE(write_file(dir.at(lone), "lone"));
#elif IW_OS_LINUX
  // Linux names are bytes: invalid UTF-8 comes back as it is.
  Str lone = "bad\xFF\xFE.bin";
  REQUIRE(write_file(dir.at(lone), "lone"));
#else
  Str lone;
#endif
  ListState st;
  fs::Listing* l = start_list(&st, dir.str());
  REQUIRE(wait_for([&] { return st.done; }));
  for (Str n : names) EXPECTF(find_entry(l, n), "missing %.*s", (int)n.len(), n.ptr);
  if (lone.len()) {
    const fs::Entry* e = find_entry(l, lone);
    EXPECT(e != nullptr);
    String data;
    EXPECT(e && read_file(dir.at(e->name()), &data) && data.str() == "lone");  // the listed name opens
  }
  for (Str n : names) {
    String data;
    EXPECT(read_file(dir.at(n), &data) && data.str() == n);
  }
  fs::list_close(l);
  EXPECT(settle());
}

TEST(fs_list_long_paths) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("long");
  String path;
  path.append(dir.str());
  for (int i = 0; i < 12; i++) {
    path.appendf("%c%02d-a-long-folder-name-to-pass-max-path-xxxxxxxx", fs::kSeparator, i);
    REQUIRE(make_dir(path.str()));
  }
  REQUIRE(path.len() > 400);
  Str file = join(path.str(), "deep file.txt");
  REQUIRE(write_file(file, "deep"));
  ListState st;
  fs::Listing* l = start_list(&st, path.str());
  REQUIRE(wait_for([&] { return st.done; }));
  EXPECT_EQ(st.result.error, fs::Error::None);
  EXPECT(find_entry(l, "deep file.txt") && find_entry(l, "deep file.txt")->size == 4);
  fs::list_close(l);
  EXPECT(exists(file));
#if IW_OS_WINDOWS
  // Forward slashes, "." and ".." resolve before the path becomes \\?\.
  String odd;
  odd.append(path.str());
  odd.append("/./../");
  odd.append(fs::path_name(path.str()));
  odd.append("/deep file.txt");
  EXPECT(exists(odd.str()));
#endif
  EXPECT(settle());
}

TEST(fs_list_links) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("links");
  REQUIRE(make_dir(dir.at("target")));
  REQUIRE(write_file(join(dir.at("target"), "inside.txt"), "in"));
  REQUIRE(write_file(dir.at("file.txt"), "file"));
  bool file_link = make_symlink(dir.at("lf"), dir.at("file.txt"), false);
  bool dir_link = make_symlink(dir.at("ld"), dir.at("target"), true);
  if (!file_link || !dir_link) printf("  fs_list_links: no symbolic links here (developer mode off?)\n");
#if IW_OS_WINDOWS
  REQUIRE(make_junction(dir.at("j"), dir.at("target")));
#else
  REQUIRE(make_symlink(dir.at("broken"), dir.at("missing"), false));
#endif
  ListState st;
  fs::Listing* l = start_list(&st, dir.str());
  REQUIRE(wait_for([&] { return st.done; }));
  if (file_link) {
    const fs::Entry* e = find_entry(l, "lf");
    EXPECT(e && (e->flags & fs::EntryLink) && !e->is_dir());
  }
  if (dir_link) {
    const fs::Entry* e = find_entry(l, "ld");
    EXPECT(e && (e->flags & fs::EntryLink) && e->is_dir());
  }
#if IW_OS_WINDOWS
  const fs::Entry* j = find_entry(l, "j");
  EXPECT(j && j->is_dir() && (j->flags & fs::EntryJunction) && (j->flags & fs::EntryReparse) && !(j->flags & fs::EntryLink));
  Str through = dir.at("j");
#else
  const fs::Entry* broken = find_entry(l, "broken");
  EXPECT(broken && (broken->flags & fs::EntryLink) && !broken->is_dir());
  Str through = dir_link ? dir.at("ld") : Str();
#endif
  fs::list_close(l);
  if (through.len()) {  // listing through a link shows what it points to
    ListState in;
    fs::Listing* li = start_list(&in, through);
    REQUIRE(wait_for([&] { return in.done; }));
    EXPECT(find_entry(li, "inside.txt") != nullptr);
    fs::list_close(li);
  }
  EXPECT(settle());
}

TEST(fs_list_errors) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("errors");
  REQUIRE(make_dir(dir.at("empty")));
  REQUIRE(write_file(dir.at("file.txt"), "x"));
  ListState a, b, c;
  fs::Listing* la = start_list(&a, dir.at("empty"));
  fs::Listing* lb = start_list(&b, dir.at("missing"));
  fs::Listing* lc = start_list(&c, dir.at("file.txt"));
  REQUIRE(wait_for([&] { return a.done && b.done && c.done; }));
  EXPECT(a.result.error == fs::Error::None && a.entries == 0 && a.batches == 0);
  EXPECT_EQ(b.result.error, fs::Error::NotFound);
  EXPECT(b.result.os_error != 0);
  EXPECT_EQ(c.result.error, fs::Error::NotDir);
  fs::list_close(la);
  fs::list_close(lb);
  fs::list_close(lc);
  EXPECT(settle());
}

TEST(fs_list_batches_and_cancel) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("batches");
  const u32 count = 1500;
  for (u32 i = 0; i < count; i++) {
    char name[32];
    snprintf(name, sizeof name, "file-%05u.dat", i);
    REQUIRE(write_file(dir.at(cstr(name)), ""));
  }
  // Every entry once, in consecutive batches; the first small.
  ListState st;
  fs::Listing* l = fs::list({.path = dir.str(),
                             .interval_ms = 0,
                             .on_batch =
                                 [s = &st](fs::Listing*, Slice<const fs::Entry> b) {
                                   if (!s->batches) s->first_batch = (u32)b.len;
                                   if (s->next && b.data != s->next) s->contiguous = false;
                                   s->next = b.data + b.len;
                                   s->batches++;
                                   s->entries += (u32)b.len;
                                 },
                             .on_done = [s = &st](fs::Listing*, const fs::ListResult& r) {
                               s->done = true;
                               s->result = r;
                             }});
  REQUIRE(wait_for([&] { return st.done; }));
  EXPECT_EQ(st.entries, count);
  EXPECT_EQ(st.result.count, count);
  EXPECT(st.contiguous);
  // The first batch goes out after the first read; a UI that comes to it late gets everything read
  // by then in it (fewer, bigger batches), so only the first read's size is certain.
  EXPECT(st.batches >= 1 && st.first_batch > 0);
  {
    DirList whole(dir.str());
    fs::DirReader r;
    r.cap = fs::kListBuffer;
    r.first = fs::kListFirstRead;
    r.buf = (u8*)arena_alloc(scratch(), r.cap, 16);
    Arena entries{}, names{};
    fs::EntrySink sink = {.entries = &entries, .names = &names};
    fs::OsResult res;
    REQUIRE(fs::dir_open(&r, dir.str(), &res));
    EXPECT(fs::dir_read(&r, sink, &res));
    u32 first = sink.count;
    while (fs::dir_read(&r, sink, &res)) {
    }
    fs::dir_close(&r);
    EXPECT(first > 0 && first < 300);
    EXPECT_EQ(sink.count, count);
    EXPECT_EQ(whole.all.len, count);
    arena_destroy(entries);
    arena_destroy(names);
  }
  EXPECT(fs::list_memory(l) >= count * sizeof(fs::Entry));
  if (test::verbose()) printf("  %u entries in %u batches, the first %u\n", st.entries, st.batches, st.first_batch);
  fs::list_close(l);

  // Closed in its first batch: nothing more comes.
  ListState c1;
  c1.close_in_batch = true;
  start_list(&c1, dir.str());
  REQUIRE(wait_for([&] { return c1.batches > 0; }));
  EXPECT(settle());
  EXPECT_EQ(c1.batches, 1);
  EXPECT(!c1.done);

  // Closed before the worker even ran: no callback at all.
  ListState c2;
  fs::list_close(start_list(&c2, dir.str()));
  EXPECT(settle());
  EXPECT(c2.batches == 0 && !c2.done);

  // Many listings closed at once while they run.
  ListState many[8];
  fs::Listing* ls[8];
  for (int i = 0; i < 8; i++) ls[i] = start_list(&many[i], dir.str());
  REQUIRE(wait_for([&] { return many[0].batches > 0; }));
  for (int i = 0; i < 8; i++) fs::list_close(ls[i]);
  EXPECT(settle());
}

// ---------------------------------------------------------------------------------------------
// Watching

struct ChangeLog {
  struct Rec {
    fs::ChangeKind kind;
    String name, old_name;
    u32 flags = 0;
    u64 size = 0;
  };
  Array<Rec> recs;
  u32 rescans = 0, gone = 0;
  u64 last_ns = 0;
  void add(Slice<const fs::Change> cs) {
    last_ns = time_ns();
    for (const fs::Change& c : cs) {
      Rec& r = recs.emplace();
      r.kind = c.kind;
      r.name.append(c.entry.name());
      r.old_name.append(c.old_name);
      r.flags = c.entry.flags;
      r.size = c.entry.size;
      rescans += c.kind == fs::ChangeKind::Rescan;
      gone += c.kind == fs::ChangeKind::Gone;
    }
  }
  // The index of the first change at or after from that matches, or -1.
  i32 find(u32 from, fs::ChangeKind kind, Str name) const {
    for (u32 i = from; i < recs.len; i++)
      if (recs[i].kind == kind && recs[i].name.str() == name) return (i32)i;
    return -1;
  }
  // The same for a change of any kind.
  i32 find_name(u32 from, Str name) const {
    for (u32 i = from; i < recs.len; i++)
      if (recs[i].name.str() == name) return (i32)i;
    return -1;
  }
  u32 count(fs::ChangeKind kind) const {
    u32 n = 0;
    for (const Rec& r : recs) n += r.kind == kind;
    return n;
  }
  // The latest size the changes report for name (Added, Modified or Renamed), or -1.
  i64 size_of(Str name) const {
    for (u32 i = recs.len; i > 0; i--) {
      const Rec& r = recs[i - 1];
      if (r.name.str() == name && r.kind != fs::ChangeKind::Removed) return (i64)r.size;
    }
    return -1;
  }
};

static fs::Watch* start_watch(ChangeLog* log, Str path) {
  return fs::watch({.path = path, .on_change = [log](fs::Watch*, Slice<const fs::Change> cs) { log->add(cs); }});
}

// The worker publishes Running only after registering the OS notifications.
static bool watch_ready(fs::Watch* w) {
  return wait_for([&] { return fs::fs_load(&w->state) == fs::kWatchRunning; });
}

TEST(fs_watch_changes) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("watch");
  ChangeLog log;
  fs::Watch* w = start_watch(&log, dir.str());
  REQUIRE(watch_ready(w));
  u32 mark = log.recs.len;
  REQUIRE(write_file(dir.at("a.txt"), "0123456789"));
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Added, "a.txt") >= 0 && log.size_of("a.txt") == 10; }));
  mark = log.recs.len;
  REQUIRE(write_file(dir.at("a.txt"), "more bytes", true));
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Modified, "a.txt") >= 0 && log.size_of("a.txt") == 20; }));
  mark = log.recs.len;
  {
    fs::OsResult r;
    REQUIRE(fs::os_rename(dir.at("a.txt"), dir.at("b.txt"), false, &r));
  }
#if IW_OS_MACOS
  // FSEvents reports both names of a rename without pairing them.
  EXPECT(wait_for([&] {
    return log.find(mark, fs::ChangeKind::Removed, "a.txt") >= 0 && log.find(mark, fs::ChangeKind::Added, "b.txt") >= 0;
  }));
#else
  EXPECT(wait_for([&] {
    i32 i = log.find(mark, fs::ChangeKind::Renamed, "b.txt");
    return i >= 0 && log.recs[(u32)i].old_name.str() == "a.txt" && log.recs[(u32)i].size == 20;
  }));
#endif
  mark = log.recs.len;
  REQUIRE(make_dir(dir.at("d")));
  EXPECT(wait_for([&] {
    i32 i = log.find(mark, fs::ChangeKind::Added, "d");
    return i >= 0 && (log.recs[(u32)i].flags & fs::EntryDir);
  }));
  mark = log.recs.len;
  {
    fs::OsResult r;
    REQUIRE(fs::os_remove(dir.at("b.txt"), stat_of(dir.at("b.txt")), &r));
  }
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Removed, "b.txt") >= 0; }));
  EXPECT_EQ(log.rescans, 0);
  EXPECT_EQ(log.gone, 0);
  fs::unwatch(w);
  EXPECT(settle());
}

// A path below a watched folder, as recursive changes name it.
static Str rel_path(const char* a, const char* b = nullptr, const char* c = nullptr) {
  char buf[256];
  if (c) snprintf(buf, sizeof buf, "%s%c%s%c%s", a, fs::kSeparator, b, fs::kSeparator, c);
  else if (b) snprintf(buf, sizeof buf, "%s%c%s", a, fs::kSeparator, b);
  else snprintf(buf, sizeof buf, "%s", a);
  return fs::fs_copy(scratch(), cstr(buf));
}

#if !IW_OS_MACOS
// Waits for a Renamed record matching old_name -> new_name after mark; prints post-mark records on timeout.
static bool wait_renamed(const ChangeLog& log, u32 mark, Str old_name, Str new_name) {
  bool ok = wait_for([&] {
    for (u32 i = mark; i < log.recs.len; i++) {
      const ChangeLog::Rec& r = log.recs[i];
      if (r.kind == fs::ChangeKind::Renamed && r.name.str() == new_name && r.old_name.str() == old_name) return true;
    }
    return false;
  });
  if (!ok) {
    u32 renamed = 0;
    for (u32 i = mark; i < log.recs.len; i++) {
      const ChangeLog::Rec& r = log.recs[i];
      renamed += r.kind == fs::ChangeKind::Renamed;
      fprintf(stderr, "  change[%u] kind=%u old='%s' new='%s'\n", i - mark, (unsigned)r.kind, r.old_name.c_str(), r.name.c_str());
    }
    fprintf(stderr, "  expected Renamed '%.*s' -> '%.*s': %s (%u Renamed in %u changes since mark)\n", (int)old_name.len(),
            old_name.ptr, (int)new_name.len(), new_name.ptr, renamed ? "mismatched paths" : "no Renamed record", renamed,
            log.recs.len - mark);
  }
  return ok;
}
#endif

TEST(fs_watch_recursive) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("watchtree");
  REQUIRE(make_dir(dir.at("a")));
  REQUIRE(make_dir(dir.at(rel_path("a", "b"))));
  ChangeLog log, flat;
  fs::Watch* w = fs::watch(
      {.path = dir.str(), .recursive = true, .on_change = [&log](fs::Watch*, Slice<const fs::Change> cs) { log.add(cs); }});
  fs::Watch* wf = start_watch(&flat, dir.str());
  REQUIRE(watch_ready(w) && watch_ready(wf));
  // Deep in a folder that was there.
  u32 mark = log.recs.len, flat_mark = flat.recs.len;
  Str deep = rel_path("a", "b", "deep.txt");
  REQUIRE(write_file(dir.at(deep), "12345"));
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Added, deep) >= 0 && log.size_of(deep) == 5; }));
  // In a folder made after the watch started (Linux adds its watch as it appears).
  mark = log.recs.len;
  Str fresh = rel_path("a", "new");
  REQUIRE(make_dir(dir.at(fresh)));
  REQUIRE(write_file(dir.at(rel_path("a", "new", "x.txt")), ""));
  EXPECT(wait_for([&] {
    return log.find(mark, fs::ChangeKind::Added, fresh) >= 0 && log.find(mark, fs::ChangeKind::Added, rel_path("a", "new", "x.txt")) >= 0;
  }));
  // A rename deep down.
  mark = log.recs.len;
  Str deep2 = rel_path("a", "b", "deep2.txt");
  {
    fs::OsResult r;
    REQUIRE(fs::os_rename(dir.at(deep), dir.at(deep2), false, &r));
  }
#if IW_OS_MACOS
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Removed, deep) >= 0 && log.find(mark, fs::ChangeKind::Added, deep2) >= 0; }));
#else
  EXPECT(wait_renamed(log, mark, deep, deep2));
#endif
  // A folder moved within the tree: changes inside it come under its new path.
  mark = log.recs.len;
  {
    fs::OsResult r;
    REQUIRE(fs::os_rename(dir.at(fresh), dir.at("c"), false, &r));
  }
#if !IW_OS_LINUX
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Removed, fresh) >= 0 && log.find(mark, fs::ChangeKind::Added, "c") >= 0; }));
#else
  EXPECT(wait_renamed(log, mark, fresh, "c"));
#endif
  mark = log.recs.len;
  Str moved = rel_path("c", "y.txt");
  REQUIRE(write_file(dir.at(moved), ""));
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Added, moved) >= 0; }));
  mark = log.recs.len;
  {
    fs::OsResult r;
    REQUIRE(fs::os_remove(dir.at(deep2), stat_of(dir.at(deep2)), &r));
  }
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Removed, deep2) >= 0; }));
  EXPECT_EQ(log.rescans, 0);
  EXPECT_EQ(log.gone, 0);
  // The independent flat watcher need not have delivered its batch when the recursive one did.
  EXPECT(wait_for([&] { return flat.find(flat_mark, fs::ChangeKind::Added, "c") >= 0 ||
                               flat.find(flat_mark, fs::ChangeKind::Renamed, "c") >= 0; }));
  bool top_only = true;
  for (u32 i = flat_mark; i < flat.recs.len; i++)
    for (char ch : flat.recs[i].name.str()) top_only &= ch != fs::kSeparator;
  EXPECT(top_only);
  fs::unwatch(w);
  fs::unwatch(wf);
  EXPECT(settle());
}

#if IW_OS_LINUX
// Past the folder limit, the watch says so once and goes on with the folders it has.
TEST(fs_watch_recursive_limit) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("watchlimit");
  static const char* dirs[] = {"d1", "d2", "d3", "d4"};
  for (const char* d : dirs) REQUIRE(make_dir(dir.at(cstr(d))));
  u32 was = fs::g_lx_watch_limit;
  fs::g_lx_watch_limit = 3;  // the folder and two below it
  ChangeLog log;
  u32 limited = 0;
  fs::Watch* w = fs::watch({.path = dir.str(), .recursive = true, .on_change = [&log, &limited](fs::Watch*, Slice<const fs::Change> cs) {
                              for (const fs::Change& c : cs) limited += c.kind == fs::ChangeKind::Limited;
                              log.add(cs);
                            }});
  REQUIRE(watch_ready(w));
  EXPECT(wait_for([&] { return limited == 1; }));
  REQUIRE(make_dir(dir.at("d5")));
  u32 mark = log.recs.len;
  REQUIRE(write_file(dir.at("top.txt"), ""));
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Added, "top.txt") >= 0; }));
  EXPECT_EQ(limited, 1u);  // once
  fs::unwatch(w);
  fs::g_lx_watch_limit = was;
  EXPECT(settle());
}

// IN_MOVED_FROM and IN_MOVED_TO can arrive in separate read() calls (EAGAIN in between) or with
// unrelated events and concurrent renames interleaved on the shared inotify fd (#282).
TEST(fs_watch_recursive_split_rename) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("watchsplit");
  REQUIRE(make_dir(dir.at("a")));
  REQUIRE(make_dir(dir.at("a/b")));
  REQUIRE(make_dir(dir.at("c")));
  REQUIRE(write_file(dir.at("a/b/deep2.txt"), "12345"));
  REQUIRE(write_file(dir.at("a/b/p2.txt"), "p"));
  REQUIRE(write_file(dir.at("a/q2.txt"), "q"));
  REQUIRE(write_file(dir.at("a/note.txt"), "n"));
  REQUIRE(write_file(dir.at("a/b/reuse.txt"), "r"));

  int pfd[2] = {-1, -1};
  REQUIRE_EQ(pipe2(pfd, O_NONBLOCK | O_CLOEXEC), 0);

  ChangeLog log;
  fs::Watch* w = fs::watch_new(dir.str());
  w->recursive = true;
  w->on_change = [&log](fs::Watch*, Slice<const fs::Change> cs) { log.add(cs); };
  fs::LxTree* tree = heap_new<fs::LxTree>();
  tree->folders = 4;
  w->os = tree;

  fs::LxWatcher x;
  x.fd = pfd[0];
  x.buf = (u8*)heap_alloc(64 << 10);
  x.pairs.push({1, w, {}});
  x.pairs.push({2, w, String("a")});
  x.pairs.push({3, w, String("a/b")});
  x.pairs.push({4, w, String("a/new")});

  auto send = [&](int wd, u32 mask, u32 cookie, Str name) -> bool {
    u32 name_len = name.len() ? (u32)((name.len() + 1 + 3) & ~3u) : 0u;
    u32 total = (u32)sizeof(struct inotify_event) + name_len;
    alignas(struct inotify_event) u8 raw[128] = {};
    IW_CHECK(total <= sizeof raw);
    struct inotify_event ev = {.wd = wd, .mask = mask, .cookie = cookie, .len = name_len};
    memcpy(raw, &ev, sizeof ev);
    if (name.len()) memcpy(raw + sizeof ev, name.ptr, name.len());
    return write(pfd[1], raw, total) == (ssize_t)total;
  };

  // 1. Deep file rename split across two read() calls (EAGAIN after IN_MOVED_FROM).
  u32 mark = log.recs.len;
  REQUIRE(send(3, IN_MOVED_FROM, 42, "deep.txt"));
  fs::lx_watch_events(&x);
  pump();
  REQUIRE(send(3, IN_MOVED_TO, 42, "deep2.txt"));
  fs::lx_watch_events(&x);
  pump();
  i32 deep_idx = log.find(mark, fs::ChangeKind::Renamed, "a/b/deep2.txt");
  EXPECT(deep_idx >= 0 && log.recs[(u32)deep_idx].old_name.str() == "a/b/deep.txt");
  EXPECT_EQ(log.find(mark, fs::ChangeKind::Removed, "a/b/deep.txt"), -1);
  EXPECT_EQ(log.find(mark, fs::ChangeKind::Added, "a/b/deep2.txt"), -1);

  // 2. Unrelated event and a second concurrent rename interleaved between FROM and TO.
  mark = log.recs.len;
  REQUIRE(send(3, IN_MOVED_FROM, 101, "p1.txt"));
  REQUIRE(send(2, IN_CREATE, 0, "note.txt"));
  REQUIRE(send(2, IN_MOVED_FROM, 102, "q1.txt"));
  REQUIRE(send(3, IN_MOVED_TO, 101, "p2.txt"));
  REQUIRE(send(2, IN_MOVED_TO, 102, "q2.txt"));
  fs::lx_watch_events(&x);
  pump();
  i32 p_idx = log.find(mark, fs::ChangeKind::Renamed, "a/b/p2.txt");
  i32 q_idx = log.find(mark, fs::ChangeKind::Renamed, "a/q2.txt");
  EXPECT(p_idx >= 0 && log.recs[(u32)p_idx].old_name.str() == "a/b/p1.txt");
  EXPECT(q_idx >= 0 && log.recs[(u32)q_idx].old_name.str() == "a/q1.txt");
  EXPECT(log.find(mark, fs::ChangeKind::Added, "a/note.txt") >= 0);

  // 3. Cross-folder directory rename split across two read() calls keeps and retargets its watch.
  mark = log.recs.len;
  REQUIRE(send(2, IN_MOVED_FROM | IN_ISDIR, 301, "new"));
  fs::lx_watch_events(&x);
  pump();
  REQUIRE(send(1, IN_MOVED_TO | IN_ISDIR, 301, "c"));
  fs::lx_watch_events(&x);
  pump();
  i32 dir_idx = log.find(mark, fs::ChangeKind::Renamed, "c");
  EXPECT(dir_idx >= 0 && log.recs[(u32)dir_idx].old_name.str() == "a/new");
  bool retargeted = false;
  for (const fs::LxPair& p : x.pairs)
    if (p.wd == 4 && p.w == w && p.rel.str() == "c") retargeted = true;
  EXPECT(retargeted);

  // 4. Unpaired move-out waits until its deadline; same-name IN_CREATE flushes it first.
  mark = log.recs.len;
  REQUIRE(send(3, IN_MOVED_FROM, 401, "gone.txt"));
  fs::lx_watch_events(&x);
  pump();
  EXPECT_EQ(log.find(mark, fs::ChangeKind::Removed, "a/b/gone.txt"), -1);
  fs::lx_watch_flush_expired(&x, UINT64_MAX);
  pump();
  EXPECT(log.find(mark, fs::ChangeKind::Removed, "a/b/gone.txt") >= 0);

  mark = log.recs.len;
  REQUIRE(send(3, IN_MOVED_FROM, 402, "reuse.txt"));
  fs::lx_watch_events(&x);
  REQUIRE(send(3, IN_CREATE, 0, "reuse.txt"));
  fs::lx_watch_events(&x);
  fs::lx_watch_flush_expired(&x, UINT64_MAX);
  pump();
  EXPECT(log.find(mark, fs::ChangeKind::Added, "a/b/reuse.txt") >= 0);
  EXPECT_EQ(log.find(mark, fs::ChangeKind::Removed, "a/b/reuse.txt"), -1);

  // 5. Expiry dispatch drains x->fd before flushing so an IN_MOVED_TO that arrived after poll()
  // (e.g. during stops or a held watch gate) pairs as Renamed instead of flushing Removed first.
  mark = log.recs.len;
  REQUIRE(send(3, IN_MOVED_FROM, 42, "deep.txt"));
  fs::lx_watch_events(&x);
  REQUIRE(send(3, IN_MOVED_TO, 42, "deep2.txt"));
  fs::lx_watch_dispatch(&x, false, 0);
  pump();
  EXPECT_EQ(log.recs.len, mark);
  fs::lx_watch_dispatch(&x, false, UINT64_MAX);
  pump();
  i32 late_idx = log.find(mark, fs::ChangeKind::Renamed, "a/b/deep2.txt");
  EXPECT(late_idx >= 0 && log.recs[(u32)late_idx].old_name.str() == "a/b/deep.txt");
  EXPECT_EQ(log.find(mark, fs::ChangeKind::Removed, "a/b/deep.txt"), -1);
  EXPECT_EQ(log.find(mark, fs::ChangeKind::Added, "a/b/deep2.txt"), -1);
  EXPECT_EQ(x.pending_from.len, 0u);

  // 6. IN_Q_OVERFLOW flushes pending move-outs before Rescan so moved-out subtrees are unwatched.
  for (fs::LxPair& p : x.pairs) {
    if (p.wd == 4) {
      p.rel.clear();
      p.rel.append("a/new");
    }
  }
  x.pairs.push({5, w, String("a/new/sub")});
  tree->folders = x.pairs.len;
  mark = log.recs.len;
  REQUIRE(send(2, IN_MOVED_FROM | IN_ISDIR, 501, "new"));
  REQUIRE(send(-1, IN_Q_OVERFLOW, 0, {}));
  fs::lx_watch_events(&x);
  pump();
  bool has_wd4 = false;
  bool has_wd5 = false;
  for (const fs::LxPair& p : x.pairs) {
    if (p.wd == 4) has_wd4 = true;
    if (p.wd == 5) has_wd5 = true;
  }
  EXPECT(!has_wd4);
  EXPECT(!has_wd5);
  EXPECT_EQ(tree->folders, 3u);
  EXPECT_EQ(x.pending_from.len, 0u);
  EXPECT_EQ(log.find(mark, fs::ChangeKind::Removed, "a/new"), -1);
  EXPECT(log.find(mark, fs::ChangeKind::Rescan, {}) >= 0);

  pump();
  heap_delete((fs::LxTree*)w->os);
  w->os = nullptr;
  fs::watch_free(w);
  heap_free(x.buf);
  close(pfd[0]);
  close(pfd[1]);
  EXPECT(fs::idle());
}
#endif

// Coalescing (watch_push), without an OS watch behind it.
TEST(fs_watch_coalesce) {
  fs::Watch* w = fs::watch_new("/nowhere");
  w->hold = true;  // keep everything in pending
  fs::Entry info;
  info.size = 1;
  fs::watch_push(w, fs::ChangeKind::Added, "a", &info);
  info.size = 2;
  fs::watch_push(w, fs::ChangeKind::Modified, "a", &info);
  info.size = 3;
  fs::watch_push(w, fs::ChangeKind::Modified, "a", &info);
  fs::watch_push(w, fs::ChangeKind::Added, "tmp", &info);
  fs::watch_push(w, fs::ChangeKind::Removed, "tmp");
  fs::watch_push(w, fs::ChangeKind::Removed, "x");
  info.size = 9;
  fs::watch_push(w, fs::ChangeKind::Added, "x", &info);
  fs::watch_push(w, fs::ChangeKind::Renamed, "new", &info, "old");
  info.size = 10;
  fs::watch_push(w, fs::ChangeKind::Modified, "new", &info);
  REQUIRE_EQ(w->pending.len, 4);
  EXPECT(w->pending[0].kind == fs::ChangeKind::Added && w->pending[0].entry.name() == "a" && w->pending[0].entry.size == 3);
  EXPECT(w->pending[1].kind == fs::ChangeKind::Removed && w->pending[1].entry.name() == "tmp");
  EXPECT(w->pending[2].kind == fs::ChangeKind::Added && w->pending[2].entry.name() == "x" && w->pending[2].entry.size == 9);
  EXPECT(w->pending[3].kind == fs::ChangeKind::Renamed && w->pending[3].old_name == "old" && w->pending[3].entry.size == 10);
  // A rescan supersedes everything before it.
  fs::watch_push(w, fs::ChangeKind::Rescan, {});
  REQUIRE_EQ(w->pending.len, 1);
  EXPECT(w->pending[0].kind == fs::ChangeKind::Rescan);
  fs::watch_push(w, fs::ChangeKind::Removed, "y");
  EXPECT_EQ(w->pending.len, 2);
  // A flood the app would rather relist becomes a rescan.
  for (u32 i = 0; i < 100010; i++) {
    char name[16];
    snprintf(name, sizeof name, "f%u", i);
    fs::watch_push(w, fs::ChangeKind::Removed, cstr(name));
  }
  EXPECT(w->pending.len < 100);
  EXPECT(w->pending[0].kind == fs::ChangeKind::Rescan);
  fs::watch_free(w);
  EXPECT(fs::idle());
}

TEST(fs_watch_overflow) {
#if IW_OS_MACOS
  test::skip("FSEvents has no buffer to overflow");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("overflow");
  ChangeLog log;
  fs::Watch* w = start_watch(&log, dir.str());
  REQUIRE(watch_ready(w));
  // The watcher thread holds what it gets while far more changes than the OS keeps pile up.
  fs::fs_test_watch_hold(true);
  REQUIRE(write_file(dir.at("first.txt"), ""));
#if IW_OS_WINDOWS
  const u32 flood = 1200;  // 64 KB of extended records hold about 500
#else
  const u32 flood = 20000;  // max_queued_events is 16384 by default
#endif
  for (u32 i = 0; i < flood; i++) {
    char name[32];
    snprintf(name, sizeof name, "flood-%05u.txt", i);
    REQUIRE(write_file(dir.at(cstr(name)), ""));
  }
  fs::fs_test_watch_hold(false);
  EXPECT(wait_for([&] { return log.rescans > 0; }));
  // Watching goes on after the rescan.
  u32 mark = log.recs.len;
  REQUIRE(write_file(dir.at("after.txt"), "x"));
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Added, "after.txt") >= 0; }));
  fs::unwatch(w);
  EXPECT(settle());
#endif
}

TEST(fs_watch_gone_and_unwatch) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("gone");
  REQUIRE(make_dir(dir.at("w")));
  // A folder that does not exist cannot be watched.
  ChangeLog missing;
  fs::Watch* wm = start_watch(&missing, dir.at("missing"));
  EXPECT(wait_for([&] { return missing.gone > 0; }));
  fs::unwatch(wm);
  // A watched folder deleted: Gone, then nothing.
  REQUIRE(make_dir(dir.at("doomed")));
  ChangeLog doomed;
  fs::Watch* wd = start_watch(&doomed, dir.at("doomed"));
  REQUIRE(watch_ready(wd));
  remove_tree(dir.at("doomed"));
  EXPECT(wait_for([&] { return doomed.gone > 0; }));
  fs::unwatch(wd);
  // Unwatched at once, and many watches started and stopped together.
  ChangeLog quiet;
  fs::unwatch(start_watch(&quiet, dir.at("w")));
  fs::Watch* ws[6];
  for (int i = 0; i < 6; i++) ws[i] = start_watch(&quiet, dir.at("w"));
  for (int i = 0; i < 6; i++) fs::unwatch(ws[i]);
  EXPECT(settle());
  EXPECT_EQ(quiet.recs.len, 0);
}

// The names of a folder after applying changes in order, as fs.h says (Rescan: not applied).
static void apply_changes(Array<String>* names, const ChangeLog& log, u32 from) {
  auto drop = [&](Str n) {
    for (u32 k = 0; k < names->len; k++)
      if ((*names)[k].str() == n) {
        names->remove_swap(k);
        return;
      }
  };
  auto upsert = [&](Str n) {
    for (const String& s : *names)
      if (s.str() == n) return;
    names->emplace().append(n);
  };
  for (u32 i = from; i < log.recs.len; i++) {
    const ChangeLog::Rec& r = log.recs[i];
    if (r.kind == fs::ChangeKind::Added || r.kind == fs::ChangeKind::Modified) {
      upsert(r.name.str());
    } else if (r.kind == fs::ChangeKind::Removed) {
      drop(r.name.str());
    } else if (r.kind == fs::ChangeKind::Renamed) {
      drop(r.old_name.str());
      upsert(r.name.str());
    }
  }
}

static bool has_name(const Array<String>& names, Str n) {
  for (const String& s : names)
    if (s.str() == n) return true;
  return false;
}

// A name renamed away before the watcher looked (a to b to c; x to y, then y deleted): its old
// name still goes. Linux dropped the change when the new name was gone too ("names after applying:
// a.txt c.txt").
TEST(fs_watch_renamed_away) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("renamedaway");
  REQUIRE(write_file(dir.at("a.txt"), "a") && write_file(dir.at("x.txt"), "x"));
  ChangeLog log;
  fs::Watch* w = start_watch(&log, dir.str());
  REQUIRE(watch_ready(w));
  u32 mark = log.recs.len;
  fs::fs_test_watch_hold(true);
  fs::OsResult r;
  bool changed = fs::os_rename(dir.at("a.txt"), dir.at("b.txt"), false, &r) && fs::os_rename(dir.at("b.txt"), dir.at("c.txt"), false, &r) &&
                 fs::os_rename(dir.at("x.txt"), dir.at("y.txt"), false, &r) && fs::os_remove(dir.at("y.txt"), stat_of(dir.at("y.txt")), &r);
  fs::fs_test_watch_hold(false);
  REQUIRE(changed);
  EXPECT(wait_for(
      [&] {
        Array<String> names;
        names.emplace().append("a.txt");
        names.emplace().append("x.txt");
        apply_changes(&names, log, mark);
        return has_name(names, "c.txt") && !has_name(names, "a.txt") && !has_name(names, "b.txt") && !has_name(names, "x.txt") &&
               !has_name(names, "y.txt");
      }));
  EXPECT_EQ(log.rescans, 0);
  fs::unwatch(w);
  EXPECT(settle());
}

// Moving an item out of a watched tree reports Removed, does not clobber a same-name recreation
// that follows immediately, and cleans up if unwatched while unpaired.
TEST(fs_watch_move_out) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("watchmoveout");
  Str watched = dir.at("watched");
  Str outside = dir.at("outside");
  REQUIRE(make_dir(watched));
  REQUIRE(make_dir(outside));
  REQUIRE(make_dir(join(watched, "a")));
  REQUIRE(make_dir(join(watched, rel_path("a", "b"))));

  ChangeLog log;
  fs::Watch* w = fs::watch(
      {.path = watched, .recursive = true, .on_change = [&log](fs::Watch*, Slice<const fs::Change> cs) { log.add(cs); }});
  REQUIRE(watch_ready(w));

  Str out_rel = rel_path("a", "b", "out.txt");
  Str reuse_rel = rel_path("a", "b", "reuse.txt");
  Str bye_rel = rel_path("a", "b", "bye.txt");
  REQUIRE(write_file(join(watched, out_rel), "1"));
  REQUIRE(write_file(join(watched, reuse_rel), "2"));
  REQUIRE(write_file(join(watched, bye_rel), "3"));
  EXPECT(wait_for([&] {
    return log.find(0, fs::ChangeKind::Added, out_rel) >= 0 && log.find(0, fs::ChangeKind::Added, reuse_rel) >= 0 &&
           log.find(0, fs::ChangeKind::Added, bye_rel) >= 0;
  }));

  u32 mark = log.recs.len;
  {
    fs::OsResult r;
    REQUIRE(fs::os_rename(join(watched, out_rel), join(outside, "out.txt"), false, &r));
  }
  EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Removed, out_rel) >= 0; }));

  mark = log.recs.len;
  {
    fs::OsResult r;
    REQUIRE(fs::os_rename(join(watched, reuse_rel), join(outside, "reuse.txt"), false, &r));
  }
  REQUIRE(write_file(join(watched, reuse_rel), "fresh"));
  EXPECT(wait_for([&] {
    return (log.find(mark, fs::ChangeKind::Added, reuse_rel) >= 0 || log.find(mark, fs::ChangeKind::Modified, reuse_rel) >= 0) &&
           log.size_of(reuse_rel) == 5;
  }));
#if IW_OS_LINUX
  // Wait past the inotify rename-pair timeout so any stale move-out would have flushed.
  u64 wait_until = time_ns() + 120'000'000ull;
  while (time_ns() < wait_until) {
    pump();
    yield();
  }
#endif
  u32 sent_mark = log.recs.len;
  Str sentinel_rel = rel_path("a", "b", "sentinel.txt");
  REQUIRE(write_file(join(watched, sentinel_rel), "ok"));
  EXPECT(wait_for([&] { return log.find(sent_mark, fs::ChangeKind::Added, sentinel_rel) >= 0; }));
  Array<String> names;
  names.emplace().append(reuse_rel);
  apply_changes(&names, log, mark);
  EXPECT(has_name(names, reuse_rel));

  {
    fs::OsResult r;
    REQUIRE(fs::os_rename(join(watched, bye_rel), join(outside, "bye.txt"), false, &r));
  }
  fs::unwatch(w);
  EXPECT(settle());
}

TEST(fs_list_with_watch) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("listwatch");
  for (int i = 0; i < 20; i++) {
    char name[16];
    snprintf(name, sizeof name, "f%02d", i);
    REQUIRE(write_file(dir.at(cstr(name)), ""));
  }
  struct State {
    bool done = false;
    bool change_before_done = false;
    u32 entries = 0;
    ChangeLog log;
  } st;
  fs::Listing* l = fs::list({.path = dir.str(),
                             .watch = true,
                             .on_batch = [s = &st](fs::Listing*, Slice<const fs::Entry> b) { s->entries += (u32)b.len; },
                             .on_done = [s = &st](fs::Listing*, const fs::ListResult&) { s->done = true; },
                             .on_change =
                                 [s = &st](fs::Listing*, Slice<const fs::Change> cs) {
                                   if (!s->done) s->change_before_done = true;
                                   s->log.add(cs);
                                 }});
  REQUIRE(wait_for([&] { return st.done; }));
  EXPECT_EQ(st.entries, 20);
  // The watch started before the listing: a change made now comes through.
  REQUIRE(write_file(dir.at("new.txt"), "abc"));
  EXPECT(wait_for([&] { return st.log.find(0, fs::ChangeKind::Added, "new.txt") >= 0; }));
  EXPECT(!st.change_before_done);
  fs::list_close(l);
  EXPECT(settle());
}

// ---------------------------------------------------------------------------------------------
// Operations

struct SavedTransfer {
  String source, destination;
  u32 flags, sequence;
  bool merged_dir;
};

struct SavedLeaf {
  String root, source;
  fs::Entry entry;
  Array<u64> folders;
};

struct OpState {
  bool done = false;
  fs::OpResult result;
  String path;
  Array<String> trashed;
  Array<String> completed_sources;
  Array<String> placed_from, placed_to;  // OpResult::placed
  Array<String> renamed_from, renamed_to;
  Array<SavedTransfer> transfers;
  Array<fs::Entry> placed;
  Array<u8> placed_existing;
  Array<SavedLeaf> placed_leaves;
  Array<SavedLeaf> remaining;
  u32 progress_calls = 0;
  u64 last_bytes = 0, last_total = 0;
  u32 last_items = 0;
  bool monotonic = true;
  u32 conflicts = 0;
  fs::Resolution answer = fs::Resolution::Skip;
  bool answer_all = false;
  bool cancel_on_progress = false;
  bool cancel_on_bytes = false;  // at the first progress with file bytes copied
  fs::Op* op = nullptr;
};

static fs::Op* run_op(OpState* st, fs::OpOptions o) {
  o.on_progress = [st](fs::Op* op, const fs::OpProgress& p) {
    st->progress_calls++;
    if (p.bytes_done < st->last_bytes || p.items_done < st->last_items) st->monotonic = false;
    st->last_bytes = p.bytes_done;
    st->last_total = p.bytes_total;
    st->last_items = p.items_done;
    if ((st->cancel_on_progress && p.items_done > 0) || (st->cancel_on_bytes && p.bytes_done > 0)) fs::op_cancel(op);
  };
  if (!o.on_conflict)
    o.on_conflict = [st](fs::Op* op, const fs::OpConflict& c) {
      st->conflicts++;
      IW_CHECK(c.source.len() && c.target.len() && c.target_entry.name_len);
      fs::op_resolve(op, st->answer, st->answer_all);
    };
  o.on_done = [st](fs::Op*, const fs::OpResult& r) {
    st->done = true;
    st->result = r;
    st->result.error_path = {};
    st->path.append(r.path);
    st->result.path = {};
    for (Str t : r.trashed) st->trashed.emplace().append(t);
    st->result.trashed = {};
    for (Str source : r.completed_sources) st->completed_sources.emplace().append(source);
    st->result.completed_sources = {};
    for (const fs::OpPlaced& p : r.placed) {
      st->placed_from.emplace().append(p.source);
      st->placed_to.emplace().append(p.path);
      st->placed.push(p.entry);
      st->placed_existing.push(p.existing);
      for (const fs::OpRemaining& leaf : p.leaves) {
        SavedLeaf& s = st->placed_leaves.emplace();
        s.root.append(leaf.root);
        s.source.append(leaf.source);
        s.entry = leaf.entry;
        for (u64 id : leaf.folders) s.folders.push(id);
      }
    }
    st->result.placed = {};
    for (const fs::OpRemaining& leaf : r.remaining) {
      SavedLeaf& s = st->remaining.emplace();
      s.root.append(leaf.root);
      s.source.append(leaf.source);
      s.entry = leaf.entry;
      for (u64 id : leaf.folders) s.folders.push(id);
    }
    st->result.remaining = {};
    for (const auto& [source, destination] : r.renamed_children) {
      st->renamed_from.emplace().append(source);
      st->renamed_to.emplace().append(destination);
    }
    st->result.renamed_children = {};
    for (const fs::OpTransfer& t : r.transfers)
      st->transfers.push({String(t.source), String(t.actual_destination), t.flags, t.sequence, t.merged_dir});
    st->result.transfers = {};
  };
  st->op = fs::op_start(o);
  return st->op;
}

static bool run_sync(OpState* st, const fs::OpOptions& o) {
  run_op(st, o);
  return wait_for([&] { return st->done; });
}

TEST(fs_ops_nested_copy_placements) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  TempDir d("nested-placements");
  REQUIRE(make_dir(d.at("src")) && make_dir(d.at("src/set")) && make_dir(d.at("dst")) && make_dir(d.at("dst/set")));
  REQUIRE(write_file(d.at("src/set/note"), "incoming") && write_file(d.at("dst/set/note"), "resident"));
  REQUIRE(write_file(d.at("dst/set/note (2)"), "another"));
  REQUIRE(write_file(d.at("src/set/skip"), "incoming") && write_file(d.at("dst/set/skip"), "resident"));
  REQUIRE(write_file(d.at("src/set/plain"), "plain"));
  Str src = d.at("src/set");
  OpState st;
  REQUIRE(run_sync(&st, {.kind = fs::OpKind::Copy, .sources = {&src, 1}, .target = d.at("dst"),
                         .on_conflict = [](fs::Op* op, const fs::OpConflict& c) {
                           Str name = fs::path_name(c.source);
                           fs::op_resolve(op, name == "set" ? fs::Resolution::Replace :
                                              name == "note" ? fs::Resolution::KeepBoth : fs::Resolution::Skip, false);
                         }}));
  EXPECT_EQ(st.result.failed, 0u);
  EXPECT_EQ(st.result.skipped, 1u);
  EXPECT_EQ(st.placed.len, 0u);  // the top-level folder was not placed whole
  REQUIRE_EQ(st.renamed_from.len, 1u);  // skipped and ordinary children have no record
  EXPECT(fs::fs_same_path(st.renamed_from[0].str(), d.at("src/set/note")));
  EXPECT(fs::fs_same_path(st.renamed_to[0].str(), d.at("dst/set/note (3)")));
  String bytes;
  EXPECT(read_file(st.renamed_to[0].str(), &bytes) && bytes.str() == "incoming");
}

TEST(fs_ops_ordered_transfer_view) {
  PrivateOpLoop loop;
  for (u32 opt = 0; opt < 2; opt++) {
    ArenaScope scope(scratch());
    TempDir d("ordered-transfer");
    REQUIRE(make_dir(d.at("in")) && make_dir(d.at("in/set")) && make_dir(d.at("out")) && make_dir(d.at("out/set")));
    REQUIRE(make_dir(d.at("in/set/new")) && write_file(d.at("in/set/new/child"), "new child"));
    REQUIRE(write_file(d.at("in/set/leaf"), "incoming") && write_file(d.at("out/set/leaf"), "resident"));
    REQUIRE(write_file(d.at("in/set/note"), "incoming") && write_file(d.at("out/set/note"), "resident"));
    Str src = d.at("in/set");
    OpState st;
    fs::OpOptions o{.kind = fs::OpKind::Copy, .sources = {&src, 1}, .target = d.at("out")};
    if (opt) o.record_transfers = true;
    o.on_conflict = [](fs::Op* op, const fs::OpConflict& c) {
      fs::op_resolve(op, fs::path_name(c.source) == "note" ? fs::Resolution::KeepBoth : fs::Resolution::Replace, false);
    };
    REQUIRE(run_sync(&st, o));
    REQUIRE_EQ(st.result.failed, 0u);
    REQUIRE_EQ(st.placed.len, 1u);
    EXPECT(st.placed_existing[0]);
    REQUIRE_EQ(st.renamed_to.len, 1u);
    EXPECT(fs::fs_same_path(st.renamed_to[0].str(), d.at("out/set/note (2)")));
    if (!opt) {
      EXPECT_EQ(st.transfers.len, 0u);
      continue;
    }

    REQUIRE_EQ(st.transfers.len, 4u);  // the new directory is one placement, not a walk of its children
    u32 previous = 0, seen = 0;
    for (const SavedTransfer& t : st.transfers) {
      EXPECT(t.sequence > previous);
      previous = t.sequence;
      Str name = fs::path_name(t.source.str());
      EXPECT(t.merged_dir == (name == "set"));
      EXPECT(((t.flags & fs::EntryDir) != 0) == (name == "set" || name == "new"));
      if (name == "set" && fs::fs_same_path(t.destination.str(), d.at("out/set"))) seen |= 1;
      if (name == "new" && fs::fs_same_path(t.destination.str(), d.at("out/set/new"))) seen |= 2;
      if (name == "leaf" && fs::fs_same_path(t.destination.str(), d.at("out/set/leaf"))) seen |= 4;
      if (name == "note" && fs::fs_same_path(t.destination.str(), d.at("out/set/note (2)"))) seen |= 8;
    }
    EXPECT_EQ(seen, 15u);
    EXPECT(st.transfers.last().merged_dir);
  }
}

TEST(fs_transfers_kind_after_conflict) {
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  Str names[] = {"item", "out/item", "out/item (2)", "out"};
  OwnedOpFolder d("conflict-kind", {names, IW_COUNT(names)});
  Str src = d.at("item"), placed = d.at("out/item (2)");
  REQUIRE(d.root.len() && make_dir(src) && make_dir(d.at("out")) && write_file(d.at("out/item"), "resident"));
  OpState st;
  REQUIRE(run_sync(&st, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .target = d.at("out"), .record_transfers = true,
                         .on_conflict = [](fs::Op* op, const fs::OpConflict& c) {
                           fs::OsResult r;
                           IW_CHECK(c.source_entry.is_dir() && fs::os_remove(c.source, c.source_entry, &r));
                           IW_CHECK(write_file(c.source, "replacement file"));
                           fs::op_resolve(op, fs::Resolution::KeepBoth);
                         }}));
  REQUIRE_EQ(st.result.failed, 0u);
  String bytes;
  REQUIRE(read_file(placed, &bytes) && bytes.str() == "replacement file" && !stat_of(placed).is_dir() && !exists(src));
  REQUIRE_EQ(st.transfers.len, 1u);
  EXPECT(fs::fs_same_path(st.transfers[0].destination.str(), placed));
  EXPECT(!(st.transfers[0].flags & fs::EntryDir));
}

TEST(fs_transfer_r1_replacement_decision) {
  // Mock metadata and identity only. No path is opened and there is no mutation function.
  PrivateOpLoop loop;
  fs::test_set_post([](Fn<void()> task) { task(); });
  static struct { int scenario; bool answered; } state;
  constexpr auto stat = +[](Arena&, Str path, fs::Entry* out, fs::OsResult*) {
    *out = {};
    if (path == "source" && state.scenario == 0) out->flags = fs::EntryLink;
    if (path == "destination" && state.scenario == 2) out->flags = fs::EntryDir;
    return true;
  };
  constexpr auto same = +[](Str, Str, bool follow_source, bool) {
    return state.answered && (state.scenario == 0 ? follow_source : state.scenario == 1 && !follow_source);
  };
  for (int i = 0; i < 3; i++) {
    state = {i, false};
    fs::Op op{};
    op.opts.kind = fs::OpKind::Move;
    op.opts.record_transfers = true;
    op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
      state.answered = true;
      fs::op_resolve(o, fs::Resolution::Replace);
    };
    fs::Entry source{}, target{};
    auto answer = fs::op_conflict<fs::op_identity<>, stat, same>(&op, "source", "destination", source, target, false, &source);
    EXPECT(state.answered && answer != fs::Resolution::Replace);
    arena_destroy(op.arena);
  }
}

TEST(fs_transfer_r1_prompted_copy_kind) {
  PrivateOpLoop loop;
  for (u32 nested = 0; nested < 2; nested++) {
    ArenaScope scope(scratch());
    Str names[] = {"set/item", "set", "out/set/item", "out/set/item (2)", "out/set", "out/item", "out/item (2)", "out"};
    OwnedOpFolder d("copy-kind", {names, IW_COUNT(names)});
    REQUIRE(d.root.len() && make_dir(d.at("set")) && make_dir(d.at("set/item")) && make_dir(d.at("out")));
    if (nested) REQUIRE(make_dir(d.at("out/set")));
    REQUIRE(write_file(d.at(nested ? Str("out/set/item") : Str("out/item")), "resident"));
    Str src = d.at(nested ? Str("set") : Str("set/item"));
    OpState st;
    REQUIRE(run_sync(&st, {.sources = {&src, 1}, .target = d.at("out"), .record_transfers = true,
                           .on_conflict = [](fs::Op* op, const fs::OpConflict& c) {
                             if (fs::path_name(c.source) == "set") return fs::op_resolve(op, fs::Resolution::Replace);
                             fs::OsResult sr;
                             IW_CHECK(c.source_entry.is_dir() && fs::os_remove(c.source, c.source_entry, &sr));
                             IW_CHECK(write_file(c.source, "new file"));
                             fs::op_resolve(op, fs::Resolution::KeepBoth);
                           }}));
    Str actual = d.at(nested ? Str("out/set/item (2)") : Str("out/item (2)"));
    String bytes;
    EXPECT(!st.result.failed && read_file(actual, &bytes) && bytes.str() == "new file");
    bool file = false;
    for (const SavedTransfer& t : st.transfers)
      if (fs::fs_same_path(t.destination.str(), actual)) file = !(t.flags & fs::EntryDir);
    EXPECT(file);
  }
}

TEST(fs_undo_merge_checks_enclosing_folders) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"src/a", "dst/a", "aside/a", "src", "dst", "aside"};
  OwnedOpFolder d("merge-guard", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Str src = d.at("src"), dst = d.at("dst"), aside = d.at("aside");
  REQUIRE(make_dir(src) && make_dir(dst));
  REQUIRE(write_file(d.at("src/a"), "source") && write_file(d.at("dst/a"), "target"));
  // Finish publishing the setup metadata before presenting either folder.
  REQUIRE(fs::os_file_id(src) && fs::os_file_id(dst));
  fs::Entry want = stat_of(src);
  want.size = 1;
  OpState move;
  fs::OpOptions undo{.kind = fs::OpKind::Move, .sources = {&src, 1}, .targets = {&dst, 1}, .expect = {&want, 1}};
  undo.on_conflict = [&](fs::Op* op, const fs::OpConflict& c) {
    bool child = c.source != src;
    fs::OsResult r;
    if (child) EXPECT(fs::os_rename(dst, aside, false, &r));
    fs::op_resolve(op, child ? fs::Resolution::Skip : fs::Resolution::Replace, false);
  };
  REQUIRE(run_sync(&move, undo));
  EXPECT_EQ(move.result.error, fs::Error::Busy);
  EXPECT(exists(d.at("aside/a")) && exists(d.at("src/a")));
}

TEST(fs_undo_merge_checks_pending_sibling) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"src/a", "src/b", "dst/a", "dst/b", "saved", "src", "dst"};
  OwnedOpFolder d("pending-sibling", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Str src = d.at("src"), dst = d.at("dst");
  REQUIRE(make_dir(src) && make_dir(dst));
  Str dirs[] = {src, dst};
  for (Str dir : dirs) {
    REQUIRE(write_file(join(dir, "a"), "old") && write_file(join(dir, "b"), "old"));
  }
  REQUIRE(fs::os_file_id(src) && fs::os_file_id(dst));
  fs::Entry want = stat_of(src);
  want.size = 2;
  bool replace_sibling = false;
  fs::OpOptions undo{.kind = fs::OpKind::Move, .sources = {&src, 1}, .targets = {&dst, 1}, .expect = {&want, 1}};
  undo.on_conflict = [&](fs::Op* op, const fs::OpConflict& c) {
    if (c.source == src) return fs::op_resolve(op, fs::Resolution::Replace, false);
    if (replace_sibling) {
      Str other = join(src, fs::path_name(c.source) == "a" ? Str("b") : Str("a"));
      fs::Entry old = stat_of(other);
      fs::OsResult r;
      EXPECT(fs::os_rename(other, d.at("saved"), false, &r) && write_file(other, "new"));
      fs::os_copy_dir_times(other, old);
    }
    // Both destinations exist. Skip-all protects both files even on the unfixed worker:
    // the distinction is whether it detects the changed sibling before settling its name.
    fs::op_resolve(op, fs::Resolution::Skip, true);
  };
  OpState clean;
  REQUIRE(run_sync(&clean, undo));
  REQUIRE_EQ(clean.result.error, fs::Error::None);
  REQUIRE_EQ(clean.result.skipped, 2);
  replace_sibling = true;
  OpState move;
  REQUIRE(run_sync(&move, undo));
  EXPECT_EQ(move.result.error, fs::Error::Busy);
  EXPECT_EQ(move.result.skipped, 1);
  String a, b;
  REQUIRE(read_file(d.at("src/a"), &a) && read_file(d.at("src/b"), &b));
  EXPECT((a.str() == "new" && b.str() == "old") || (a.str() == "old" && b.str() == "new"));
  EXPECT(read_file(d.at("dst/a"), &a) && a.str() == "old" && read_file(d.at("dst/b"), &b) && b.str() == "old");
}

TEST(fs_undo_journal_permuted_membership) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  constexpr u32 count = 32;  // enough to regrow an unreserved table more than once
  Str names[2 * count + 2];
  for (u32 i = 0; i < count; ++i) {
    char name[16];
    snprintf(name, sizeof name, "leaf%u", i);
    names[2 * i] = join("src", cstr(name));
    names[2 * i + 1] = join("dst", cstr(name));
  }
  names[2 * count] = "src";
  names[2 * count + 1] = "dst";
  for (unsigned reverse = 0; reverse < 2; ++reverse) {
    OwnedOpFolder d("order", {names, IW_COUNT(names)});
    REQUIRE(d.root.len());
    Str src = d.at("src"), dst = d.at("dst");
    REQUIRE(make_dir(src));
    for (u32 i = 0; i < count; ++i) REQUIRE(write_file(d.at(names[2 * i]), "leaf"));
    DirList listed(src);
    REQUIRE_EQ(listed.all.len, count);
    fs::Entry placed = stat_of(src);
    placed.id = fs::os_file_id(src);
    placed.size = count;
    fs::OpRemaining pending[count];
    fs::JournalNode nodes[count];
    for (u32 i = 0; i < count; ++i) {
      Str path = join(src, listed.all[reverse ? count - 1 - i : i].name());
      fs::Entry e = stat_of(path);
      e.id = fs::os_file_id(path);
      pending[i] = {src, path, e, {&placed.id, 1}};
      nodes[i].path = path;
      nodes[i].next = i + 1 < count ? &nodes[i + 1] : nullptr;
    }
    // Measure just the membership comparison, not I/O or reconstruction on the worker.
    u64 before = heap_alloc_count();
    Str changed = fs::journal_changed_names(nodes, listed.all);
    u64 allocs = heap_alloc_count() - before;
    EXPECT(!changed.len());
    EXPECT_EQ(allocs, reverse ? 1u : 0u);
    OpState retry;
    REQUIRE(run_sync(&retry, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .targets = {&dst, 1},
                              .expect = {&placed, 1}, .pending = {pending, count}}));
    EXPECT(retry.result.error == fs::Error::None);
    EXPECT(!retry.conflicts && !exists(src));
    for (u32 i = 0; i < count; ++i) EXPECT(exists(d.at(names[2 * i + 1])));
  }
}

static Array<fs::OpRemaining> to_pending(const Array<SavedLeaf>& leaves) {
  Array<fs::OpRemaining> out;
  for (const SavedLeaf& l : leaves) out.push({l.root.str(), l.source.str(), l.entry, l.folders.slice()});
  return out;
}

TEST(fs_undo_journal_missing_root_is_busy) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"q", "m/q", "m/Q", "staging", "m"};
  OwnedOpFolder d("missing-root-busy", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Str original = d.at("q"), dir = d.at("m"), q = d.at("m/q"), upper = d.at("m/Q");
  REQUIRE(write_file(original, "pending") && make_dir(dir));

  // Ordinary move with a missing source must still return NotFound.
  Str missing = d.at("staging");
  OpState plain;
  REQUIRE(run_sync(&plain, {.kind = fs::OpKind::Move, .sources = {&missing, 1}, .target = dir}));
  EXPECT_EQ(plain.result.error, fs::Error::NotFound);

  // Move q -> m/q with record_move.
  OpState fwd;
  REQUIRE(run_sync(&fwd, {.kind = fs::OpKind::Move, .sources = {&original, 1}, .target = dir, .record_move = true}));
  REQUIRE_EQ(fwd.result.error, fs::Error::None);
  REQUIRE_EQ(fwd.placed_leaves.len, 1u);

  // Occupy original destination and undo with Skip so remaining carries the journal root.
  REQUIRE(write_file(original, "keep"));
  Array<fs::OpRemaining> pend = to_pending(fwd.placed_leaves);
  Str undo_src = fwd.placed_to[0].str();
  Str undo_dst = fwd.placed_from[0].str();
  OpState skip;
  REQUIRE(run_sync(&skip, {.kind = fs::OpKind::Move, .sources = {&undo_src, 1}, .targets = {&undo_dst, 1},
                           .expect = fwd.placed.slice(), .pending = pend.slice(), .conflicts = fs::Resolution::Skip}));
  REQUIRE_EQ(skip.result.error, fs::Error::None);
  REQUIRE_EQ(skip.remaining.len, 1u);

  // Rename m/q -> staging -> m/Q, then retry undo: must return Busy (not NotFound).
  fs::OsResult r;
  REQUIRE(fs::os_rename(q, d.at("staging"), false, &r) && fs::os_rename(d.at("staging"), upper, false, &r));
  Array<fs::OpRemaining> retry_pend = to_pending(skip.remaining);
  OpState retry;
  REQUIRE(run_sync(&retry, {.kind = fs::OpKind::Move, .sources = {&undo_src, 1}, .targets = {&undo_dst, 1},
                            .expect = fwd.placed.slice(), .pending = retry_pend.slice(), .conflicts = fs::Resolution::Skip}));
  EXPECTF(retry.result.error == fs::Error::Busy, "expected Busy, got error=%d", (int)retry.result.error);
  EXPECT_EQ(retry.result.done, 0u);
  String bytes;
  EXPECT(read_file(upper, &bytes) && bytes.str() == "pending");
  EXPECT(read_file(original, &bytes) && bytes.str() == "keep");
}

#if IW_OS_LINUX
struct ModeGuard {
  String path;
  mode_t restore;
  ~ModeGuard() {
    if (path.len()) chmod(path.c_str(), restore);
  }
};

struct ForceScanGuard {
  bool prev;
  explicit ForceScanGuard(bool on) : prev(fs::fs_load(&fs::g_lx_test_force_scan)) { fs::fs_store(&fs::g_lx_test_force_scan, on); }
  ~ForceScanGuard() { fs::fs_store(&fs::g_lx_test_force_scan, prev); }
};

TEST(fs_undo_journal_unreadable_parent_pin) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir d("pin-0300");
  REQUIRE(d.ok);
  Str src = d.at("src"), box = d.at("box");
  REQUIRE(make_dir(src) && make_dir(box));
  Str f1 = join(src, "normal.txt"), f2 = join(src, "literal (deleted)");
  REQUIRE(write_file(f1, "one") && write_file(f2, "two"));
  REQUIRE(chmod(fs::fs_dup(scratch(), box), 0300) == 0);
  ModeGuard guard{String(box), 0700};

  // Confirm non-root enforcement: opendir on 0300 must fail with EACCES.
  DIR* probe = opendir(fs::fs_dup(scratch(), box));
  if (probe) {
    closedir(probe);
    return test::skip("requires non-root process without CAP_DAC_OVERRIDE");
  }
  REQUIRE_EQ(errno, EACCES);

  u32 pins_before = fs::lx_root_pin_count();
  Str srcs[] = {f1, f2};
  OpState fwd;
  REQUIRE(run_sync(&fwd, {.kind = fs::OpKind::Move, .sources = {srcs, 2}, .target = box, .record_move = true}));
  REQUIRE_EQ(fwd.result.error, fs::Error::None);
  EXPECTF(fwd.placed_leaves.len == 2u, "expected 2 undo leaves for 0300 parent, got %u", fwd.placed_leaves.len);
  if (fwd.placed_leaves.len != 2u) return;
  EXPECT_EQ(fs::lx_root_pin_count(), pins_before + 2u);

  // Conflict + Skip must retain the pins so retrying undo still succeeds.
  REQUIRE(write_file(f1, "occupy"));
  Array<fs::OpRemaining> pend = to_pending(fwd.placed_leaves);
  Str undo_srcs[] = {fwd.placed_to[0].str(), fwd.placed_to[1].str()};
  Str undo_dsts[] = {fwd.placed_from[0].str(), fwd.placed_from[1].str()};
  OpState skip;
  REQUIRE(run_sync(&skip, {.kind = fs::OpKind::Move, .sources = {undo_srcs, 2}, .targets = {undo_dsts, 2},
                           .expect = fwd.placed.slice(), .pending = pend.slice(), .conflicts = fs::Resolution::Skip}));
  REQUIRE_EQ(skip.result.error, fs::Error::None);
  REQUIRE_EQ(skip.result.done, 1u);
  REQUIRE_EQ(skip.result.skipped, 1u);
  EXPECT_EQ(fs::lx_root_pin_count(), pins_before + 1u);
  REQUIRE(unlink(fs::fs_dup(scratch(), f1)) == 0);

  Array<fs::OpRemaining> retry_pend = to_pending(skip.remaining);
  OpState undo;
  REQUIRE(run_sync(&undo, {.kind = fs::OpKind::Move, .sources = {&undo_srcs[0], 1}, .targets = {&undo_dsts[0], 1},
                           .expect = {&fwd.placed[0], 1}, .pending = retry_pend.slice()}));
  EXPECT_EQ(undo.result.error, fs::Error::None);
  EXPECT_EQ(undo.result.done, 1u);
  EXPECT_EQ(fs::lx_root_pin_count(), pins_before);
  String b1, b2;
  EXPECT(read_file(f1, &b1) && b1.str() == "one");
  EXPECT(read_file(f2, &b2) && b2.str() == "two");

  // Negative controls inside 0300 parent: rename and unlink of literal "(deleted)" must return Busy.
  Str f3 = join(src, "rename_me.txt"), f4 = join(src, "unlink_me (deleted)");
  REQUIRE(write_file(f3, "three") && write_file(f4, "four"));
  Str neg_srcs[] = {f3, f4};
  OpState fwd2;
  REQUIRE(run_sync(&fwd2, {.kind = fs::OpKind::Move, .sources = {neg_srcs, 2}, .target = box, .record_move = true}));
  REQUIRE_EQ(fwd2.placed_leaves.len, 2u);
  EXPECT_EQ(fs::lx_root_pin_count(), pins_before + 2u);
  fs::OsResult r;
  REQUIRE(fs::os_rename(join(box, "rename_me.txt"), join(box, "RENAME_ME.TXT"), false, &r));
  REQUIRE(unlink(fs::fs_dup(scratch(), join(box, "unlink_me (deleted)"))) == 0);
  Array<fs::OpRemaining> pend2 = to_pending(fwd2.placed_leaves);
  Str u2_srcs[] = {fwd2.placed_to[0].str(), fwd2.placed_to[1].str()};
  Str u2_dsts[] = {fwd2.placed_from[0].str(), fwd2.placed_from[1].str()};
  OpState undo2;
  REQUIRE(run_sync(&undo2, {.kind = fs::OpKind::Move, .sources = {u2_srcs, 2}, .targets = {u2_dsts, 2},
                            .expect = fwd2.placed.slice(), .pending = pend2.slice()}));
  EXPECT_EQ(undo2.result.error, fs::Error::Busy);
  EXPECT_EQ(undo2.result.done, 0u);
  EXPECT_EQ(fs::lx_root_pin_count(), pins_before);
  EXPECT(exists(join(box, "RENAME_ME.TXT")) && !exists(f3) && !exists(f4));
}

TEST(fs_undo_journal_batched_root_visits) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  constexpr u32 kCount = 32;
  TempDir d("batched-32");
  REQUIRE(d.ok);
  Str src = d.at("src"), dst = d.at("dst");
  REQUIRE(make_dir(src) && make_dir(dst));
  Array<String> paths;
  Array<Str> srcs;
  for (u32 i = 0; i < kCount; ++i) {
    char buf[32];
    snprintf(buf, sizeof buf, "item_%02u.txt", i);
    paths.emplace().append(join(src, cstr(buf)));
    REQUIRE(write_file(paths.last().str(), "x"));
  }
  for (const String& p : paths) srcs.push(p.str());

  // Pass 0: native ext4 path (byte-exact fast path). Pass 1: forced readdir single-scan batching.
  for (int pass = 0; pass < 2; ++pass) {
    ForceScanGuard scan(pass == 1);
    fs::fs_store(&fs::g_lx_exact_name_visits, (u64)0);
    OpState fwd;
    REQUIRE(run_sync(&fwd, {.kind = fs::OpKind::Move, .sources = srcs.slice(), .target = dst, .record_move = true}));
    u64 capture_visits = fs::fs_load(&fs::g_lx_exact_name_visits);
    REQUIRE_EQ(fwd.result.error, fs::Error::None);
    REQUIRE_EQ(fwd.placed_leaves.len, kCount);
    EXPECTF(capture_visits <= kCount + 2, "32-root capture (pass=%d) visited %llu sibling entries (limit %u)",
            pass, (unsigned long long)capture_visits, kCount + 2);
    if (pass == 1) EXPECT(capture_visits > 0);

    Array<Str> undo_srcs, undo_dsts;
    for (u32 i = 0; i < fwd.placed_to.len; ++i) {
      undo_srcs.push(fwd.placed_to[i].str());
      undo_dsts.push(fwd.placed_from[i].str());
    }
    Array<fs::OpRemaining> pend = to_pending(fwd.placed_leaves);
    fs::fs_store(&fs::g_lx_exact_name_visits, (u64)0);
    OpState undo;
    REQUIRE(run_sync(&undo, {.kind = fs::OpKind::Move, .sources = undo_srcs.slice(), .targets = undo_dsts.slice(),
                             .expect = fwd.placed.slice(), .pending = pend.slice()}));
    u64 undo_visits = fs::fs_load(&fs::g_lx_exact_name_visits);
    REQUIRE_EQ(undo.result.error, fs::Error::None);
    REQUIRE_EQ(undo.result.done, kCount);
    EXPECTF(undo_visits <= kCount + 2, "32-root undo (pass=%d) visited %llu sibling entries (limit %u)",
            pass, (unsigned long long)undo_visits, kCount + 2);
    if (pass == 1) EXPECT(undo_visits > 0);
  }
}

TEST(fs_undo_journal_skip_all_1000_visits) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  constexpr u32 kCount = 1000;
  TempDir d("skip-all-1000");
  REQUIRE(d.ok);
  Str src = d.at("src"), dst = d.at("dst");
  REQUIRE(make_dir(src) && make_dir(dst));
  Array<String> paths;
  Array<Str> srcs;
  for (u32 i = 0; i < kCount; ++i) {
    char buf[32];
    snprintf(buf, sizeof buf, "f%04u.txt", i);
    paths.emplace().append(join(src, cstr(buf)));
    REQUIRE(write_file(paths.last().str(), "v"));
  }
  for (const String& p : paths) srcs.push(p.str());

  OpState fwd;
  REQUIRE(run_sync(&fwd, {.kind = fs::OpKind::Move, .sources = srcs.slice(), .target = dst, .record_move = true}));
  REQUIRE_EQ(fwd.result.error, fs::Error::None);
  REQUIRE_EQ(fwd.placed_leaves.len, kCount);

  for (const String& p : paths) REQUIRE(write_file(p.str(), "occupied"));
  Array<Str> undo_srcs, undo_dsts;
  for (u32 i = 0; i < fwd.placed_to.len; ++i) {
    undo_srcs.push(fwd.placed_to[i].str());
    undo_dsts.push(fwd.placed_from[i].str());
  }
  Array<fs::OpRemaining> pend = to_pending(fwd.placed_leaves);

  // Native byte-exact directories (ext4/tmpfs/btrfs) skip sibling enumeration (0 visits);
  // other filesystems (XFS/overlayfs/VFAT) do at most 2 scans (pre-dialog + post-dialog refresh).
  int dfd = open(fs::fs_dup(scratch(), dst), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  REQUIRE(dfd >= 0);
  bool byte_exact = fs::lx_dir_byte_exact(dfd, dst);
  close(dfd);
  fs::fs_store(&fs::g_lx_exact_name_visits, (u64)0);
  OpState undo;
  undo.answer = fs::Resolution::Skip;
  undo.answer_all = true;
  REQUIRE(run_sync(&undo, {.kind = fs::OpKind::Move, .sources = undo_srcs.slice(), .targets = undo_dsts.slice(),
                           .expect = fwd.placed.slice(), .pending = pend.slice(), .conflicts = fs::Resolution::Ask}));
  u64 visits = fs::fs_load(&fs::g_lx_exact_name_visits);
  REQUIRE_EQ(undo.result.error, fs::Error::None);
  REQUIRE_EQ(undo.result.skipped, kCount);
  REQUIRE_EQ(undo.remaining.len, kCount);
  if (byte_exact) {
    EXPECTF(visits == 0, "1000-root Skip All on byte-exact dir visited %llu sibling entries (expected 0)",
            (unsigned long long)visits);
  } else {
    EXPECTF(visits <= 2 * (kCount + 2), "1000-root Skip All visited %llu sibling entries (limit %u)", (unsigned long long)visits,
            2 * (kCount + 2));
  }

  // Forced enumeration path: preset Skip does a single scan (<= 1,002); interactive Skip All
  // does at most 2 scans (pre-dialog + shared post-dialog refresh), never O(n^2).
  {
    ForceScanGuard scan(true);
    fs::fs_store(&fs::g_lx_exact_name_visits, (u64)0);
    OpState preset;
    REQUIRE(run_sync(&preset, {.kind = fs::OpKind::Move, .sources = undo_srcs.slice(), .targets = undo_dsts.slice(),
                               .expect = fwd.placed.slice(), .pending = pend.slice(), .conflicts = fs::Resolution::Skip}));
    u64 preset_visits = fs::fs_load(&fs::g_lx_exact_name_visits);
    REQUIRE_EQ(preset.result.error, fs::Error::None);
    REQUIRE_EQ(preset.result.skipped, kCount);
    EXPECTF(preset_visits > 0 && preset_visits <= kCount + 2,
            "1000-root forced-scan Skip visited %llu sibling entries (limit %u)",
            (unsigned long long)preset_visits, kCount + 2);

    fs::fs_store(&fs::g_lx_exact_name_visits, (u64)0);
    OpState interactive;
    interactive.answer = fs::Resolution::Skip;
    interactive.answer_all = true;
    REQUIRE(run_sync(&interactive, {.kind = fs::OpKind::Move, .sources = undo_srcs.slice(), .targets = undo_dsts.slice(),
                                    .expect = fwd.placed.slice(), .pending = pend.slice(), .conflicts = fs::Resolution::Ask}));
    u64 interactive_visits = fs::fs_load(&fs::g_lx_exact_name_visits);
    REQUIRE_EQ(interactive.result.error, fs::Error::None);
    REQUIRE_EQ(interactive.result.skipped, kCount);
    EXPECTF(interactive_visits > 0 && interactive_visits <= 2 * (kCount + 2),
            "1000-root forced-scan interactive Skip All visited %llu sibling entries (limit %u)",
            (unsigned long long)interactive_visits, 2 * (kCount + 2));
  }
}

struct FsVfatGuard {
  String dir;
  explicit FsVfatGuard(Str path) : dir(path) {
    fs::fs_store(&fs::g_lx_test_vfat_dir_len, dir.len());
    fs::fs_store(&fs::g_lx_test_vfat_dir, dir.c_str());
  }
  ~FsVfatGuard() {
    fs::fs_store(&fs::g_lx_test_vfat_dir, (const char*)nullptr);
    fs::fs_store(&fs::g_lx_test_vfat_dir_len, (usize)0);
  }
};

TEST(fs_undo_journal_vfat_nameless_placed_entry) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir d("vfat-nameless");
  REQUIRE(d.ok);
  Str src = d.at("src"), vfat = d.at("vfat");
  REQUIRE(make_dir(src) && make_dir(vfat));
  FsVfatGuard vfat_guard(vfat);

  Str orig = join(src, "README.TXT");
  REQUIRE(write_file(orig, "hello-vfat"));
  OpState fwd;
  REQUIRE(run_sync(&fwd, {.kind = fs::OpKind::Move, .sources = {&orig, 1}, .target = vfat, .record_move = true}));
  REQUIRE_EQ(fwd.result.error, fs::Error::None);
  REQUIRE_EQ(fwd.placed.len, 1u);
  REQUIRE_EQ(fwd.placed_leaves.len, 1u);
  EXPECT_EQ(fwd.placed_to[0].str(), join(vfat, "readme.txt"));
  EXPECTF(fwd.placed[0].name_ptr == nullptr && fwd.placed[0].name_len == 0u,
          "OpPlaced::entry must stay nameless (got name_ptr=%p name_len=%u)", (const void*)fwd.placed[0].name_ptr,
          fwd.placed[0].name_len);
  EXPECT(fwd.placed_leaves[0].entry.name_ptr == nullptr && fwd.placed_leaves[0].entry.name_len == 0u);

  Array<fs::OpRemaining> pend = to_pending(fwd.placed_leaves);
  Str undo_src = fwd.placed_to[0].str();
  Str undo_dst = fwd.placed_from[0].str();
  OpState undo;
  REQUIRE(run_sync(&undo, {.kind = fs::OpKind::Move,
                           .sources = {&undo_src, 1},
                           .targets = {&undo_dst, 1},
                           .expect = fwd.placed.slice(),
                           .pending = pend.slice()}));
  EXPECT_EQ(undo.result.error, fs::Error::None);
  EXPECT_EQ(undo.result.done, 1u);
  String bytes;
  EXPECT(read_file(orig, &bytes) && bytes.str() == "hello-vfat");
}

TEST(fs_undo_journal_vfat_external_rename_not_adopted) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir d("vfat-ext-rename");
  REQUIRE(d.ok);
  Str src = d.at("src"), vfat = d.at("vfat");
  REQUIRE(make_dir(src) && make_dir(vfat));
  FsVfatGuard vfat_guard(vfat);

  Str orig = join(src, "README.TXT");
  REQUIRE(write_file(orig, "original"));
  OpState fwd;
  REQUIRE(run_sync(&fwd, {.kind = fs::OpKind::Move, .sources = {&orig, 1}, .target = vfat}));
  REQUIRE_EQ(fwd.result.error, fs::Error::None);
  REQUIRE_EQ(fwd.placed.len, 1u);
  u64 orig_id = fwd.placed[0].id;
  REQUIRE(orig_id != 0u);

  Str placed_lower = join(vfat, "readme.txt");
  Str keep_me = join(vfat, "keep_me");
  REQUIRE_EQ(stat_of(placed_lower).id, orig_id);

  // Externally rename vfat/readme.txt -> vfat/keep_me and place a new inode at vfat/readme.txt.
  fs::OsResult r;
  REQUIRE(fs::os_rename(placed_lower, keep_me, false, &r));
  REQUIRE(write_file(placed_lower, "replacement"));
  REQUIRE_EQ(stat_of(keep_me).id, orig_id);
  REQUIRE(stat_of(placed_lower).id != orig_id);

  fs::RootCheck checks[1] = {{.path = fwd.placed_to[0].str(), .entry = fwd.placed[0]}};
  fs::lx_check_roots(scratch(), {checks, 1}, true);
  EXPECTF(!checks[0].ok, "externally renamed file must not be adopted (resolved='%.*s')", (int)checks[0].resolved.len(),
          checks[0].resolved.ptr ? checks[0].resolved.ptr : "");
  EXPECT_EQ(checks[0].resolved.len(), 0u);
}

TEST(fs_undo_journal_unreadable_parent_pin_overflow) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  constexpr u32 kCount = fs::kLxMaxRootPins + 1;
  TempDir d("pin-0300-257");
  REQUIRE(d.ok);
  Str src = d.at("src"), box = d.at("box");
  REQUIRE(make_dir(src) && make_dir(box));
  Array<String> paths;
  Array<Str> srcs;
  for (u32 i = 0; i < kCount; ++i) {
    char buf[32];
    snprintf(buf, sizeof buf, "p%03u.txt", i);
    paths.emplace().append(join(src, cstr(buf)));
    REQUIRE(write_file(paths.last().str(), cstr(buf)));
  }
  for (const String& p : paths) srcs.push(p.str());
  REQUIRE(chmod(fs::fs_dup(scratch(), box), 0300) == 0);
  ModeGuard guard{String(box), 0700};

  DIR* probe = opendir(fs::fs_dup(scratch(), box));
  if (probe) {
    closedir(probe);
    return test::skip("requires non-root process without CAP_DAC_OVERRIDE");
  }
  REQUIRE_EQ(errno, EACCES);

  u32 pins_before = fs::lx_root_pin_count();
  OpState fwd;
  REQUIRE(run_sync(&fwd, {.kind = fs::OpKind::Move, .sources = srcs.slice(), .target = box, .record_move = true}));
  REQUIRE_EQ(fwd.result.error, fs::Error::None);
  REQUIRE_EQ(fwd.placed.len, kCount);
  REQUIRE(fwd.placed_leaves.len > 0u);

  HashMap<Str, u32> placed_by_path;
  placed_by_path.reserve(fwd.placed_to.len);
  for (u32 i = 0; i < fwd.placed_to.len; ++i) placed_by_path.set(fwd.placed_to[i].str(), i);

  Array<Str> undo_srcs, undo_dsts;
  Array<fs::Entry> undo_expect;
  for (const SavedLeaf& leaf : fwd.placed_leaves) {
    u32* idx = placed_by_path.find(leaf.root.str());
    REQUIRE(idx != nullptr);
    undo_srcs.push(fwd.placed_to[*idx].str());
    undo_dsts.push(fwd.placed_from[*idx].str());
    undo_expect.push(fwd.placed[*idx]);
  }
  Array<fs::OpRemaining> pend = to_pending(fwd.placed_leaves);

  OpState undo;
  REQUIRE(run_sync(&undo, {.kind = fs::OpKind::Move,
                           .sources = undo_srcs.slice(),
                           .targets = undo_dsts.slice(),
                           .expect = undo_expect.slice(),
                           .pending = pend.slice()}));
  EXPECTF(undo.result.error == fs::Error::None,
          "expected Error::None undoing %u exported leaves, got error=%d (done=%u failed=%u)", fwd.placed_leaves.len,
          (int)undo.result.error, undo.result.done, undo.result.failed);
  EXPECT_EQ(undo.result.done, fwd.placed_leaves.len);
  EXPECT_EQ(undo.result.failed, 0u);
  EXPECT_EQ(fwd.placed_leaves.len, fs::kLxMaxRootPins);
  EXPECT_EQ(fs::lx_root_pin_count(), pins_before);

  u32 restored = 0, kept_in_box = 0;
  for (u32 i = 0; i < kCount; ++i) {
    if (exists(paths[i].str())) restored++;
    else if (exists(join(box, fs::path_name(paths[i].str())))) kept_in_box++;
  }
  EXPECT_EQ(restored, fwd.placed_leaves.len);
  EXPECT_EQ(kept_in_box, kCount - fwd.placed_leaves.len);
}

TEST(fs_undo_journal_hardlink_not_adopted) {
  ArenaScope scope(scratch());
  struct OwnArena {
    Arena a{};
    ~OwnArena() { arena_destroy(a); }
  } out;
  PrivateOpLoop loop;
  TempDir d("vfat-hardlink");
  REQUIRE(d.ok);
  Str src = d.at("src"), vfat = d.at("vfat"), other = d.at("other");
  REQUIRE(make_dir(src) && make_dir(vfat) && make_dir(other));
  FsVfatGuard vfat_guard(vfat);

  Str orig = join(src, "README.TXT");
  REQUIRE(write_file(orig, "hardlink-data"));
  OpState fwd;
  REQUIRE(run_sync(&fwd, {.kind = fs::OpKind::Move, .sources = {&orig, 1}, .target = vfat}));
  REQUIRE_EQ(fwd.result.error, fs::Error::None);
  REQUIRE_EQ(fwd.placed.len, 1u);
  Str placed_lower = join(vfat, "readme.txt");
  Str alias = join(vfat, "alias.txt");
  REQUIRE(::link(fs::fs_dup(scratch(), placed_lower), fs::fs_dup(scratch(), alias)) == 0);

  // Pre-existing hard link in the same directory must never be adopted when another root
  // matches the lowercase spelling exactly.
  fs::RootCheck same_dir[2] = {
      {.path = join(vfat, "README.TXT"), .entry = fwd.placed[0]},
      {.path = placed_lower, .entry = fwd.placed[0]},
  };
  fs::lx_check_roots(out.a, {same_dir, 2}, true);
  EXPECTF(!same_dir[0].ok, "same-dir hard link must not be adopted (resolved='%.*s')", (int)same_dir[0].resolved.len(),
          same_dir[0].resolved.ptr ? same_dir[0].resolved.ptr : "");
  EXPECT_EQ(same_dir[0].resolved.len(), 0u);
  EXPECT(same_dir[1].ok);

  // Non-directory candidate with st_nlink > 1 (hard link elsewhere) must be rejected for non-exact
  // resolution, then succeed once st_nlink returns to 1.
  REQUIRE(unlink(fs::fs_dup(scratch(), alias)) == 0);
  Str ext_alias = join(other, "ext_alias.txt");
  REQUIRE(::link(fs::fs_dup(scratch(), placed_lower), fs::fs_dup(scratch(), ext_alias)) == 0);
  fs::RootCheck ext_check[1] = {{.path = join(vfat, "README.TXT"), .entry = fwd.placed[0]}};
  fs::lx_check_roots(out.a, {ext_check, 1}, true);
  EXPECTF(!ext_check[0].ok, "st_nlink > 1 non-dir candidate must be rejected (resolved='%.*s')", (int)ext_check[0].resolved.len(),
          ext_check[0].resolved.ptr ? ext_check[0].resolved.ptr : "");
  EXPECT_EQ(ext_check[0].resolved.len(), 0u);

  REQUIRE(unlink(fs::fs_dup(scratch(), ext_alias)) == 0);
  fs::RootCheck single_check[1] = {{.path = join(vfat, "README.TXT"), .entry = fwd.placed[0]}};
  fs::lx_check_roots(out.a, {single_check, 1}, true);
  EXPECT(single_check[0].ok);
  EXPECT_EQ(single_check[0].resolved, Str("readme.txt"));

  // Directories naturally have st_nlink >= 2 and must still resolve, rebase leaves, and undo cleanly.
  Str dir_src = join(src, "FOLDER");
  Str dir_sub = join(dir_src, "sub");
  Str dir_file = join(dir_sub, "leaf.txt");
  REQUIRE(make_dir(dir_src) && make_dir(dir_sub) && write_file(dir_file, "tree-vfat"));
  OpState dir_fwd;
  REQUIRE(run_sync(&dir_fwd, {.kind = fs::OpKind::Move, .sources = {&dir_src, 1}, .target = vfat, .record_move = true}));
  REQUIRE_EQ(dir_fwd.result.error, fs::Error::None);
  EXPECT_EQ(dir_fwd.placed.len, 1u);
  EXPECT_EQ(dir_fwd.placed_leaves.len, 1u);
  if (dir_fwd.placed.len != 1u || dir_fwd.placed_leaves.len != 1u) return;
  EXPECT_EQ(dir_fwd.placed_to[0].str(), join(vfat, "folder"));
  EXPECT_EQ(dir_fwd.placed_leaves[0].root.str(), join(vfat, "folder"));
  EXPECT_EQ(dir_fwd.placed_leaves[0].source.str(), join(join(join(vfat, "folder"), "sub"), "leaf.txt"));

  Array<fs::OpRemaining> dir_pend = to_pending(dir_fwd.placed_leaves);
  Str u_src = dir_fwd.placed_to[0].str();
  Str u_dst = dir_fwd.placed_from[0].str();
  OpState dir_undo;
  REQUIRE(run_sync(&dir_undo, {.kind = fs::OpKind::Move,
                               .sources = {&u_src, 1},
                               .targets = {&u_dst, 1},
                               .expect = dir_fwd.placed.slice(),
                               .pending = dir_pend.slice()}));
  EXPECT_EQ(dir_undo.result.error, fs::Error::None);
  EXPECT_EQ(dir_undo.result.done, 1u);
  String bytes;
  EXPECT(read_file(dir_file, &bytes) && bytes.str() == "tree-vfat");
}
#endif

TEST(fs_undo_journal_folder_cancel_keeps_placed_leaves) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir d("folder-cancel-leaves");
  REQUIRE(d.ok);
  Str src = d.at("src"), dst = d.at("dst");
  Str folder_a = join(src, "folderA");
  Str sub_a = join(folder_a, "sub");
  Str file_a1 = join(folder_a, "a.txt");
  Str file_a2 = join(sub_a, "b.txt");
  Str file_b = join(src, "collidingFileB");
  Str dst_b = join(dst, "collidingFileB");
  REQUIRE(make_dir(src) && make_dir(dst) && make_dir(folder_a) && make_dir(sub_a));
  REQUIRE(write_file(file_a1, "alpha") && write_file(file_a2, "beta"));
  REQUIRE(write_file(file_b, "incoming") && write_file(dst_b, "existing"));

  Str srcs[] = {folder_a, file_b};
  OpState fwd;
  REQUIRE(run_sync(
      &fwd,
      {.kind = fs::OpKind::Move, .sources = {srcs, 2}, .target = dst, .record_move = true, .conflicts = fs::Resolution::Cancel}));
  EXPECT_EQ(fwd.result.error, fs::Error::Cancelled);
  REQUIRE_EQ(fwd.placed.len, 1u);
  EXPECT(fs::fs_same_path(fwd.placed_from[0].str(), folder_a));
  EXPECT(fs::fs_same_path(fwd.placed_to[0].str(), join(dst, "folderA")));
  EXPECTF(fwd.placed_leaves.len == 2u, "expected 2 undo leaves for placed folderA after later cancel, got %u",
          fwd.placed_leaves.len);
  if (fwd.placed_leaves.len != 2u) return;

  Array<fs::OpRemaining> pend = to_pending(fwd.placed_leaves);
  Str undo_src = fwd.placed_to[0].str();
  Str undo_dst = fwd.placed_from[0].str();
  OpState undo;
  REQUIRE(run_sync(&undo, {.kind = fs::OpKind::Move,
                           .sources = {&undo_src, 1},
                           .targets = {&undo_dst, 1},
                           .expect = fwd.placed.slice(),
                           .pending = pend.slice()}));
  EXPECT_EQ(undo.result.error, fs::Error::None);
  EXPECT_EQ(undo.result.done, 1u);
  EXPECT(!exists(join(dst, "folderA")));
  String a1, a2, b_src, b_dst;
  EXPECT(read_file(file_a1, &a1) && a1.str() == "alpha");
  EXPECT(read_file(file_a2, &a2) && a2.str() == "beta");
  EXPECT(read_file(file_b, &b_src) && b_src.str() == "incoming");
  EXPECT(read_file(dst_b, &b_dst) && b_dst.str() == "existing");
}

TEST(fs_restore_checks_presented_target) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"saved", "original", "withdrawn"};
  OwnedOpFolder d("restore-guard", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Str src = d.at("saved"), dst = d.at("original"), aside = d.at("withdrawn");
  REQUIRE(write_file(src, "saved") && write_file(dst, "original"));
  fs::OpOptions undo{.kind = fs::OpKind::Restore, .sources = {&src, 1}, .targets = {&dst, 1}};
  undo.on_conflict = [&](fs::Op* op, const fs::OpConflict&) {
    fs::OsResult r;
    EXPECT(fs::os_rename(dst, aside, false, &r));
    fs::op_resolve(op, fs::Resolution::Replace, false);
  };
  OpState restore;
  REQUIRE(run_sync(&restore, undo));
  EXPECT(restore.result.failed && !restore.result.done && !restore.result.skipped);
  EXPECT(exists(src) && !exists(dst) && exists(aside));
}

TEST(fs_undo_conflict_confirms_only_presented_identities) {
  // Only metadata changes in the callback. No worker, disk operations or platform event loop.
  struct Model {
    fs::Entry source{.size = 7, .modified = 9, .id = 11}, target{.size = 7, .modified = 9, .id = 22};
    u32 calls = 0;
  };
  static Model m;
  auto post = fs::fs_load(&fs::g_fs_test_post);
  fs::test_set_post([](Fn<void()> task) { task(); });
  for (int changed = 0; changed < 4; ++changed) {
    m = {};
    Str src = "source", dst = "target";
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    fs::Entry placed = m.source;
    op.opts.kind = fs::OpKind::Move;
    if (changed != 3) op.opts.expect = {&placed, 1};
    op.opts.on_conflict = [changed](fs::Op* o, const fs::OpConflict&) {
      ++m.calls;
      if (changed == 1) ++m.source.id;
      if (changed == 2) ++m.target.id;
      fs::op_resolve(o, fs::Resolution::Replace);
    };
    constexpr auto read = +[](fs::Op*, Str p, fs::Entry* out, fs::OsResult*, bool, fs::ObjectIdentity* oid) {
      *out = p == "source" ? m.source : m.target;
      if (oid) *oid = {.volume = 1, .object_low = out->id, .valid = out->id != 0};
      return true;
    };
    auto answer = fs::op_conflict<read>(&op, src, dst, placed, m.target);
    bool stale = changed == 1 || changed == 2;
    EXPECT_EQ(m.calls, 1);
    EXPECT_EQ(answer == fs::Resolution::Replace, !stale);
    EXPECT_EQ(op.result.error, stale ? fs::Error::Busy : fs::Error::None);
    arena_destroy(op.arena);
  }
  fs::test_set_post(post);
}

TEST(fs_conflict_replace_checks_volume) {
  // Missing or mismatched device identifiers must never match a known local device.
  fs::ObjectIdentity local_a{.volume = 1, .device = 10, .object_low = 22, .device_kind = fs::ObjectDevice::Local, .valid = true};
  fs::ObjectIdentity local_b{.volume = 1, .device = 20, .object_low = 22, .device_kind = fs::ObjectDevice::Local, .valid = true};
  fs::ObjectIdentity missing_dev{.volume = 1, .device = 0, .object_low = 22, .device_kind = fs::ObjectDevice::None, .valid = true};
  fs::ObjectIdentity remote_a{.volume = 1, .device = 0, .object_low = 22, .device_kind = fs::ObjectDevice::Remote, .valid = true};
  fs::ObjectIdentity bare_dev{.volume = 1, .device = 10, .object_low = 22, .device_kind = fs::ObjectDevice::None, .valid = true};
  EXPECT(fs::same_object_identity(local_a, local_a));
  EXPECT(fs::same_object_identity(remote_a, remote_a));
  EXPECT(!fs::same_object_identity(local_a, local_b));
  EXPECT(!fs::same_object_identity(local_a, missing_dev));
  EXPECT(!fs::same_object_identity(missing_dev, local_a));
  EXPECT(!fs::same_object_identity(bare_dev, missing_dev));
  EXPECT(!fs::same_object_identity(local_a, remote_a));

  // Target switches volume, local device, or device kind while keeping the exact same inode/id,
  // size, and mtime: ordinary Replace must prompt again (not replace); guarded/stale source fails closed.
  struct Model {
    fs::Entry source{.size = 7, .modified = 9, .id = 11}, target{.size = 7, .modified = 9, .id = 22};
    u64 source_vol = 1, target_vol = 1, source_dev = 10, target_dev = 10;
    fs::ObjectDevice source_kind = fs::ObjectDevice::Local, target_kind = fs::ObjectDevice::Local;
    bool target_valid = true;
    u32 calls = 0;
  };
  static Model m;
  auto post = fs::fs_load(&fs::g_fs_test_post);
  fs::test_set_post([](Fn<void()> task) { task(); });
  constexpr auto read = +[](fs::Op*, Str p, fs::Entry* out, fs::OsResult*, bool, fs::ObjectIdentity* oid) {
    bool is_src = p == "source";
    *out = is_src ? m.source : m.target;
    if (oid) {
      *oid = {.volume = is_src ? m.source_vol : m.target_vol,
              .device = is_src ? m.source_dev : m.target_dev,
              .object_low = out->id,
              .device_kind = is_src ? m.source_kind : m.target_kind,
              .valid = out->id != 0 && (is_src || m.target_valid)};
    }
    return true;
  };
  fs::OpKind kinds[] = {fs::OpKind::Move, fs::OpKind::Copy, fs::OpKind::Rename};
  for (fs::OpKind kind : kinds) {
    for (int guarded = 0; guarded < 2; ++guarded) {
      if (guarded && kind == fs::OpKind::Copy) continue;
      // Scenarios: 0=volume switch, 1=local device switch, 2=local->remote switch,
      // 3=failed local device query (invalid oid), 4=source volume switch, 5=unchanged control.
      for (int scenario = 0; scenario < 6; ++scenario) {
        for (int second = 0; second < 2; ++second) {
          bool reprompt = !guarded && scenario <= 3;
          if (!reprompt && second > 0) continue;
          m = {};
          Str src = "source", dst = "target";
          fs::Op op{};
          arena_init(op.arena, 1 << 16);
          fs::Entry placed = m.source;
          op.opts.kind = kind;
          if (guarded) op.opts.expect = {&placed, 1};
          op.opts.on_conflict = [scenario, second](fs::Op* o, const fs::OpConflict&) {
            ++m.calls;
            if (m.calls == 1) {
              if (scenario == 0) m.target_vol = 2;
              if (scenario == 1) m.target_dev = 20;
              if (scenario == 2) m.target_dev = 0, m.target_kind = fs::ObjectDevice::Remote;
              if (scenario == 3) m.target_dev = 0, m.target_kind = fs::ObjectDevice::None, m.target_valid = false;
              if (scenario == 4) m.source_vol = 2;
              fs::op_resolve(o, fs::Resolution::Replace);
            } else {
              fs::op_resolve(o, second == 0 ? fs::Resolution::Skip : fs::Resolution::Replace);
            }
          };
          auto answer = fs::op_conflict<read>(&op, src, dst, placed, m.target);
          if (reprompt) {
            EXPECT_EQ(m.calls, 2u);
            EXPECT_EQ(answer, second == 0 ? fs::Resolution::Skip : fs::Resolution::Replace);
            EXPECT_EQ(op.result.error, fs::Error::None);
          } else {
            bool stale = scenario != 5;
            EXPECT_EQ(m.calls, 1u);
            EXPECT_EQ(answer == fs::Resolution::Replace, !stale);
            EXPECT_EQ(op.result.error, stale ? fs::Error::Busy : fs::Error::None);
          }
          arena_destroy(op.arena);
        }
      }
    }
  }
  fs::test_set_post(post);
  // Real filesystem check: os_stat_identity populates valid volume-qualified identities.
  ArenaScope scope(scratch());
  TempDir dir("oid");
  Str a = dir.at("a.txt"), b = dir.at("b.txt");
  REQUIRE(write_file(a, "a") && write_file(b, "b"));
  fs::Entry ea, eb;
  fs::ObjectIdentity oa1, oa2, ob;
  fs::OsResult r;
  REQUIRE(fs::os_stat_identity(scratch(), a, &ea, &oa1, &r));
  REQUIRE(fs::os_stat_identity(scratch(), a, &ea, &oa2, &r));
  REQUIRE(fs::os_stat_identity(scratch(), b, &eb, &ob, &r));
  EXPECT(oa1.valid && ob.valid && oa1.object_low == ea.id && ob.object_low == eb.id);
  EXPECT(fs::same_object_identity(oa1, oa2));
  EXPECT(!fs::same_object_identity(oa1, ob));
}

TEST(fs_conflict_replace_invalid_oid) {
  // Prompted Replace on a volume where object identity cannot be read (file id 0 or failed local
  // device query) must succeed when metadata is unchanged, reprompt if metadata changes, preserve
  // Replace all across subsequent items, and keep guarded paths (Restore, expect) fail-closed.
  struct Model {
    fs::Entry source{.size = 7, .modified = 9, .id = 0}, target{.size = 7, .modified = 9, .id = 0};
    bool source_valid = false, target_valid = false;
    u32 calls = 0;
  };
  static Model m;
  auto post = fs::fs_load(&fs::g_fs_test_post);
  fs::test_set_post([](Fn<void()> task) { task(); });
  constexpr auto read = +[](fs::Op*, Str p, fs::Entry* out, fs::OsResult*, bool, fs::ObjectIdentity* oid) {
    bool is_src = p == "source";
    *out = is_src ? m.source : m.target;
    if (oid) {
      bool v = is_src ? m.source_valid : m.target_valid;
      *oid = {.volume = 1, .device = v ? 10u : 0u, .object_low = out->id,
              .device_kind = v ? fs::ObjectDevice::Local : fs::ObjectDevice::None, .valid = v};
    }
    return true;
  };
  fs::OpKind kinds[] = {fs::OpKind::Copy, fs::OpKind::Move, fs::OpKind::Rename};
  for (fs::OpKind kind : kinds) {
    // 1. Prompted Replace succeeds when target (and/or source) has id 0 / invalid oid.
    for (int which = 0; which < 3; ++which) {
      m = {};
      m.source_valid = which == 0;
      m.source.id = m.source_valid ? 11 : 0;
      m.target_valid = which == 1;
      m.target.id = m.target_valid ? 22 : (which == 2 ? 22 : 0);  // which==2: nonzero id, failed device query
      fs::Op op{};
      arena_init(op.arena, 1 << 16);
      op.opts.kind = kind;
      op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
        ++m.calls;
        fs::op_resolve(o, fs::Resolution::Replace);
      };
      auto answer = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
      EXPECT_EQ(m.calls, 1u);
      EXPECT_EQ(answer, fs::Resolution::Replace);
      EXPECT_EQ(op.result.failed, 0u);
      EXPECT_EQ(op.result.error, fs::Error::None);
      arena_destroy(op.arena);
    }

    // 2. Replace all over id-0 items: file 1 succeeds and sets op.all; file 2 replaces without prompting.
    {
      m = {};
      fs::Op op{};
      arena_init(op.arena, 1 << 16);
      op.opts.kind = kind;
      op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
        ++m.calls;
        fs::op_resolve(o, fs::Resolution::Replace, true);
      };
      auto a1 = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
      auto a2 = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
      EXPECT_EQ(m.calls, 1u);
      EXPECT_EQ(a1, fs::Resolution::Replace);
      EXPECT_EQ(a2, fs::Resolution::Replace);
      EXPECT_EQ(op.all, fs::Resolution::Replace);
      EXPECT_EQ(op.result.failed, 0u);
      EXPECT_EQ(op.result.error, fs::Error::None);
      arena_destroy(op.arena);
    }

    // 3. Target with id 0 / invalid oid rewritten while dialog is open: reprompts and resets Replace all.
    {
      m = {};
      fs::Op op{};
      arena_init(op.arena, 1 << 16);
      op.opts.kind = kind;
      op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
        ++m.calls;
        if (m.calls == 1) {
          m.target.size = 99;
          fs::op_resolve(o, fs::Resolution::Replace, true);
        } else {
          fs::op_resolve(o, fs::Resolution::Replace);
        }
      };
      auto answer = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
      EXPECT_EQ(m.calls, 2u);
      EXPECT_EQ(answer, fs::Resolution::Replace);
      EXPECT_EQ(op.all, fs::Resolution::Ask);
      EXPECT_EQ(op.result.failed, 0u);
      EXPECT_EQ(op.result.error, fs::Error::None);
      arena_destroy(op.arena);
    }

    // 4. Source with id 0 / invalid oid rewritten while dialog is open: fails closed Busy.
    {
      m = {};
      fs::Op op{};
      arena_init(op.arena, 1 << 16);
      op.opts.kind = kind;
      op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
        ++m.calls;
        m.source.modified = 100;
        fs::op_resolve(o, fs::Resolution::Replace);
      };
      auto answer = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
      EXPECT_EQ(m.calls, 1u);
      EXPECT_EQ(answer, fs::Resolution::Ask);
      EXPECT_EQ(op.result.failed, 1u);
      EXPECT_EQ(op.result.error, fs::Error::Busy);
      arena_destroy(op.arena);
    }
  }

  // 5. Guarded paths (Restore, and Move/Rename with expect) MUST stay fail-closed on invalid oid.
  fs::OpKind guarded_kinds[] = {fs::OpKind::Restore, fs::OpKind::Move, fs::OpKind::Rename};
  for (fs::OpKind kind : guarded_kinds) {
    m = {};
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    fs::Entry expect_entry = m.source;
    op.opts.kind = kind;
    if (kind != fs::OpKind::Restore) op.opts.expect = {&expect_entry, 1};
    op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
      ++m.calls;
      fs::op_resolve(o, fs::Resolution::Replace);
    };
    auto answer = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
    EXPECT_EQ(m.calls, 0u);
    EXPECT_EQ(answer, fs::Resolution::Ask);
    EXPECT_EQ(op.result.failed, 1u);
    EXPECT_EQ(op.result.error, fs::Error::Busy);
    arena_destroy(op.arena);
  }
  fs::test_set_post(post);
}

TEST(fs_conflict_replace_reprompt_cap) {
  // Swapping the Replace target on every answer must cap at 3 dialogs (kMaxReprompts == 2) and
  // fail with Error::Busy rather than looping indefinitely or prompting 9 times.
  struct Model {
    fs::Entry source{.size = 7, .modified = 9, .id = 11}, target{.size = 7, .modified = 9, .id = 22};
    u64 target_vol = 1;
    u32 calls = 0;
  };
  static Model m;
  auto post = fs::fs_load(&fs::g_fs_test_post);
  fs::test_set_post([](Fn<void()> task) { task(); });
  constexpr auto read = +[](fs::Op*, Str p, fs::Entry* out, fs::OsResult*, bool, fs::ObjectIdentity* oid) {
    bool is_src = p == "source";
    *out = is_src ? m.source : m.target;
    if (oid) {
      *oid = {.volume = is_src ? 1u : m.target_vol,
              .device = 10,
              .object_low = out->id,
              .device_kind = fs::ObjectDevice::Local,
              .valid = true};
    }
    return true;
  };
  fs::OpKind kinds[] = {fs::OpKind::Copy, fs::OpKind::Move, fs::OpKind::Rename};
  for (fs::OpKind kind : kinds) {
    m = {};
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    op.opts.kind = kind;
    op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
      ++m.calls;
      ++m.target_vol;
      fs::op_resolve(o, fs::Resolution::Replace, true);
    };
    auto answer = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
    EXPECT_EQ(m.calls, 3u);
    EXPECT_EQ(answer, fs::Resolution::Ask);
    EXPECT_EQ(op.result.failed, 1u);
    EXPECT_EQ(op.result.error, fs::Error::Busy);
    EXPECT_EQ(op.all, fs::Resolution::Replace);
    auto a2 = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
    EXPECT_EQ(m.calls, 3u);
    EXPECT_EQ(a2, fs::Resolution::Replace);
    arena_destroy(op.arena);
  }
  fs::test_set_post(post);
}

TEST(fs_conflict_replace_all_kept_on_busy) {
  // Picking "Replace all" must survive an item failing with Busy so unrelated later items
  // still auto-replace without re-prompting.
  struct Model {
    fs::Entry src1{.size = 7, .modified = 9, .id = 11}, dst1{.size = 7, .modified = 9, .id = 21};
    fs::Entry src2{.size = 5, .modified = 8, .id = 12}, dst2{.size = 5, .modified = 8, .id = 22};
    bool fail_first_read = false;
    u32 calls = 0;
  };
  static Model m;
  auto post = fs::fs_load(&fs::g_fs_test_post);
  fs::test_set_post([](Fn<void()> task) { task(); });
  constexpr auto read = +[](fs::Op*, Str p, fs::Entry* out, fs::OsResult* sr, bool, fs::ObjectIdentity* oid) {
    if (m.fail_first_read) {
      m.fail_first_read = false;
      if (sr) *sr = {.error = fs::Error::Io};
      return false;
    }
    bool first = p == "source1" || p == "target1";
    bool is_src = p == "source1" || p == "source2";
    *out = first ? (is_src ? m.src1 : m.dst1) : (is_src ? m.src2 : m.dst2);
    if (oid) {
      *oid = {.volume = 1, .device = 10, .object_low = out->id, .device_kind = fs::ObjectDevice::Local, .valid = true};
    }
    return true;
  };
  fs::OpKind kinds[] = {fs::OpKind::Copy, fs::OpKind::Move, fs::OpKind::Rename};
  for (fs::OpKind kind : kinds) {
    // 1. Source of item 1 changes after "Replace all": item 1 fails Busy, item 2 replaces with no dialog.
    {
      m = {};
      fs::Op op{};
      arena_init(op.arena, 1 << 16);
      op.opts.kind = kind;
      op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
        ++m.calls;
        m.src1.modified = 100;
        fs::op_resolve(o, fs::Resolution::Replace, true);
      };
      auto a1 = fs::op_conflict<read>(&op, "source1", "target1", m.src1, m.dst1);
      EXPECT_EQ(m.calls, 1u);
      EXPECT_EQ(a1, fs::Resolution::Ask);
      EXPECT_EQ(op.result.failed, 1u);
      EXPECT_EQ(op.result.error, fs::Error::Busy);
      EXPECT_EQ(op.all, fs::Resolution::Replace);

      auto a2 = fs::op_conflict<read>(&op, "source2", "target2", m.src2, m.dst2);
      EXPECT_EQ(m.calls, 1u);
      EXPECT_EQ(a2, fs::Resolution::Replace);
      EXPECT_EQ(op.result.failed, 1u);
      arena_destroy(op.arena);
    }

    // 2. Initial capture fails (!replace_shown) on item 1: item 1 fails Busy, item 2 replaces with no dialog.
    {
      m = {};
      m.fail_first_read = true;
      fs::Op op{};
      arena_init(op.arena, 1 << 16);
      op.opts.kind = kind;
      op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) {
        ++m.calls;
        fs::op_resolve(o, fs::Resolution::Replace, true);
      };
      auto a1 = fs::op_conflict<read>(&op, "source1", "target1", m.src1, m.dst1);
      EXPECT_EQ(m.calls, 1u);
      EXPECT_EQ(a1, fs::Resolution::Ask);
      EXPECT_EQ(op.result.failed, 1u);
      EXPECT_EQ(op.result.error, fs::Error::Busy);
      EXPECT_EQ(op.all, fs::Resolution::Replace);

      auto a2 = fs::op_conflict<read>(&op, "source2", "target2", m.src2, m.dst2);
      EXPECT_EQ(m.calls, 1u);
      EXPECT_EQ(a2, fs::Resolution::Replace);
      EXPECT_EQ(op.result.failed, 1u);
      arena_destroy(op.arena);
    }
  }
  fs::test_set_post(post);

  // 3. End-to-end 2-item Copy: item 1 source changes while its conflict dialog is open and
  // fails Busy; item 2 is replaced automatically with no second dialog.
  PrivateOpLoop loop;
  ArenaScope scope(scratch());
  TempDir d("replace-all-busy");
  REQUIRE(make_dir(d.at("src")) && make_dir(d.at("dst")));
  Str s1 = d.at("src/a.txt"), s2 = d.at("src/b.txt");
  Str t1 = d.at("dst/a.txt"), t2 = d.at("dst/b.txt");
  REQUIRE(write_file(s1, "new-a") && write_file(s2, "new-b"));
  REQUIRE(write_file(t1, "old-a") && write_file(t2, "old-b"));
  Str srcs[] = {s1, s2};
  u32 calls = 0;
  OpState st;
  REQUIRE(run_sync(&st, {.kind = fs::OpKind::Copy,
                         .sources = {srcs, 2},
                         .target = d.at("dst"),
                         .on_conflict = [&](fs::Op* op, const fs::OpConflict&) {
                           ++calls;
                           if (calls == 1) write_file(s1, "new-a-rewritten");
                           fs::op_resolve(op, fs::Resolution::Replace, true);
                         }}));
  EXPECT_EQ(calls, 1u);
  EXPECT_EQ(st.result.done, 1u);
  EXPECT_EQ(st.result.failed, 1u);
  EXPECT_EQ(st.result.error, fs::Error::Busy);
  String b1, b2;
  EXPECT(read_file(t1, &b1) && b1.str() == "old-a");
  EXPECT(read_file(t2, &b2) && b2.str() == "new-b");
  EXPECT(settle());
}

TEST(fs_merge_frame_checks_volume) {
  // Enclosing MergeFrame destination directory swaps to another volume or local device with the
  // exact same inode during a child Skip prompt: merge must stop stale instead of moving siblings.
  struct Model {
    fs::Entry source{.size = 5, .modified = 9, .id = 11}, target{.size = 5, .modified = 9, .id = 22};
    fs::Entry dir{.flags = fs::EntryDir, .modified = 9, .id = 77};
    u64 dir_vol = 1, dir_dev = 10;
    bool dir_valid = true;
  };
  static Model m;
  auto post = fs::fs_load(&fs::g_fs_test_post);
  fs::test_set_post([](Fn<void()> task) { task(); });
  constexpr auto read = +[](fs::Op*, Str p, fs::Entry* out, fs::OsResult*, bool, fs::ObjectIdentity* oid) {
    if (p == "merge-dst") {
      *out = m.dir;
      if (oid)
        *oid = {.volume = m.dir_vol, .device = m.dir_dev, .object_low = m.dir.id,
                .device_kind = fs::ObjectDevice::Local, .valid = m.dir_valid};
      return true;
    }
    *out = p == "source" ? m.source : m.target;
    if (oid) *oid = {.volume = 1, .device = 10, .object_low = out->id, .device_kind = fs::ObjectDevice::Local, .valid = true};
    return true;
  };
  for (int scenario = 0; scenario < 4; ++scenario) {
    m = {};
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    fs::JournalNode journal{};
    journal.done = true;  // source journal already verified; isolate MergeFrame check
    fs::MergeFrame frame{nullptr, "merge-dst",
                         {.volume = 1, .device = 10, .object_low = 77, .device_kind = fs::ObjectDevice::Local, .valid = true}};
    op.journal = &journal;
    op.merge = &frame;
    op.opts.kind = fs::OpKind::Move;
    op.opts.on_conflict = [scenario](fs::Op* o, const fs::OpConflict&) {
      if (scenario == 0) m.dir_vol = 2;       // different volume, same inode 77
      if (scenario == 1) m.dir_dev = 20;      // different local device, same volume + inode 77
      if (scenario == 2) m.dir_valid = false; // unreadable device identity
      fs::op_resolve(o, fs::Resolution::Skip);
    };
    auto answer = fs::op_conflict<read>(&op, "source", "target", m.source, m.target);
    bool stale = scenario < 3;
    EXPECT_EQ(answer, fs::Resolution::Skip);
    EXPECT_EQ(op.stale, stale);
    EXPECT_EQ(op.result.error, stale ? fs::Error::Busy : fs::Error::None);
    arena_destroy(op.arena);
  }
  fs::test_set_post(post);
}

TEST(fs_placed_keeps_zero_id) {
  // Volumes that report file id 0 still record placed entries (so tags and sort choices follow
  // moves/renames), while undo falls back to flags/size/mtime when want.id == 0 and still fails
  // closed when want.id != 0 but now.id reads 0.
  static fs::Entry mock_entry;
  static bool mock_ok;
  constexpr auto read = +[](fs::Op*, Str, fs::Entry* out, fs::OsResult* r, bool, fs::ObjectIdentity* oid) {
    if (!mock_ok) {
      if (r) r->error = fs::Error::NotFound;
      return false;
    }
    *out = mock_entry;
    if (oid) *oid = {.volume = 1, .object_low = mock_entry.id, .valid = mock_entry.id != 0};
    return true;
  };
  for (int mode = 0; mode < 2; ++mode) {
    mock_ok = true;
    mock_entry = {.size = 12, .modified = 99, .id = mode == 0 ? 0u : 42u};
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    fs::Entry expect_entry{.size = 12, .modified = 99, .id = 7};
    Str src = "src/item";
    op.opts.kind = fs::OpKind::Move;
    op.opts.sources = {&src, 1};
    op.opts.expect = {&expect_entry, 1};
    fs::op_placed<read>(&op, src, "dst/item", false);
    EXPECT_EQ(op.completed_sources.len, 1u);
    REQUIRE_EQ(op.placed.len, 1u);
    EXPECT_EQ(op.placed[0].entry.id, mode == 0 ? 0u : 42u);
    EXPECT_EQ(op.placed[0].entry.size, 12u);
    EXPECT_EQ(op.placed[0].entry.modified, 99);
    arena_destroy(op.arena);
  }
  // Gone destination is still omitted from placed.
  {
    mock_ok = false;
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    fs::op_placed<read>(&op, "src/item", "dst/item", false);
    EXPECT_EQ(op.placed.len, 0u);
    arena_destroy(op.arena);
  }
  // Undo (op_expected): want.id == 0 falls back to flags/size/mtime; want.id != 0 still fails
  // closed when now.id reads 0.
  {
    mock_ok = true;
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    fs::Entry want{.size = 12, .modified = 99, .id = 0};
    op.opts.expect = {&want, 1};
    mock_entry = {.size = 12, .modified = 99, .id = 0};
    EXPECT(fs::op_expected<read>(&op, 0, "dst/item"));
    EXPECT_EQ(op.result.failed, 0u);

    mock_entry.size = 13;
    EXPECT(!fs::op_expected<read>(&op, 0, "dst/item"));
    EXPECT_EQ(op.result.error, fs::Error::Busy);

    op.result = {};
    want.id = 42;
    mock_entry = {.size = 12, .modified = 99, .id = 0};
    EXPECT(!fs::op_expected<read>(&op, 0, "dst/item"));
    EXPECT_EQ(op.result.error, fs::Error::Busy);
    arena_destroy(op.arena);
  }
}

#if IW_OS_WINDOWS
TEST(fs_win32_reparse_stamp_uses_substitute_and_flags) {
  // Build synthetic IO_REPARSE_TAG_SYMLINK buffers to verify win_reparse_stamp fingerprints
  // SubstituteName + Flags (including SYMLINK_FLAG_RELATIVE) rather than PrintName.
  auto make_buf = [](const wchar_t* sub, const wchar_t* print, u32 flags, Array<u8>& out) {
    u16 sub_len = (u16)(wcslen(sub) * sizeof(wchar_t));
    u16 print_len = (u16)(wcslen(print) * sizeof(wchar_t));
    u16 sub_off = 0, print_off = sub_len;
    u32 total = 20u + sub_len + print_len;
    out.resize(total);
    memset(out.data, 0, total);
    DWORD tag = IO_REPARSE_TAG_SYMLINK;
    u16 data_len = (u16)(12u + sub_len + print_len);
    memcpy(out.data + 0, &tag, 4);
    memcpy(out.data + 4, &data_len, 2);
    memcpy(out.data + 8, &sub_off, 2);
    memcpy(out.data + 10, &sub_len, 2);
    memcpy(out.data + 12, &print_off, 2);
    memcpy(out.data + 14, &print_len, 2);
    memcpy(out.data + 16, &flags, 4);
    memcpy(out.data + 20 + sub_off, sub, sub_len);
    memcpy(out.data + 20 + print_off, print, print_len);
  };
  Array<u8> a, b, c, d, e;
  make_buf(L"\\??\\C:\\alpha", L"shared", 0, a);
  make_buf(L"\\??\\C:\\beta", L"shared", 0, b);           // same PrintName, different SubstituteName
  make_buf(L"\\??\\C:\\alpha", L"other-display", 0, c);  // same SubstituteName+Flags, different PrintName
  make_buf(L"rel\\target", L"rel\\target", 0, d);        // absolute flag
  make_buf(L"rel\\target", L"rel\\target", 1, e);        // SYMLINK_FLAG_RELATIVE
  u64 sa = 0, sb = 0, sc = 0, sd = 0, se = 0;
  fs::OsResult r{};
  REQUIRE(fs::win_reparse_stamp(a.data, (DWORD)a.len, &sa, &r));
  REQUIRE(fs::win_reparse_stamp(b.data, (DWORD)b.len, &sb, &r));
  REQUIRE(fs::win_reparse_stamp(c.data, (DWORD)c.len, &sc, &r));
  REQUIRE(fs::win_reparse_stamp(d.data, (DWORD)d.len, &sd, &r));
  REQUIRE(fs::win_reparse_stamp(e.data, (DWORD)e.len, &se, &r));
  EXPECT(sa != sb);
  EXPECT_EQ(sa, sc);
  EXPECT(sd != se);
  // Out-of-bounds SubstituteName length must fail with Io.
  u16 bad_len = 512;
  memcpy(a.data + 10, &bad_len, 2);
  r = {};
  EXPECT(!fs::win_reparse_stamp(a.data, (DWORD)a.len, &sa, &r));
  EXPECT_EQ(r.error, fs::Error::Io);
}
#endif

static bool same_file(Str a, Str b) {
  String x, y;
  return read_file(a, &x) && read_file(b, &y) && x.str() == y.str();
}

// src/a.txt, src/sub/b.txt, src/sub/deep/c.bin, src/empty/: 7 items, 105100 bytes.
static void make_tree(Str src) {
  IW_CHECK(make_dir(src));
  IW_CHECK(write_size(join(src, "a.txt"), 100));
  IW_CHECK(make_dir(join(src, "sub")));
  IW_CHECK(write_size(join(join(src, "sub"), "b.txt"), 5000));
  IW_CHECK(make_dir(join(join(src, "sub"), "deep")));
  IW_CHECK(write_size(join(join(join(src, "sub"), "deep"), "c.bin"), 100000));
  IW_CHECK(make_dir(join(src, "empty")));
}

static bool same_tree(Str a, Str b) {
  ArenaScope scope(scratch());
  return same_file(join(a, "a.txt"), join(b, "a.txt")) && same_file(join(join(a, "sub"), "b.txt"), join(join(b, "sub"), "b.txt")) &&
         same_file(join(join(join(a, "sub"), "deep"), "c.bin"), join(join(join(b, "sub"), "deep"), "c.bin")) &&
         stat_of(join(b, "empty")).is_dir();
}

TEST(fs_ops_copy_move) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("copy");
  Str src = dir.at("src");
  make_tree(src);
  REQUIRE(make_dir(dir.at("dst")));
  Str dst = dir.at("dst");
  Str sources[] = {src};

  OpState copy;
  REQUIRE(run_sync(&copy, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = dst, .interval_ms = 0}));
  EXPECT_EQ(copy.result.error, fs::Error::None);
  EXPECT_EQ(copy.result.done, 7);
  EXPECT(same_tree(src, join(dst, "src")));
  EXPECT_EQ(copy.path.str(), join(dst, "src"));
  EXPECT(copy.monotonic);
  EXPECT_EQ(copy.last_bytes, 105100);
  EXPECT_EQ(copy.last_total, 105100);
  EXPECT_EQ(copy.last_items, 7);
  EXPECT(stat_of(join(join(dst, "src"), "a.txt")).modified == stat_of(join(src, "a.txt")).modified);

  // Again: the folder conflicts. Replace merges it; its files conflict one by one (replaced too).
  OpState again;
  REQUIRE(run_sync(&again, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = dst, .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(again.result.error, fs::Error::None);
  EXPECT(same_tree(src, join(dst, "src")));
  // Asked: the answer applies to the rest.
  OpState asked;
  asked.answer = fs::Resolution::Skip;
  asked.answer_all = true;
  REQUIRE(run_sync(&asked, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = dst}));
  EXPECT_EQ(asked.conflicts, 1);
  EXPECT_EQ(asked.result.skipped, 1);
  // Keep both: "src (2)".
  OpState both;
  REQUIRE(run_sync(&both, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = dst, .conflicts = fs::Resolution::KeepBoth}));
  EXPECT_EQ(both.path.str(), join(dst, "src (2)"));
  EXPECT(same_tree(src, join(dst, "src (2)")));

  // A file copied into its own folder: a copy next to it.
  Str a = join(src, "a.txt");
  Str file[] = {a};
  OpState self;
  REQUIRE(run_sync(&self, {.kind = fs::OpKind::Copy, .sources = {file, 1}, .target = src}));
  EXPECT_EQ(self.path.str(), join(src, "a (2).txt"));
  EXPECT(same_file(a, join(src, "a (2).txt")));
  // A folder into itself: refused.
  OpState into;
  REQUIRE(run_sync(&into, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = join(src, "sub")}));
  EXPECT_EQ(into.result.error, fs::Error::Invalid);
  // Missing sources and targets fail, the rest goes on.
  Str two[] = {dir.at("missing"), a};
  OpState partial;
  REQUIRE(run_sync(&partial, {.kind = fs::OpKind::Copy, .sources = {two, 2}, .target = dir.at("dst")}));
  EXPECT(partial.result.error == fs::Error::NotFound && partial.result.failed == 1 && partial.result.done == 1);
  EXPECT(exists(join(dst, "a.txt")));

  // Move on one volume: a rename. The source goes, the tree arrives whole.
  Str moving[] = {join(dst, "src (2)")};
  REQUIRE(make_dir(dir.at("moved")));
  OpState move;
  REQUIRE(run_sync(&move, {.kind = fs::OpKind::Move, .sources = {moving, 1}, .target = dir.at("moved")}));
  EXPECT_EQ(move.result.error, fs::Error::None);
  EXPECT(!exists(moving[0]));
  EXPECT(same_tree(src, join(dir.at("moved"), "src (2)")));
  // Onto an existing folder with Replace: merged entry by entry, the emptied source removed.
  Str back[] = {join(dir.at("moved"), "src (2)")};
  REQUIRE(make_dir(join(dst, "src (2)")));
  REQUIRE(write_file(join(join(dst, "src (2)"), "keep.txt"), "keep"));
  OpState merge;
  REQUIRE(run_sync(&merge, {.kind = fs::OpKind::Move, .sources = {back, 1}, .target = dst, .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(merge.result.error, fs::Error::None);
  EXPECT(!exists(back[0]));
  EXPECT(same_tree(src, join(dst, "src (2)")));
  EXPECT(exists(join(join(dst, "src (2)"), "keep.txt")));
  EXPECT(settle());
}

// Stop the worker at a known boundary until the UI has requested cancellation.
static thread_local fs::Op* cancel_gate_op;
static void await_cancel(fs::Op* op) {
  fs::fs_lock(op->lock);
  while (!fs::fs_load(&op->cancel)) fs::fs_wait(op->cond, op->lock);
  fs::fs_unlock(op->lock);
}

ISOLATED_TEST(fs_ops_cancel) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("cancel");
  Str src = dir.at("many");
  REQUIRE(make_dir(src));
  for (u32 i = 0; i < 300; i++) {
    char name[32];
    snprintf(name, sizeof name, "f%03u.bin", i);
    REQUIRE(write_size(join(src, cstr(name)), 4096));
  }
  REQUIRE(make_dir(dir.at("dst")));
  Str sources[] = {src};
  // Cancelled at the first progress: it stops between files.
  struct ClearHooks {
    ~ClearHooks() {
      fs::fs_store(&fs::g_fs_test_op_hook, (void (*)(u32, Str))nullptr);
      iw_test_op_started = nullptr;
    }
  } hooks;
  // on_done is the last callback. On any early return keep its storage (and the gates) alive
  // until cancellation drains; only the external watchdog can end a genuinely stuck worker.
  struct ScopedOp : OpState {
    ~ScopedOp() {
      if (!op || done) return;
      fs::op_cancel(op);
      while (!done) { pump(); yield(); }
    }
  };
  ScopedOp st;
  st.cancel_on_progress = true;
  iw_test_op_started = [](fs::Op* op) { cancel_gate_op = op; };
  fs::fs_store(&fs::g_fs_test_op_hook, +[](u32 where, Str) {
    if (where == fs::kFsTestCopied) await_cancel(cancel_gate_op);
  });
  run_op(&st, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = dir.at("dst"), .interval_ms = 0});
  REQUIRE(wait_for([&] { return st.done; }));
  fs::fs_store(&fs::g_fs_test_op_hook, (void (*)(u32, Str)) nullptr);
  iw_test_op_started = nullptr;
  EXPECT(st.result.cancelled);
  EXPECT_EQ(st.result.error, fs::Error::Cancelled);
  EXPECT(st.result.done < 301);
  // Cancelled before it starts.
  ScopedOp early;
  iw_test_op_started = await_cancel;
  fs::op_cancel(run_op(&early, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = dir.at("dst")}));
  REQUIRE(wait_for([&] { return early.done; }));
  iw_test_op_started = nullptr;
  EXPECT(early.result.cancelled);
  // A big file: cancelled while it copies, no partial copy stays (or it finished first, whole).
  Str big = dir.at("big.bin");
  REQUIRE(write_size(big, 32 << 20));
  Str bigs[] = {big};
  REQUIRE(make_dir(dir.at("dst2")));
  ScopedOp mid;
  run_op(&mid, {.kind = fs::OpKind::Copy, .sources = {bigs, 1}, .target = dir.at("dst2"), .interval_ms = 0});
  REQUIRE(wait_for([&] { return mid.done || mid.last_bytes > 0; }));
  if (!mid.done) fs::op_cancel(mid.op);  // valid until on_done ran
  REQUIRE(wait_for([&] { return mid.done; }));
  Str copy = join(dir.at("dst2"), "big.bin");
  if (mid.result.cancelled) EXPECT(!exists(copy));
  else EXPECT(stat_of(copy).size == (32u << 20));
  // Waiting on a conflict: the cancel wakes it.
  ScopedOp waiting;
  waiting.answer = fs::Resolution::Ask;  // never answered by the callback below
  REQUIRE(write_file(join(dir.at("dst"), "x.txt"), "old"));
  REQUIRE(write_file(dir.at("x.txt"), "new"));
  Str xs[] = {dir.at("x.txt")};
  run_op(&waiting, {.kind = fs::OpKind::Copy,
                    .sources = {xs, 1},
                    .target = dir.at("dst"),
                    .on_conflict = [s = &waiting](fs::Op*, const fs::OpConflict&) { s->conflicts++; }});
  REQUIRE(wait_for([&] { return waiting.conflicts > 0; }));
  fs::op_cancel(waiting.op);
  REQUIRE(wait_for([&] { return waiting.done; }));
  EXPECT(waiting.result.cancelled);
  String old;
  EXPECT(read_file(join(dir.at("dst"), "x.txt"), &old) && old.str() == "old");
  EXPECT(settle());
}

TEST(fs_ops_rename_create) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename");
  REQUIRE(write_file(dir.at("a.txt"), "a"));
  REQUIRE(write_file(dir.at("c.txt"), "c"));
  Str a[] = {dir.at("a.txt")};
  OpState r1;
  REQUIRE(run_sync(&r1, {.kind = fs::OpKind::Rename, .sources = {a, 1}, .target = "b.txt"}));
  EXPECT(r1.result.error == fs::Error::None && r1.result.done == 1);
  EXPECT_EQ(r1.path.str(), dir.at("b.txt"));
  EXPECT(!exists(dir.at("a.txt")) && exists(dir.at("b.txt")));
  // Onto an existing name: asked (no answer given: skipped), then replaced, then kept both.
  Str b[] = {dir.at("b.txt")};
  OpState r2;
  REQUIRE(run_sync(&r2, {.kind = fs::OpKind::Rename, .sources = {b, 1}, .target = "c.txt"}));
  EXPECT(r2.conflicts == 1 && r2.result.skipped == 1);
  EXPECT(exists(dir.at("b.txt")));
  OpState r3;
  REQUIRE(run_sync(&r3, {.kind = fs::OpKind::Rename, .sources = {b, 1}, .target = "c.txt", .conflicts = fs::Resolution::KeepBoth}));
  EXPECT_EQ(r3.path.str(), dir.at("c (2).txt"));
  Str c2[] = {dir.at("c (2).txt")};
  OpState r4;
  REQUIRE(run_sync(&r4, {.kind = fs::OpKind::Rename, .sources = {c2, 1}, .target = "c.txt", .conflicts = fs::Resolution::Replace}));
  String data;
  EXPECT(read_file(dir.at("c.txt"), &data) && data.str() == "a");
  EXPECT(!exists(dir.at("c (2).txt")));
  // Case only: the same item, no conflict.
  Str c[] = {dir.at("c.txt")};
  OpState r5;
  REQUIRE(run_sync(&r5, {.kind = fs::OpKind::Rename, .sources = {c, 1}, .target = "C.txt"}));
  EXPECT(r5.result.error == fs::Error::None && r5.conflicts == 0);
  {
    DirList d(dir.str());
    EXPECT(d.find("C.txt") != nullptr);
  }
  // Names that cannot be.
  Str big[] = {dir.at("C.txt")};
  OpState bad1, bad2;
  REQUIRE(run_sync(&bad1, {.kind = fs::OpKind::Rename, .sources = {big, 1}, .target = "x/y"}));
  REQUIRE(run_sync(&bad2, {.kind = fs::OpKind::Rename, .sources = {big, 1}, .target = ".."}));
  EXPECT(bad1.result.error == fs::Error::InvalidName && bad2.result.error == fs::Error::InvalidName);

  // New folders: the name, then "(2)" with KeepBoth, skipped by default.
  OpState f1, f2, f3;
  REQUIRE(run_sync(&f1, {.kind = fs::OpKind::CreateFolder, .target = dir.at("New folder")}));
  EXPECT(f1.result.done == 1 && stat_of(dir.at("New folder")).is_dir());
  REQUIRE(run_sync(&f2, {.kind = fs::OpKind::CreateFolder, .target = dir.at("New folder"), .conflicts = fs::Resolution::KeepBoth}));
  EXPECT_EQ(f2.path.str(), dir.at("New folder (2)"));
  EXPECT(stat_of(dir.at("New folder (2)")).is_dir());
  REQUIRE(run_sync(&f3, {.kind = fs::OpKind::CreateFolder, .target = dir.at("New folder"), .conflicts = fs::Resolution::Skip}));
  EXPECT(f3.result.skipped == 1 && f3.result.error == fs::Error::None);
  OpState f4;
  REQUIRE(run_sync(&f4, {.kind = fs::OpKind::CreateFolder, .target = join(dir.at("missing"), "x")}));
  EXPECT_EQ(f4.result.error, fs::Error::NotFound);
  EXPECT(settle());
}

TEST(fs_ops_win32_reserved_names) {
#if !IW_OS_WINDOWS
  test::skip("Windows-only file name rules");
  return;
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("win32-names");
  REQUIRE(write_file(dir.at("d.txt"), "d"));
  const Str refused[] = {
      "report.", "report. .", "report ", "CON", "PRN", "aux.txt", "nul.tar.gz", "con .txt", "Aux",
      "COM0", "COM9", "COM\xC2\xB9", "COM\xC2\xB2", "COM\xC2\xB3",
      "LPT0", "LPT9", "LPT\xC2\xB9", "LPT\xC2\xB2", "LPT\xC2\xB3",
  };
  for (Str name : refused) {
    if (!exists(dir.at("d.txt"))) REQUIRE(write_file(dir.at("d.txt"), "d"));
    Str src[] = {dir.at("d.txt")};
    OpState rn;
    REQUIRE(run_sync(&rn, {.kind = fs::OpKind::Rename, .sources = {src, 1}, .target = name}));
    EXPECTF(rn.result.error == fs::Error::InvalidName, "rename to \"%.*s\" got error=%d done=%u", (int)name.len(), name.ptr,
            (int)rn.result.error, rn.result.done);
    OpState mk;
    REQUIRE(run_sync(&mk, {.kind = fs::OpKind::CreateFolder, .target = dir.at(name)}));
    EXPECTF(mk.result.error == fs::Error::InvalidName, "create folder \"%.*s\" got error=%d done=%u", (int)name.len(),
            name.ptr, (int)mk.result.error, mk.result.done);
  }
  EXPECT(exists(dir.at("d.txt")));

  const Str allowed[] = {"CONSOLE.txt", "con2", "nul_report.txt"};
  REQUIRE(make_dir(dir.at("dirs")));
  for (Str name : allowed) {
    Str src[] = {dir.at("d.txt")};
    OpState rn;
    REQUIRE(run_sync(&rn, {.kind = fs::OpKind::Rename, .sources = {src, 1}, .target = name}));
    EXPECTF(rn.result.error == fs::Error::None && rn.result.done == 1, "rename to \"%.*s\" failed: error=%d",
            (int)name.len(), name.ptr, (int)rn.result.error);
    EXPECT(exists(dir.at(name)));
    Str back[] = {dir.at(name)};
    OpState rb;
    REQUIRE(run_sync(&rb, {.kind = fs::OpKind::Rename, .sources = {back, 1}, .target = "d.txt"}));
    EXPECT(rb.result.error == fs::Error::None && rb.result.done == 1);

    OpState mk;
    REQUIRE(run_sync(&mk, {.kind = fs::OpKind::CreateFolder, .target = join(dir.at("dirs"), name)}));
    EXPECTF(mk.result.error == fs::Error::None && mk.result.done == 1, "create folder \"%.*s\" failed: error=%d",
            (int)name.len(), name.ptr, (int)mk.result.error);
  }
  EXPECT(settle());
#endif
}

TEST(fs_ops_rename_restore_name) {
#if !IW_OS_WINDOWS
  test::skip("Windows-only file name rules");
  return;
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("win32-restore-name");
  REQUIRE(write_file(dir.at("notes.txt"), "n"));
  const Str restored[] = {"aux.txt", "report."};
  for (Str name : restored) {
    Str src[] = {dir.at("notes.txt")};
    OpState blocked;
    REQUIRE(run_sync(&blocked, {.kind = fs::OpKind::Rename, .sources = {src, 1}, .target = name}));
    EXPECTF(blocked.result.error == fs::Error::InvalidName, "without restore_name \"%.*s\" got error=%d",
            (int)name.len(), name.ptr, (int)blocked.result.error);
    OpState mk;
    REQUIRE(run_sync(&mk, {.kind = fs::OpKind::CreateFolder, .target = dir.at(name), .restore_name = true}));
    EXPECTF(mk.result.error == fs::Error::InvalidName, "create folder with restore_name \"%.*s\" got error=%d",
            (int)name.len(), name.ptr, (int)mk.result.error);
    OpState ok;
    REQUIRE(run_sync(&ok, {.kind = fs::OpKind::Rename, .sources = {src, 1}, .target = name, .restore_name = true}));
    EXPECTF(ok.result.error == fs::Error::None && ok.result.done == 1, "with restore_name \"%.*s\" got error=%d done=%u",
            (int)name.len(), name.ptr, (int)ok.result.error, ok.result.done);
    EXPECT(exists(dir.at(name)) && !exists(dir.at("notes.txt")));
    if (exists(dir.at(name))) {
      Str back[] = {dir.at(name)};
      OpState rb;
      REQUIRE(run_sync(&rb, {.kind = fs::OpKind::Rename, .sources = {back, 1}, .target = "notes.txt"}));
      EXPECT(rb.result.error == fs::Error::None && rb.result.done == 1);
    }
  }
  const Str bad[] = {"a\\b", "a/b", "", ".", ".."};
  for (Str name : bad) {
    Str src[] = {dir.at("notes.txt")};
    OpState rn;
    REQUIRE(run_sync(&rn, {.kind = fs::OpKind::Rename, .sources = {src, 1}, .target = name, .restore_name = true}));
    EXPECTF(rn.result.error == fs::Error::InvalidName, "bad restore_name \"%.*s\" got error=%d done=%u",
            (int)name.len(), name.ptr, (int)rn.result.error, rn.result.done);
  }
  EXPECT(exists(dir.at("notes.txt")));
  EXPECT(settle());
#endif
}

TEST(fs_ops_valid_name) {
  const Str ok[] = {"notes.txt", "a", "console.txt", "aux1.txt", "com10.txt", ".gitignore", "a.b.c"};
  for (Str name : ok) EXPECTF(fs::valid_name(name), "expected valid: \"%.*s\"", (int)name.len(), name.ptr);

  const Str bad[] = {"", ".", "..", "a/b", Str("a\0b", 3)};
  for (Str name : bad) EXPECTF(!fs::valid_name(name), "expected invalid: len=%zu", name.len());

#if IW_OS_WINDOWS
  const Str win_bad[] = {"a\\b", "report.", "report ", "...", "CON", "con", "PRN", "aux.txt", "nul.tar.gz",
                         "COM0", "COM9", "LPT1.txt", "aux .txt", "com\xC2\xB9", "lpt\xC2\xB2.txt", "COM\xC2\xB3"};
  for (Str name : win_bad) EXPECTF(!fs::valid_name(name), "expected invalid on Windows: \"%.*s\"", (int)name.len(), name.ptr);
#else
  EXPECT(fs::valid_name("report."));
  EXPECT(fs::valid_name("CON"));
  EXPECT(fs::valid_name("aux.txt"));
#endif
}

// A folder renamed right after a watch below it stopped, while the watcher thread is busy (#380):
// Windows refuses to rename a folder while something below it is open, and the stopped watch keeps
// its folder open until the watcher thread gets to the stop, so the rename waits for that. The
// watcher thread is held on a change of the watched folder (queued before the stop) until then.
TEST(fs_ops_rename_waits_for_stopped_watch) {
#if !IW_OS_WINDOWS
  test::skip("only Windows refuses to rename a folder while something below it is open");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-unwatched");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Drafts/Art")));
  ChangeLog log;
  fs::Watch* w = start_watch(&log, dir.at("Drafts/Art"));
  REQUIRE(watch_ready(w));
  fs::fs_test_watch_hold(true);
  bool changed = write_file(dir.at("Drafts/Art/x.txt"), "x");  // completes the pending read
  fs::unwatch(w);
  iw_test_op_waits_for_watch = [] { fs::fs_test_watch_hold(false); };
  Str drafts[] = {dir.at("Drafts")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {drafts, 1}, .target = "Archive"});
  iw_test_op_waits_for_watch = nullptr;
  fs::fs_test_watch_hold(false);
  REQUIRE(wait_for([&] { return st.done; }));  // on_done has run before st goes
  REQUIRE(changed && finished);
  Str why = fs::error_text(st.result.error);
  EXPECTF(st.result.error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
  EXPECT(exists(dir.at("Archive/Art")) && !exists(dir.at("Drafts")));
  EXPECT(settle());
#endif
}

#if IW_OS_WINDOWS
// Parks the next listing until released: after a read, its folder still open (or at another gate:
// &iw_test_next_done, its folder read and closed, its end not posted yet).
struct HeldListing {
  static inline fs::FsMutex lock;
  static inline fs::FsCond cond;
  static inline test::ThreadFlag entered;
  static inline bool released;
  static inline IwTestListGate* gate;
  explicit HeldListing(IwTestListGate* at = &iw_test_next_read) {
    entered = false;
    released = false;
    gate = at;
    fs::fs_store(gate, +[] {
      fs::fs_lock(lock);
      entered = true;
      while (!released) fs::fs_wait(cond, lock);
      fs::fs_unlock(lock);
    });
  }
  static void release() {
    fs::fs_store(gate, IwTestListGate{});
    fs::fs_lock(lock);
    released = true;
    fs::fs_wake_all(cond);
    fs::fs_unlock(lock);
  }
  ~HeldListing() { release(); }
};

// Lists path and closes the listing while HeldListing parks its worker with the folder open (a view
// closed while its folder is still being read). false: the worker finished without parking.
static bool held_listing(Str path) {
  bool done = false;
  fs::Listing* l = fs::list({.path = path, .on_done = [&done](fs::Listing*, const fs::ListResult&) { done = true; }});
  bool parked = wait_for([&] { return (bool)HeldListing::entered || done; }) && HeldListing::entered;
  fs::list_close(l);
  return parked;
}

// Notes when an operation's worker posts to the UI thread: without on_progress, only its on_done.
// A test can then let UI tasks queue up behind that on_done before it runs any of them.
struct OpDonePosted {
  static inline u32 worker;   // atomic: the operation's thread (iw_test_op_started)
  static inline bool posted;  // atomic
  decltype(fs::g_fs_test_post) post = fs::fs_load(&fs::g_fs_test_post);
  OpDonePosted() {
    fs::fs_store(&worker, 0u);
    fs::fs_store(&posted, false);
    iw_test_op_started = [](fs::Op*) { fs::fs_store(&worker, (u32)GetCurrentThreadId()); };
    fs::test_set_post([](Fn<void()> task) {
      queue_post(task);
      if ((u32)GetCurrentThreadId() == fs::fs_load(&worker)) fs::fs_store(&posted, true);
    });
  }
  // Waits without running UI tasks.
  static bool wait() {
    for (u64 end = time_ns() + test::kWatchdogNs; !fs::fs_load(&posted); yield())
      if (time_ns() > end) return false;
    return true;
  }
  ~OpDonePosted() {
    iw_test_op_started = nullptr;
    fs::test_set_post(post);
  }
};
#endif

// A folder renamed while our own watches have it or a folder below it open (#384): Windows refuses
// to rename a folder while something below it is open. The rename pauses the watches and starts
// them again where the folders went: they report their new place, then the changes there.
TEST(fs_ops_rename_moves_watches_below) {
#if !IW_OS_WINDOWS
  test::skip("only Windows refuses to rename a folder while something below it is open");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-watched");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Drafts/Art")));
  ChangeLog art_log, drafts_log;
  fs::Watch* art = start_watch(&art_log, join(dir.at("Drafts"), "Art"));
  fs::Watch* drafts = start_watch(&drafts_log, dir.at("Drafts"));
  REQUIRE(watch_ready(art) && watch_ready(drafts));
  Str sources[] = {dir.at("Drafts")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = "Sketches"});
  Str why = fs::error_text(st.result.error);
  EXPECTF(st.result.error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
  if (finished && st.result.error == fs::Error::None) {
    Str sketches = dir.at("Sketches"), sketches_art = join(sketches, "Art");
    // Both have reported their new place by the rename's on_done, without more pumping.
    EXPECT(art_log.find(0, fs::ChangeKind::Moved, sketches_art) >= 0);
    EXPECT(drafts_log.find(0, fs::ChangeKind::Moved, sketches) >= 0);
    EXPECT_EQ(art->path.str(), sketches_art);
    EXPECT_EQ(drafts->path.str(), sketches);
    u32 art_mark = art_log.recs.len, drafts_mark = drafts_log.recs.len;
    REQUIRE(write_file(join(sketches_art, "new.txt"), "x") && write_file(join(sketches, "new.txt"), "x"));
    EXPECT(wait_for([&] {
      return art_log.find(art_mark, fs::ChangeKind::Added, "new.txt") >= 0 &&
             drafts_log.find(drafts_mark, fs::ChangeKind::Added, "new.txt") >= 0;
    }));
  }
  fs::unwatch(art);
  fs::unwatch(drafts);
  REQUIRE(finished);
  EXPECT(settle());
#endif
}

// The same through a junction: the watch sees the folder below by another path, and the rename
// pauses it too (the paths differ, the folders are the same).
TEST(fs_ops_rename_moves_watch_through_junction) {
#if !IW_OS_WINDOWS
  test::skip("only Windows refuses to rename a folder while something below it is open");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-junction");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Drafts/Art")));
  if (!make_junction(dir.at("Link"), dir.at("Drafts"))) return test::skip("no junctions here");
  ChangeLog log;
  fs::Watch* w = start_watch(&log, join(dir.at("Link"), "Art"));
  REQUIRE(watch_ready(w));
  Str sources[] = {dir.at("Drafts")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = "Sketches"});
  Str why = fs::error_text(st.result.error);
  EXPECTF(st.result.error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
  if (finished && st.result.error == fs::Error::None) {
    Str moved = join(dir.at("Sketches"), "Art");
    EXPECT(wait_for([&] { return log.find_name(0, moved) >= 0; }));
    u32 mark = log.recs.len;
    REQUIRE(write_file(join(moved, "new.txt"), "x"));
    EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Added, "new.txt") >= 0; }));
  }
  fs::unwatch(w);
  REQUIRE(finished);
  EXPECT(settle());
#endif
}

#if IW_OS_WINDOWS
// Makes copy look like original on a mounted copy of its disk (a sector clone, a shadow copy): the
// same volume serial number and file id, on a device of its own.
struct MountedCopy {
  static inline FILE_ID_INFO original, copy;
  bool ready = false;
  static bool real_id(HANDLE h, FILE_ID_INFO* id) { return GetFileInformationByHandleEx(h, FileIdInfo, id, sizeof *id); }
  static bool is_copy(const FILE_ID_INFO& id) {
    return id.VolumeSerialNumber == copy.VolumeSerialNumber && memcmp(&id.FileId, &copy.FileId, sizeof id.FileId) == 0;
  }
  MountedCopy(Str original_path, Str copy_path) {
    HANDLE a = fs::win_open_item(original_path, false), b = fs::win_open_item(copy_path, false);
    ready = a != INVALID_HANDLE_VALUE && b != INVALID_HANDLE_VALUE && real_id(a, &original) && real_id(b, &copy);
    if (a != INVALID_HANDLE_VALUE) CloseHandle(a);
    if (b != INVALID_HANDLE_VALUE) CloseHandle(b);
    if (!ready) return;
    fs::fs_store(&iw_test_file_id, +[](void*, void* id) {
      if (is_copy(*(FILE_ID_INFO*)id)) *(FILE_ID_INFO*)id = original;
    });
    fs::fs_store(&iw_test_volume_device, +[](void* h, wchar_t* device, unsigned long long cap) {
      static const wchar_t name[] = L"\\Device\\IwTestCopy";
      FILE_ID_INFO id;
      if (real_id(h, &id) && is_copy(id) && cap >= IW_COUNT(name)) memcpy(device, name, sizeof name);
    });
  }
  ~MountedCopy() {
    fs::fs_store(&iw_test_file_id, decltype(iw_test_file_id){});
    fs::fs_store(&iw_test_volume_device, decltype(iw_test_volume_device){});
  }
};
#endif

// A folder with the ids of the one renamed, on another device (on a mounted copy of the disk): a
// watch there stays where it is.
TEST(fs_ops_rename_leaves_watch_on_mounted_copy) {
#if !IW_OS_WINDOWS
  test::skip("only Windows pauses watches for a rename");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-copy");
  REQUIRE(make_dir(dir.at("Projects")) && make_dir(dir.at("Mirror")));
  MountedCopy copy(dir.at("Projects"), dir.at("Mirror"));
  REQUIRE(copy.ready);
  ChangeLog log;
  fs::Watch* w = start_watch(&log, dir.at("Mirror"));
  REQUIRE(watch_ready(w));
  Str sources[] = {dir.at("Projects")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = "Projects.old"});
  Str why = fs::error_text(st.result.error);
  EXPECTF(st.result.error == fs::Error::None, "renaming Projects: %.*s", (int)why.len(), why.ptr);
  EXPECT_EQ(w->path.str(), dir.at("Mirror"));
  EXPECT_EQ(log.count(fs::ChangeKind::Moved), 0u);
  if (w->path.str() == dir.at("Mirror")) {
    u32 mark = log.recs.len;
    REQUIRE(write_file(dir.at("Mirror/new.txt"), "x"));
    EXPECT(wait_for([&] { return log.find(mark, fs::ChangeKind::Added, "new.txt") >= 0; }));
  }
  fs::unwatch(w);
  REQUIRE(finished);
  EXPECT(settle());
#endif
}

// A rename that fails (a folder has the name) starts the paused watches again on their old paths.
TEST(fs_ops_failed_rename_restarts_watches) {
#if !IW_OS_WINDOWS
  test::skip("only Windows pauses watches for a rename");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-taken");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Drafts/Art")) && make_dir(dir.at("Sketches")));
  REQUIRE(write_file(dir.at("Sketches/keep.txt"), "x"));
  Str drafts_art = join(dir.at("Drafts"), "Art");
  ChangeLog log;
  fs::Watch* w = start_watch(&log, drafts_art);
  REQUIRE(watch_ready(w));
  Str sources[] = {dir.at("Drafts")};
  OpState st;
  st.answer = fs::Resolution::Replace;  // a folder never replaces a folder: Exists
  u32 rescans = log.rescans;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = "Sketches"});
  EXPECT_EQ(st.result.error, fs::Error::Exists);
  EXPECT_EQ(w->path.str(), drafts_art);
  EXPECT(log.rescans > rescans);  // what changed while it was paused went unseen: list it again
  u32 mark = log.recs.len;
  bool wrote = write_file(join(drafts_art, "new.txt"), "x");
  EXPECT(wrote && wait_for([&] { return log.find(mark, fs::ChangeKind::Added, "new.txt") >= 0; }));
  EXPECT(!log.gone);
  fs::unwatch(w);
  REQUIRE(finished);
  EXPECT(settle());
#endif
}

// A listing still reading a folder below (its view closed meanwhile): the rename waits for it to
// let go of the folder.
TEST(fs_ops_rename_waits_for_listing_below) {
#if !IW_OS_WINDOWS
  test::skip("only Windows refuses to rename a folder while something below it is open");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-listed");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Drafts/Art")) && write_file(dir.at("Drafts/Art/a.txt"), "x"));
  HeldListing held;
  REQUIRE(held_listing(join(dir.at("Drafts"), "Art")));
  iw_test_op_waits_for_watch = [] { HeldListing::release(); };
  Str sources[] = {dir.at("Drafts")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = "Sketches"});
  iw_test_op_waits_for_watch = nullptr;
  HeldListing::release();
  REQUIRE(finished);
  Str why = fs::error_text(st.result.error);
  EXPECTF(st.result.error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
  EXPECT(exists(dir.at("Sketches/Art")) && !exists(dir.at("Drafts")));
  EXPECT(settle());
#endif
}

// A listing that never lets go (a slow share): after a bounded wait (100 ms here, 2 s in the
// library) the rename runs anyway and fails, saying a folder in it is open, instead of hanging.
TEST(fs_ops_rename_listing_below_never_lets_go) {
#if !IW_OS_WINDOWS
  test::skip("only Windows refuses to rename a folder while something below it is open");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-held");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Drafts/Art")) && write_file(dir.at("Drafts/Art/a.txt"), "x"));
  HeldListing held;
  REQUIRE(held_listing(join(dir.at("Drafts"), "Art")));
  IwTestOpWaitBound bound(100'000'000);
  Str sources[] = {dir.at("Drafts")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = "Sketches"});
  HeldListing::release();
  REQUIRE(finished);
  EXPECT_EQ(bound.ran_out().listings, 1u);
  EXPECT_EQ(fs::error_text(st.result.error), "a file or folder in it is open in another program");
  EXPECT(exists(dir.at("Drafts/Art")) && !exists(dir.at("Sketches")));
  EXPECT(settle());
#endif
}

// A folder renamed while a listing below it, its watch on, is about to end: the listing's on_done,
// then its watch's Moved, then the rename's on_done, even when the UI thread runs none of them until
// all are queued. The rename waits for the listing's end to be on its way (not only for its folder to
// close), and that end hands over the Moved its watch kept meanwhile at once.
TEST(fs_ops_rename_orders_listing_end_moved_done) {
#if !IW_OS_WINDOWS
  test::skip("only Windows pauses watches for a rename");
#else
  PrivateOpLoop private_loop;
  ArenaScope scope(scratch());
  TempDir dir("rename-order");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Drafts/Art")) && write_file(dir.at("Drafts/Art/a.txt"), "x"));
  Str moved = join(dir.at("Sketches"), "Art");
  String order;  // L: the listing's on_done, M: its watch's Moved, O: the rename's on_done
  HeldListing held(&iw_test_next_done);
  fs::Listing* l = fs::list({.path = join(dir.at("Drafts"), "Art"),
                             .watch = true,
                             .on_done = [&order](fs::Listing*, const fs::ListResult&) { order.append('L'); },
                             .on_change =
                                 [&order, moved](fs::Listing*, Slice<const fs::Change> cs) {
                                   for (const fs::Change& c : cs)
                                     if (c.kind == fs::ChangeKind::Moved && c.entry.name() == moved) order.append('M');
                                 }});
  REQUIRE(wait_for([] { return (bool)HeldListing::entered; }));
  OpDonePosted posts;
  iw_test_op_waits_for_watch = [] { HeldListing::release(); };
  Str sources[] = {dir.at("Drafts")};
  fs::Error error = fs::Error::Io;
  fs::op_start({.kind = fs::OpKind::Rename,
                .sources = {sources, 1},
                .target = "Sketches",
                .on_done = [&order, &error](fs::Op*, const fs::OpResult& r) {
                  order.append('O');
                  error = r.error;
                }});
  bool queued = OpDonePosted::wait();
  iw_test_op_waits_for_watch = nullptr;
  HeldListing::release();
  REQUIRE(queued);
  REQUIRE(wait_for([&] { return order.len() >= 3; }));
  EXPECT_EQ(order.str(), "LMO");
  Str why = fs::error_text(error);
  EXPECTF(error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
  fs::list_close(l);
#endif
}

#if IW_OS_WINDOWS
// Folders named Share pass for folders on a network share where they are opened (iw_test_remote),
// and lookups by identity of the folders of watches and listings are counted (iw_test_pause_lookup).
struct FakeShare {
  static inline u32 lookups;  // atomic: operations and the watcher thread count
  FakeShare() {
    fs::fs_store(&lookups, 0u);
    fs::fs_store(
        &iw_test_remote, +[](const char* path, unsigned long long len, bool* remote) {
          if (fs::path_name(Str(path, (usize)len)) == "Share") *remote = true;
        });
    fs::fs_store(
        &iw_test_pause_lookup, +[](const char*, unsigned long long) { __atomic_add_fetch(&lookups, 1u, __ATOMIC_SEQ_CST); });
  }
  ~FakeShare() {
    fs::fs_store(&iw_test_remote, decltype(iw_test_remote){});
    fs::fs_store(&iw_test_pause_lookup, decltype(iw_test_pause_lookup){});
  }
};
#endif

// A listing still reading a folder on a network share, its watch on (a tab stuck on a server that
// hangs): a rename of a folder elsewhere looks up neither (a lookup would wait for the server) and
// goes on.
TEST(fs_ops_rename_skips_listing_on_share) {
#if !IW_OS_WINDOWS
  test::skip("only Windows pauses watches and waits for listings for a rename");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-share");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Share")) && write_file(dir.at("Share/a.txt"), "x"));
  FakeShare share;
  HeldListing held;
  bool done = false;
  fs::Listing* l = fs::list(
      {.path = dir.at("Share"), .watch = true, .on_done = [&done](fs::Listing*, const fs::ListResult&) { done = true; }});
  REQUIRE(wait_for([&] { return (bool)HeldListing::entered || done; }) && HeldListing::entered);
  Str sources[] = {dir.at("Drafts")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = "Sketches"});
  HeldListing::release();
  REQUIRE(finished);
  Str why = fs::error_text(st.result.error);
  EXPECTF(st.result.error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
  EXPECT_EQ(fs::fs_load(&FakeShare::lookups), 0u);
  EXPECT(wait_for([&] { return done; }));
  fs::list_close(l);
  EXPECT(settle());
#endif
}

// A listing reading a folder below through a junction removed since (its folder stays open): the
// rename finds it by the identity of the folder it has open, not by opening its path again (a path
// may lead to a share that hangs), and waits for it.
TEST(fs_ops_rename_waits_for_listing_through_removed_junction) {
#if !IW_OS_WINDOWS
  test::skip("only Windows refuses to rename a folder while something below it is open");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("rename-listed-link");
  REQUIRE(make_dir(dir.at("Drafts")) && make_dir(dir.at("Drafts/Art")) && write_file(dir.at("Drafts/Art/a.txt"), "x"));
  if (!make_junction(dir.at("Link"), dir.at("Drafts"))) return test::skip("no junctions here");
  HeldListing held;
  REQUIRE(held_listing(join(dir.at("Link"), "Art")));
  REQUIRE(RemoveDirectoryW(fs::win_path(scratch(), dir.at("Link"))));
  iw_test_op_waits_for_watch = [] { HeldListing::release(); };
  Str sources[] = {dir.at("Drafts")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {sources, 1}, .target = "Sketches"});
  iw_test_op_waits_for_watch = nullptr;
  HeldListing::release();
  REQUIRE(finished);
  Str why = fs::error_text(st.result.error);
  EXPECTF(st.result.error == fs::Error::None, "renaming Drafts: %.*s", (int)why.len(), why.ptr);
  EXPECT(exists(dir.at("Sketches/Art")) && !exists(dir.at("Drafts")));
  EXPECT(settle());
#endif
}

TEST(fs_ops_delete) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("delete");
  Str tree = dir.at("tree");
  make_tree(tree);
  // What a link inside the tree points to must survive the tree's deletion.
  REQUIRE(make_dir(dir.at("keep")));
  REQUIRE(write_file(join(dir.at("keep"), "keep.txt"), "keep"));
#if IW_OS_WINDOWS
  REQUIRE(make_junction(join(tree, "junction"), dir.at("keep")));
  REQUIRE(write_file(join(tree, "readonly.txt"), "r"));
  set_attrs(join(tree, "readonly.txt"), FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_HIDDEN);
#endif
  bool linked = make_symlink(join(tree, "link"), dir.at("keep"), true);
  Str sources[] = {tree};
  OpState del;
  REQUIRE(run_sync(&del, {.kind = fs::OpKind::Delete, .sources = {sources, 1}, .interval_ms = 0}));
  EXPECT_EQ(del.result.error, fs::Error::None);
  EXPECT(!exists(tree));
  EXPECT(exists(join(dir.at("keep"), "keep.txt")));
  EXPECT(del.result.done >= 7);
  EXPECT(del.last_items == del.result.done);
  (void)linked;
  // Roots and missing items are refused.
#if IW_OS_WINDOWS
  Str roots[] = {"C:\\", dir.at("missing")};
#else
  Str roots[] = {"/", dir.at("missing")};
#endif
  OpState refused;
  REQUIRE(run_sync(&refused, {.kind = fs::OpKind::Delete, .sources = {roots, 2}}));
  EXPECT(refused.result.error == fs::Error::Invalid && refused.result.failed == 2);
  EXPECT(settle());
}

TEST(fs_ops_trash_restore) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("trash");
  Str file = dir.at("iw-fs-trash-test.txt");
  REQUIRE(write_file(file, "trash me"));
  REQUIRE(make_dir(dir.at("folder")));
  REQUIRE(write_file(join(dir.at("folder"), "inner.txt"), "inner"));
  Str sources[] = {file, dir.at("folder")};
  OpState trash;
  REQUIRE(run_sync(&trash, {.kind = fs::OpKind::Trash, .sources = {sources, 2}}));
  if (trash.result.error == fs::Error::Unsupported) {
    return test::skip("no trash support on this volume");
  }
  EXPECT_EQ(trash.result.error, fs::Error::None);
  EXPECT_EQ(trash.result.done, 2);
  REQUIRE_EQ(trash.trashed.len, 2);
  EXPECT(!exists(file) && !exists(dir.at("folder")));
  REQUIRE(trash.trashed[0].len() && trash.trashed[1].len());
  if (test::verbose()) printf("  trashed to %s\n", trash.trashed[0].c_str());
  EXPECT(exists(trash.trashed[0].str()));
  // And back.
  Str from[] = {trash.trashed[0].str(), trash.trashed[1].str()};
  OpState restore;
  REQUIRE(run_sync(&restore, {.kind = fs::OpKind::Restore, .sources = {from, 2}, .targets = {sources, 2}}));
  EXPECT_EQ(restore.result.error, fs::Error::None);
  String data;
  EXPECT(read_file(file, &data) && data.str() == "trash me");
  EXPECT(read_file(join(dir.at("folder"), "inner.txt"), &data) && data.str() == "inner");
  EXPECT(!exists(trash.trashed[0].str()));
  EXPECT(settle());
}

// Where each item went (placed), exactly, also when KeepBoth renamed one and another was skipped;
// a move with a destination per item; and expect: what changed since it was placed is left alone.
TEST(fs_ops_placed_and_expect) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("placed");
  Str x = dir.at("x"), dst = dir.at("dst"), y = dir.at("y");
  REQUIRE(make_dir(x) && make_dir(dst) && make_dir(y));
  REQUIRE(write_file(join(dst, "a.txt"), "a") && write_file(join(x, "b.txt"), "b"));
  REQUIRE(write_file(join(x, "c.txt"), "c") && write_file(join(dst, "c.txt"), "old c") && write_file(join(x, "d.txt"), "d"));

  // A paste of dst/a.txt (into its own folder) and x/b.txt: "a (2).txt" and "b.txt". The last
  // path alone (b.txt) does not say where a.txt went.
  Str mixed[] = {join(dst, "a.txt"), join(x, "b.txt")};
  OpState copy;
  REQUIRE(run_sync(&copy, {.kind = fs::OpKind::Copy, .sources = {mixed, 2}, .target = dst, .conflicts = fs::Resolution::KeepBoth}));
  EXPECT_EQ(copy.result.error, fs::Error::None);
  REQUIRE_EQ(copy.placed_to.len, 2);
  EXPECT_EQ(copy.placed_from[0].str(), mixed[0]);
  EXPECT_EQ(copy.placed_to[0].str(), join(dst, "a (2).txt"));
  EXPECT_EQ(copy.placed_to[1].str(), join(dst, "b.txt"));
  EXPECT(!copy.placed_existing[0] && !copy.placed_existing[1]);
  EXPECT_EQ(copy.placed[1].size, 1);
  EXPECT(copy.placed[1].id != 0 && copy.placed[1].name_ptr == nullptr);

  // A skipped item is not placed; the one after it is.
  Str two[] = {join(x, "c.txt"), join(x, "d.txt")};
  OpState skip;
  REQUIRE(run_sync(&skip, {.kind = fs::OpKind::Copy, .sources = {two, 2}, .target = dst, .conflicts = fs::Resolution::Skip}));
  EXPECT_EQ(skip.result.skipped, 1);
  REQUIRE_EQ(skip.placed_to.len, 1);
  EXPECT_EQ(skip.placed_to[0].str(), join(dst, "d.txt"));
  // Replace: placed over what was there.
  Str c[] = {join(x, "c.txt")};
  OpState over;
  REQUIRE(run_sync(&over, {.kind = fs::OpKind::Copy, .sources = {c, 1}, .target = dst, .conflicts = fs::Resolution::Replace}));
  REQUIRE_EQ(over.placed_to.len, 1);
  EXPECT(over.placed_existing[0]);

  // Move, each to its own destination (back where they came from: an undo), as they were placed.
  Str back_from[] = {copy.placed_to[0].str(), copy.placed_to[1].str()};
  Str back_to[] = {join(y, "a.txt"), join(x, "b moved.txt")};
  fs::Entry as_placed[] = {copy.placed[0], copy.placed[1]};
  OpState back;
  REQUIRE(run_sync(&back, {.kind = fs::OpKind::Move, .sources = {back_from, 2}, .targets = {back_to, 2}, .expect = {as_placed, 2}}));
  EXPECT_EQ(back.result.error, fs::Error::None);
  EXPECT_EQ(back.result.done, 2);
  EXPECT(exists(back_to[0]) && exists(back_to[1]) && !exists(back_from[0]) && !exists(back_from[1]));
  REQUIRE_EQ(back.placed_to.len, 2);
  EXPECT_EQ(back.placed_to[1].str(), back_to[1]);

  // Changed since: a file written again, a folder that got an entry. Neither moves; the one still
  // as it was does.
  REQUIRE(make_dir(join(x, "folder")));
  Str folder[] = {join(x, "folder"), join(x, "d.txt")};
  OpState fc;
  REQUIRE(run_sync(&fc, {.kind = fs::OpKind::Copy, .sources = {folder, 2}, .target = y}));
  REQUIRE_EQ(fc.placed_to.len, 2);
  REQUIRE(write_file(join(fc.placed_to[0].str(), "new.txt"), "new"));
  Str moved_file = back_to[0];
  REQUIRE(write_file(moved_file, "written again"));
  Str changed[] = {fc.placed_to[0].str(), moved_file, fc.placed_to[1].str()};
  Str targets[] = {join(dst, "folder"), join(dst, "a again.txt"), join(dst, "d again.txt")};
  fs::Entry was[] = {fc.placed[0], back.placed[0], fc.placed[1]};
  OpState kept;
  REQUIRE(run_sync(&kept, {.kind = fs::OpKind::Move, .sources = {changed, 3}, .targets = {targets, 3}, .expect = {was, 3}}));
  EXPECT_EQ(kept.result.error, fs::Error::Busy);
  EXPECT_EQ(kept.result.failed, 2);
  String text;
  EXPECT(exists(join(changed[0], "new.txt")) && read_file(moved_file, &text) && text.str() == "written again");
  EXPECT(!exists(changed[2]) && exists(targets[2]));
  // Another item under the name (deleted and made again): not the one placed.
  fs::OsResult rr;
  REQUIRE(fs::os_remove(targets[2], stat_of(targets[2]), &rr) && write_file(targets[2], "d"));
  Str same_name[] = {targets[2]};
  fs::Entry d_was[] = {kept.placed[0]};
  OpState renamed;
  REQUIRE(run_sync(&renamed, {.kind = fs::OpKind::Rename, .sources = {same_name, 1}, .target = "d renamed.txt", .expect = {d_was, 1}}));
  EXPECT_EQ(renamed.result.error, fs::Error::Busy);
  EXPECT(exists(targets[2]));

  // Trash: the changed folder stays, the unchanged file goes; trashed stays in source order.
  Str trash[] = {changed[0], fc.placed_from[1].str()};
  fs::Entry d_entry = stat_of(trash[1]);
  d_entry.name_ptr = nullptr, d_entry.name_len = 0;
  OpState t;
  fs::Entry expect[] = {fc.placed[0], d_entry};
  REQUIRE(run_sync(&t, {.kind = fs::OpKind::Trash, .sources = {trash, 2}, .expect = {expect, 2}}));
  if (t.result.error == fs::Error::Unsupported) return test::skip("no trash support on this volume");
  EXPECT_EQ(t.result.error, fs::Error::None);
  EXPECT_EQ(t.result.skipped, 1);
  EXPECT(exists(trash[0]) && !exists(trash[1]));
  REQUIRE_EQ(t.trashed.len, 2);
  EXPECT(!t.trashed[0].len() && t.trashed[1].len());
  // An expectation per source or none.
  OpState wrong;
  REQUIRE(run_sync(&wrong, {.kind = fs::OpKind::Trash, .sources = {trash, 1}, .expect = {expect, 2}}));
  EXPECT_EQ(wrong.result.error, fs::Error::Invalid);
  EXPECT(exists(trash[0]));
  EXPECT(settle());
}

TEST(fs_ops_undo_copied_folder_descendants) {
  ArenaScope scope(scratch());
  Str owned[] = {"D/nested/notes.txt", "D/nested", "D", "destination/D/nested/notes.txt",
                 "destination/D/nested", "destination/D", "destination"};
  OwnedOpFolder dir("undo-descendants", {owned, IW_COUNT(owned)});
  REQUIRE(dir.root.len());
  // Use the worker queue without initializing a desktop. Count admissions instead of using OS trash.
  struct Fixture : PrivateOpLoop {
    Fixture() {
      iw_test_guarded_trash = [](fs::Op* op) {
        for (u32 i = 0; i < op->opts.sources.len; i++) fs::op_trashed(op, i, {});
        op->result.done += (u32)op->opts.sources.len;
      };
    }
    ~Fixture() {
      IW_CHECK(settle());
      iw_test_guarded_trash = nullptr;
    }
  } fixture;
  Str src = dir.at("D"), dst = dir.at("destination");
  REQUIRE(make_dir(src) && make_dir(join(src, "nested")) && make_dir(dst));
  REQUIRE(write_file(join(src, "nested/notes.txt"), "old"));
  OpState copy;
  REQUIRE(run_sync(&copy, {.kind = fs::OpKind::Copy, .sources = {&src, 1}, .target = dst}));
  REQUIRE_EQ(copy.placed.len, 1);
  Str placed = copy.placed_to[0].str(), child = join(placed, "nested/notes.txt");
  fs::OpOptions undo = {.kind = fs::OpKind::Trash, .sources = {&placed, 1}, .expect = {copy.placed.data, 1}};
  OpState clean;
  REQUIRE(run_sync(&clean, undo));
  REQUIRE_EQ(clean.conflicts, 0);
  REQUIRE_EQ(clean.result.done, 1);
  fs::Entry original = stat_of(child);
  REQUIRE(write_file(child, "edited notes"));
  fs::os_copy_dir_times(child, original);
  REQUIRE_EQ(stat_of(child).modified, original.modified);  // size alone changed
  OpState edited;
  REQUIRE(run_sync(&edited, undo));  // the default answer is Skip
  EXPECT_EQ(edited.conflicts, 1);
  EXPECT_EQ(edited.result.done, 0);
  String contents;
  EXPECT(read_file(child, &contents) && contents.str() == "edited notes");
  // The skipped tree is not a completion. A later batch reports its own original source.
  Str mixed[] = {placed, join(src, "nested/notes.txt")};
  fs::Entry expected[] = {copy.placed[0], stat_of(mixed[1])};
  OpState partial;
  REQUIRE(run_sync(&partial, {.kind = fs::OpKind::Trash, .sources = {mixed, 2}, .expect = {expected, 2}}));
  EXPECT_EQ(partial.result.skipped, 1);
  REQUIRE_EQ(partial.completed_sources.len, 1);
  EXPECT_EQ(partial.completed_sources[0].str(), mixed[1]);
  REQUIRE(write_file(child, "new"));  // same size; force a different mtime even on coarse filesystems
  original.modified -= 10000000000ll;
  fs::os_copy_dir_times(child, original);
  REQUIRE_EQ(stat_of(child).modified, original.modified);
  OpState confirmed;
  confirmed.answer = fs::Resolution::Replace;
  REQUIRE(run_sync(&confirmed, undo));
  EXPECT_EQ(confirmed.conflicts, 1);
  EXPECT_EQ(confirmed.result.done, 1);
}

// Characterization of the intentional metadata-only tree fingerprint limit: an equal-length
// overwrite that restores the original modification time is not re-hashed (to avoid re-reading
// large copies), while either a size change or a timestamp change is detected.
TEST(fs_copy_stamp_equal_length_rewrite) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  struct Fixture {
    Fixture() {
      iw_test_guarded_trash = [](fs::Op* op) {
        for (u32 i = 0; i < op->opts.sources.len; i++) fs::op_trashed(op, i, {});
        op->result.done += (u32)op->opts.sources.len;
      };
    }
    ~Fixture() {
      IW_CHECK(settle());
      iw_test_guarded_trash = nullptr;
    }
  } fixture;
  TempDir dir("eqlen-stamp");
  Str src = dir.at("src"), dst = dir.at("dst");
  REQUIRE(make_dir(src) && make_dir(dst) && write_file(join(src, "f.txt"), "aaaa"));
  OpState copy;
  REQUIRE(run_sync(&copy, {.kind = fs::OpKind::Copy, .sources = {&src, 1}, .target = dst}));
  REQUIRE_EQ(copy.placed.len, 1u);
  Str placed = copy.placed_to[0].str(), child = join(placed, "f.txt");
  fs::Entry orig = stat_of(child);
  REQUIRE(write_file(child, "bbbb"));
  fs::os_copy_dir_times(child, orig);
  REQUIRE_EQ(stat_of(child).size, orig.size);
  REQUIRE_EQ(stat_of(child).modified, orig.modified);
  fs::OpOptions undo = {.kind = fs::OpKind::Trash, .sources = {&placed, 1}, .expect = {copy.placed.data, 1}};
  OpState same_meta;
  REQUIRE(run_sync(&same_meta, undo));
  EXPECT_EQ(same_meta.conflicts, 0u);
  EXPECT_EQ(same_meta.result.done, 1u);
}

TEST(fs_copy_stamp_symlink_identity) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  struct Fixture {
    Fixture() {
      iw_test_guarded_trash = [](fs::Op* op) {
        for (u32 i = 0; i < op->opts.sources.len; i++) fs::op_trashed(op, i, {});
        op->result.done += (u32)op->opts.sources.len;
      };
    }
    ~Fixture() {
      IW_CHECK(settle());
      iw_test_guarded_trash = nullptr;
    }
  } fixture;
  TempDir dir("sym-stamp");
  Str src = dir.at("src"), dst = dir.at("dst");
#if !IW_OS_WINDOWS
  Str target = dir.at("target.txt"), alt = dir.at("other1.txt");
  REQUIRE(make_dir(src) && make_dir(dst) && write_file(target, "hello") && write_file(alt, "world"));
  Str link = join(src, "link"), dangling = join(src, "dangling"), self_loop = join(src, "loop");
  REQUIRE(make_symlink(link, target, false));
  REQUIRE(make_symlink(dangling, dir.at("no-such-file.txt"), false));
  REQUIRE(make_symlink(self_loop, ".", true));
  // Age the source link itself by 1 hour so the newly created copy has a different link mtime.
  struct stat st_before{};
  REQUIRE(lstat(fs::fs_dup(scratch(), link), &st_before) == 0);
#if IW_OS_MACOS
  struct timespec src_mtime = st_before.st_mtimespec;
#else
  struct timespec src_mtime = st_before.st_mtim;
#endif
  struct timespec old_ts[2] = {{0, UTIME_OMIT}, {src_mtime.tv_sec - 3600, 0}};
  REQUIRE(utimensat(AT_FDCWD, fs::fs_dup(scratch(), link), old_ts, AT_SYMLINK_NOFOLLOW) == 0);

  OpState copy;
  REQUIRE(run_sync(&copy, {.kind = fs::OpKind::Copy, .sources = {&src, 1}, .target = dst}));
  REQUIRE_EQ(copy.result.error, fs::Error::None);
  REQUIRE_EQ(copy.placed.len, 1u);
  Str placed = copy.placed_to[0].str();
  Str placed_link = join(placed, "link");
  fs::OpOptions undo = {.kind = fs::OpKind::Trash, .sources = {&placed, 1}, .expect = {copy.placed.data, 1}};

  // 1. Untouched copy of an aged symlink (plus dangling and loop links) must match its fingerprint.
  OpState untouched;
  REQUIRE(run_sync(&untouched, undo));
  EXPECT_EQ(untouched.conflicts, 0u);
  EXPECT_EQ(untouched.result.done, 1u);

  // 2. Fail-first control: mutating the link target's mtime, content, or file/dir type must NOT change fingerprint.
  REQUIRE(write_file(target, "mutated content"));
  struct timespec target_ts[2] = {{0, UTIME_OMIT}, {src_mtime.tv_sec - 7200, 0}};
  REQUIRE(utimensat(AT_FDCWD, fs::fs_dup(scratch(), target), target_ts, 0) == 0);
  OpState target_mtime;
  REQUIRE(run_sync(&target_mtime, undo));
  EXPECT_EQ(target_mtime.conflicts, 0u);
  EXPECT_EQ(target_mtime.result.done, 1u);

  REQUIRE(unlink(fs::fs_dup(scratch(), target)) == 0 && make_dir(target));
  OpState target_dir;
  REQUIRE(run_sync(&target_dir, undo));
  EXPECT_EQ(target_dir.conflicts, 0u);
  EXPECT_EQ(target_dir.result.done, 1u);

  REQUIRE(rmdir(fs::fs_dup(scratch(), target)) == 0);  // now dangling
  OpState target_gone;
  REQUIRE(run_sync(&target_gone, undo));
  EXPECT_EQ(target_gone.conflicts, 0u);
  EXPECT_EQ(target_gone.result.done, 1u);

  // 3. Retargeting the copied symlink to a same-length target with restored link mtime MUST conflict.
  struct stat copied_st{};
  REQUIRE(lstat(fs::fs_dup(scratch(), placed_link), &copied_st) == 0);
#if IW_OS_MACOS
  struct timespec copied_mtime = copied_st.st_mtimespec;
#else
  struct timespec copied_mtime = copied_st.st_mtim;
#endif
  REQUIRE(unlink(fs::fs_dup(scratch(), placed_link)) == 0);
  REQUIRE(make_symlink(placed_link, alt, false));
  struct timespec restore_ts[2] = {{0, UTIME_OMIT}, copied_mtime};
  REQUIRE(utimensat(AT_FDCWD, fs::fs_dup(scratch(), placed_link), restore_ts, AT_SYMLINK_NOFOLLOW) == 0);
  OpState retargeted;
  REQUIRE(run_sync(&retargeted, undo));
  EXPECT_EQ(retargeted.conflicts, 1u);
  EXPECT_EQ(retargeted.result.done, 0u);
#else
  Str target_a = dir.at("target_a"), target_b = dir.at("target_b");
  REQUIRE(make_dir(src) && make_dir(dst) && make_dir(target_a) && make_dir(target_b));
  REQUIRE(write_file(join(target_a, "f.txt"), "hello"));
  Str jlink = join(src, "junc");
  REQUIRE(make_junction(jlink, target_a));
  OpState copy;
  REQUIRE(run_sync(&copy, {.kind = fs::OpKind::Copy, .sources = {&src, 1}, .target = dst}));
  REQUIRE_EQ(copy.result.error, fs::Error::None);
  REQUIRE_EQ(copy.placed.len, 1u);
  Str placed = copy.placed_to[0].str(), placed_junc = join(placed, "junc");
  fs::OpOptions undo = {.kind = fs::OpKind::Trash, .sources = {&placed, 1}, .expect = {copy.placed.data, 1}};
  // Mutating target folder contents/mtime must NOT change fingerprint.
  REQUIRE(write_file(join(target_a, "f.txt"), "mutated content"));
  fs::Entry target_e = stat_of(target_a);
  target_e.modified -= 3600000000000ll;
  fs::os_copy_dir_times(target_a, target_e);
  OpState untouched;
  REQUIRE(run_sync(&untouched, undo));
  EXPECT_EQ(untouched.conflicts, 0u);
  EXPECT_EQ(untouched.result.done, 1u);
  // Retargeting the copied junction to a same-length target folder MUST conflict.
  fs::OsResult r;
  REQUIRE(fs::os_remove(placed_junc, stat_of(placed_junc), &r));
  REQUIRE(make_junction(placed_junc, target_b));
  OpState retargeted;
  REQUIRE(run_sync(&retargeted, undo));
  EXPECT_EQ(retargeted.conflicts, 1u);
  EXPECT_EQ(retargeted.result.done, 0u);
#endif
}

static String text_of(Str path) {
  String s;
  if (!read_file(path, &s)) s.append("<missing>");
  return s;
}

#if IW_OS_LINUX
// What the trash holds stays: files/NAME without its .trashinfo (left by another tool, a crash, a
// cleanup) was replaced by the next item named NAME, as only the .trashinfo reserved the name.
TEST(fs_ops_trash_orphan) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("orphan");
  Str data = dir.at("data");
  Str trash = join(data, "Trash");
  Str files = join(trash, "files");
  Str info = join(trash, "info");
  REQUIRE(make_dir(data) && make_dir(trash) && make_dir(files) && make_dir(info));
  REQUIRE(write_file(join(files, "a.txt"), "orphan"));
  REQUIRE(write_file(dir.at("a.txt"), "new"));
  const char* old = getenv("XDG_DATA_HOME");
  bool had = old != nullptr;
  String saved;
  if (had) saved.append(cstr(old));
  setenv("XDG_DATA_HOME", fs::fs_dup(scratch(), data), 1);
  Str sources[] = {dir.at("a.txt")};
  OpState st;
  bool ran = run_sync(&st, {.kind = fs::OpKind::Trash, .sources = {sources, 1}});
  if (had)
    setenv("XDG_DATA_HOME", saved.c_str(), 1);
  else
    unsetenv("XDG_DATA_HOME");
  REQUIRE(ran);
  EXPECT_EQ(st.result.error, fs::Error::None);
  EXPECT_EQ(st.result.done, 1);
  EXPECT_EQ(text_of(join(files, "a.txt")).str(), "orphan");
  REQUIRE_EQ(st.trashed.len, 1);
  EXPECT_EQ(st.trashed[0].str(), join(files, "a.txt.2"));
  EXPECT_EQ(text_of(st.trashed[0].str()).str(), "new");
  EXPECT(exists(join(info, "a.txt.2.trashinfo")) && !exists(join(info, "a.txt.trashinfo")));
  EXPECT(!exists(dir.at("a.txt")));
  EXPECT(settle());
}
#endif
#if IW_OS_WINDOWS
// An operation on a claimed drive letter. The shell may keep working on the letter and its folder
// until the operation ends, so neither may go before it does. Bounded well inside the fixture
// watchdog: a blocked operation is reported here, then the process exits and leaves the mapping
// and folder to the next drive fixture's journal recovery.
static bool run_on_drive(OpState* st, const fs::OpOptions& o) {
  run_op(st, o);
  constexpr u64 kLimitNs = test::kWatchdogNs / 2;
  if (wait_for([&] { return st->done; }, kLimitNs)) return true;
  test::fail(__FILE__, __LINE__, "the operation on the claimed drive letter did not finish within %llu s",
             kLimitNs / 1000000000ull);
  fs::op_cancel(st->op);
  if (wait_for([&] { return st->done; }, 5'000'000'000ull)) return false;
  _Exit(test::kChildFailed);  // still running: nothing may remove what it works on
}

// A drive without a recycle bin (a temporary drive letter on the test folder, as subst makes):
// the item is refused and stays, where the shell would delete it for good without asking.
DRIVE_TEST(fs_ops_trash_refused) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("refused");
  REQUIRE(make_dir(dir.at("drive")));
  REQUIRE(write_file(join(dir.at("drive"), "keep.txt"), "keep"));
  wchar_t letter = test::claim_drive(fs::win_path(scratch(), dir.at("drive")));
  if (!letter) return;
  char path[16];
  snprintf(path, sizeof path, "%c:\\keep.txt", (char)letter);
  Str sources[] = {cstr(path)};
  OpState trash;
  bool ran = run_on_drive(&trash, {.kind = fs::OpKind::Trash, .sources = {sources, 1}});
  EXPECT(test::recover_drive());
  REQUIRE(ran);
  EXPECT_EQ(trash.result.error, fs::Error::Unsupported);
  EXPECT(trash.result.failed == 1 && trash.result.done == 0);
  EXPECT(exists(join(dir.at("drive"), "keep.txt")));
  EXPECT(settle());
}
#endif

// ---------------------------------------------------------------------------------------------
// Data safety: Replace, links at the target, moves across volumes, special files, case-only
// renames, Cancel answers, far dates, paths with "..", deleting walks (the review of 59ae4e0)

static bool make_hardlink(Str link, Str target) {
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  return CreateHardLinkW(fs::win_path(scratch(), link), fs::win_path(scratch(), target), nullptr);
#else
  return ::link(fs::fs_dup(scratch(), target), fs::fs_dup(scratch(), link)) == 0;
#endif
}

TEST(fs_ops_move_distinct_hardlink_count) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"src/a.txt", "dst/a.txt", "src", "dst"};
  OwnedOpFolder dir("move-hardlink", {names, 4});
  REQUIRE(dir.root.len() && make_dir(dir.at("src")) && make_dir(dir.at("dst")));
  Str src = dir.at(names[0]), dst = dir.at(names[1]);
  REQUIRE(write_file(src, "content") && make_hardlink(dst, src));
  u64 id = fs::os_file_id(src);
  REQUIRE(id && fs::os_file_id(dst) == id);

  OpState move;
  REQUIRE(run_sync(&move, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .target = dir.at("dst")}));
  if (test::verbose())
    printf("  hard-link move: done=%u skipped=%u placed=%u completed_sources=%u\n",
           move.result.done, move.result.skipped, move.placed.len, move.completed_sources.len);
  EXPECT_EQ(move.result.error, fs::Error::None);
  EXPECT(!move.result.cancelled && !move.result.failed && !move.conflicts);
  EXPECT_EQ(fs::os_file_id(src), id);
  EXPECT_EQ(fs::os_file_id(dst), id);
  EXPECT_EQ(text_of(dst).str(), "content");
  EXPECT_EQ(move.placed.len, 0u);
  EXPECT_EQ(move.completed_sources.len, 0u);
  EXPECT_EQ(move.result.done, 0u);
  EXPECT_EQ(move.result.skipped, 1u);
  EXPECT_EQ(move.result.done + move.result.skipped + move.result.failed, 1u);
  EXPECT(settle());
}

// A link to the folder target: a junction on Windows (no privileges needed), else a symlink.
static bool make_dir_link(Str link, Str target) {
#if IW_OS_WINDOWS
  return make_junction(link, target);
#else
  return make_symlink(link, target, true);
#endif
}

TEST(fs_ops_move_distinct_hardlink_targets) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"alias", "dir/note", "dir/other", "dir/NOTE", "dir/moved", "dir"};
  OwnedOpFolder d("move-link-targets", {names, IW_COUNT(names)});
  REQUIRE(d.root.len() && make_dir(d.at("dir")) && make_dir_link(d.at("alias"), d.at("dir")));
  Str src = d.at("dir/note"), other = d.at("dir/other"), upper = d.at("dir/NOTE");
  REQUIRE(write_file(src, "content") && make_hardlink(other, src));
  u64 id = fs::os_file_id(src);
  REQUIRE(id);
  bool folded = exists(upper);
  if (!folded) REQUIRE(make_hardlink(upper, src));

  Str targets[] = {d.at("alias/note"), d.at("alias/other"), upper};
  u32 counts[] = {1, 0, folded ? 1u : 0u};
  for (u32 i = 0; i < IW_COUNT(targets); i++) {
    OpState noop;
    REQUIRE(run_sync(&noop, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .targets = {targets + i, 1}}));
    EXPECT(noop.result.error == fs::Error::None && !noop.result.failed && !noop.conflicts);
    EXPECT_EQ(noop.result.done, counts[i]);
    EXPECT_EQ(noop.result.skipped, 1u - counts[i]);
    EXPECT(!noop.completed_sources.len && !noop.placed.len);
    EXPECT(fs::os_file_id(src) == id && fs::os_file_id(targets[i]) == id);
  }
  Str dst = join(d.at("dir"), "moved");
  OpState moved;
  REQUIRE(run_sync(&moved, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .targets = {&dst, 1}}));
  EXPECT_EQ(moved.result.done, 1u);
  REQUIRE_EQ(moved.completed_sources.len, 1u);
  EXPECT_EQ(moved.completed_sources[0].str(), src);
  REQUIRE_EQ(moved.placed_to.len, 1u);
  EXPECT_EQ(moved.placed_to[0].str(), dst);
  EXPECT(!exists(src) && fs::os_file_id(other) == id && fs::os_file_id(dst) == id);
}

#if IW_OS_LINUX
TEST(fs_move_no_proc_leaf) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"note", "NOTE", "other", "not\xC3\xA9", "NOT\xC3\xA9", "utf8-other"};
  OwnedOpFolder d("move-no-proc", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Str src = d.at("note"), upper = d.at("NOTE"), other = d.at("other");
  REQUIRE(write_file(src, "content"));
  bool folded = exists(upper);
  if (!folded) REQUIRE(make_hardlink(upper, src));
  auto check = [&](Str from, Str dst, u32 count) {
    OpState st;
    fs::fs_store(&fs::g_fs_test_no_proc_leaf, true);
    bool ran = run_sync(&st, {.kind = fs::OpKind::Move, .sources = {&from, 1}, .targets = {&dst, 1}});
    fs::fs_store(&fs::g_fs_test_no_proc_leaf, false);
    REQUIRE(ran);
    EXPECT_EQ(st.result.done, count);
    EXPECT_EQ(st.result.skipped, 1u - count);
    EXPECT(st.result.error == fs::Error::None && !st.result.failed && !st.conflicts);
    EXPECT(!st.placed.len && !st.completed_sources.len && fs::os_same_file(from, dst, false));
  };
  check(src, upper, folded ? 1u : 0u);
  REQUIRE(make_hardlink(other, src));
  check(src, other, 0);
  check(src, upper, folded ? 1u : 0u);
  // Mixed UTF-8 + ASCII case folding ("noté" -> "NOTé") with proc leaf disabled.
  Str utf8_src = d.at("not\xC3\xA9"), utf8_upper = d.at("NOT\xC3\xA9"), utf8_other = d.at("utf8-other");
  REQUIRE(write_file(utf8_src, "utf8"));
  bool utf8_folded = exists(utf8_upper);
  struct stat utf8_st{};
  REQUIRE(lstat(fs::fs_dup(scratch(), utf8_src), &utf8_st) == 0);
  EXPECT_EQ(fs::lx_listed_leaf(scratch(), utf8_upper, utf8_st), Str("not\xC3\xA9"));
  if (utf8_folded) check(utf8_src, utf8_upper, 1u);
  REQUIRE(make_hardlink(utf8_other, utf8_src));
  EXPECT_EQ(fs::lx_listed_leaf(scratch(), utf8_upper, utf8_st), Str("not\xC3\xA9"));
  check(utf8_src, utf8_other, 0u);
  if (utf8_folded) check(utf8_src, utf8_upper, 1u);
  if (test::verbose()) printf("  proc leaf disabled; case-folding lookup: %s (utf8: %s)\n",
                              folded ? "yes" : "no", utf8_folded ? "yes" : "no");
}
#endif

TEST(fs_settle_no_duplicate_noop) {
  // op_settle must not repeat op_move_noop when op_conflict returned without prompting (preset
  // Replace or Replace all), while still rechecking after an actual prompt (including guarded moves).
  ArenaScope scope(scratch());
  TempDir d("settle-noop");
  REQUIRE(make_dir(d.at("src")) && make_dir(d.at("dst")));
  Str s1 = d.at("src/a.txt"), s2 = d.at("src/b.txt");
  Str t1 = d.at("dst/a.txt"), t2 = d.at("dst/b.txt");
  REQUIRE(write_file(s1, "s1") && write_file(s2, "s2") && write_file(t1, "t1") && write_file(t2, "t2"));
  static u32 noop_calls;
  constexpr auto count_noop = +[](fs::Op* op, Str src, const fs::Entry& se, Str dst, const fs::Entry& de) {
    ++noop_calls;
    return fs::op_move_noop(op, src, se, dst, de);
  };
  auto post = fs::fs_load(&fs::g_fs_test_post);
  fs::test_set_post([](Fn<void()> task) { task(); });

  // 1. Preset Replace: no prompt -> exactly one op_move_noop call.
  {
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    op.opts.kind = fs::OpKind::Move;
    op.opts.conflicts = fs::Resolution::Replace;
    fs::Entry se = stat_of(s1);
    Str out_dst;
    fs::CopyMode mode = fs::CopyMode::New;
    noop_calls = 0;
    EXPECT(fs::op_settle<count_noop>(&op, s1, se, d.at("dst"), "a.txt", true, &out_dst, &mode));
    EXPECT_EQ(mode, fs::CopyMode::Replace);
    EXPECT_EQ(noop_calls, 1u);
    arena_destroy(op.arena);
  }

  // 2. Replace all across two items: item 1 prompts (2 checks), item 2 does not prompt (1 check).
  {
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    op.opts.kind = fs::OpKind::Move;
    op.opts.conflicts = fs::Resolution::Ask;
    u32 prompts = 0;
    op.opts.on_conflict = [&prompts](fs::Op* o, const fs::OpConflict&) {
      ++prompts;
      fs::op_resolve(o, fs::Resolution::Replace, true);
    };
    fs::Entry se1 = stat_of(s1), se2 = stat_of(s2);
    Str out_dst;
    fs::CopyMode mode = fs::CopyMode::New;
    noop_calls = 0;
    EXPECT(fs::op_settle<count_noop>(&op, s1, se1, d.at("dst"), "a.txt", true, &out_dst, &mode));
    EXPECT_EQ(prompts, 1u);
    EXPECT_EQ(mode, fs::CopyMode::Replace);
    EXPECT_EQ(noop_calls, 2u);
    noop_calls = 0;
    EXPECT(fs::op_settle<count_noop>(&op, s2, se2, d.at("dst"), "b.txt", true, &out_dst, &mode));
    EXPECT_EQ(prompts, 1u);
    EXPECT_EQ(mode, fs::CopyMode::Replace);
    EXPECT_EQ(noop_calls, 1u);
    arena_destroy(op.arena);
  }

  // 3. Guarded move with prompt: post-prompt op_move_noop recheck still runs (2 checks).
  {
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    fs::Entry se1 = stat_of(s1);
    fs::Entry exp = se1;
    op.opts.kind = fs::OpKind::Move;
    op.opts.expect = {&exp, 1};
    op.opts.conflicts = fs::Resolution::Ask;
    u32 prompts = 0;
    op.opts.on_conflict = [&prompts](fs::Op* o, const fs::OpConflict&) {
      ++prompts;
      fs::op_resolve(o, fs::Resolution::Replace, false);
    };
    Str out_dst;
    fs::CopyMode mode = fs::CopyMode::New;
    noop_calls = 0;
    EXPECT(fs::op_settle<count_noop>(&op, s1, se1, d.at("dst"), "a.txt", true, &out_dst, &mode));
    EXPECT_EQ(prompts, 1u);
    EXPECT_EQ(mode, fs::CopyMode::Replace);
    EXPECT_EQ(noop_calls, 2u);
    arena_destroy(op.arena);
  }
  fs::test_set_post(post);
}

TEST(fs_move_replace_revalidates_inputs) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  // swap 0: target swapped -> must NOT replace, must prompt again; declining leaves new target intact.
  // swap 1: source swapped -> fails closed Busy on first prompt.
  // swap 2: target swapped to hard link of source -> fails closed Busy on first prompt.
  // swap 3: target swapped -> prompts again, confirming Replace on stable new target succeeds.
  for (int swap = 0; swap < 4; swap++) {
    Str names[] = {"source", "target", "saved"};
    OwnedOpFolder d("move-revalidate", {names, IW_COUNT(names)});
    REQUIRE(d.root.len());
    Str src = d.at("source"), dst = d.at("target"), saved = d.at("saved");
    REQUIRE(write_file(src, "source") && write_file(dst, "target"));
    struct SwapCtx {
      int swap;
      Str saved;
      bool swapped = false;
      u32 prompts = 0;
      u64 second_target_size = 0;
    } ctx{swap, saved};
    fs::OpOptions opts{.kind = fs::OpKind::Move, .sources = {&src, 1}, .targets = {&dst, 1}};
    opts.on_conflict = [&ctx](fs::Op* op, const fs::OpConflict& c) {
      ++ctx.prompts;
      if (ctx.prompts == 1) {
        fs::OsResult r;
        Str path = ctx.swap == 1 ? c.source : c.target;
        ctx.swapped = fs::os_rename(path, ctx.saved, false, &r) &&
                      (ctx.swap == 2 ? make_hardlink(path, c.source) : write_file(path, "new"));
        fs::op_resolve(op, ctx.swapped ? fs::Resolution::Replace : fs::Resolution::Cancel);
      } else {
        ctx.second_target_size = c.target_entry.size;
        fs::op_resolve(op, ctx.swap == 3 ? fs::Resolution::Replace : fs::Resolution::Skip);
      }
    };
    OpState st;
    REQUIRE(run_sync(&st, opts) && ctx.swapped);
    if (swap == 0) {
      EXPECT_EQ(ctx.prompts, 2u);
      EXPECT_EQ(ctx.second_target_size, 3u);
      EXPECT(st.result.error == fs::Error::None && !st.result.done && st.result.skipped == 1);
      EXPECT(!st.placed.len && !st.completed_sources.len);
      EXPECT_EQ(text_of(src).str(), "source");
      EXPECT_EQ(text_of(dst).str(), "new");
      EXPECT_EQ(text_of(saved).str(), "target");
    } else if (swap == 3) {
      EXPECT_EQ(ctx.prompts, 2u);
      EXPECT_EQ(ctx.second_target_size, 3u);
      EXPECT(st.result.error == fs::Error::None && st.result.done == 1 && !st.result.skipped);
      EXPECT(!exists(src) && text_of(dst).str() == "source" && text_of(saved).str() == "target");
    } else {
      EXPECT_EQ(ctx.prompts, 1u);
      EXPECT(st.result.error == fs::Error::Busy && !st.result.done && !st.result.skipped);
      EXPECT(!st.placed.len && !st.completed_sources.len);
      EXPECT_EQ(text_of(src).str(), swap == 1 ? Str("new") : Str("source"));
      EXPECT_EQ(text_of(dst).str(), swap == 1 ? Str("target") : Str("source"));
      EXPECT_EQ(text_of(saved).str(), swap == 1 ? Str("source") : Str("target"));
    }
  }
}

TEST(fs_move_case_distinct_conflict) {
  // Post-answer Replace must check object identity rather than case-folding path equality, so
  // distinct "note" and "NOTE" in a case-sensitive folder can Replace on macOS/Windows too.
  {
    auto post = fs::fs_load(&fs::g_fs_test_post);
    fs::test_set_post([](Fn<void()> task) { task(); });
    constexpr auto read = +[](fs::Op*, Str p, fs::Entry* out, fs::OsResult*, bool, fs::ObjectIdentity* oid) {
      bool is_src = p == "dir/note";
      *out = {.size = is_src ? 1u : 2u, .modified = 9, .id = is_src ? 101u : 202u};
      if (oid) *oid = {.volume = 1, .device = 10, .object_low = out->id, .device_kind = fs::ObjectDevice::Local, .valid = true};
      return true;
    };
    constexpr auto stat = +[](Arena&, Str p, fs::Entry* out, fs::OsResult*) {
      bool is_src = p == "dir/note";
      *out = {.size = is_src ? 1u : 2u, .modified = 9, .id = is_src ? 101u : 202u};
      return true;
    };
    constexpr auto same = +[](Str, Str, bool, bool) { return false; };
    fs::Op op{};
    arena_init(op.arena, 1 << 16);
    op.opts.kind = fs::OpKind::Move;
    op.opts.on_conflict = [](fs::Op* o, const fs::OpConflict&) { fs::op_resolve(o, fs::Resolution::Replace); };
    fs::Entry se{.size = 1, .modified = 9, .id = 101}, te{.size = 2, .modified = 9, .id = 202};
    fs::Entry rsrc{}, rdst{};
    auto answer = fs::op_conflict<read, stat, same>(&op, "dir/note", "dir/NOTE", se, te, false, &rsrc, &rdst);
    EXPECT_EQ(answer, fs::Resolution::Replace);
    EXPECT_EQ(op.result.error, fs::Error::None);
    arena_destroy(op.arena);
    fs::test_set_post(post);
  }
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"note", "NOTE"};
  OwnedOpFolder d("move-case-conflict", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  Str src = d.at("note"), dst = d.at("NOTE");
  REQUIRE(write_file(src, "a"));
  if (exists(dst)) return test::skip("requires two case-distinct files");
  REQUIRE(write_file(dst, "b"));
  OpState st;
  REQUIRE(run_sync(&st, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .targets = {&dst, 1}}));
  EXPECT(st.conflicts == 1 && st.result.skipped == 1 && !st.result.done && !st.completed_sources.len && !st.placed.len);
  EXPECT_EQ(text_of(src).str(), "a");
  EXPECT_EQ(text_of(dst).str(), "b");
  // Confirming Replace on case-distinct siblings must move "note" over "NOTE".
  OpState rep;
  rep.answer = fs::Resolution::Replace;
  REQUIRE(run_sync(&rep, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .targets = {&dst, 1}}));
  EXPECT(rep.conflicts == 1 && rep.result.error == fs::Error::None && rep.result.done == 1 && !rep.result.skipped);
  EXPECT(!exists(src) && text_of(dst).str() == "a");
}

static bool is_dir_link(const fs::Entry& e) { return e.is_dir() && (e.flags & (fs::EntryLink | fs::EntryJunction)); }

static void set_readonly(Str path) {
#if IW_OS_WINDOWS
  set_attrs(path, FILE_ATTRIBUTE_READONLY);
#else
  ArenaScope scope(scratch());
  chmod(fs::fs_dup(scratch(), path), 0444);
#endif
}

static void set_writable(Str path) {
  ArenaScope scope(scratch());
#if IW_OS_WINDOWS
  wchar_t* w = fs::win_path(scratch(), path);
  SetFileAttributesW(w, GetFileAttributesW(w) & ~(DWORD)FILE_ATTRIBUTE_READONLY);
#else
  chmod(fs::fs_dup(scratch(), path), 0644);
#endif
}

// A folder for a TempDir on another volume than the temporary folder's (Linux: /dev/shm, a tmpfs),
// so that moves copy; empty where there is none.
static Str other_volume(const TempDir& home) {
#if IW_OS_LINUX
  struct stat a, b;
  ArenaScope scope(scratch());
  if (stat("/dev/shm", &a) == 0 && S_ISDIR(a.st_mode) && stat(fs::fs_dup(scratch(), home.str()), &b) == 0 && a.st_dev != b.st_dev &&
      access("/dev/shm", W_OK) == 0)
    return "/dev/shm";
#endif
  (void)home;
  return {};
}

// An operation that never runs, for calling the engine's steps directly.
struct BareOp {
  fs::Op op;
  BareOp() { op.read_buf = (u8*)heap_alloc(fs::kOpReadBuffer); }
  ~BareOp() {
    arena_destroy(op.arena);
    arena_destroy(op.walk);
    arena_destroy(op.moved_names);
    heap_free(op.read_buf);
  }
};

// Replace never destroys the existing item before the new one is whole: the copy goes to a
// temporary name and takes the target's place in one rename. (It was overwritten in place, and a
// cancel or a failure then deleted it.)
TEST(fs_ops_replace_keeps_target) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("replace");
  REQUIRE(make_dir(dir.at("src")) && make_dir(dir.at("dst")));
  Str src = join(dir.at("src"), "big.bin"), dst = join(dir.at("dst"), "big.bin");
  REQUIRE(write_size(src, 16 << 20));
  REQUIRE(write_file(dst, "precious"));
  {
    // Cancelled before its first byte: the target stays, nothing else is left behind.
    BareOp b;
    fs::fs_store(&b.op.cancel, true);
    fs::OsResult r;
    bool ok = fs::op_copy_replace(&b.op, src, stat_of(src), dst, &r);
#if IW_OS_MACOS
    if (ok) EXPECT_EQ(stat_of(dst).size, 16u << 20);  // clonefile takes no time to cancel in
    else EXPECT_EQ(text_of(dst).str(), "precious");
#else
    EXPECT(!ok && r.error == fs::Error::Cancelled);
    EXPECT_EQ(text_of(dst).str(), "precious");
#endif
    DirList d(dir.at("dst"));
    EXPECT_EQ(d.all.len, 1);
  }
  // Cancelled as soon as bytes move: the old target, or (finished first) the whole new one.
  Str srcs[] = {src};
  OpState mid;
  mid.cancel_on_bytes = true;
  REQUIRE(run_sync(&mid, {.kind = fs::OpKind::Copy,
                          .sources = {srcs, 1},
                          .target = dir.at("dst"),
                          .conflicts = fs::Resolution::Replace,
                          .interval_ms = 0}));
  if (mid.result.cancelled) EXPECT_EQ(text_of(dst).str(), "precious");
  else EXPECT(same_file(src, dst));
  {
    DirList d(dir.at("dst"));
    EXPECT_EQ(d.all.len, 1);
  }
  // Finished: replaced whole, read-only targets too (and the copy stays read-only, as its target).
  set_readonly(dst);
  OpState full;
  REQUIRE(run_sync(&full, {.kind = fs::OpKind::Copy, .sources = {srcs, 1}, .target = dir.at("dst"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(full.result.error, fs::Error::None);
  EXPECT(same_file(src, dst));
  EXPECT(stat_of(dst).flags & fs::EntryReadonly);
  set_writable(dst);
  {
    DirList d(dir.at("dst"));
    EXPECT_EQ(d.all.len, 1);
  }
  // A move across volumes with Replace, cancelled midway: the target and the source both stay.
  Str other = other_volume(dir);
  if (!other.len()) {
    if (test::verbose()) printf("  fs_ops_replace_keeps_target: no second volume here, moves across volumes not tried\n");
    EXPECT(settle());
    return;
  }
  TempDir away("replacefar", other);
  REQUIRE(away.ok);
  Str far_src = away.at("big.bin");
  REQUIRE(write_size(far_src, 64 << 20));
  REQUIRE(write_file(dst, "precious"));
  Str fars[] = {far_src};
  OpState move;
  move.cancel_on_bytes = true;
  REQUIRE(run_sync(&move, {.kind = fs::OpKind::Move,
                           .sources = {fars, 1},
                           .target = dir.at("dst"),
                           .conflicts = fs::Resolution::Replace,
                           .interval_ms = 0}));
  if (move.result.cancelled) {
    EXPECT_EQ(text_of(dst).str(), "precious");
    EXPECT_EQ(stat_of(far_src).size, 64u << 20);
  } else {
    EXPECT_EQ(stat_of(dst).size, 64u << 20);
    EXPECT(!exists(far_src));
  }
  EXPECT(settle());
}

#if IW_OS_WINDOWS
static String dacl_of(Str path) {
  String s;
  ArenaScope scope(scratch());
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (GetNamedSecurityInfoW(fs::win_path(scratch(), path), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, nullptr,
                            &sd) != ERROR_SUCCESS)
    return s;
  LPSTR text = nullptr;
  if (ConvertSecurityDescriptorToStringSecurityDescriptorA(sd, SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &text, nullptr)) {
    s.append(cstr(text));
    LocalFree(text);
  }
  LocalFree(sd);
  return s;
}
#endif

// Replace keeps what the target carries beyond its data, as an overwrite in place did (the copy
// took its place by a rename, and they were lost): Windows its security descriptor, attributes,
// creation time and alternate data streams (and the copy's own); POSIX its permissions and
// extended attributes. Still one atomic swap: nothing is left next to it, a held target is Busy.
TEST(fs_ops_replace_keeps_meta) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("replmeta");
  REQUIRE(make_dir(dir.at("src")) && make_dir(dir.at("dst")));
  Str src = join(dir.at("src"), "doc.txt"), dst = join(dir.at("dst"), "doc.txt");
  REQUIRE(write_file(src, "new content") && write_file(dst, "old"));
  Str srcs[] = {src};
#if IW_OS_WINDOWS
  Str zone = join(dir.at("dst"), "doc.txt:Zone.Identifier");
  REQUIRE(write_file(zone, "[ZoneTransfer]") && write_file(join(dir.at("src"), "doc.txt:Mine"), "the copy's own"));
  {
    PSECURITY_DESCRIPTOR sd = nullptr;
    REQUIRE(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;FA;;;WD)", SDDL_REVISION_1, &sd, nullptr));
    BOOL present, defaulted;
    PACL dacl = nullptr;
    GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted);
    DWORD set = SetNamedSecurityInfoW(fs::win_path(scratch(), dst), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                      nullptr, nullptr, dacl, nullptr);
    LocalFree(sd);
    REQUIRE(set == ERROR_SUCCESS);
    HANDLE h = CreateFileW(fs::win_path(scratch(), dst), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    REQUIRE(h != INVALID_HANDLE_VALUE);
    FILETIME created = fs::win_filetime(978307200ll * 1000000000ll);  // 2001-01-01
    SetFileTime(h, &created, nullptr, nullptr);
    CloseHandle(h);
  }
  set_attrs(dst, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_READONLY);
  String dacl = dacl_of(dst);
  REQUIRE(find(dacl.str(), "(A;;FA;;;WD)") >= 0);
#else
  ArenaScope paths(scratch());
  const char* d = fs::fs_dup(scratch(), dst);
  REQUIRE(chmod(fs::fs_dup(scratch(), src), 0755) == 0 && chmod(d, 0640) == 0);
#if IW_OS_MACOS
  bool xattrs = setxattr(d, "com.inkwell.kept", "kept", 4, 0, 0) == 0;
#else
  bool xattrs = setxattr(d, "user.inkwell.kept", "kept", 4, 0) == 0;
#endif
  if (!xattrs && test::verbose()) printf("  fs_ops_replace_keeps_meta: no extended attributes here\n");
#endif
  OpState st;
  REQUIRE(run_sync(&st, {.kind = fs::OpKind::Copy, .sources = {srcs, 1}, .target = dir.at("dst"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(st.result.error, fs::Error::None);
  EXPECT_EQ(text_of(dst).str(), "new content");
  {
    DirList list(dir.at("dst"));
    EXPECT_EQ(list.all.len, 1);  // no temporary name or link left
  }
#if IW_OS_WINDOWS
  fs::Entry e;  // from the file itself: the folder's entry can show the replaced file's attributes a while
  HANDLE h = fs::win_open_item(dst, false);
  REQUIRE(h != INVALID_HANDLE_VALUE);
  EXPECT(fs::win_open_entry(h, &e));
  CloseHandle(h);
  EXPECT((e.flags & fs::EntryHidden) && (e.flags & fs::EntryReadonly));
  EXPECT_EQ(e.created, 978307200ll * 1000000000ll);
  EXPECT_EQ(text_of(zone).str(), "[ZoneTransfer]");
  EXPECT_EQ(text_of(join(dir.at("dst"), "doc.txt:Mine")).str(), "the copy's own");
  EXPECT_EQ(dacl_of(dst).str(), dacl.str());
  // Nothing but attributes and a creation time (its folder's security, no streams): the copy takes
  // them and the plain swap follows (ReplaceFileW costs about 10 ms a file).
  Str plain = join(dir.at("dst"), "plain.txt"), plain_src = join(dir.at("src"), "plain.txt");
  REQUIRE(write_file(plain, "old plain") && write_file(plain_src, "new plain"));
  {
    HANDLE ph = CreateFileW(fs::win_path(scratch(), plain), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, 0, nullptr);
    REQUIRE(ph != INVALID_HANDLE_VALUE);
    FILETIME created = fs::win_filetime(978307200ll * 1000000000ll);
    SetFileTime(ph, &created, nullptr, nullptr);
    CloseHandle(ph);
  }
  set_attrs(plain, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_READONLY);
  Str plains[] = {plain_src};
  OpState cheap;
  REQUIRE(run_sync(&cheap, {.kind = fs::OpKind::Copy, .sources = {plains, 1}, .target = dir.at("dst"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(cheap.result.error, fs::Error::None);
  EXPECT_EQ(text_of(plain).str(), "new plain");
  h = fs::win_open_item(plain, false);
  REQUIRE(h != INVALID_HANDLE_VALUE);
  EXPECT(fs::win_open_entry(h, &e));
  CloseHandle(h);
  EXPECT((e.flags & fs::EntryHidden) && (e.flags & fs::EntryReadonly));
  EXPECT_EQ(e.created, 978307200ll * 1000000000ll);
  {
    DirList list(dir.at("dst"));
    EXPECT_EQ(list.all.len, 2);
  }
  // Held without delete sharing: Busy, the target as it was, nothing left behind.
  REQUIRE(write_file(src, "newer"));
  HANDLE held = CreateFileW(fs::win_path(scratch(), dst), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  REQUIRE(held != INVALID_HANDLE_VALUE);
  OpState busy;
  REQUIRE(run_sync(&busy, {.kind = fs::OpKind::Copy, .sources = {srcs, 1}, .target = dir.at("dst"), .conflicts = fs::Resolution::Replace}));
  CloseHandle(held);
  EXPECT_EQ(busy.result.error, fs::Error::Busy);
  EXPECT_EQ(text_of(dst).str(), "new content");
  EXPECT(stat_of(dst).flags & fs::EntryReadonly);
  {
    DirList list(dir.at("dst"));
    EXPECT_EQ(list.all.len, 2);
  }
#else
  struct stat after;
  REQUIRE(lstat(d, &after) == 0);
  EXPECT_EQ((u32)(after.st_mode & 07777), 0640u);
  if (xattrs) {
    char value[16] = {};
#if IW_OS_MACOS
    EXPECT_EQ(getxattr(d, "com.inkwell.kept", value, sizeof value, 0, 0), 4);
#else
    EXPECT_EQ(getxattr(d, "user.inkwell.kept", value, sizeof value), 4);
#endif
    EXPECT_EQ(Str(value, 4), "kept");
  }
#endif
  EXPECT(settle());
}

#if IW_OS_MACOS
// A locked file (Finder's Lock, UF_IMMUTABLE, which clonefile copies) replacing another: its copy
// could neither take the target's place nor be removed, and stayed as a hidden locked .iw-*.tmp.
TEST(fs_ops_replace_locked) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("repllocked");
  REQUIRE(make_dir(dir.at("src")) && make_dir(dir.at("dst")));
  Str src = join(dir.at("src"), "a.txt"), dst = join(dir.at("dst"), "a.txt");
  REQUIRE(write_file(src, "locked content") && write_file(dst, "old"));
  const char* s = fs::fs_dup(scratch(), src);
  const char* d = fs::fs_dup(scratch(), dst);
  REQUIRE(chflags(s, UF_IMMUTABLE) == 0);
  Str srcs[] = {src};
  OpState st;
  REQUIRE(run_sync(&st, {.kind = fs::OpKind::Copy, .sources = {srcs, 1}, .target = dir.at("dst"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(st.result.error, fs::Error::None);
  EXPECT_EQ(text_of(dst).str(), "locked content");
  struct stat after;
  EXPECT(lstat(d, &after) == 0 && (after.st_flags & UF_IMMUTABLE));  // locked again, as its source
  {
    DirList list(dir.at("dst"));
    EXPECT_EQ(list.all.len, 1);
  }
  // Onto a locked target: refused (Finder asks to unlock first), the copy removed, the target kept.
  REQUIRE(chflags(s, 0) == 0 && write_file(src, "newer") && chflags(s, UF_IMMUTABLE) == 0);
  OpState refused;
  REQUIRE(run_sync(&refused, {.kind = fs::OpKind::Copy, .sources = {srcs, 1}, .target = dir.at("dst"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(refused.result.error, fs::Error::AccessDenied);
  EXPECT_EQ(text_of(dst).str(), "locked content");
  {
    DirList list(dir.at("dst"));
    EXPECT_EQ(list.all.len, 1);
  }
  chflags(s, 0);
  chflags(d, 0);
  EXPECT(settle());
}
#endif

// Replace never writes through the target: the same file reached another way is copied next to
// itself (it was truncated: "a.txt now 0 bytes"), a link at the target is replaced, not followed.
TEST(fs_ops_replace_links) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("replinks");
  REQUIRE(make_dir(dir.at("docs")));
  Str a = join(dir.at("docs"), "a.txt");
  REQUIRE(write_file(a, "content"));
  Str one[] = {a};
  // Into a link to the source's own folder.
  REQUIRE(make_dir_link(dir.at("docs-link"), dir.at("docs")));
  OpState via;
  REQUIRE(run_sync(&via, {.kind = fs::OpKind::Copy, .sources = {one, 1}, .target = dir.at("docs-link"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(via.result.error, fs::Error::None);
  EXPECT_EQ(text_of(a).str(), "content");
  EXPECT_EQ(text_of(join(dir.at("docs"), "a (2).txt")).str(), "content");
  OpState onto;
  REQUIRE(run_sync(&onto, {.kind = fs::OpKind::Move, .sources = {one, 1}, .target = dir.at("docs-link"), .conflicts = fs::Resolution::Replace}));
  EXPECT(onto.result.error == fs::Error::None && onto.result.done == 1);
  EXPECT_EQ(text_of(a).str(), "content");
  // The folder itself into the link to it: refused (it would copy its own copy, endlessly).
  Str docs[] = {dir.at("docs")};
  OpState loop;
  REQUIRE(run_sync(&loop, {.kind = fs::OpKind::Copy, .sources = {docs, 1}, .target = dir.at("docs-link")}));
  EXPECT_EQ(loop.result.error, fs::Error::Invalid);
  EXPECT(!exists(join(dir.at("docs"), "docs")));
  // Onto a hard link of itself.
  REQUIRE(make_dir(dir.at("hard")));
  REQUIRE(make_hardlink(join(dir.at("hard"), "a.txt"), a));
  OpState hard;
  REQUIRE(run_sync(&hard, {.kind = fs::OpKind::Copy, .sources = {one, 1}, .target = dir.at("hard"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(hard.result.error, fs::Error::None);
  EXPECT_EQ(text_of(a).str(), "content");
  EXPECT_EQ(text_of(join(dir.at("hard"), "a.txt")).str(), "content");
  // A symbolic link at the target: replaced by the file, what it pointed to untouched.
  REQUIRE(make_dir(dir.at("src")) && make_dir(dir.at("dst")));
  REQUIRE(write_file(dir.at("victim.txt"), "victim"));
  Str x = join(dir.at("src"), "x.txt");
  REQUIRE(write_file(x, "new content"));
  Str xs[] = {x};
  if (make_symlink(join(dir.at("dst"), "x.txt"), dir.at("victim.txt"), false)) {
    OpState through;
    REQUIRE(run_sync(&through, {.kind = fs::OpKind::Copy, .sources = {xs, 1}, .target = dir.at("dst"), .conflicts = fs::Resolution::Replace}));
    EXPECT_EQ(through.result.error, fs::Error::None);
    EXPECT_EQ(text_of(dir.at("victim.txt")).str(), "victim");
    EXPECT(!(stat_of(join(dir.at("dst"), "x.txt")).flags & fs::EntryLink));
    EXPECT_EQ(text_of(join(dir.at("dst"), "x.txt")).str(), "new content");
  } else if (test::verbose()) {
    printf("  fs_ops_replace_links: no symbolic links here (developer mode off?)\n");
  }
  // A link to a folder replaced by a link to another: the old link goes (Windows swaps it aside,
  // renaming over folders is refused), the folder it pointed to stays.
  REQUIRE(make_dir(dir.at("A")) && make_dir(dir.at("B")) && make_dir(dir.at("lsrc")) && make_dir(dir.at("ldst")));
  REQUIRE(write_file(join(dir.at("A"), "in-a.txt"), "a"));
  REQUIRE(write_file(join(dir.at("B"), "in-b.txt"), "b"));
  REQUIRE(make_dir_link(join(dir.at("lsrc"), "l"), dir.at("A")));
  REQUIRE(make_dir_link(join(dir.at("ldst"), "l"), dir.at("B")));
  Str ls[] = {join(dir.at("lsrc"), "l")};
  OpState relink;
  REQUIRE(run_sync(&relink, {.kind = fs::OpKind::Copy, .sources = {ls, 1}, .target = dir.at("ldst"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(relink.result.error, fs::Error::None);
  EXPECT(exists(join(dir.at("B"), "in-b.txt")));
  EXPECT(exists(join(join(dir.at("ldst"), "l"), "in-a.txt")));
  {
    DirList d(dir.at("ldst"));
    EXPECT_EQ(d.all.len, 1);
  }
  // A folder never replaces a link to a folder (that would write through it): refused.
  REQUIRE(make_dir(dir.at("real")));
  REQUIRE(make_dir(join(dir.at("real"), "l")));
  Str reals[] = {join(dir.at("real"), "l")};
  OpState folder;
  REQUIRE(run_sync(&folder, {.kind = fs::OpKind::Copy, .sources = {reals, 1}, .target = dir.at("ldst"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(folder.result.error, fs::Error::Exists);
  EXPECT(exists(join(join(dir.at("ldst"), "l"), "in-a.txt")));
  // Across volumes onto a link to the source itself: the link is replaced by the file, which arrives
  // whole (the copy truncated the source through the link, then the move deleted it).
  Str other = other_volume(dir);
  if (other.len()) {
    TempDir away("replinksfar", other);
    REQUIRE(away.ok);
    Str fx = away.at("x.txt");
    REQUIRE(write_file(fx, "moved content"));
    REQUIRE(make_dir(dir.at("dst2")));
    REQUIRE(make_symlink(join(dir.at("dst2"), "x.txt"), fx, false));
    Str fxs[] = {fx};
    OpState move;
    REQUIRE(run_sync(&move, {.kind = fs::OpKind::Move, .sources = {fxs, 1}, .target = dir.at("dst2"), .conflicts = fs::Resolution::Replace}));
    EXPECT_EQ(move.result.error, fs::Error::None);
    EXPECT(!(stat_of(join(dir.at("dst2"), "x.txt")).flags & fs::EntryLink));
    EXPECT_EQ(text_of(join(dir.at("dst2"), "x.txt")).str(), "moved content");
    EXPECT(!exists(fx));
  }
  EXPECT(settle());
}

// Rename's Replace answer covers the source the prompt showed. Rename x.txt to y.txt (y.txt exists),
// and while the prompt is open x.txt becomes a link (a folder link, or a file link to y.txt). Replace
// is refused with Busy, as prompted copies and moves are: y.txt keeps its bytes and never becomes a
// link to itself.
TEST(fs_ops_rename_prompt_refreshes_source) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("renameprompt");
  static struct {
    Str folder;
    bool file_link;
    u32 conflicts;
  } state;
  state = {dir.at("d"), false, 0};
  Str x = dir.at("x.txt"), y = dir.at("y.txt");
  REQUIRE(make_dir(state.folder) && write_file(dir.at("probe.txt"), "p"));
  bool file_links = make_symlink(dir.at("probe link"), dir.at("probe.txt"), false);
  for (int file_link = 0; file_link < (file_links ? 2 : 1); file_link++) {
    state.file_link = file_link != 0;
    state.conflicts = 0;
    REQUIRE(write_file(x, "x") && write_file(y, "y"));
    Str xs[] = {x};
    OpState st;
    REQUIRE(run_sync(&st, {.kind = fs::OpKind::Rename, .sources = {xs, 1}, .target = "y.txt",
                           .on_conflict = [](fs::Op* op, const fs::OpConflict& c) {
                             state.conflicts++;
                             fs::OsResult r;
                             IW_CHECK(fs::os_remove(c.source, c.source_entry, &r));
                             IW_CHECK(state.file_link ? make_symlink(c.source, c.target, false)
                                                      : make_dir_link(c.source, state.folder));
                             fs::op_resolve(op, fs::Resolution::Replace);
                           }}));
    EXPECT_EQ(state.conflicts, 1u);
    EXPECT_EQ(st.result.error, fs::Error::Busy);
    EXPECT(!(stat_of(y).flags & (fs::EntryLink | fs::EntryJunction)));
    EXPECT_EQ(text_of(y).str(), "y");
    fs::Entry left = stat_of(x);
    EXPECT(left.flags & (fs::EntryLink | fs::EntryJunction));
    fs::OsResult r;
    if (left.flags & (fs::EntryLink | fs::EntryJunction)) REQUIRE(fs::os_remove(x, left, &r));
    if (stat_of(y).flags & (fs::EntryLink | fs::EntryJunction)) REQUIRE(fs::os_remove(y, stat_of(y), &r));
  }
  if (!file_links && test::verbose())
    printf("  fs_ops_rename_prompt_refreshes_source: no symbolic links to files here (developer mode off?): folder links only\n");
}

// A link that leads to the item it would replace is that item: Replace never puts the link in its
// place (it led to itself and the data was gone: "a/x.txt is a link ... content '<missing>'"). A
// copy goes next to it, a move has nothing to do, a rename or a restore is refused, a merge copies
// it next to the item it meets.
TEST(fs_ops_link_onto_target) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("linkonto");
  Str a = dir.at("a"), b = dir.at("b");
  REQUIRE(make_dir(a) && make_dir(b));
  Str ax = join(a, "x.txt"), bx = join(b, "x.txt");
  REQUIRE(write_file(ax, "data"));
  REQUIRE(make_dir(dir.at("m1")) && make_dir(dir.at("m2")));
  Str m1 = join(dir.at("m1"), "sub"), m2 = join(dir.at("m2"), "sub");
  REQUIRE(make_dir(m1) && make_dir(m2));
  if (make_symlink(bx, ax, false)) {
    Str bxs[] = {bx};
    for (int moving = 0; moving < 2; moving++) {
      OpState st;
      REQUIRE(run_sync(&st, {.kind = moving ? fs::OpKind::Move : fs::OpKind::Copy,
                             .sources = {bxs, 1},
                             .target = a,
                             .conflicts = fs::Resolution::Replace}));
      EXPECT(st.result.error == fs::Error::None && st.result.done == 1);
      EXPECT(!(stat_of(ax).flags & fs::EntryLink));
      EXPECT_EQ(text_of(ax).str(), "data");
      EXPECT(stat_of(bx).flags & fs::EntryLink);  // the move had nothing to do
    }
    EXPECT(stat_of(join(a, "x (2).txt")).flags & fs::EntryLink);
    Str al = join(a, "l.txt");
    REQUIRE(make_symlink(al, ax, false));
    Str als[] = {al};
    OpState ren;
    REQUIRE(run_sync(&ren, {.kind = fs::OpKind::Rename, .sources = {als, 1}, .target = "x.txt", .conflicts = fs::Resolution::Replace}));
    EXPECT_EQ(ren.result.error, fs::Error::Exists);
    EXPECT_EQ(text_of(ax).str(), "data");
    EXPECT(stat_of(al).flags & fs::EntryLink);
    Str axs[] = {ax};
    OpState restore;
    REQUIRE(run_sync(&restore, {.kind = fs::OpKind::Restore, .sources = {als, 1}, .targets = {axs, 1}, .conflicts = fs::Resolution::Replace}));
    EXPECT_EQ(restore.result.error, fs::Error::Exists);
    EXPECT_EQ(text_of(ax).str(), "data");
    REQUIRE(write_file(join(m2, "y.txt"), "merged"));
    REQUIRE(make_symlink(join(m1, "y.txt"), join(m2, "y.txt"), false));
  } else if (test::verbose()) {
    printf("  fs_ops_link_onto_target: no symbolic links to files here (developer mode off?): links to folders only\n");
  }
  // Links to folders (junctions on Windows) the same way.
  Str ad = join(a, "d"), bd = join(b, "d");
  REQUIRE(make_dir(ad) && write_file(join(ad, "in.txt"), "in"));
  REQUIRE(make_dir_link(bd, ad));
  Str bds[] = {bd};
  OpState copy, move;
  REQUIRE(run_sync(&copy, {.kind = fs::OpKind::Copy, .sources = {bds, 1}, .target = a, .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(copy.result.error, fs::Error::None);
  EXPECT(is_dir_link(stat_of(join(a, "d (2)"))));
  REQUIRE(run_sync(&move, {.kind = fs::OpKind::Move, .sources = {bds, 1}, .target = a, .conflicts = fs::Resolution::Replace}));
  EXPECT(move.result.error == fs::Error::None && move.result.done == 1);
  EXPECT(is_dir_link(stat_of(bd)));
  EXPECT(!is_dir_link(stat_of(ad)) && text_of(join(ad, "in.txt")).str() == "in");
  // In a merge (m1/sub into m2/sub): the links in m1/sub to m2/sub's items.
  REQUIRE(make_dir(join(m2, "e")) && write_file(join(join(m2, "e"), "in.txt"), "in e"));
  REQUIRE(make_dir_link(join(m1, "e"), join(m2, "e")));
  Str m1s[] = {m1};
  OpState merge;
  REQUIRE(run_sync(&merge, {.kind = fs::OpKind::Copy, .sources = {m1s, 1}, .target = dir.at("m2"), .conflicts = fs::Resolution::Replace}));
  EXPECT_EQ(merge.result.error, fs::Error::None);
  EXPECT(!is_dir_link(stat_of(join(m2, "e"))) && text_of(join(join(m2, "e"), "in.txt")).str() == "in e");
  EXPECT(is_dir_link(stat_of(join(m2, "e (2)"))));
  if (exists(join(m1, "y.txt"))) {
    EXPECT(!(stat_of(join(m2, "y.txt")).flags & fs::EntryLink));
    EXPECT_EQ(text_of(join(m2, "y.txt")).str(), "merged");
    EXPECT(stat_of(join(m2, "y (2).txt")).flags & fs::EntryLink);
  }
  EXPECT(settle());
}

// What the deleting half of a move across volumes leaves: copy with records (as such a move does,
// here on one volume), change the source, then delete by the records.
TEST(fs_ops_move_records) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("records");
  Str src = dir.at("src");
  make_tree(src);
  BareOp b;
  fs::op_records_clear(&b.op);
  REQUIRE(fs::op_copy_to(&b.op, src, stat_of(src), dir.at("copy"), fs::CopyMode::New, fs::kOpTopParent));
  EXPECT(same_tree(src, dir.at("copy")));
  Str sub = join(src, "sub");
  REQUIRE(write_file(join(src, "late.txt"), "came in later"));
  REQUIRE(write_file(join(sub, "b.txt"), "changed", true));
  REQUIRE(write_file(join(join(sub, "deep"), "late.txt"), "deep and late"));
  EXPECT(!fs::op_delete_tree(&b.op, nullptr, src, fs::path_name(src), stat_of(src), 0));
  EXPECT(exists(join(src, "late.txt")));
  EXPECT(exists(join(sub, "b.txt")));
  EXPECT(exists(join(join(sub, "deep"), "late.txt")));
  EXPECT(!exists(join(src, "a.txt")));
  EXPECT(!exists(join(join(sub, "deep"), "c.bin")));
  EXPECT(!exists(join(src, "empty")));
  EXPECT_EQ(b.op.result.error, fs::Error::Busy);  // b.txt changed after its copy: kept
  EXPECT_EQ(b.op.result.failed, 1);
}

// Hold a file open for reading or writing while sharing read, write and delete access
// (as Rust's std and libuv do).
struct HeldFile {
#if IW_OS_WINDOWS
  HANDLE h = INVALID_HANDLE_VALUE;
  HeldFile(Str path, bool writer) {
    ArenaScope scope(scratch());
    h = CreateFileW(fs::win_path(scratch(), path), writer ? FILE_APPEND_DATA : GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                    nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  }
  bool ok() const { return h != INVALID_HANDLE_VALUE; }
  bool write(Str s) {
    DWORD put = 0;
    return WriteFile(h, s.ptr, (DWORD)s.len(), &put, nullptr) && put == s.len();
  }
  void close() {
    if (ok()) CloseHandle(h);
    h = INVALID_HANDLE_VALUE;
  }
  ~HeldFile() { close(); }
#else
  int fd = -1;
  HeldFile(Str path, bool writer) {
    ArenaScope scope(scratch());
    fd = open(fs::fs_dup(scratch(), path), writer ? O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC : O_RDONLY | O_CLOEXEC, 0644);
  }
  bool ok() const { return fd >= 0; }
  bool write(Str s) { return ::write(fd, s.ptr, s.len()) == (ssize_t)s.len(); }
  ~HeldFile() {
    if (ok()) close(fd);
  }
#endif
};

// A file a program keeps open and appends to after a move across volumes copied it stays at the
// source: NTFS updates the folder's entry (the size and time listings show) only when the writer
// closes, so the move found it unchanged and deleted it, and the appended data with it ("copied
// while the writer holds it: 1 | os_stat now: size 7 (recorded 7), same modified: 1 / deleted: 1,
// source now: '<missing>'"). A reader sharing deletion does not keep a file.
TEST(fs_ops_move_held_writer) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("heldwriter");
  Str src = dir.at("src");
  REQUIRE(make_dir(src));
  Str log = join(src, "log.txt"), read = join(src, "read.txt"), quiet = join(src, "quiet.txt");
  REQUIRE(write_file(read, "read") && write_file(quiet, "quiet"));
  bool kept = false;
  {
    HeldFile writer(log, true), reader(read, false);
    REQUIRE(writer.ok() && reader.ok() && writer.write("written"));
    // Another handle's close makes NTFS update the folder's entry: the copy records 7 bytes, and
    // so does every listing from here on while the writer goes on.
    EXPECT_EQ(text_of(log).str(), "written");
    BareOp b;
    fs::op_records_clear(&b.op);
    REQUIRE(fs::op_copy_to(&b.op, src, stat_of(src), dir.at("copy"), fs::CopyMode::New, fs::kOpTopParent));
    EXPECT_EQ(text_of(join(dir.at("copy"), "log.txt")).str(), "written");
    REQUIRE(writer.write(" and more"));
#if IW_OS_WINDOWS
    EXPECT_EQ(stat_of(log).size, 7u);  // what the folder's entry still says
#endif
    kept = !fs::op_delete_tree(&b.op, nullptr, src, fs::path_name(src), stat_of(src), 0);
    EXPECT_EQ(b.op.result.error, fs::Error::Busy);
    EXPECT_EQ(b.op.result.failed, 1);
    REQUIRE(writer.write(", still open"));
  }
  EXPECT(kept);
  EXPECT_EQ(text_of(log).str(), "written and more, still open");
  EXPECT(!exists(read) && !exists(quiet));
}

// What happens while an operation waits to try again the rename of a folder that another program
// has a file below open in: the program lets go, the folder changes, or the operation is cancelled.
// Cancels: the program never lets go, each wait lasts 30 s, and another thread cancels during the
// first. SlowCheck: the program never lets go, and the check after each wait takes 150 ms.
// CancelsCheck: the program never lets go, and the operation is cancelled during the check after the
// first wait.
enum class Meanwhile { LetsGo, Changes, Cancels, SlowCheck, CancelsCheck };

#if IW_OS_WINDOWS
// Set by the test, then used by the operation's worker in iw_test_op_refused_below,
// iw_test_op_refused_sleep, iw_test_op_recheck and iw_test_file_id; read once the operation is done.
static struct {
  HeldFile* held;
  Meanwhile meanwhile;
  Str late;           // Changes: written into the folder
  Str held_in;        // beside_held_listing: the folder our listing keeps open (A)
  u32 refusals;       // the waits to try again
  u32 sleeps;         // the sleeps in them
  u32 rechecks;       // the checks after them
  u32 held_waits;     // beside_held_listing: the waits in held_in or below it (none, it waited for our listing)
  u32 cancelling;     // Cancels (atomic): 1 once the first sleep starts the canceller, 2 once the test stops waiting
  Thread* canceller;  // Cancels: started at the first sleep (atomic: the test waits for it)
  bool in_expected;   // SlowCheck, CancelsCheck of an undone rename: act in its check, op_expected
  bool wrote;
} g_open_below;

// An undone rename's check after a wait is op_expected, which comes after iw_test_op_recheck: that
// hook sets this on the worker, and the worker's next identity read (iw_test_file_id), the check's
// own, acts on it.
static thread_local fs::Op* g_open_below_expected;

// SlowCheck: the check after a wait takes 150 ms. CancelsCheck: the operation is cancelled during it.
static void open_below_during_check(fs::Op* op) {
  if (g_open_below.meanwhile == Meanwhile::SlowCheck) Sleep(150);
  if (g_open_below.meanwhile == Meanwhile::CancelsCheck) fs::op_cancel(op);
}
#endif

// A program that reads what was just written (a file indexer, a real-time scanner) has a file below
// a folder open for a moment: Windows refuses to rename the folder (access denied) until it lets go.
// A move or a rename failed at once ("a file or folder in it is open in another program"; the move of
// D into m in files_undo_journal_retries_nested_leaves did once, D intact, m\D absent). It waits a
// little and tries again. The file is held here until the operation's first wait and let go there
// (LetsGo, Changes), or for good. Changes: an undo (the item moved or renamed first, then back as
// placed) whose folder gets a file meanwhile fails, as it would had the file come before it started.
// Cancels: the cancel wakes the wait at once (it sleeps once, not 30 s), and nothing failed. SlowCheck:
// an undo checks again after each wait that nothing changed (an undone move reads its whole tree, an
// undone rename the folder and how many entries it holds), and those checks count toward the bound
// of the waits (100 ms here): one wait of 10 ms and one check of 150 ms run it out, and the item
// fails (OpenBelow) without a second wait. CancelsCheck: a cancel during that check cuts short what
// it reads, so the folder looked changed (Busy, 1 failed); it ends the undo as a cancel during the
// wait does. An undone rename's check (op_expected) was neither timed nor followed by the cancel
// check: up to 5 checks, or Busy.
static void check_open_below(fs::OpKind kind, Meanwhile meanwhile) {
#if !IW_OS_WINDOWS
  (void)kind;
  (void)meanwhile;
  test::skip("only Windows refuses to rename a folder while something below it is open");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("open-below");
  REQUIRE(make_dir(dir.at("D")) && make_dir(dir.at("D/a")) && write_file(dir.at("D/a/p"), "p") && make_dir(dir.at("m")));
  bool checks = meanwhile == Meanwhile::SlowCheck || meanwhile == Meanwhile::CancelsCheck;
  bool move = kind == fs::OpKind::Move, undo = meanwhile == Meanwhile::Changes || checks;
  Str src = dir.at("D"), dst = move ? dir.at("m/D") : dir.at("E");
  OpState placed;
  if (undo) {
    REQUIRE(run_sync(&placed, {.kind = kind, .sources = {&src, 1}, .target = move ? dir.at("m") : Str("E")}));
    REQUIRE(placed.result.error == fs::Error::None && placed.placed.len == 1);
    Str was = src;
    src = dst;
    dst = was;
  }
  fs::OpOptions o = {.kind = kind, .sources = {&src, 1}};
  if (!move) o.target = fs::path_name(dst);
  else if (undo) o.targets = {&dst, 1};
  else o.target = dir.at("m");
  if (undo) o.expect = {placed.placed.data, 1};
  HeldFile held(join(src, "a/p"), false);
  REQUIRE(held.ok());
  g_open_below = {.held = &held, .meanwhile = meanwhile, .late = join(src, "late"), .in_expected = checks && !move};
  fs::fs_store(
      &iw_test_op_refused_below, +[](fs::Op*, const char*, unsigned long long) {
        if (g_open_below.refusals++) return;
        Meanwhile m = g_open_below.meanwhile;
        if (m == Meanwhile::Changes) g_open_below.wrote = write_file(g_open_below.late, "late");
        if (m == Meanwhile::LetsGo || m == Meanwhile::Changes) g_open_below.held->close();
      });
  fs::fs_store(
      &iw_test_op_refused_sleep, +[](fs::Op* op) {
        if (g_open_below.sleeps++ || g_open_below.meanwhile != Meanwhile::Cancels) return;
        if (fs::fs_swap(&g_open_below.cancelling, 1u)) return;  // the test stopped waiting for it
        fs::fs_store(&g_open_below.canceller, thread_start([op] { fs::op_cancel(op); }, "cancel during the wait"));
      });
  fs::fs_store(
      &iw_test_op_recheck, +[](fs::Op* op) {
        g_open_below.rechecks++;
        if (g_open_below.in_expected) g_open_below_expected = op;
        else open_below_during_check(op);
      });
  if (g_open_below.in_expected)
    fs::fs_store(
        &iw_test_file_id, +[](void*, void*) {
          if (fs::Op* op = g_open_below_expected) {
            g_open_below_expected = nullptr;
            open_below_during_check(op);
          }
        });
  IwTestOpWaitBound bound(meanwhile == Meanwhile::SlowCheck ? 100'000'000ull : 0);  // 0: 2 s, as in the library
  fs::fs_store(&iw_test_op_refused_wait_ns, meanwhile == Meanwhile::Cancels ? 30'000'000'000ull : 0ull);
  OpState st;
  u64 started = time_ns();
  run_op(&st, o);
  if (meanwhile == Meanwhile::Cancels) {
    // Joined before the loop runs: the operation's end there frees what the canceller uses. A first
    // sleep later than 5 s starts none (the test fails on the time).
    u64 end = started + 5'000'000'000ull;
    while (!fs::fs_load(&g_open_below.canceller) && time_ns() < end) yield();
    if (fs::fs_swap(&g_open_below.cancelling, 2u) == 1u) {
      while (!fs::fs_load(&g_open_below.canceller)) yield();
      thread_join(fs::fs_load(&g_open_below.canceller));
    }
  }
  bool finished = wait_for([&] { return st.done; });
  u64 took = time_ns() - started;
  fs::fs_store(&iw_test_op_refused_below, decltype(iw_test_op_refused_below){});
  fs::fs_store(&iw_test_op_refused_sleep, decltype(iw_test_op_refused_sleep){});
  fs::fs_store(&iw_test_op_recheck, decltype(iw_test_op_recheck){});
  fs::fs_store(&iw_test_file_id, decltype(iw_test_file_id){});
  fs::fs_store(&iw_test_op_refused_wait_ns, 0ull);
  held.close();
  REQUIRE(finished);
  Str why = fs::error_text(st.result.error);
  if (meanwhile == Meanwhile::LetsGo) {
    EXPECT(g_open_below.refusals >= 1);  // or more, when a program here opens something too
    EXPECTF(st.result.error == fs::Error::None, "%.*s", (int)why.len(), why.ptr);
    EXPECT(exists(join(dst, "a/p")) && !exists(src));
  } else {
    EXPECT_EQ(g_open_below.refusals, 1u);
    EXPECT(exists(join(src, "a/p")) && !exists(dst));
  }
  if (meanwhile == Meanwhile::Changes) {
    EXPECT(g_open_below.wrote);
    EXPECTF(st.result.error == fs::Error::Busy, "%.*s", (int)why.len(), why.ptr);
    EXPECT_EQ(st.result.failed, 1);
  }
  if (meanwhile == Meanwhile::Cancels || meanwhile == Meanwhile::CancelsCheck) {
    EXPECT(st.result.cancelled);
    EXPECTF(st.result.error == fs::Error::Cancelled, "%.*s", (int)why.len(), why.ptr);
    EXPECT_EQ(st.result.failed, 0);
  }
  if (meanwhile == Meanwhile::Cancels) {
    EXPECT_EQ(g_open_below.sleeps, 1u);
    EXPECTF(took < 5'000'000'000ull, "done after %llu ms", (unsigned long long)(took / 1'000'000));
  }
  if (checks) EXPECT_EQ(g_open_below.rechecks, 1u);
  if (meanwhile == Meanwhile::SlowCheck) {
    EXPECTF(st.result.error == fs::Error::OpenBelow, "%.*s", (int)why.len(), why.ptr);
    EXPECT_EQ(st.result.failed, 1);
  }
  EXPECT(settle());
#endif
}

TEST(fs_ops_move_open_below_for_a_moment) { check_open_below(fs::OpKind::Move, Meanwhile::LetsGo); }
TEST(fs_ops_rename_open_below_for_a_moment) { check_open_below(fs::OpKind::Rename, Meanwhile::LetsGo); }
TEST(fs_ops_undo_move_changed_while_open_below) { check_open_below(fs::OpKind::Move, Meanwhile::Changes); }
TEST(fs_ops_undo_rename_changed_while_open_below) { check_open_below(fs::OpKind::Rename, Meanwhile::Changes); }
TEST(fs_ops_rename_open_below_cancelled) { check_open_below(fs::OpKind::Rename, Meanwhile::Cancels); }
TEST(fs_ops_undo_move_open_below_checks_count_toward_bound) { check_open_below(fs::OpKind::Move, Meanwhile::SlowCheck); }
TEST(fs_ops_undo_move_open_below_cancelled_while_checking) { check_open_below(fs::OpKind::Move, Meanwhile::CancelsCheck); }
TEST(fs_ops_undo_rename_open_below_checks_count_toward_bound) { check_open_below(fs::OpKind::Rename, Meanwhile::SlowCheck); }
TEST(fs_ops_undo_rename_open_below_cancelled_while_checking) { check_open_below(fs::OpKind::Rename, Meanwhile::CancelsCheck); }

// Counted by the operation's worker in iw_test_op_recheck; read once the operation is done.
static u32 g_prompt_rechecks;

// An undo prompted about a folder in its way checks again, once answered, that what it moves back
// did not change meanwhile (it reads m\D's tree). A cancel during that check cut short what it read,
// so m\D looked changed: the undo failed Busy and counted D skipped (the answer). It ends as a cancel
// during the prompt does: cancelled, nothing failed or skipped, m\D as it was.
TEST(fs_ops_undo_move_prompt_cancelled_while_checking) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("prompt-check");
  REQUIRE(make_dir(dir.at("D")) && make_dir(dir.at("D/a")) && write_file(dir.at("D/a/p"), "p") && make_dir(dir.at("m")));
  Str src = dir.at("D"), placed_at = dir.at("m/D");
  OpState placed;
  REQUIRE(run_sync(&placed, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .target = dir.at("m")}));
  REQUIRE(placed.result.error == fs::Error::None && placed.placed.len == 1);
  REQUIRE(make_dir(src));  // in the way of the undo
  g_prompt_rechecks = 0;
  fs::fs_store(
      &iw_test_op_recheck, +[](fs::Op* op) {
        if (!g_prompt_rechecks++) fs::op_cancel(op);
      });
  OpState st;  // answers Skip
  bool finished = run_sync(
      &st, {.kind = fs::OpKind::Move, .sources = {&placed_at, 1}, .targets = {&src, 1}, .expect = {placed.placed.data, 1}});
  fs::fs_store(&iw_test_op_recheck, decltype(iw_test_op_recheck){});
  REQUIRE(finished);
  Str why = fs::error_text(st.result.error);
  EXPECT_EQ(st.conflicts, 1u);
  EXPECT_EQ(g_prompt_rechecks, 1u);
  EXPECT(st.result.cancelled);
  EXPECTF(st.result.error == fs::Error::Cancelled, "%.*s", (int)why.len(), why.ptr);
  EXPECT_EQ(st.result.failed, 0);
  EXPECT_EQ(st.result.skipped, 0);
  EXPECT(exists(dir.at("m/D/a/p")) && !exists(dir.at("D/a")));
  EXPECT(settle());
}

// An operation that waited for one of our listings in one of its folders (it never let go) tried no
// rename again in any of its folders: a move of A and B into m, our listing of A\sub open past the
// bound of the waits (100 ms here), another program with B\a\p open until the first wait. A failed,
// and B failed at once too (0 waits, 2 failed, B in place). Only A goes without the waits now: B
// waits and moves, and A starts none. The 100 ms are the bound of the waits to try again too, so B's
// first one puts the library's 2 s back: a program that reads what was just written (#7) may open
// B\a\p again as the test lets go.
TEST(fs_ops_move_open_below_beside_held_listing) {
#if !IW_OS_WINDOWS
  test::skip("only Windows refuses to rename a folder while something below it is open");
#else
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("open-beside-held");
  REQUIRE(make_dir(dir.at("A")) && make_dir(dir.at("A/sub")) && write_file(dir.at("A/sub/x"), "x"));
  REQUIRE(make_dir(dir.at("B")) && make_dir(dir.at("B/a")) && write_file(dir.at("B/a/p"), "p") && make_dir(dir.at("m")));
  HeldListing listing;
  REQUIRE(held_listing(dir.at("A/sub")));
  IwTestOpWaitBound bound(100'000'000);
  HeldFile held(dir.at("B/a/p"), false);
  REQUIRE(held.ok());
  g_open_below = {.held = &held, .held_in = dir.at("A")};
  fs::fs_store(
      &iw_test_op_refused_below, +[](fs::Op*, const char* path, unsigned long long len) {
        if (fs::fs_inside(Str(path, (usize)len), g_open_below.held_in)) {
          g_open_below.held_waits++;
          return;
        }
        if (g_open_below.refusals++) return;
        // This wait read its bound already, and A's wait for our listing is over.
        __atomic_store_n(&iw_test_op_waits.ns, 0ull, __ATOMIC_SEQ_CST);
        g_open_below.held->close();
      });
  Str sources[] = {dir.at("A"), dir.at("B")};
  OpState st;
  bool finished = run_sync(&st, {.kind = fs::OpKind::Move, .sources = {sources, 2}, .target = dir.at("m")});
  fs::fs_store(&iw_test_op_refused_below, decltype(iw_test_op_refused_below){});
  HeldListing::release();
  held.close();
  REQUIRE(finished);
  EXPECT_EQ(bound.ran_out().listings, 1u);
  EXPECT_EQ(g_open_below.held_waits, 0u);
  EXPECTF(g_open_below.refusals >= 1, "%u waits", g_open_below.refusals);  // or more, when a program here opens something too
  EXPECT_EQ(st.result.failed, 1);
  EXPECT_EQ(fs::error_text(st.result.error), "a file or folder in it is open in another program");
  EXPECT(exists(dir.at("A/sub/x")) && !exists(dir.at("m/A")));
  EXPECT(exists(dir.at("m/B/a/p")) && !exists(dir.at("B")));
  EXPECT(settle());
#endif
}

static struct {
  String late;     // created when the first item arrives
  String changed;  // appended to once it arrived
  String swap, swap_aside, swap_to;  // a folder the deleting walk is about to open, swapped for a link
  bool late_done, changed_done, swapped;
} g_hook;

static void hook_op(u32 where, Str path) {
  if (where == fs::kFsTestCopied) {
    if (!g_hook.late_done && g_hook.late.len()) g_hook.late_done = write_file(g_hook.late.str(), "came in later");
    if (!g_hook.changed_done && path == g_hook.changed.str()) g_hook.changed_done = write_file(path, " and changed", true);
  }
  if (where == fs::kFsTestWalk && !g_hook.swapped && g_hook.swap.len() && path == g_hook.swap.str()) {
    fs::OsResult r;
    g_hook.swapped = fs::os_rename(path, g_hook.swap_aside.str(), false, &r) && make_dir_link(path, g_hook.swap_to.str());
  }
}

// A move across volumes deletes from the source only what it copied and is still as it was
// (it listed the source again and deleted whatever was there: "late.txt in source=0 in target=0").
TEST(fs_ops_move_across_keeps_new) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("acrossdst");
  Str other = other_volume(dir);
  if (!other.len()) {
    return test::skip("no second writable volume");
  }
  TempDir away("across", other);
  REQUIRE(away.ok);
  Str src = away.at("src");
  REQUIRE(make_dir(src));
  REQUIRE(write_size(join(src, "a.bin"), 4 << 20));
  REQUIRE(write_file(join(src, "b.txt"), "b"));
  REQUIRE(make_dir(join(src, "sub")));
  REQUIRE(write_file(join(join(src, "sub"), "c.txt"), "c"));
  g_hook = {};
  g_hook.late.append(join(src, "late.txt"));
  g_hook.changed.append(join(src, "b.txt"));
  fs::fs_store(&fs::g_fs_test_op_hook, &hook_op);
  Str s[] = {src};
  OpState move;
  bool ran = run_sync(&move, {.kind = fs::OpKind::Move, .sources = {s, 1}, .target = dir.str()});
  fs::fs_store(&fs::g_fs_test_op_hook, (void (*)(u32, Str)) nullptr);
  REQUIRE(ran);
  REQUIRE(g_hook.late_done && g_hook.changed_done);
  EXPECT(exists(join(src, "late.txt")));          // came in later: stays, and so does its folder
  EXPECT_EQ(text_of(join(src, "b.txt")).str(), "b and changed");  // changed after its copy: stays
  EXPECT_EQ(move.result.error, fs::Error::Busy);
  EXPECT(!exists(join(src, "a.bin")) && !exists(join(src, "sub")));
  EXPECT_EQ(stat_of(join(dir.at("src"), "a.bin")).size, 4u << 20);
  EXPECT_EQ(text_of(join(join(dir.at("src"), "sub"), "c.txt")).str(), "c");
  EXPECT(!exists(join(dir.at("src"), "late.txt")));
  EXPECT(settle());
}

#if !IW_OS_WINDOWS
// Pipes and devices are not copied as data: a pipe's open waited for a writer forever (op_cancel
// could not stop it), /dev/zero would never end. They fail with Unsupported, the rest is copied.
TEST(fs_ops_copy_special) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("special");
  Str src = dir.at("src");
  REQUIRE(make_dir(src) && make_dir(dir.at("dst")));
  REQUIRE(write_file(join(src, "a.txt"), "a"));
  Str pipe = join(src, "pipe");
  REQUIRE(mkfifo(fs::fs_dup(scratch(), pipe), 0644) == 0);
  Str s[] = {src};
  OpState copy;
  run_op(&copy, {.kind = fs::OpKind::Copy, .sources = {s, 1}, .target = dir.at("dst")});
  REQUIRE(wait_for([&] { return copy.done; }));
  EXPECT_EQ(copy.result.error, fs::Error::Unsupported);
  EXPECT(copy.result.failed == 1 && copy.result.done == 2);
  EXPECT_EQ(text_of(join(join(dir.at("dst"), "src"), "a.txt")).str(), "a");
  EXPECT(!exists(join(join(dir.at("dst"), "src"), "pipe")));
  // Handed to the copy directly (a file swapped for a pipe or a device after the listing).
  BareOp b;
  fs::OsResult r1, r2;
  EXPECT(!fs::os_copy_file(&b.op, pipe, dir.at("pipe-copy"), &r1) && r1.error == fs::Error::Unsupported);
  EXPECT(!fs::os_copy_file(&b.op, "/dev/zero", dir.at("zero-copy"), &r2) && r2.error == fs::Error::Unsupported);
  EXPECT(!exists(dir.at("pipe-copy")) && !exists(dir.at("zero-copy")));
  EXPECT(settle());
}
#endif

// A name that differs only in case, on a case-insensitive file system (Windows, macOS; Linux where
// TMPDIR is on one: vfat, ntfs3, ext4 casefold, WSL's /mnt/c): the item finds itself under the new
// name. Linux said EEXIST (RENAME_NOREPLACE).
TEST(fs_ops_rename_case) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("case");
  REQUIRE(write_file(dir.at("CaseProbe.txt"), ""));
  if (!exists(dir.at("caseprobe.txt"))) {
    return test::skip("case-sensitive volume; set TMPDIR to a case-insensitive file system");
  }
  REQUIRE(write_file(dir.at("File.txt"), "data"));
  REQUIRE(make_dir(dir.at("Dir")));
  REQUIRE(write_file(join(dir.at("Dir"), "inner.txt"), "inner"));
  Str file[] = {dir.at("File.txt")};
  OpState r1;
  REQUIRE(run_sync(&r1, {.kind = fs::OpKind::Rename, .sources = {file, 1}, .target = "file.txt"}));
  EXPECT(r1.result.error == fs::Error::None && r1.result.done == 1 && r1.conflicts == 0);
  Str folder[] = {dir.at("Dir")};
  OpState r2;
  REQUIRE(run_sync(&r2, {.kind = fs::OpKind::Rename, .sources = {folder, 1}, .target = "dir"}));
  EXPECT(r2.result.error == fs::Error::None && r2.result.done == 1);
  {
    DirList d(dir.str());
    EXPECT(d.find("file.txt") && !d.find("File.txt"));
    EXPECT(d.find("dir") && !d.find("Dir"));
    EXPECT_EQ(d.all.len, 3);  // no temporary name left
  }
  EXPECT_EQ(text_of(dir.at("file.txt")).str(), "data");
  EXPECT_EQ(text_of(join(dir.at("dir"), "inner.txt")).str(), "inner");
  // Another item that differs in more than case is a conflict as always.
  Str again[] = {dir.at("file.txt")};
  OpState r3;
  REQUIRE(run_sync(&r3, {.kind = fs::OpKind::Rename, .sources = {again, 1}, .target = "CASEPROBE.TXT"}));
  EXPECT(r3.conflicts == 1 && r3.result.skipped == 1);
  // Letters beyond the folding of compare_names (Vietnamese, Armenian, fullwidth): the file id and
  // the stored name tell, not a case table ("ạ.txt -> Ạ.txt: conflicts=1 skipped=1"; the Armenian
  // folder with Replace: Exists).
  const char* pairs[][2] = {{"\xE1\xBA\xA1.txt", "\xE1\xBA\xA0.txt"},          // ạ.txt, Ạ.txt
                            {"\xD5\xA1-dir", "\xD4\xB1-dir"},                  // ա-dir, Ա-dir
                            {"\xEF\xBD\x81.txt", "\xEF\xBC\xA1.txt"}};         // ａ.txt, Ａ.txt
  for (u32 i = 0; i < IW_COUNT(pairs); i++) {
    Str from = dir.at(cstr(pairs[i][0]));
    bool folder = i == 1;
    REQUIRE(folder ? make_dir(from) : write_file(from, "script"));
    if (!exists(dir.at(cstr(pairs[i][1])))) {
      if (test::verbose()) printf("  fs_ops_rename_case: %s and %s are two names here\n", pairs[i][0], pairs[i][1]);
      continue;
    }
    Str one[] = {from};
    OpState st;
    REQUIRE(run_sync(&st, {.kind = fs::OpKind::Rename,
                           .sources = {one, 1},
                           .target = cstr(pairs[i][1]),
                           .conflicts = folder ? fs::Resolution::Replace : fs::Resolution::Ask}));
    EXPECT(st.result.error == fs::Error::None && st.result.done == 1 && st.conflicts == 0);
    DirList d(dir.str());
    EXPECT(d.find(cstr(pairs[i][1])) && !d.find(cstr(pairs[i][0])));
    if (!folder) EXPECT_EQ(text_of(dir.at(cstr(pairs[i][1]))).str(), "script");
  }
  // A hard link of the item under another name is another entry: never renamed over, both stay
  // (Windows asks, as for any other item; elsewhere renames without replacing may refuse it).
  REQUIRE(write_file(dir.at("one.txt"), "one"));
  if (make_hardlink(dir.at("Two.txt"), dir.at("one.txt"))) {
    Str ones[] = {dir.at("one.txt")};
    OpState hard;
    REQUIRE(run_sync(&hard, {.kind = fs::OpKind::Rename, .sources = {ones, 1}, .target = "two.txt"}));
#if IW_OS_WINDOWS
    EXPECT(hard.conflicts == 1 && hard.result.skipped == 1);
#endif
    EXPECT(hard.result.done == 0);
    EXPECT_EQ(text_of(dir.at("one.txt")).str(), "one");
    EXPECT_EQ(text_of(dir.at("Two.txt")).str(), "one");
  }
  EXPECT(settle());
}

#if IW_OS_WINDOWS
// One file is one volume serial number, file id and, on local volumes, device: sector clones,
// shadow copies and mounted copies of a disk keep serial numbers and file ids (their files counted
// as the ones they were copied from: a copy went next to the "same" file, a move did nothing).
TEST(fs_win_identity) {
  FILE_ID_INFO x = {}, y = {};
  x.VolumeSerialNumber = y.VolumeSerialNumber = 0x1234;
  x.FileId.Identifier[0] = y.FileId.Identifier[0] = 7;
  EXPECT(fs::win_same_identity(x, L"\\Device\\HarddiskVolume3", y, L"\\Device\\HarddiskVolume3"));
  EXPECT(!fs::win_same_identity(x, L"\\Device\\HarddiskVolume3", y, L"\\Device\\HarddiskVolumeShadowCopy2"));
  EXPECT(fs::win_same_identity(x, L"", y, L"\\Device\\HarddiskVolume3"));  // a share's device: the ids alone
  y.FileId.Identifier[0] = 8;
  EXPECT(!fs::win_same_identity(x, L"\\Device\\HarddiskVolume3", y, L"\\Device\\HarddiskVolume3"));
  // The devices of real files: a local volume's, one for the whole volume.
  ArenaScope scope(scratch());
  TempDir dir("identity");
  REQUIRE(make_dir(dir.at("sub")) && write_file(dir.at("a.txt"), "a") && write_file(join(dir.at("sub"), "b.txt"), "b"));
  wchar_t da[64], db[64];
  HANDLE ha = fs::win_open_item(dir.at("a.txt"), false), hb = fs::win_open_item(join(dir.at("sub"), "b.txt"), false);
  REQUIRE(ha != INVALID_HANDLE_VALUE && hb != INVALID_HANDLE_VALUE);
  fs::win_volume_device(ha, da, IW_COUNT(da));
  fs::win_volume_device(hb, db, IW_COUNT(db));
  CloseHandle(ha);
  CloseHandle(hb);
  EXPECT(wcsncmp(da, L"\\Device\\", 8) == 0 && wcschr(da + 8, L'\\') == nullptr);
  EXPECT(wcscmp(da, db) == 0);
  // Still one file through a hard link and through a junction, two files apart.
  REQUIRE(make_hardlink(dir.at("hard.txt"), dir.at("a.txt")));
  REQUIRE(make_junction(dir.at("via"), dir.at("sub")));
  EXPECT(fs::os_same_file(dir.at("a.txt"), dir.at("hard.txt"), false));
  EXPECT(fs::os_same_file(join(dir.at("via"), "b.txt"), join(dir.at("sub"), "b.txt"), false));
  EXPECT(!fs::os_same_file(dir.at("a.txt"), join(dir.at("sub"), "b.txt"), false));
  EXPECT(!fs::os_same_file(dir.at("via"), dir.at("sub"), false));
  EXPECT(fs::os_same_file(dir.at("via"), dir.at("sub"), true));
}
#endif

// Cancel as the answer to a conflict (preset or asked) stops the operation and reports it
// cancelled: the next item was copied and the result said not cancelled.
TEST(fs_ops_conflict_cancel) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("ccancel");
  REQUIRE(make_dir(dir.at("src")) && make_dir(dir.at("dst")));
  Str x = join(dir.at("src"), "x.txt"), y = join(dir.at("src"), "y.txt");
  REQUIRE(write_file(x, "new") && write_file(y, "y"));
  REQUIRE(write_file(join(dir.at("dst"), "x.txt"), "old"));
  Str both[] = {x, y};
  for (int asked = 0; asked < 2; asked++)
    for (int moving = 0; moving < 2; moving++) {
      OpState st;
      st.answer = fs::Resolution::Cancel;
      REQUIRE(run_sync(&st, {.kind = moving ? fs::OpKind::Move : fs::OpKind::Copy,
                             .sources = {both, 2},
                             .target = dir.at("dst"),
                             .conflicts = asked ? fs::Resolution::Ask : fs::Resolution::Cancel}));
      EXPECT(st.result.cancelled && st.result.error == fs::Error::Cancelled);
      EXPECT_EQ(st.conflicts, asked ? 1u : 0u);
      EXPECT(!exists(join(dir.at("dst"), "y.txt")) && exists(y));
      EXPECT_EQ(text_of(join(dir.at("dst"), "x.txt")).str(), "old");
    }
  Str ys[] = {y};
  OpState rename;
  rename.answer = fs::Resolution::Cancel;
  REQUIRE(run_sync(&rename, {.kind = fs::OpKind::Rename, .sources = {ys, 1}, .target = "x.txt"}));
  EXPECT(rename.result.cancelled && rename.conflicts == 1);
  EXPECT(exists(y) && text_of(x).str() == "new");
  OpState create;
  REQUIRE(run_sync(&create, {.kind = fs::OpKind::CreateFolder, .target = dir.at("src"), .conflicts = fs::Resolution::Cancel}));
  EXPECT(create.result.cancelled && create.result.skipped == 0 && create.path.len() == 0);
  Str xs[] = {x};
  OpState restore;
  REQUIRE(run_sync(&restore,
                   {.kind = fs::OpKind::Restore, .sources = {ys, 1}, .targets = {xs, 1}, .conflicts = fs::Resolution::Cancel}));
  EXPECT(restore.result.cancelled && exists(y) && text_of(x).str() == "new");
  EXPECT(settle());
}

// Dates past 2262 (or before 1678) do not fit nanoseconds in an i64: clamped, not overflowed (a
// file dated 3000 aborted debug builds and listed garbage in release ones).
TEST(fs_times_far) {
  EXPECT_EQ(fs::fs_time_ns(32503680000ll, 0), INT64_MAX);  // 3000-01-01
  EXPECT_EQ(fs::fs_time_ns(-32503680000ll, 0), INT64_MIN);
  EXPECT_EQ(fs::fs_time_ns(9223372036ll, 854775807), INT64_MAX);
  EXPECT_EQ(fs::fs_time_ns(9223372036ll, 854775808), INT64_MAX);
  EXPECT_EQ(fs::fs_time_ns(-1, 5), -999999995);
#if IW_OS_WINDOWS
  EXPECT_EQ(fs::win_time(441481536000000000ll), INT64_MAX);  // FILETIME of 3000-01-01
  EXPECT_EQ(fs::win_time(1), INT64_MIN);                     // 1601
  EXPECT_EQ(fs::win_time(116444736000000000ll + 15), 1500);
#endif
  fs::LocalTime hi = fs::local_time(INT64_MAX), lo = fs::local_time(INT64_MIN);
  EXPECT(hi.year == 2262 || hi.year == 0);
  EXPECT(lo.year == 1677 || lo.year == 0);  // Windows has no local time before 1970
  // A file the system dates 3000: it lists and stats with the latest time there is.
  ArenaScope scope(scratch());
  TempDir dir("times");
  Str f = dir.at("future.txt");
  REQUIRE(write_file(f, "x"));
  bool beyond;
#if IW_OS_WINDOWS
  HANDLE h = CreateFileW(fs::win_path(scratch(), f), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  REQUIRE(h != INVALID_HANDLE_VALUE);
  u64 ft = 441481536000000000ull;
  FILETIME t = {(DWORD)ft, (DWORD)(ft >> 32)}, got = {};
  SetFileTime(h, nullptr, nullptr, &t);
  GetFileTime(h, nullptr, nullptr, &got);
  CloseHandle(h);
  beyond = (((u64)got.dwHighDateTime << 32) | got.dwLowDateTime) > 116444736000000000ull + 92233720368547758ull;
#else
  struct timespec t[2] = {{0, UTIME_OMIT}, {(time_t)32503680000ll, 0}};
  utimensat(AT_FDCWD, fs::fs_dup(scratch(), f), t, 0);
  struct stat st;
  REQUIRE(stat(fs::fs_dup(scratch(), f), &st) == 0);
#if IW_OS_MACOS
  beyond = (i64)st.st_mtimespec.tv_sec > 9223372036ll;
#else
  beyond = (i64)st.st_mtim.tv_sec > 9223372036ll;
#endif
#endif
  if (!beyond) {
    if (test::verbose()) printf("  fs_times_far: this file system keeps no date past 2262\n");
    return;
  }
  EXPECT_EQ(stat_of(f).modified, INT64_MAX);
  DirList d(dir.str());
  REQUIRE(d.find("future.txt"));
  EXPECT_EQ(d.find("future.txt")->modified, INT64_MAX);
}

// Operations take absolute paths without "." or "..": "/tmp/.." passed the root check before Delete
// ("C:\Users\x\.." emptied C:\Users), and "x/.." became an item named "..". Refused, nothing touched.
TEST(fs_ops_dotted_paths) {
  loop_init();
#if IW_OS_WINDOWS
  EXPECT(fs::fs_op_path("C:\\a\\b") && fs::fs_op_path("C:/a/b/") && fs::fs_op_path("C:\\"));
  EXPECT(fs::fs_op_path("\\\\server\\share\\a") && fs::fs_op_path("\\\\?\\C:\\a") && fs::fs_op_path("\\\\?\\UNC\\server\\share\\a"));
  EXPECT(!fs::fs_op_path("C:\\Windows\\..") && !fs::fs_op_path("C:\\a\\.\\b") && !fs::fs_op_path("C:\\a\\..\\"));
  EXPECT(!fs::fs_op_path("C:a") && !fs::fs_op_path("\\a") && !fs::fs_op_path("a\\b") && !fs::fs_op_path(""));
  EXPECT(!fs::fs_op_path("\\\\.\\C:\\a") && !fs::fs_op_path("\\\\?\\Volume{01234567-89ab-cdef-0123-456789abcdef}\\a"));
  EXPECT(!fs::fs_op_path("\\\\server\\..\\a") && !fs::fs_op_path("\\\\?\\UNC\\..\\share\\a"));
#else
  EXPECT(fs::fs_op_path("/a/b") && fs::fs_op_path("/a//b/") && fs::fs_op_path("/") && fs::fs_op_path("/a/.hidden/..."));
  EXPECT(!fs::fs_op_path("/tmp/..") && !fs::fs_op_path("/.") && !fs::fs_op_path("/a/./b") && !fs::fs_op_path("/a/../"));
  EXPECT(!fs::fs_op_path("a/b") && !fs::fs_op_path("") && !fs::fs_op_path(Str("/a\0b", 4)));
#endif
  ArenaScope scope(scratch());
  TempDir dir("dots");
  Str a = dir.at("a");
  REQUIRE(make_dir(a) && make_dir(join(a, "b")) && make_dir(dir.at("dst")));
  REQUIRE(write_file(join(a, "keep.txt"), "keep"));
  Str up = join(join(a, "b"), "..");  // the system would take it for a
  Str ups[] = {up};
  Str keep[] = {join(up, "keep.txt")};
  Str plain[] = {join(a, "keep.txt")};
  Str relative[] = {"keep.txt"};
  struct Case {
    fs::OpKind kind;
    Slice<const Str> sources;
    Str target;
    Slice<const Str> targets;
  } cases[] = {
      {fs::OpKind::Delete, {ups, 1}, {}, {}},
      {fs::OpKind::Delete, {relative, 1}, {}, {}},
      {fs::OpKind::Trash, {ups, 1}, {}, {}},
      {fs::OpKind::Copy, {ups, 1}, dir.at("dst"), {}},
      {fs::OpKind::Move, {plain, 1}, join(join(dir.at("dst"), "x"), ".."), {}},
      {fs::OpKind::Rename, {keep, 1}, "renamed.txt", {}},
      {fs::OpKind::CreateFolder, {}, join(up, "new"), {}},
      {fs::OpKind::Restore, {plain, 1}, {}, {keep, 1}},
  };
  for (const Case& c : cases) {
    OpState st;
    REQUIRE(run_sync(&st, {.kind = c.kind, .sources = c.sources, .target = c.target, .targets = c.targets}));
    EXPECTF(st.result.error == fs::Error::Invalid && st.result.done == 0, "op kind %d", (int)c.kind);
  }
  EXPECT_EQ(text_of(join(a, "keep.txt")).str(), "keep");
  EXPECT(exists(join(a, "b")) && !exists(join(a, "new")) && !exists(join(a, "renamed.txt")));
  {
    DirList d(dir.at("dst"));
    EXPECT_EQ(d.all.len, 0);
  }
  EXPECT(settle());
}

#if IW_OS_WINDOWS
// Verbatim roots ("\\?\C:\") are roots: their '?' was taken for a wildcard, so stat refused them
// with InvalidName, and so did copies into one (the target's check, and "keep both" naming).
DRIVE_TEST(fs_ops_verbatim_root) {
  loop_init();
  ArenaScope scope(scratch());
  fs::Entry e;
  fs::OsResult res;
  EXPECT(fs::os_stat(scratch(), "\\\\?\\C:\\", &e, &res) && e.is_dir());
  res = {};
  EXPECT(!fs::os_stat(scratch(), "C:\\a?b", &e, &res) && res.error == fs::Error::InvalidName);  // still refused below a root
  TempDir dir("verbatim");
  REQUIRE(make_dir(dir.at("drive")) && write_file(dir.at("a.txt"), "verbatim"));
  // A temporary drive letter on the test folder, so its root can be written to.
  wchar_t letter = test::claim_drive(fs::win_path(scratch(), dir.at("drive")));
  if (!letter) return;
  char root[16];
  snprintf(root, sizeof root, "\\\\?\\%c:\\", (char)letter);
  res = {};
  bool stat_ok = fs::os_stat(scratch(), cstr(root), &e, &res) && e.is_dir();
  Str sources[] = {dir.at("a.txt")};
  OpState copy, both;
  bool ran = run_on_drive(&copy, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = cstr(root)}) &&
             run_on_drive(&both, {.kind = fs::OpKind::Copy, .sources = {sources, 1}, .target = cstr(root),
                                  .conflicts = fs::Resolution::KeepBoth});
  EXPECT(test::recover_drive());
  REQUIRE(ran);
  EXPECT(stat_ok);
  EXPECT_EQ(copy.result.error, fs::Error::None);
  EXPECT_EQ(copy.result.done, 1);
  EXPECT_EQ(both.result.error, fs::Error::None);
  EXPECT_EQ(both.result.done, 1);
  EXPECT_EQ(text_of(join(dir.at("drive"), "a.txt")).str(), "verbatim");
  DirList d(dir.at("drive"));
  EXPECT_EQ(d.all.len, 2);
  EXPECT(settle());
}
#endif
// A path that is not UTF-8 never becomes the working directory: macOS built the trash's URL from
// an empty string for such bytes, and trashed the working directory.
TEST(fs_ops_trash_odd_bytes) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir cwd("cwd");
  TempDir dir("odd");
#if IW_OS_WINDOWS
  wchar_t old[MAX_PATH * 2];
  DWORD n = GetCurrentDirectoryW((DWORD)IW_COUNT(old), old);
  REQUIRE(n && n < IW_COUNT(old) && SetCurrentDirectoryW(fs::win_path(scratch(), cwd.str())));
#else
  char old[4096];
  REQUIRE(getcwd(old, sizeof old) && chdir(fs::fs_dup(scratch(), cwd.str())) == 0);
#endif
  Str odd[] = {join(dir.str(), Str("\xFF\xFE-missing.txt", 14))};
  OpState trash;
  bool ran = run_sync(&trash, {.kind = fs::OpKind::Trash, .sources = {odd, 1}});
#if IW_OS_WINDOWS
  SetCurrentDirectoryW(old);
#else
  REQUIRE(chdir(old) == 0);
#endif
  REQUIRE(ran);
  EXPECT(trash.result.failed == 1 && trash.result.done == 0);
  EXPECT(exists(cwd.str()));
  EXPECT(settle());
}

// The walk of a Delete never follows a link swapped in for a folder after it was listed (the
// classic rm -rf race): it deleted what the link pointed to.
TEST(fs_ops_delete_swapped_link) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("swap");
  REQUIRE(make_dir(dir.at("victim")));
  REQUIRE(write_file(join(dir.at("victim"), "keep.txt"), "keep"));
  Str del = dir.at("del"), sub = join(dir.at("del"), "sub");
  REQUIRE(make_dir(del) && make_dir(sub));
  REQUIRE(write_file(join(sub, "f.txt"), "f"));
  REQUIRE(write_file(join(del, "g.txt"), "g"));
  g_hook = {};
  g_hook.swap.append(sub);
  g_hook.swap_aside.append(dir.at("sub-aside"));
  g_hook.swap_to.append(dir.at("victim"));
  fs::fs_store(&fs::g_fs_test_op_hook, &hook_op);
  Str dels[] = {del};
  OpState st;
  bool ran = run_sync(&st, {.kind = fs::OpKind::Delete, .sources = {dels, 1}});
  fs::fs_store(&fs::g_fs_test_op_hook, (void (*)(u32, Str)) nullptr);
  REQUIRE(ran);
  REQUIRE(g_hook.swapped);
  EXPECT_EQ(text_of(join(dir.at("victim"), "keep.txt")).str(), "keep");
  EXPECT_EQ(st.result.error, fs::Error::Invalid);  // the link where the folder was: refused
  EXPECT(!exists(join(del, "g.txt")));
  EXPECT(exists(join(dir.at("sub-aside"), "f.txt")));
  EXPECT(settle());
}

// A Delete holds a few folders open whatever the depth: one descriptor per level ran processes
// out of them (EMFILE at depth 300 with 256 descriptors, macOS's default; 1100 with 1024). Here
// the process gets 80 more descriptors than it has open, for a tree 300 folders deep.
TEST(fs_ops_delete_deep) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("deep");
  constexpr u32 kDepth = 300;
  String p;
  p.append(dir.at("d"));
  u32 items = 0;
  for (u32 i = 0; i < kDepth; i++) {
    REQUIRE(make_dir(p.str()));
    items++;
    if (i % 60 == 0 || i == kDepth - 1) items += write_file(join(p.str(), "f.txt"), "f") ? 1 : 0;
    p.append(fs::kSeparator);
    p.append('d');
  }
  Str top[] = {dir.at("d")};
  OpState st;
#if IW_OS_WINDOWS
  REQUIRE(run_sync(&st, {.kind = fs::OpKind::Delete, .sources = {top, 1}}));
#else
  struct rlimit old;
  REQUIRE(getrlimit(RLIMIT_NOFILE, &old) == 0);
  int highest = 0;
  for (int fd = 0; fd < 65536 && (rlim_t)fd < old.rlim_cur; fd++)
    if (fcntl(fd, F_GETFD) != -1) highest = fd;
  struct rlimit tight = old;
  tight.rlim_cur = (rlim_t)highest + 1 + 80;
  bool limited = tight.rlim_cur < kDepth && tight.rlim_cur <= old.rlim_cur && setrlimit(RLIMIT_NOFILE, &tight) == 0;
  if (!limited && test::verbose()) printf("  fs_ops_delete_deep: descriptors not limited (%d open)\n", highest + 1);
  bool ran = run_sync(&st, {.kind = fs::OpKind::Delete, .sources = {top, 1}});
  if (limited) setrlimit(RLIMIT_NOFILE, &old);
  REQUIRE(ran);
#endif
  EXPECT_EQ(st.result.error, fs::Error::None);
  EXPECT_EQ(st.result.done, items);
  EXPECT(!exists(dir.at("d")));
  EXPECT(settle());
}

#if !IW_OS_WINDOWS
// Moving a directory whose destination metadata cannot be read (write+execute only: 0300) still
// reports the move completion separately from the omitted undo placement.
TEST(fs_ops_move_unreadable_directory) {
  if (geteuid() == 0) return test::skip("root ignores mode 0300");
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  TempDir dir("move-0300");
  Str src = dir.at("secret"), dst_dir = dir.at("dst"), dst = join(dst_dir, "secret");
  REQUIRE(make_dir(src) && make_dir(dst_dir) && write_file(join(src, "inner.txt"), "hi"));
  struct RestoreMode {
    const char* a = nullptr;
    const char* b = nullptr;
    ~RestoreMode() {
      if (a) chmod(a, 0700);
      if (b) chmod(b, 0700);
    }
  } restore{fs::fs_dup(scratch(), src), fs::fs_dup(scratch(), dst)};
  REQUIRE(chmod(restore.a, 0300) == 0);
  OpState move;
  REQUIRE(run_sync(&move, {.kind = fs::OpKind::Move, .sources = {&src, 1}, .target = dst_dir}));
  EXPECT_EQ(move.result.error, fs::Error::None);
  EXPECT_EQ(move.result.done, 1u);
  EXPECT_EQ(move.result.failed, 0u);
  EXPECT(!exists(src) && exists(dst));
  REQUIRE_EQ(move.completed_sources.len, 1u);
  EXPECT_EQ(move.completed_sources[0].str(), src);
  EXPECT_EQ(move.placed.len, 0u);
}

static u32 count_open_fds(rlim_t limit) {
  u32 open = 0;
  int cap = limit < 4096 ? (int)limit : 4096;
  for (int fd = 0; fd < cap; fd++)
    if (fcntl(fd, F_GETFD) != -1) open++;
  return open;
}

TEST(fs_ops_copied_tree_descriptor_depth) {
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  struct Fixture {
    Fixture() {
      iw_test_guarded_trash = [](fs::Op* op) {
        for (u32 i = 0; i < op->opts.sources.len; i++) fs::op_trashed(op, i, {});
        op->result.done += (u32)op->opts.sources.len;
      };
    }
    ~Fixture() {
      IW_CHECK(settle());
      fs::fs_store(&fs::g_fs_test_op_hook, (void (*)(u32, Str)) nullptr);
      iw_test_guarded_trash = nullptr;
    }
  } fixture;
  TempDir dir("stamp-depth");
  Str src = dir.at("src"), dst = dir.at("dst");
  REQUIRE(make_dir(src) && make_dir(dst));
  constexpr u32 kDepth = 200;
  String deep;
  deep.append(src);
  for (u32 i = 0; i < kDepth; i++) {
    deep.append(fs::kSeparator);
    deep.append('d');
    REQUIRE(make_dir(deep.str()));
  }
  REQUIRE(make_dir(join(deep.str(), "left")) && make_dir(join(deep.str(), "right")));
  REQUIRE(write_file(join(join(deep.str(), "left"), "a.txt"), "left"));
  REQUIRE(write_file(join(join(deep.str(), "right"), "b.txt"), "right"));
  REQUIRE(make_symlink(join(join(deep.str(), "right"), "link"), "b.txt", false));

  OpState copy;
  REQUIRE(run_sync(&copy, {.kind = fs::OpKind::Copy, .sources = {&src, 1}, .target = dst}));
  REQUIRE_EQ(copy.result.error, fs::Error::None);
  REQUIRE_EQ(copy.placed.len, 1u);
  Str placed = copy.placed_to[0].str();
  String placed_deep, mid_deep;
  placed_deep.append(placed);
  for (u32 i = 0; i < kDepth; i++) {
    placed_deep.append(fs::kSeparator);
    placed_deep.append('d');
    if (i == 99) mid_deep.append(placed_deep.str());
  }
  Str extra = join(join(placed_deep.str(), "right"), "extra.txt");

  struct rlimit old{};
  REQUIRE(getrlimit(RLIMIT_NOFILE, &old) == 0);
  struct RestoreLimit {
    struct rlimit saved;
    bool active = false;
    ~RestoreLimit() {
      if (active) setrlimit(RLIMIT_NOFILE, &saved);
    }
  } restore{old, false};
  struct rlimit tight = old;
  tight.rlim_cur = 64;
  if (tight.rlim_cur <= old.rlim_max && setrlimit(RLIMIT_NOFILE, &tight) == 0) restore.active = true;
  REQUIRE(restore.active);

  // Measure open descriptors at every directory visited by op_tree_stamp (zero extra FDs).
  static struct {
    u32 baseline, peak_delta, visits;
    rlim_t limit;
    String reparent_at, reparent_parent, reparent_aside;
    bool reparented;
  } probe;
  probe = {};
  probe.limit = tight.rlim_cur;
  probe.baseline = count_open_fds(tight.rlim_cur);
  auto hook = [](u32 where, Str path) {
    if (where != fs::kFsTestStamp) return;
    probe.visits++;
    u32 now = count_open_fds(probe.limit);
    u32 delta = now > probe.baseline ? now - probe.baseline : 0;
    if (delta > probe.peak_delta) probe.peak_delta = delta;
    if (!probe.reparented && probe.reparent_at.len() && path == probe.reparent_at.str()) {
      fs::OsResult r;
      probe.reparented = fs::os_rename(probe.reparent_parent.str(), probe.reparent_aside.str(), false, &r);
    }
  };
  fs::fs_store(&fs::g_fs_test_op_hook, +hook);

  fs::OpOptions undo = {.kind = fs::OpKind::Trash, .sources = {&placed, 1}, .expect = {copy.placed.data, 1}};
  REQUIRE(write_file(extra, "extra"));
  OpState edited;
  REQUIRE(run_sync(&edited, undo));
  EXPECT_EQ(edited.result.error, fs::Error::None);
  EXPECT_EQ(edited.conflicts, 1u);
  EXPECT_EQ(edited.result.done, 0u);
  EXPECT(probe.visits >= kDepth + 3);
  EXPECT(probe.peak_delta <= fs::kOpHeldDirs + 2u);
  EXPECT_EQ(count_open_fds(tight.rlim_cur), probe.baseline);

  REQUIRE(unlink(fs::fs_dup(scratch(), extra)) == 0);
  probe.visits = 0;
  probe.peak_delta = 0;
  OpState clean;
  REQUIRE(run_sync(&clean, undo));
  EXPECT_EQ(clean.result.error, fs::Error::None);
  EXPECT_EQ(clean.conflicts, 0u);
  EXPECT_EQ(clean.result.done, 1u);
  EXPECT(probe.visits >= kDepth + 3);
  EXPECT(probe.peak_delta <= fs::kOpHeldDirs + 2u);
  EXPECT_EQ(count_open_fds(tight.rlim_cur), probe.baseline);
  if (test::verbose())
    printf("  200-deep stamp under RLIMIT_NOFILE=64: visits=%u peak_extra_fds=%u baseline=%u\n",
           probe.visits, probe.peak_delta, probe.baseline);

  // Reparenting a parked directory mid-walk must fail Busy with zero leaked descriptors.
  probe.reparent_at.append(placed_deep.str());
  probe.reparent_parent.append(mid_deep.str());
  probe.reparent_aside.append(dir.at("moved-aside"));
  probe.reparented = false;
  OpState moved;
  REQUIRE(run_sync(&moved, undo));
  EXPECT(probe.reparented);
  EXPECT_EQ(moved.result.error, fs::Error::Busy);
  EXPECT_EQ(moved.result.done, 0u);
  EXPECT_EQ(count_open_fds(tight.rlim_cur), probe.baseline);
  fs::fs_store(&fs::g_fs_test_op_hook, (void (*)(u32, Str)) nullptr);
}
#endif

TEST(fs_tree_stamp_shallow_does_not_park) {
  // Shallow copied-folder stamp walks (depth <= kOpHeldDirs) must not pay park/unpark syscalls.
  ArenaScope scope(scratch());
  TempDir d("stamp-shallow");
  REQUIRE(make_dir(d.at("a")) && make_dir(d.at("a/b")) && make_dir(d.at("a/b/c")));
  REQUIRE(write_file(d.at("a/b/c/leaf.txt"), "leaf"));
  static u32 park_calls;
  park_calls = 0;
  constexpr auto count_park = +[](fs::DirReader* dir, fs::OsResult* res) -> fs::DirPark {
    ++park_calls;
    return fs::dir_park(dir, res);
  };
  BareOp bare;
  u64 stamp = 0;
  fs::OsResult res{};
  EXPECT(fs::op_tree_stamp<count_park>(&bare.op, nullptr, d.at("a"), &stamp, &res));
  EXPECT_EQ(res.error, fs::Error::None);
  EXPECT_EQ(park_calls, 0u);
  EXPECT(stamp != 0);
}

TEST(fs_tree_stamp_park_failure_stops) {
  // If dir_park fails past kOpHeldDirs, op_tree_stamp must stop immediately and close every open
  // directory instead of continuing with the parent still open and breaking the descriptor bound.
  ArenaScope scope(scratch());
  TempDir d("park-fail");
  String deep;
  deep.append(d.at("a"));
  REQUIRE(make_dir(deep.str()));
  for (u32 i = 0; i < fs::kOpHeldDirs + 2; ++i) {
    deep.append(fs::kSeparator);
    deep.append('d');
    REQUIRE(make_dir(deep.str()));
  }
  REQUIRE(write_file(join(deep.str(), "leaf.txt"), "leaf"));
#if !IW_OS_WINDOWS
  struct rlimit lim{};
  REQUIRE(getrlimit(RLIMIT_NOFILE, &lim) == 0);
  rlim_t scan = lim.rlim_cur < 256 ? lim.rlim_cur : 256;
  u32 fds_before = count_open_fds(scan);
#endif
  static u32 park_calls;
  park_calls = 0;
  constexpr auto fail_park = +[](fs::DirReader*, fs::OsResult* res) -> fs::DirPark {
    ++park_calls;
    if (res) res->error = fs::Error::Io;
    return fs::DirPark::Failed;
  };
  BareOp bare;
  u64 stamp = 0;
  fs::OsResult res{};
  EXPECT(!fs::op_tree_stamp<fail_park>(&bare.op, nullptr, d.at("a"), &stamp, &res));
  EXPECT_EQ(res.error, fs::Error::Io);
  EXPECT_EQ(park_calls, 1u);
#if !IW_OS_WINDOWS
  EXPECT_EQ(count_open_fds(scan), fds_before);
#endif
}

// ---------------------------------------------------------------------------------------------
// Volumes and places

#if IW_OS_LINUX
// Independent of query_volumes: an empty result on an eligible root must still fail.
static String excluded_volume_root() {
  FILE* f = fopen("/proc/self/mountinfo", "r");
  if (!f) return {};
  String reason;
  char* line = nullptr;
  size_t cap = 0;
  while (getline(&line, &cap, f) >= 0) {
    char at[3];
    if (sscanf(line, "%*s %*s %*s %*s %2s", at) != 1 || strcmp(at, "/")) continue;
    reason.clear();
    char* dash = strstr(line, " - ");
    char type[128];
    if (!dash || sscanf(dash + 3, "%127s", type) != 1) break;
    static const Str excluded[] = {"proc", "sysfs", "devtmpfs", "devpts", "tmpfs", "cgroup", "cgroup2", "pstore", "bpf",
                                   "securityfs", "debugfs", "tracefs", "configfs", "fusectl", "mqueue", "hugetlbfs", "autofs",
                                   "binfmt_misc", "nsfs", "squashfs", "efivarfs", "rpc_pipefs", "nfsd", "ramfs", "selinuxfs",
                                   "overlay", "fuse.portal", "fuse.gvfsd-fuse", "none"};
    bool pseudo = false;
    for (Str name : excluded) pseudo |= name == cstr(type);
    if (!pseudo) break;
    reason.appendf("system volume unavailable: / has excluded filesystem type %s", type);
  }
  // Unknown, ambiguous or unreadable input is not evidence for a skip.
  if (!feof(f) || ferror(f)) reason.clear();
  free(line);
  fclose(f);
  return reason;
}

TEST(fs_volumes_places_mountinfo_classification) {
  ArenaScope scope(scratch());
  Str mounts = "10 1 8:1 / / rw shared:1 - ext4 /dev/test1 rw\n"
               "11 10 8:2 /sub /workspace rw - btrfs /dev/test2 rw\n"
               "12 10 8:3 / /run/media/test/usb rw - vfat /dev/test3 rw\n"
               "13 10 0:1 / /memory rw - tmpfs tmpfs rw\n"
               "14 10 0:2 / /merged rw - overlay overlay rw\n"
               "15 10 0:3 / /processes rw - proc proc rw\n"
               "16 10 8:1 /sub /bound rw - ext4 /dev/test1 rw\n";
  auto vs = fs::lx_mountinfo_volumes(scratch(), mounts, [](fs::Volume&) {});
  REQUIRE_EQ(vs.len, 3u);
  EXPECT(vs[0].path == "/" && vs[0].fs == "ext4" && vs[0].kind == fs::VolumeKind::Fixed);
  EXPECT(vs[1].path == "/workspace" && vs[1].fs == "btrfs" && vs[1].kind == fs::VolumeKind::Fixed);
  EXPECT(vs[2].path == "/run/media/test/usb" && vs[2].fs == "vfat" && vs[2].kind == fs::VolumeKind::Removable);
  for (usize i = 0; i < vs.len; i++) EXPECT_EQ(bool(vs[i].flags & fs::VolumeSystem), i == 0);
}
#endif

TEST(fs_volumes_places_live_system_volume) {
#if IW_OS_LINUX
  String reason = excluded_volume_root();
  if (reason.len()) return test::skip(reason.c_str());
#endif
  ArenaScope scope(scratch());
  Slice<const fs::Volume> vs = fs::query_volumes(scratch());
  REQUIRE(vs.len > 0);
  const fs::Volume* sys = nullptr;
  for (const fs::Volume& v : vs) {
    if (v.flags & fs::VolumeSystem) sys = &v;
    if (test::verbose())
      printf("  volume %.*s \"%.*s\" %.*s %.*s kind %d flags %d: %.1f of %.1f GB free\n", (int)v.path.len(), v.path.ptr, (int)v.label.len(),
             v.label.ptr, (int)v.fs.len(), v.fs.ptr, (int)v.device.len(), v.device.ptr, (int)v.kind, (int)v.flags, (f64)v.free / 1e9,
             (f64)v.total / 1e9);
  }
  REQUIRE(sys);
  EXPECT(sys->path.len() > 0 && sys->fs.len() > 0);
  EXPECT(sys->total > 0 && sys->free <= sys->total && sys->available <= sys->total);
  EXPECT(sys->flags & fs::VolumeReady);
}

TEST(fs_volumes_places_async_callback) {
  loop_init();
  // The callback can still be queued if the wait times out.
  static isize count;
  count = -1;
  fs::volumes([](Slice<const fs::Volume> volumes) { count = (isize)volumes.len; });
  REQUIRE(wait_for([] { return count >= 0; }));
#if IW_OS_LINUX
  EXPECT(count > 0 || excluded_volume_root().len() != 0);
#else
  EXPECT(count > 0);
#endif
  EXPECT(settle());
}

TEST(fs_volumes_places_known_folders) {
  ArenaScope scope(scratch());
  Slice<const fs::Place> ps = fs::places(scratch());
  REQUIRE(ps.len > 0);
  EXPECT(ps[0].kind == fs::PlaceKind::Home && ps[0].name == "Home");
  for (const fs::Place& p : ps) {
    EXPECT(stat_of(p.path).is_dir());
    if (test::verbose()) printf("  place %.*s: %.*s\n", (int)p.name.len(), p.name.ptr, (int)p.path.len(), p.path.ptr);
  }
}

// Changes close together come as one call to every watch; unwatching from a call stops the next.
TEST(fs_volume_watch_calls) {
  loop_init();
  struct Calls {
    u32 a = 0, b = 0;
    fs::VolumeWatch* b_watch = nullptr;
  } calls;
  fs::VolumeWatch* a = fs::watch_volumes([&calls] { calls.a++; });
#if IW_OS_WINDOWS
  REQUIRE(wait_for([&] { return calls.a != 0; }));  // consume the registration refresh
  calls.a = 0;
#endif
  calls.b_watch = fs::watch_volumes([&calls] {
    calls.b++;
    fs::unwatch_volumes(calls.b_watch);  // from its own call
  });
  fs::volumes_changed();
  fs::volumes_changed();
  REQUIRE(wait_for([&] { return calls.a > 0; }));
  pump();
  EXPECT_EQ(calls.a, 1u);
  EXPECT_EQ(calls.b, 1u);
  fs::volumes_changed();
  REQUIRE(wait_for([&] { return calls.a == 2; }));
  EXPECT_EQ(calls.b, 1u);
  fs::unwatch_volumes(a);
  fs::volumes_changed();
  EXPECT(settle());
  pump();
  EXPECT_EQ(calls.a, 2u);
}

#if IW_DEBUG
// The isolated child's exact diagnostic, rather than a crash from corrupting the list, is the pass condition.
static void check_volume_watch_owner(bool subscribe) {
  fs::test_set_post(queue_post);
  fs::VolumeWatch* vw = fs::watch_volumes([] {});
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "owning UI thread") ? 0 : 73); });
  thread_join(thread_start([&] {
    if (subscribe) fs::watch_volumes([] {});
    else fs::unwatch_volumes(vw);
  }, "wrong volume owner"));
  _Exit(74);  // the wrong-thread call returned
}
ISOLATED_TEST(fs_volume_watch_rejects_foreign_subscribe) { check_volume_watch_owner(true); }
ISOLATED_TEST(fs_volume_watch_rejects_foreign_unsubscribe) { check_volume_watch_owner(false); }
ISOLATED_TEST(fs_volume_watch_rejects_foreign_first_subscribe) {
  if (!iw::test_platform::platform_ready(false)) return test::skip("no platform loop");
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "owning UI thread") ? 0 : 73); });
  thread_join(thread_start([] { fs::watch_volumes([] {}); }, "wrong first owner"));
  _Exit(74);
}
ISOLATED_TEST(fs_volume_watch_rejects_foreign_delivery) {
  fs::test_set_post(queue_post);
  fs::watch_volumes([] {});
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "owning UI thread") ? 0 : 73); });
  thread_join(thread_start([] { fs::volumes_deliver(); }, "wrong delivery owner"));
  _Exit(74);
}
#endif

#if IW_OS_WINDOWS
ISOLATED_TEST(fs_volume_watch_joins_at_exit) {
  static HANDLE worker;
  static fs::VolumeWatch* owner;
  // Exit callbacks run in reverse order. Check after the watcher's own cleanup, while the
  // process is still alive: process termination itself would also signal the thread handle.
  REQUIRE(atexit([] {
    if (!worker) return;  // setup failure was already reported by REQUIRE
    DWORD status = WaitForSingleObject(worker, 0);
    CloseHandle(worker);
    fs::unwatch_volumes(owner);  // a static owner's destructor can run after worker cleanup
    fs::unwatch_volumes(fs::watch_volumes([] {}));
    if (fs::g_win_volumes.thread || fs::g_win_volumes.wake ||
        fs::fs_load(&fs::g_win_volumes.state) != fs::kWinVolumesShutdown) _Exit(72);
    if (status != WAIT_OBJECT_0) {
      fprintf(stderr, "volume worker not joined at exit (wait %lu)\n", status);
      _Exit(71);  // the isolated fixture parent checks this status and bounds the whole exit
    }
  }) == 0);
  fs::test_set_post(queue_post);
  owner = fs::watch_volumes([] {});  // deliberately leave the subscription active at exit
  REQUIRE(wait_for([] { return fs::fs_load(&fs::g_win_volumes.hwnd) != nullptr; }));
  HANDLE self = GetCurrentProcess();
  REQUIRE(DuplicateHandle(self, fs::g_win_volumes.thread->handle, self, &worker, SYNCHRONIZE, FALSE, 0));
}

ISOLATED_TEST(fs_volume_watch_registration_refresh) {
  fs::test_set_post(queue_post);
  static HANDLE sample = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  static DWORD mask;
  REQUIRE(sample);
  fs::win_volume_mask = []() -> DWORD {
    IW_CHECK(WaitForSingleObject(sample, (DWORD)(test::kWatchdogNs / 1000000)) == WAIT_OBJECT_0);
    return fs::fs_load(&mask);
  };
  const DWORD masks[] = {1, 3};
  for (DWORD next : masks) {
    ResetEvent(sample);
    DWORD displayed = fs::fs_load(&mask);
    fs::VolumeWatch* vw = fs::watch_volumes([&] { displayed = fs::fs_load(&mask); });
    fs::fs_store(&mask, next);  // after subscribing but before the worker takes its baseline
    SetEvent(sample);
    bool refreshed = wait_for([&] { return displayed == next && fs::fs_load(&fs::g_win_volumes.state) == fs::kWinVolumesReady; });
    fs::unwatch_volumes(vw);
    REQUIRE(refreshed);
    REQUIRE(wait_for([] { return !fs::fs_load(&fs::g_win_volumes.hwnd); }));
  }
  CloseHandle(sample);
}

ISOLATED_TEST(fs_volume_watch_registration_retry) {
  fs::test_set_post(queue_post);
  static HWND failed_window;
  fs::win_volume_timer = [](HWND h, UINT_PTR id, UINT ms, TIMERPROC proc) -> UINT_PTR {
    if (failed_window) return SetTimer(h, id, ms, proc);
    failed_window = h;
    return 0;
  };
  unsigned calls = 0;
  fs::VolumeWatch* first = fs::watch_volumes([&] { ++calls; });
  REQUIRE(wait_for([] { return fs::fs_load(&fs::g_win_volumes.state) == fs::kWinVolumesFailed; }));
  EXPECT(!IsWindow(failed_window));
  EXPECT(!fs::fs_load(&fs::g_win_volumes.hwnd));
  EXPECT_EQ(calls, 0u);
  fs::VolumeWatch* second = fs::watch_volumes([] {});
  bool refreshed = wait_for([&] { return calls != 0; });
  fs::unwatch_volumes(first);
  fs::unwatch_volumes(second);
  REQUIRE(refreshed);
}

ISOLATED_TEST(fs_volume_watch_superseded_registration) {
  fs::test_set_post(queue_post);
  fs::win_volume_mask = []() -> DWORD { return 1; };
  static HANDLE entered = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  static HANDLE resume = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  static unsigned attempts;
  REQUIRE(entered && resume);
  fs::win_volume_notify = [](HANDLE h, void* filter, DWORD flags) -> HDEVNOTIFY {
    if (++attempts != 1) return RegisterDeviceNotificationW(h, filter, flags);
    SetEvent(entered);
    IW_CHECK(WaitForSingleObject(resume, (DWORD)(test::kWatchdogNs / 1000000)) == WAIT_OBJECT_0);
    return nullptr;
  };
  fs::VolumeWatch* a = fs::watch_volumes([] {});
  REQUIRE(WaitForSingleObject(entered, (DWORD)(test::kWatchdogNs / 1000000)) == WAIT_OBJECT_0);
  fs::unwatch_volumes(a);
  bool refreshed = false;
  fs::VolumeWatch* b = fs::watch_volumes([&] { refreshed = true; });
  SetEvent(resume);  // the failed A completion must not mark B failed or reuse A's partial window
  bool ready = wait_for([&] { return refreshed || fs::fs_load(&fs::g_win_volumes.state) == fs::kWinVolumesFailed; });
  fs::unwatch_volumes(b);
  REQUIRE(ready && refreshed);
  EXPECT_EQ(attempts, 2u);
  CloseHandle(entered);
  CloseHandle(resume);
}

ISOLATED_TEST(fs_volume_watch_shutdown_during_start) {
  fs::test_set_post(queue_post);
  static HANDLE entered = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  static HANDLE resume = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  static HANDLE published = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  static HANDLE detach = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  REQUIRE(entered && resume && published && detach);
  fs::win_volume_mask = []() -> DWORD {
    SetEvent(entered);
    IW_CHECK(WaitForSingleObject(resume, (DWORD)(test::kWatchdogNs / 1000000)) == WAIT_OBJECT_0);
    return 3;
  };
  fs::VolumeWatch* a = fs::watch_volumes([] {});
  REQUIRE(WaitForSingleObject(entered, (DWORD)(test::kWatchdogNs / 1000000)) == WAIT_OBJECT_0);
  fs::win_test_shutdown_published = [] {
    SetEvent(published);
    IW_CHECK(WaitForSingleObject(detach, (DWORD)(test::kWatchdogNs / 1000000)) == WAIT_OBJECT_0);
  };
  Thread* exiting = thread_start([] { fs::win_stop_volume_worker(); }, "volume shutdown");
  REQUIRE(WaitForSingleObject(published, (DWORD)(test::kWatchdogNs / 1000000)) == WAIT_OBJECT_0);
  // Schedule unwatch *inside* the published-but-attached interval if the lock permits it.
  // Otherwise let exit detach first. In both paths the worker is still blocked before join.
  bool exposed = TryAcquireSRWLockExclusive(&fs::g_win_volumes.lock.srw) != FALSE;
  if (exposed) ReleaseSRWLockExclusive(&fs::g_win_volumes.lock.srw);
  else SetEvent(detach);
  fs::unwatch_volumes(a);
  if (exposed) SetEvent(detach);
  u32 state = fs::fs_load(&fs::g_win_volumes.state);
  if (state != fs::kWinVolumesShutdown) {
    test::fail(__FILE__, __LINE__, "last unwatch overwrote Shutdown before detachment (state %u)", state);
    _Exit(78);  // the worker cannot exit from Paused; do not hang in CRT cleanup
  }
  fs::unwatch_volumes(fs::watch_volumes([] {}));
  EXPECT_EQ(fs::fs_load(&fs::g_win_volumes.state), fs::kWinVolumesShutdown);
  SetEvent(resume);
  thread_join(exiting);
  fs::win_test_shutdown_published = nullptr;
  EXPECT(!fs::g_win_volumes.thread && !fs::g_win_volumes.wake && !fs::fs_load(&fs::g_win_volumes.hwnd));
  CloseHandle(entered);
  CloseHandle(resume);
  CloseHandle(published);
  CloseHandle(detach);
}

// No drive mapping or physical device needed: make the next real timer tick see a change.
ISOLATED_TEST(fs_volume_watch_idle_restart) {
  loop_init();
  for (int cycle = 0; cycle < 2; ++cycle) {
    fs::VolumeWatch* first = fs::watch_volumes([] {});
    bool armed = false;
    fs::VolumeWatch* last = nullptr;
    last = fs::watch_volumes([&] {
      if (!armed || fs::fs_load(&fs::g_win_volumes.drives) == 0xffffffff) return;
      fs::unwatch_volumes(last);
      last = nullptr;
    });
    fs::unwatch_volumes(first);
    bool ready = wait_for([] { return fs::fs_load(&fs::g_win_volumes.hwnd) != nullptr; });
    // Bits above Z are never present in a logical drive mask.
    if (ready) {
      fs::fs_store(&fs::g_win_volumes.drives, DWORD{0xffffffff});
      armed = true;
    }
    bool polled = ready && wait_for([&] { return last == nullptr; });
    if (last) fs::unwatch_volumes(last);
    REQUIRE(polled);
    REQUIRE(wait_for([] { return fs::fs_load(&fs::g_win_volumes.hwnd) == nullptr; }));
  }
}

// What the system tells: a volume's arrival (sent as Windows would), a drive letter mapped and
// unmapped (subst; no device behind it, the drive letter poll sees it).
DRIVE_TEST(fs_volume_watch_windows) {
  loop_init();
  ArenaScope scope(scratch());
  u32 calls = 0;
  fs::VolumeWatch* vw = fs::watch_volumes([&calls] { calls++; });
  REQUIRE(wait_for([&] { return calls != 0; }));  // registration refresh, not a device arrival
  calls = 0;
  DEV_BROADCAST_VOLUME arrival = {};
  arrival.dbcv_size = sizeof arrival;
  arrival.dbcv_devicetype = DBT_DEVTYP_VOLUME;
  arrival.dbcv_unitmask = 1u << 25;
  SendMessageW(fs::g_win_volumes.hwnd, WM_DEVICECHANGE, DBT_DEVICEARRIVAL, (LPARAM)&arrival);
  EXPECT(wait_for([&] { return calls == 1; }));
  TempDir dir("volumes");
  u32 mark = calls;
  u64 t0 = time_ns();
  wchar_t claimed = test::claim_drive(fs::win_path(scratch(), dir.str()));
  if (!claimed) {
    fs::unwatch_volumes(vw);
    EXPECT(settle());
    return;
  }
  int letter = claimed - L'A';
  auto listed = [&] {
    Slice<const fs::Volume> vs = fs::query_volumes(scratch());
    for (const fs::Volume& v : vs)
      if (v.path.len() && v.path[0] == 'A' + letter) return true;
    return false;
  };
  // Whether the notification thread's drive letter poll has the letter.
  auto thread_sees = [&] { return ((fs::fs_load(&fs::g_win_volumes.drives) >> letter) & 1) != 0; };
  bool seen = wait_for([&] { return calls > mark && thread_sees(); });
  f64 latency = (f64)(time_ns() - t0) / 1e6;
  bool shown = listed();
  mark = calls;
  EXPECT(test::recover_drive());
  EXPECT(seen);
  EXPECT(shown);
  EXPECT(wait_for([&] { return calls > mark && !thread_sees(); }));
  EXPECT(!listed());
  if (test::verbose()) printf("  drive letter mapped: changed after %.0f ms\n", latency);
  fs::unwatch_volumes(vw);
  EXPECT(settle());
}
#endif

// ---------------------------------------------------------------------------------------------
// Whole files: save_file and read_file (documents the user edits)

struct FileDone {
  bool done = false;
  fs::FileResult r;
  String data;  // read_file's bytes
};

// fs::save_file, waited for.
static bool save_sync(FileDone* out, Str path, Str data, const fs::Entry* expect = nullptr) {
  auto done = [out](const fs::FileResult& r) {
    out->r = r;
    out->done = true;
  };
  fs::save_file({.path = path, .data = {(const u8*)data.ptr, data.len()}, .expect = expect, .on_done = done});
  return wait_for([out] { return out->done; }) && settle();
}

// fs::read_file, waited for: the bytes in out->data.
static bool read_sync(FileDone* out, Str path) {
  fs::read_file(path, [out](const fs::FileResult& r) {
    out->r = r;
    out->r.data = {};
    out->data.append(Str((const char*)r.data.data, r.data.len));
    out->done = true;
  });
  return wait_for([out] { return out->done; }) && settle();
}

// The temporaries saves left in dir (".iw-1f3a9c27b4d5e601.tmp").
static u32 temporaries(Str dir) {
  DirList d(dir, false);
  u32 n = 0;
  for (const fs::Entry& e : d.all) n += starts_with(e.name(), ".iw-");
  return n;
}

// What a save does once its temporary is written (iw_test_fs_save_written), on its worker.
static Str g_save_meddle;  // the file save_meddles writes to, as another program would
static bool save_fills_volume() { return true; }
static bool save_meddles() {
  write_file(g_save_meddle, "theirs, during the save");
  return false;
}

// A new file, then replaces: each result's entry is the file's own (as read_file gives it: the next
// save's expect), the file is never left hidden, and no temporary stays.
TEST(fs_save_file) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("save");
  Str path = dir.at("a.md");
  FileDone made;
  REQUIRE(save_sync(&made, path, "# One\n"));
  EXPECT_EQ(made.r.error, fs::Error::None);
  EXPECT(!made.r.changed);
  EXPECT_EQ(text_of(path).str(), "# One\n");
  EXPECT_EQ(made.r.entry.size, 6);
  EXPECT(!made.r.entry.name().len() && !(made.r.entry.flags & fs::EntryHidden));
  EXPECT(!(stat_of(path).flags & fs::EntryHidden));
  FileDone read;
  REQUIRE(read_sync(&read, path));
  EXPECT(read.r.entry.id == made.r.entry.id && read.r.entry.modified == made.r.entry.modified);
  FileDone replaced;
  REQUIRE(save_sync(&replaced, path, "# Two\n\nmore\n", &read.r.entry));
  EXPECT_EQ(replaced.r.error, fs::Error::None);
  EXPECT_EQ(text_of(path).str(), "# Two\n\nmore\n");
  EXPECT_EQ(replaced.r.entry.size, 12);
  FileDone again;
  REQUIRE(save_sync(&again, path, "x", &replaced.r.entry));
  EXPECT_EQ(again.r.error, fs::Error::None);
  EXPECT_EQ(text_of(path).str(), "x");
  EXPECT(!(stat_of(path).flags & fs::EntryHidden));
  EXPECT_EQ(DirList(dir.str()).all.len, 1);
#if IW_OS_WINDOWS
  set_attrs(path, FILE_ATTRIBUTE_HIDDEN);
  FileDone hidden;
  REQUIRE(save_sync(&hidden, path, "hidden"));
  EXPECT_EQ(hidden.r.error, fs::Error::None);
  EXPECT_EQ(text_of(path).str(), "hidden");
  EXPECT(stat_of(path).flags & fs::EntryHidden);
#else
  REQUIRE(chmod(fs::fs_dup(scratch(), path), 0640) == 0);
  FileDone moded;
  REQUIRE(save_sync(&moded, path, "mode"));
  struct stat st;
  REQUIRE(lstat(fs::fs_dup(scratch(), path), &st) == 0);
  EXPECT_EQ(st.st_mode & 07777, 0640);
#endif
  EXPECT_EQ(temporaries(dir.str()), 0);
}

// The volume fills up once the temporary is written: NoSpace, the file keeps its bytes, and the
// temporary is gone (a new file is not made at all).
TEST(fs_save_file_nospace) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("nospace");
  Str path = dir.at("a.md");
  REQUIRE(write_file(path, "old"));
  iw_test_fs_save_written = save_fills_volume;
  FileDone full, fresh;
  bool ran = save_sync(&full, path, "new bytes") && save_sync(&fresh, dir.at("b.md"), "new");
  iw_test_fs_save_written = nullptr;
  REQUIRE(ran);
  EXPECT(full.r.error == fs::Error::NoSpace && !full.r.changed);
  EXPECT_EQ(text_of(path).str(), "old");
  EXPECT_EQ(fresh.r.error, fs::Error::NoSpace);
  EXPECT(!exists(dir.at("b.md")));
  EXPECT_EQ(temporaries(dir.str()), 0);
  EXPECT_EQ(DirList(dir.str()).all.len, 1);
}

// Another program wrote the file since it was read: Busy and changed, nothing written, their bytes
// stay; read again, it saves. A write while the temporary is written is caught as well (expect is
// checked again right before the swap), a file deleted since it was read is not made again, and a
// folder (or a pipe) now in its place is changed too, not Invalid (Unsupported).
TEST(fs_save_file_expect) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("expect");
  Str path = dir.at("a.md");
  REQUIRE(write_file(path, "mine"));
  FileDone read;
  REQUIRE(read_sync(&read, path));
  REQUIRE(write_file(path, "theirs, longer"));
  FileDone stale;
  REQUIRE(save_sync(&stale, path, "mine, edited", &read.r.entry));
  EXPECT(stale.r.error == fs::Error::Busy && stale.r.changed);
  EXPECT_EQ(text_of(path).str(), "theirs, longer");
  FileDone reread;
  REQUIRE(read_sync(&reread, path));
  EXPECT_EQ(reread.data.str(), "theirs, longer");
  FileDone saved;
  REQUIRE(save_sync(&saved, path, "merged", &reread.r.entry));
  EXPECT(saved.r.error == fs::Error::None && !saved.r.changed);
  EXPECT_EQ(text_of(path).str(), "merged");
  g_save_meddle = path;
  iw_test_fs_save_written = save_meddles;
  FileDone during;
  bool ran = save_sync(&during, path, "mine again", &saved.r.entry);
  iw_test_fs_save_written = nullptr;
  REQUIRE(ran);
  EXPECT(during.r.error == fs::Error::Busy && during.r.changed);
  EXPECT_EQ(text_of(path).str(), "theirs, during the save");
  fs::OsResult rr;
  REQUIRE(fs::os_remove(path, stat_of(path), &rr));
  FileDone gone;
  REQUIRE(save_sync(&gone, path, "again", &saved.r.entry));
  EXPECT(gone.r.error == fs::Error::Busy && gone.r.changed);
  EXPECT(!exists(path));
  // A folder in its place since the read is another file now: changed as well. Without expect it is
  // a folder at the path (Invalid).
  REQUIRE(write_file(path, "mine"));
  FileDone again;
  REQUIRE(read_sync(&again, path));
  REQUIRE(fs::os_remove(path, stat_of(path), &rr));
  REQUIRE(make_dir(path));
  FileDone folder, blind;
  REQUIRE(save_sync(&folder, path, "mine, edited", &again.r.entry) && save_sync(&blind, path, "mine, edited"));
  EXPECT(folder.r.error == fs::Error::Busy && folder.r.changed);
  EXPECT(blind.r.error == fs::Error::Invalid && !blind.r.changed);
  EXPECT(stat_of(path).is_dir());
#if !IW_OS_WINDOWS
  // A pipe there instead: the same, and Unsupported without expect.
  REQUIRE(fs::os_remove(path, stat_of(path), &rr));
  REQUIRE(mkfifo(fs::fs_dup(scratch(), path), 0644) == 0);
  FileDone pipe, pipe_blind;
  REQUIRE(save_sync(&pipe, path, "mine, edited", &again.r.entry) && save_sync(&pipe_blind, path, "mine, edited"));
  EXPECT(pipe.r.error == fs::Error::Busy && pipe.r.changed);
  EXPECT(pipe_blind.r.error == fs::Error::Unsupported && !pipe_blind.r.changed);
#endif
  EXPECT_EQ(temporaries(dir.str()), 0);
}

// A symbolic link at the path stays a link: the file it leads to gets the bytes (its temporary
// beside that file). A link that leads nowhere fails with NotFound, and stays; with expect (its
// target removed since the read) the file is gone: Busy and changed.
TEST(fs_save_file_link) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("savelink");
  REQUIRE(make_dir(dir.at("real")));
  Str target = join(dir.at("real"), "a.md"), link = dir.at("a.md");
  REQUIRE(write_file(target, "old"));
  if (!make_symlink(link, target, false)) return test::skip("no symbolic links here");
  FileDone read;
  REQUIRE(read_sync(&read, link));
  EXPECT_EQ(read.data.str(), "old");
  FileDone saved;
  REQUIRE(save_sync(&saved, link, "new through the link", &read.r.entry));
  EXPECT_EQ(saved.r.error, fs::Error::None);
  EXPECT(stat_of(link).flags & fs::EntryLink);
  EXPECT_EQ(text_of(target).str(), "new through the link");
  EXPECT(saved.r.entry.size == 20 && !(saved.r.entry.flags & fs::EntryLink));
  Str nowhere = dir.at("nowhere.md");
  REQUIRE(make_symlink(nowhere, dir.at("missing.md"), false));
  FileDone dangling;
  REQUIRE(save_sync(&dangling, nowhere, "lost"));
  EXPECT_EQ(dangling.r.error, fs::Error::NotFound);
  EXPECT(stat_of(nowhere).flags & fs::EntryLink);
  EXPECT(!exists(dir.at("missing.md")));
  FileDone reread;
  REQUIRE(read_sync(&reread, link));
  fs::OsResult rr;
  REQUIRE(fs::os_remove(target, stat_of(target), &rr));
  FileDone lost;
  REQUIRE(save_sync(&lost, link, "lost", &reread.r.entry));
  EXPECT(lost.r.error == fs::Error::Busy && lost.r.changed);
  EXPECT(stat_of(link).flags & fs::EntryLink);
  EXPECT(!exists(target));
  EXPECT_EQ(temporaries(dir.str()) + temporaries(dir.at("real")), 0);
}

#if IW_OS_WINDOWS
// A reparse point that is not a link (a cloud placeholder, a deduplicated file; here a third-party
// tag no filter handles) is a file to a save: the new file takes its creation time and attributes,
// as any file's, but not the reparse point or a placeholder's state (offline).
TEST(fs_save_file_reparse) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("savereparse");
  Str path = dir.at("a.md");
  REQUIRE(write_file(path, "old"));
  wchar_t* w = fs::win_path(scratch(), path);
  HANDLE h = CreateFileW(w, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  REQUIRE(h != INVALID_HANDLE_VALUE);
  FILETIME created = fs::win_filetime(978307200ll * 1000000000ll);  // 2001-01-01
  bool dated = SetFileTime(h, &created, nullptr, nullptr);
  CloseHandle(h);
  REQUIRE(dated);
  set_attrs(path, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_OFFLINE);
  // No Microsoft bit (so the data starts with a GUID, never GUID_NULL), not a name surrogate.
  alignas(8) u8 buf[REPARSE_GUID_DATA_BUFFER_HEADER_SIZE + 8] = {};
  REPARSE_GUID_DATA_BUFFER* rp = (REPARSE_GUID_DATA_BUFFER*)buf;
  rp->ReparseTag = 0x00007a51;
  rp->ReparseDataLength = 8;
  rp->ReparseGuid = {0x6b1f4c2e, 0x93a5, 0x4d70, {0x8e, 0x2b, 0x5c, 0x41, 0x0d, 0x97, 0xa3, 0x6f}};
  memcpy(buf + REPARSE_GUID_DATA_BUFFER_HEADER_SIZE, "inkwell", 8);
  fs::OsResult rr;
  if (!fs::win_set_reparse(w, buf, sizeof buf, &rr)) {
    if (test::verbose()) printf("  fs_save_file_reparse: FSCTL_SET_REPARSE_POINT failed (%u)\n", rr.code);
    return test::skip("no third-party reparse points here");
  }
  fs::Entry was = stat_of(path);
  REQUIRE((was.flags & fs::EntryReparse) && !fs::fs_is_link(was));
  FileDone saved;
  REQUIRE(save_sync(&saved, path, "new"));
  EXPECT_EQ(saved.r.error, fs::Error::None);
  fs::Entry e;  // from the file itself: the folder's entry can show the replaced file's a while
  h = fs::win_open_item(path, false);
  REQUIRE(h != INVALID_HANDLE_VALUE);
  EXPECT(fs::win_open_entry(h, &e));
  CloseHandle(h);
  EXPECT_EQ(e.created, 978307200ll * 1000000000ll);
  EXPECT(e.flags & fs::EntryHidden);
  EXPECT(!(e.flags & (fs::EntryReparse | fs::EntryOffline)));
  FileDone read;
  REQUIRE(read_sync(&read, path));
  EXPECT_EQ(read.r.error, fs::Error::None);
  EXPECT_EQ(read.data.str(), "new");
  EXPECT_EQ(temporaries(dir.str()), 0);
}

// A pin (always keep on this device) is the user's choice and stays, while a placeholder's state
// (offline) goes, whichever way the file is replaced: a.md (nothing to merge: the plain swap) and
// b.md (an alternate data stream: ReplaceFileW merges) both start hidden, offline and pinned, and
// both end hidden and pinned with their creation time; b.md keeps its stream.
TEST(fs_save_file_pinned) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("savepin");
  Str a = dir.at("a.md"), b = dir.at("b.md");
  REQUIRE(write_file(a, "old a") && write_file(b, "old b") && write_file(dir.at("b.md:s"), "kept"));
  // 0x81022, and 0x80022 once saved.
  constexpr DWORD kStart = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_ARCHIVE | FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_PINNED;
  constexpr DWORD kSaved = kStart & ~(DWORD)FILE_ATTRIBUTE_OFFLINE;
  Str paths[] = {a, b};
  for (Str path : paths) {
    wchar_t* w = fs::win_path(scratch(), path);
    HANDLE h = CreateFileW(w, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0,
                           nullptr);
    REQUIRE(h != INVALID_HANDLE_VALUE);
    FILETIME created = fs::win_filetime(978307200ll * 1000000000ll);  // 2001-01-01
    bool dated = SetFileTime(h, &created, nullptr, nullptr);
    CloseHandle(h);
    REQUIRE(dated);
    set_attrs(path, kStart);
    if (GetFileAttributesW(w) != kStart) return test::skip("no pinned attribute here");
  }
  FileDone saved_a, saved_b;
  REQUIRE(save_sync(&saved_a, a, "new a") && save_sync(&saved_b, b, "new b"));
  EXPECT_EQ(saved_a.r.error, fs::Error::None);
  EXPECT_EQ(saved_b.r.error, fs::Error::None);
  for (Str path : paths) {
    HANDLE h = fs::win_open_item(path, false);  // the file itself: the folder's entry can lag
    REQUIRE(h != INVALID_HANDLE_VALUE);
    FILE_BASIC_INFO bi = {};
    fs::Entry e;
    bool got = GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof bi) && fs::win_open_entry(h, &e);
    CloseHandle(h);
    REQUIRE(got);
    Str name = fs::path_name(path);
    if (test::verbose()) printf("  fs_save_file_pinned: %.*s 0x%lx\n", (int)name.len(), name.ptr, bi.FileAttributes);
    EXPECT_EQ(bi.FileAttributes, kSaved);
    EXPECT_EQ(e.created, 978307200ll * 1000000000ll);
  }
  EXPECT_EQ(text_of(a).str(), "new a");
  EXPECT_EQ(text_of(b).str(), "new b");
  EXPECT_EQ(text_of(dir.at("b.md:s")).str(), "kept");
  EXPECT_EQ(temporaries(dir.str()), 0);
}
#endif

// A file with two names (hard links) is written in place: both names read the new bytes, and it
// keeps its id. A write through the other name since makes the next save fail as for any file.
TEST(fs_save_file_hardlink) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("savehard");
  Str a = dir.at("a.md"), b = dir.at("b.md");
  REQUIRE(write_file(a, "old text"));
  if (!make_hardlink(b, a)) return test::skip("no hard links here");
  FileDone read;
  REQUIRE(read_sync(&read, a));
  FileDone saved;
  REQUIRE(save_sync(&saved, a, "new", &read.r.entry));
  EXPECT_EQ(saved.r.error, fs::Error::None);
  EXPECT_EQ(text_of(a).str(), "new");
  EXPECT_EQ(text_of(b).str(), "new");
  EXPECT(saved.r.entry.size == 3 && saved.r.entry.id == read.r.entry.id);
  EXPECT_EQ(temporaries(dir.str()), 0);
  REQUIRE(write_file(b, "theirs through b"));
  FileDone stale;
  REQUIRE(save_sync(&stale, a, "mine", &saved.r.entry));
  EXPECT(stale.r.error == fs::Error::Busy && stale.r.changed);
  EXPECT_EQ(text_of(a).str(), "theirs through b");
}

// A read-only file is not replaced (a rename would): AccessDenied, and its bytes stay.
TEST(fs_save_file_readonly) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("savero");
  Str path = dir.at("a.md");
  REQUIRE(write_file(path, "locked"));
  set_readonly(path);
  FileDone saved;
  bool ran = save_sync(&saved, path, "new");
  set_writable(path);
  REQUIRE(ran);
  EXPECT_EQ(saved.r.error, fs::Error::AccessDenied);
  EXPECT_EQ(text_of(path).str(), "locked");
  EXPECT_EQ(temporaries(dir.str()), 0);
}

#if IW_OS_WINDOWS
// The protected DACL sddl on the file at path (nothing inherited from its folder).
static bool set_dacl(Str path, const wchar_t* sddl) {
  ArenaScope scope(scratch());
  PSECURITY_DESCRIPTOR sd = nullptr;
  if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr)) return false;
  BOOL present, defaulted;
  PACL dacl = nullptr;
  GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted);
  DWORD set = SetNamedSecurityInfoW(fs::win_path(scratch(), path), SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                    nullptr, nullptr, dacl, nullptr);
  LocalFree(sd);
  return set == ERROR_SUCCESS;
}
#endif

// A file this process may not write is not replaced, though its folder would allow the rename:
// AccessDenied, with expect too (not changed), and the file keeps its bytes and its security.
// Windows: a DACL that lets everyone read it only. POSIX: mode 0464, so its owner (us) may only
// read it while its group may write it (root may write anything: skipped).
TEST(fs_save_file_denied) {
  loop_init();
  ArenaScope scope(scratch());
#if !IW_OS_WINDOWS
  if (geteuid() == 0) return test::skip("root may write any file");
#endif
  TempDir dir("savedeny");
  Str path = dir.at("a.md");
  REQUIRE(write_file(path, "old"));
#if IW_OS_WINDOWS
  REQUIRE(set_dacl(path, L"D:P(A;;FR;;;WD)"));
  String dacl = dacl_of(path);
#else
  const char* p = fs::fs_dup(scratch(), path);
  REQUIRE(chmod(p, 0464) == 0);
#endif
  FileDone read, blind, checked;
  bool ran = read_sync(&read, path) && save_sync(&blind, path, "new") && save_sync(&checked, path, "new", &read.r.entry);
#if IW_OS_WINDOWS
  String after = dacl_of(path);
  bool restored = set_dacl(path, L"D:P(A;;FA;;;WD)");  // so that the TempDir goes
  REQUIRE(ran && restored);
  EXPECT_EQ(after.str(), dacl.str());
#else
  struct stat st;
  bool stated = lstat(p, &st) == 0;
  chmod(p, 0644);
  REQUIRE(ran && stated);
  EXPECT_EQ(st.st_mode & 07777, 0464);
#endif
  EXPECT_EQ(read.data.str(), "old");
  EXPECT_EQ(blind.r.error, fs::Error::AccessDenied);
  EXPECT(checked.r.error == fs::Error::AccessDenied && !checked.r.changed);
  EXPECT_EQ(text_of(path).str(), "old");
  EXPECT_EQ(temporaries(dir.str()), 0);
}

#if !IW_OS_WINDOWS
// A seccomp profile older than faccessat2 refuses it with EPERM (the hook plays that part): a save
// then asks access(), so a file this user may write (a.md) saves, and one it may not (b.md, mode
// 0464 as above) still fails with AccessDenied and keeps its bytes. Root may write anything: skipped.
TEST(fs_save_file_eperm) {
  loop_init();
  ArenaScope scope(scratch());
  if (geteuid() == 0) return test::skip("root may write any file");
  TempDir dir("saveeperm");
  Str a = dir.at("a.md"), b = dir.at("b.md");
  REQUIRE(write_file(a, "old") && write_file(b, "old"));
  const char* pb = fs::fs_dup(scratch(), b);
  REQUIRE(chmod(pb, 0464) == 0);
  fs::fs_store(&iw_test_fs_faccessat_eperm, true);
  FileDone writable, denied;
  bool ran = save_sync(&writable, a, "new") && save_sync(&denied, b, "new");
  fs::fs_store(&iw_test_fs_faccessat_eperm, false);
  chmod(pb, 0644);
  REQUIRE(ran);
  EXPECT_EQ(writable.r.error, fs::Error::None);
  EXPECT_EQ(text_of(a).str(), "new");
  EXPECT_EQ(denied.r.error, fs::Error::AccessDenied);
  EXPECT_EQ(text_of(b).str(), "old");
  EXPECT_EQ(temporaries(dir.str()), 0);
}
#endif

#if IW_OS_WINDOWS
// A program that holds the file open without sharing writing (sharing reading and deleting) does
// not stop a save: the rename replaces it all the same.
TEST(fs_save_file_held) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("saveheld");
  Str path = dir.at("a.md");
  REQUIRE(write_file(path, "old"));
  HANDLE held = CreateFileW(fs::win_path(scratch(), path), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
  REQUIRE(held != INVALID_HANDLE_VALUE);
  FileDone saved;
  bool ran = save_sync(&saved, path, "new");
  CloseHandle(held);
  REQUIRE(ran);
  EXPECT_EQ(saved.r.error, fs::Error::None);
  EXPECT_EQ(text_of(path).str(), "new");
  EXPECT_EQ(temporaries(dir.str()), 0);
}
#endif

// The bytes as they are (a NUL, CRLF) with the file's entry, an empty file, and what is not one.
TEST(fs_read_file) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("readfile");
  Str path = dir.at("a.md");
  Str bytes = Str("a\0b\r\nc", 6);
  REQUIRE(write_file(path, bytes));
  FileDone read;
  REQUIRE(read_sync(&read, path));
  EXPECT_EQ(read.r.error, fs::Error::None);
  EXPECT_EQ(read.data.str(), bytes);
  EXPECT(read.r.entry.size == 6 && read.r.entry.id && !read.r.entry.name().len() && !read.r.entry.is_dir());
  REQUIRE(write_file(dir.at("empty.md"), ""));
  FileDone empty;
  REQUIRE(read_sync(&empty, dir.at("empty.md")));
  EXPECT(empty.r.error == fs::Error::None && !empty.data.len());
  REQUIRE(make_dir(dir.at("folder")));
  FileDone folder, missing, relative, folder_save;
  REQUIRE(read_sync(&folder, dir.at("folder")) && read_sync(&missing, dir.at("missing.md")) && read_sync(&relative, "a.md"));
  EXPECT_EQ(folder.r.error, fs::Error::Invalid);
  EXPECT_EQ(missing.r.error, fs::Error::NotFound);
  EXPECT_EQ(relative.r.error, fs::Error::Invalid);
  REQUIRE(save_sync(&folder_save, dir.at("folder"), "x"));
  EXPECT_EQ(folder_save.r.error, fs::Error::Invalid);
#if !IW_OS_WINDOWS
  Str pipe = dir.at("pipe");
  REQUIRE(mkfifo(fs::fs_dup(scratch(), pipe), 0644) == 0);
  FileDone pipe_read, pipe_save;
  REQUIRE(read_sync(&pipe_read, pipe) && save_sync(&pipe_save, pipe, "x"));
  EXPECT_EQ(pipe_read.r.error, fs::Error::Unsupported);
  EXPECT_EQ(pipe_save.r.error, fs::Error::Unsupported);
#endif
  EXPECT_EQ(temporaries(dir.str()), 0);
}

// ---------------------------------------------------------------------------------------------
// Benchmarks (numbers with -v). Named fs_bench_* so they can move to their own executables.

// A folder the OS ships with thousands of entries.
static Str system_folder(Arena& a) {
#if IW_OS_WINDOWS
  wchar_t w[MAX_PATH];
  UINT n = GetSystemDirectoryW(w, MAX_PATH);
  return fs::win_utf8(a, w, n);
#elif IW_OS_LINUX
  if (exists("/usr/lib/x86_64-linux-gnu")) return fs::fs_copy(a, "/usr/lib/x86_64-linux-gnu");
  return fs::fs_copy(a, "/usr/lib");
#else
  return fs::fs_copy(a, "/usr/bin");
#endif
}

struct ListTiming {
  f64 first_ms = 0, total_ms = 0;
  u32 count = 0, first = 0, batches = 0;
  usize memory = 0;
};

static ListTiming time_listing(Str path, bool details = true) {
  ListState st;
  fs::Listing* l = start_list(&st, path, details);
  wait_for([&] { return st.done; });
  ListTiming t = {.first_ms = st.batches ? (f64)(st.first_ns - st.started) * 1e-6 : 0,
                  .total_ms = (f64)(st.done_ns - st.started) * 1e-6,
                  .count = st.entries,
                  .first = st.first_batch,
                  .batches = st.batches,
                  .memory = fs::list_memory(l)};
  fs::list_close(l);
  settle();
  return t;
}

// The OS part alone: reading every entry with the backend's reader (no thread, no UI loop).
static f64 time_reads(Str path, u32 runs, u32* count) {
  f64 best = 1e30;
  for (u32 i = 0; i < runs; i++) {
    u64 t0 = time_ns();
    DirList d(path);
    f64 ms = (f64)(time_ns() - t0) * 1e-6;
    *count = (u32)d.all.len;
    best = min(best, ms);
  }
  return best;
}

TEST(fs_bench_list_system) {
  loop_init();
  ArenaScope scope(scratch());
  Str path = system_folder(scratch());
  // Cold: the first listing of this process (the OS may have the folder cached already).
  ListTiming cold = time_listing(path);
  REQUIRE(cold.count > 100);
  ListTiming warm = {.first_ms = 1e30, .total_ms = 1e30};
  u32 runs = test::verbose() ? 10 : 2;
  for (u32 i = 0; i < runs; i++) {
    ListTiming t = time_listing(path);
    warm.first_ms = min(warm.first_ms, t.first_ms);
    warm.total_ms = min(warm.total_ms, t.total_ms);
    warm.count = t.count;
    warm.first = t.first;
    warm.batches = t.batches;
  }
  if (!test::verbose()) return;
  printf("  bench: list %.*s (%u entries): cold first batch %.3f ms, all %.2f ms; warm first batch %.3f ms (%u entries), all %.2f ms "
         "(%u batches), %.1f M entries/s\n",
         (int)path.len(), path.ptr, cold.count, cold.first_ms, cold.total_ms, warm.first_ms, warm.first, warm.total_ms, warm.batches,
         warm.count / warm.total_ms * 1e-3);
#if IW_OS_WINDOWS
  const char* names[] = {"FileIdExtdDirectoryInfo", "FileFullDirectoryInfo", "FindFirstFileExW"};
  for (u8 m = fs::kWinListExtd; m <= fs::kWinListFind; m++) {
    fs::g_fs_win_list_method = m;
    u32 n = 0;
    f64 ms = time_reads(path, 10, &n);
    printf("  bench: read %u entries with %s: %.2f ms (%.1f M entries/s)\n", n, names[m], ms, n / ms * 1e-3);
  }
  fs::g_fs_win_list_method = fs::kWinListAuto;
#else
  u32 n = 0;
  f64 ms = time_reads(path, 10, &n);
  printf("  bench: read %u entries (reader alone): %.2f ms (%.1f M entries/s)\n", n, ms, n / ms * 1e-3);
#endif
}

// IW_FS_BENCH_DIR: a folder made by tools/mkfiles (reused across runs). Otherwise one is made here
// (100k files with -v, 1000 without) and removed after.
TEST(fs_bench_list_100k) {
  loop_init();
  ArenaScope scope(scratch());
  const char* env = getenv("IW_FS_BENCH_DIR");
  TempDir tmp("bench");
  Str path;
  if (env && *env) {
    path = cstr(env);
  } else {
    path = tmp.at("files");
    REQUIRE(make_dir(path));
    u32 count = test::verbose() ? 100000 : 1000;
    u64 t0 = time_ns();
    Rng rng;
    static const char* exts[] = {"txt", "png", "jpg", "pdf", "cpp", "h", "md", "zip", "mp3", "json"};
    for (u32 i = 0; i < count; i++) {
      char name[64];
      snprintf(name, sizeof name, "file-%06u-%u.%s", i, rng.below(1000), exts[rng.below(IW_COUNT(exts))]);
      REQUIRE(write_file(join(path, cstr(name)), ""));
    }
    if (test::verbose()) printf("  made %u files in %.1f s\n", count, (f64)(time_ns() - t0) * 1e-9);
  }
  ListTiming best = {.first_ms = 1e30, .total_ms = 1e30};
  u32 runs = test::verbose() ? 5 : 1;
  for (u32 i = 0; i < runs; i++) {
    ListTiming t = time_listing(path);
    if (t.total_ms < best.total_ms) best = t;
    best.first_ms = min(best.first_ms, t.first_ms);
  }
  REQUIRE(best.count >= 1000);
  // Sorting what a listing delivers, the way a file list does.
  {
    ListState st;
    fs::Listing* l = start_list(&st, path);
    REQUIRE(wait_for([&] { return st.done; }));
    Slice<const fs::Entry> all = fs::list_entries(l);
    const fs::Entry** rows = arena_array<const fs::Entry*>(scratch(), all.len);
    f64 ms[3] = {};
    fs::SortOptions orders[3] = {{.by = fs::SortBy::Name}, {.by = fs::SortBy::Size, .descending = true}, {.by = fs::SortBy::Type}};
    for (u32 k = 0; k < 3; k++) {
      ms[k] = 1e30;
      for (u32 r = 0; r < (test::verbose() ? 3u : 1u); r++) {
        for (usize i = 0; i < all.len; i++) rows[i] = &all[i];
        u64 t0 = time_ns();
        fs::sort({rows, all.len}, orders[k]);
        ms[k] = min(ms[k], (f64)(time_ns() - t0) * 1e-6);
      }
      bool ordered = true;
      for (usize i = 1; i < all.len; i++) ordered &= fs::fs_sort_cmp(rows[i - 1], rows[i], orders[k]) <= 0;
      EXPECT(ordered);
    }
    fs::list_close(l);
    EXPECT(settle());
    if (test::verbose())
      printf("  bench: sort %zu entries: by name %.2f ms, by size %.2f ms, by type %.2f ms\n", all.len, ms[0], ms[1], ms[2]);
  }
  // Sorting on the worker: the listing keeps its order as batches come (the UI thread takes it with a
  // swap), list_sort sorts anew (the UI thread copies the pointers).
  {
    struct State {
      bool done = false;
      u64 started = 0, done_ns = 0;
      u32 batches = 0;
    } st;
    st.started = time_ns();
    fs::Listing* l = fs::list({.path = path,
                               .on_batch =
                                   [&st](fs::Listing* l, Slice<const fs::Entry>) {
                                     st.batches++;
                                     (void)fs::list_sorted(l);
                                   },
                               .on_done =
                                   [&st](fs::Listing*, const fs::ListResult&) {
                                     st.done = true;
                                     st.done_ns = time_ns();
                                   },
                               .sorted = true});
    REQUIRE(wait_for([&] { return st.done; }));
    Slice<const fs::Entry* const> s = fs::list_sorted(l);
    EXPECT(s.len == best.count || env);
    EXPECT(sorted_by(s, {}));
    bool sorted_back = false;
    u64 t0 = time_ns();
    fs::list_sort(l, s, {.by = fs::SortBy::Type}, [&sorted_back](fs::Listing*, Slice<const fs::Entry*>) { sorted_back = true; });
    u64 t1 = time_ns();
    REQUIRE(wait_for([&] { return sorted_back; }));
    u64 t2 = time_ns();
    fs::list_close(l);
    EXPECT(settle());
    if (test::verbose())
      printf("  bench: sorted listing of %zu entries: all %.2f ms in %u batches (unsorted %.2f ms); list_sort by type: "
             "UI thread %.3f ms, back after %.2f ms\n",
             s.len, (f64)(st.done_ns - st.started) * 1e-6, st.batches, best.total_ms, (f64)(t1 - t0) * 1e-6,
             (f64)(t2 - t0) * 1e-6);
  }
  if (!test::verbose()) return;
  printf("  bench: list %u entries: first batch %.3f ms (%u entries), all %.2f ms in %u batches, %.1f M entries/s; "
         "memory %.1f bytes per entry (%zu-byte Entry + name)\n",
         best.count, best.first_ms, best.first, best.total_ms, best.batches, best.count / best.total_ms * 1e-3,
         (f64)best.memory / best.count, sizeof(fs::Entry));
#if IW_OS_WINDOWS
  const char* names[] = {"FileIdExtdDirectoryInfo", "FileFullDirectoryInfo", "FindFirstFileExW"};
  for (u8 m = fs::kWinListExtd; m <= fs::kWinListFind; m++) {
    fs::g_fs_win_list_method = m;
    u32 n = 0;
    f64 ms = time_reads(path, 5, &n);
    printf("  bench: read %u entries with %s: %.2f ms (%.1f M entries/s)\n", n, names[m], ms, n / ms * 1e-3);
  }
  fs::g_fs_win_list_method = fs::kWinListAuto;
#else
  u32 n = 0;
  f64 ms = time_reads(path, 5, &n);
  printf("  bench: read %u entries (reader alone): %.2f ms (%.1f M entries/s)\n", n, ms, n / ms * 1e-3);
  ListTiming names_only = time_listing(path, false);
  printf("  bench: names and kinds only: first batch %.3f ms, all %.2f ms\n", names_only.first_ms, names_only.total_ms);
#endif
}

// From creating a file to its Added change on the UI thread, for changes apart from each other (a
// burst is coalesced: macOS FSEvents delivers a change at once after 30 ms of quiet, else up to
// 30 ms later with whatever else came).
TEST(fs_bench_watch_latency) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("latency");
  ChangeLog log;
  fs::Watch* w = start_watch(&log, dir.str());
  REQUIRE(watch_ready(w));
  const u32 runs = test::verbose() ? 50 : 5;
  f64 lat[50];
  u32 n = 0;
  for (u32 i = 0; i < runs; i++) {
    char name[32];
    snprintf(name, sizeof name, "lat-%03u.txt", i);
    u64 quiet = time_ns() + 50000000ull;
    wait_for([&] { return time_ns() >= quiet; });
    u32 mark = log.recs.len;
    u64 t0 = time_ns();
    REQUIRE(write_file(dir.at(cstr(name)), ""));
    if (!wait_for([&] { return log.find(mark, fs::ChangeKind::Added, cstr(name)) >= 0; })) break;
    lat[n++] = (f64)(log.last_ns - t0) * 1e-6;
  }
  fs::unwatch(w);
  EXPECT(settle());
  REQUIRE_EQ(n, runs);
  if (!test::verbose()) return;
  for (u32 i = 1; i < n; i++)
    for (u32 j = i; j > 0 && lat[j] < lat[j - 1]; j--) swap(lat[j], lat[j - 1]);
  printf("  bench: watcher latency (create to Added on the UI thread), %u runs: median %.3f ms, p90 %.3f ms, max %.3f ms\n", n,
         lat[n / 2], lat[n * 9 / 10], lat[n - 1]);
}

// Replace per file: onto plain targets (the copy takes attributes, one rename) and onto targets
// with more to keep (Windows: an alternate data stream, so ReplaceFileW merges; POSIX: an extended
// attribute).
TEST(fs_bench_replace) {
  loop_init();
  ArenaScope scope(scratch());
  TempDir dir("benchrepl");
  REQUIRE(make_dir(dir.at("src")) && make_dir(dir.at("dst")) && make_dir(dir.at("new")));
  const u32 n = test::verbose() ? 100 : 4;
  Str* srcs = (Str*)arena_alloc(scratch(), sizeof(Str) * n, alignof(Str));
  Str* dsts = (Str*)arena_alloc(scratch(), sizeof(Str) * n, alignof(Str));
  for (u32 i = 0; i < n; i++) {
    char name[32];
    snprintf(name, sizeof name, "f-%03u.txt", i);
    srcs[i] = join(dir.at("src"), cstr(name));
    dsts[i] = join(dir.at("dst"), cstr(name));
    REQUIRE(write_file(srcs[i], "new content"));
  }
  f64 ms[3];
  {
    OpState st;  // no conflicts: the copies alone
    u64 t0 = time_ns();
    REQUIRE(run_sync(&st, {.kind = fs::OpKind::Copy, .sources = {srcs, n}, .target = dir.at("new")}));
    ms[2] = (f64)(time_ns() - t0) * 1e-6 / n;
    EXPECT_EQ(st.result.error, fs::Error::None);
  }
  for (u32 pass = 0; pass < 2; pass++) {
    for (u32 i = 0; i < n; i++) {
      REQUIRE(write_file(dsts[i], "old"));
      if (pass == 0) continue;
#if IW_OS_WINDOWS
      char stream[32];
      snprintf(stream, sizeof stream, "f-%03u.txt:extra", i);
      REQUIRE(write_file(join(dir.at("dst"), cstr(stream)), "kept"));
#elif IW_OS_MACOS
      setxattr(fs::fs_dup(scratch(), dsts[i]), "com.inkwell.kept", "kept", 4, 0, 0);
#else
      setxattr(fs::fs_dup(scratch(), dsts[i]), "user.inkwell.kept", "kept", 4, 0);
#endif
    }
    OpState st;
    u64 t0 = time_ns();
    REQUIRE(run_sync(&st, {.kind = fs::OpKind::Copy, .sources = {srcs, n}, .target = dir.at("dst"), .conflicts = fs::Resolution::Replace}));
    ms[pass] = (f64)(time_ns() - t0) * 1e-6 / n;
    EXPECT_EQ(st.result.error, fs::Error::None);
    EXPECT_EQ(text_of(dsts[n - 1]).str(), "new content");
  }
  EXPECT(settle());
  if (test::verbose()) printf("  bench: Replace per file, %u files: plain targets %.3f ms, targets with more to keep %.3f ms (a copy alone: %.3f ms)\n", n, ms[0],
                              ms[1], ms[2]);
}

}  // namespace iw::test_fs
