// File system backend: Windows. Included at the end of fs.cpp.
//
// Listing: one handle on the folder and GetFileInformationByHandleEx(FileIdExtdDirectoryInfo), one
// NtQueryDirectoryFile per call: an 8 KB first query, so the first batch comes at once, then 32 KB
// queries (see kWinListChunk). FileFullDirectoryInfo where the file system has no ids (FAT, some
// network shares). FindFirstFileExW (FindExInfoBasic, FIND_FIRST_EX_LARGE_FETCH) stays as the
// baseline the benchmarks compare against: 64 KB queries, every entry copied into a 600-byte
// WIN32_FIND_DATAW; 100k entries take it about twice as long.
// Watching: ReadDirectoryChangesExW with extended information, so every change carries the entry's
// size, times and attributes (no I/O to look them up); overlapped reads on one completion port that
// one thread serves for every watch. ReadDirectoryChangesW and a lookup per change before Windows
// 10 1709 and where the file system has no extended information. Recursive: the same read with
// bWatchSubtree (names come relative, '\'-separated).
// Operations: CopyFileExW (progress, cancellation; never over an existing file, Replace copies to a
// temporary name first), MoveFileExW, FileRenameInfoEx to replace in one step (POSIX semantics,
// read-only targets as they are), deletion through FileDispositionInfoEx (POSIX semantics: the name
// goes at once even if another process has the file open; read-only files too), deleting walks
// holding each folder open without sharing delete (nothing renames it or swaps a junction in),
// IFileOperation for the recycle bin (ole32 and shell32 are loaded on first use, COM is initialized
// on the worker that needs it).
// Volume changes: WM_DEVICECHANGE on a hidden window of their own thread, and a drive letter poll.
// Paths: UTF-8 (WTF-8 for unpaired surrogates) in, \\?\ UTF-16 paths to the OS, so paths beyond
// MAX_PATH and names Win32 would trim (trailing dots and spaces) work.
#include <winioctl.h>
#include <ole2.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <dbt.h>

#pragma comment(lib, "uuid")

namespace iw::fs {

// ---------------------------------------------------------------------------------------------
// Strings and paths

using win_path_detail::win_path;
using win_path_detail::win_to_utf16;
using win_path_detail::win_to_utf8;
using win_path_detail::win_utf8;

static Error win_error(DWORD e) {
  switch (e) {
    case ERROR_SUCCESS: return Error::None;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE:
    case ERROR_BAD_NETPATH:
    case ERROR_BAD_NET_NAME:
    case ERROR_NOT_READY:
    case ERROR_DEV_NOT_EXIST: return Error::NotFound;
    case ERROR_ACCESS_DENIED:
    case ERROR_PRIVILEGE_NOT_HELD:
    case ERROR_CANT_ACCESS_FILE:
    case ERROR_NETWORK_ACCESS_DENIED: return Error::AccessDenied;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS: return Error::Exists;
    case ERROR_DIR_NOT_EMPTY: return Error::NotEmpty;
    case ERROR_DIRECTORY: return Error::NotDir;
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
    case ERROR_BUSY:
    case ERROR_USER_MAPPED_FILE: return Error::Busy;
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL:
    case ERROR_DISK_QUOTA_EXCEEDED: return Error::NoSpace;
    case ERROR_WRITE_PROTECT: return Error::ReadOnly;
    case ERROR_INVALID_NAME:
    case ERROR_FILENAME_EXCED_RANGE:
    case ERROR_BAD_PATHNAME:
    case ERROR_DIRECTORY_NOT_SUPPORTED: return Error::InvalidName;
    case ERROR_NOT_SUPPORTED:
    case ERROR_INVALID_FUNCTION:
    case ERROR_NOT_A_REPARSE_POINT: return Error::Unsupported;
    case ERROR_REQUEST_ABORTED:
    case ERROR_CANCELLED:
    case ERROR_OPERATION_ABORTED: return Error::Cancelled;
  }
  return Error::Io;
}

static bool win_fail(OsResult* res, DWORD e = GetLastError()) {
  res->error = win_error(e);
  res->code = e;
  res->cross_device = e == ERROR_NOT_SAME_DEVICE;
  return false;
}

static constexpr DWORD kWinTagLxSymlink = 0xA000001D;  // a WSL symlink (IO_REPARSE_TAG_LX_SYMLINK)

// FILETIME ticks (100 ns since 1601) as nanoseconds since 1970, clamped (fs_time_ns): a FILETIME
// reaches year 30828, nanoseconds in an i64 only 2262.
static i64 win_time(i64 filetime) {
  if (filetime <= 0) return 0;
  i64 ticks = filetime - 116444736000000000ll;
  return fs_time_ns(ticks / 10000000, ticks % 10000000 * 100);
}
static i64 win_time(FILETIME t) { return win_time((i64)(((u64)t.dwHighDateTime << 32) | t.dwLowDateTime)); }

static u32 win_flags(DWORD attrs, DWORD tag) {
  u32 f = 0;
  if (attrs & FILE_ATTRIBUTE_DIRECTORY) f |= EntryDir;
  if (attrs & FILE_ATTRIBUTE_HIDDEN) f |= EntryHidden;
  if (attrs & FILE_ATTRIBUTE_SYSTEM) f |= EntrySystem;
  if (attrs & FILE_ATTRIBUTE_READONLY) f |= EntryReadonly;
  if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
    f |= EntryReparse;
    if (win_path_detail::local_data(attrs, tag)) f |= EntryLocalReparse;
    if (tag == IO_REPARSE_TAG_MOUNT_POINT) f |= EntryJunction;
    else if (tag == IO_REPARSE_TAG_SYMLINK || tag == kWinTagLxSymlink || IsReparseTagNameSurrogate(tag)) f |= EntryLink;
  }
  if (attrs & (FILE_ATTRIBUTE_OFFLINE | FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS)) f |= EntryOffline;
  return f;
}

// A new entry named by UTF-16 name[0, n).
static Entry* win_add(EntrySink& sink, const wchar_t* name, usize n) {
  char tmp[1536];
  if (n * 3 <= sizeof tmp) return sink.add(tmp, win_to_utf8(name, n, tmp));
  ArenaScope scope(scratch());
  char* big = (char*)arena_alloc(scratch(), n * 3, 1);
  return sink.add(big, win_to_utf8(name, n, big));
}

static bool win_dots(const wchar_t* name, usize n) { return (n == 1 && name[0] == '.') || (n == 2 && name[0] == '.' && name[1] == '.'); }

// ---------------------------------------------------------------------------------------------
// Libraries loaded on first use

struct FsWinApi {
  bool tried;
  bool ok;
  decltype(&CoInitializeEx) CoInitializeEx;
  decltype(&CoUninitialize) CoUninitialize;
  decltype(&CoCreateInstance) CoCreateInstance;
  decltype(&CoTaskMemFree) CoTaskMemFree;
  decltype(&SHCreateItemFromParsingName) SHCreateItemFromParsingName;
  decltype(&SHGetKnownFolderPath) SHGetKnownFolderPath;
  HRESULT(WINAPI* AssocQueryStringW)(DWORD flags, int str, LPCWSTR assoc, LPCWSTR extra, LPWSTR out, DWORD* len);
};

static FsWinApi g_fs_win_api;
static FsMutex g_fs_win_api_lock;

template<typename T> static bool win_sym(HMODULE m, const char* name, T* out) {
  *out = m ? (T)(void*)GetProcAddress(m, name) : nullptr;
  return *out != nullptr;
}

// ole32 and shell32 (COM, the shell's file operations and known folders), shlwapi (type names).
static bool win_api() {
  fs_lock(g_fs_win_api_lock);
  FsWinApi& f = g_fs_win_api;
  if (!f.tried) {
    f.tried = true;
    HMODULE ole = LoadLibraryW(L"ole32.dll");
    HMODULE shell = LoadLibraryW(L"shell32.dll");
    f.ok = win_sym(ole, "CoInitializeEx", &f.CoInitializeEx) && win_sym(ole, "CoUninitialize", &f.CoUninitialize) &&
           win_sym(ole, "CoCreateInstance", &f.CoCreateInstance) && win_sym(ole, "CoTaskMemFree", &f.CoTaskMemFree) &&
           win_sym(shell, "SHCreateItemFromParsingName", &f.SHCreateItemFromParsingName) &&
           win_sym(shell, "SHGetKnownFolderPath", &f.SHGetKnownFolderPath);
    win_sym(LoadLibraryW(L"shlwapi.dll"), "AssocQueryStringW", &f.AssocQueryStringW);
  }
  bool ok = f.ok;
  fs_unlock(g_fs_win_api_lock);
  return ok;
}

// ---------------------------------------------------------------------------------------------
// Listing

enum : u8 { kWinListExtd, kWinListFull, kWinListFind, kWinListAuto = 0xFF };
// Tests and benchmarks: the listing method (kWinListAuto: FileIdExtdDirectoryInfo with fallbacks).
static u8 g_fs_win_list_method = kWinListAuto;

struct WinDir {
  HANDLE h;
  u8 method;
  bool first_pending;  // FindFirstFileExW: its entry waits at the start of the buffer
  u32 chunk;           // bytes per query
};
static_assert(sizeof(WinDir) <= sizeof(DirReader::os), "WinDir fits the reader");

// Bytes per directory query. NTFS returns at most 64 KB per call whatever the buffer, and asking
// for exactly 64 KB is the slowest choice measured (100k entries: 80 to 90 ms against 37 to 48 ms
// for 16 to 48 KB, System32: 3.0 ms against 1.5 to 2.4 ms). Network shares get 64 KB: there a call
// is a round trip.
static constexpr u32 kWinListChunk = 32 << 10;
static constexpr u32 kWinListChunkRemote = 64 << 10;

static bool dir_open(DirReader* r, Str path, OsResult* res) {
  WinDir* d = (WinDir*)r->os;
  *d = {};
  d->h = INVALID_HANDLE_VALUE;
  u8 method = fs_load(&g_fs_win_list_method);
  d->method = method == kWinListAuto ? kWinListExtd : method;
  ArenaScope scope(scratch());
  wchar_t* w = win_path(scratch(), path);
  d->chunk = wcsncmp(w, L"\\\\?\\UNC\\", 8) == 0 ? kWinListChunkRemote : kWinListChunk;
  if (d->method == kWinListFind) {
    usize n = wcslen(w);
    wchar_t* pattern = arena_array<wchar_t>(scratch(), n + 3);
    memcpy(pattern, w, n * sizeof(wchar_t));
    if (n && pattern[n - 1] != L'\\') pattern[n++] = L'\\';
    pattern[n++] = L'*';
    pattern[n] = 0;
    IW_CHECK(r->cap >= sizeof(WIN32_FIND_DATAW));
    d->h = FindFirstFileExW(pattern, FindExInfoBasic, (WIN32_FIND_DATAW*)r->buf, FindExSearchNameMatch, nullptr,
                            FIND_FIRST_EX_LARGE_FETCH);
    if (d->h == INVALID_HANDLE_VALUE) {
      DWORD e = GetLastError();
      if (e != ERROR_FILE_NOT_FOUND) return win_fail(res, e);  // not found: a root with nothing in it
    } else {
      d->first_pending = true;
    }
    return true;
  }
  d->h = CreateFileW(w, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                     FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (d->h == INVALID_HANDLE_VALUE) return win_fail(res);
  return true;
}

static void win_entry_extd(EntrySink& sink, const FILE_ID_EXTD_DIR_INFO* f) {
  usize n = f->FileNameLength / sizeof(wchar_t);
  if (win_dots(f->FileName, n)) return;
  Entry* e = win_add(sink, f->FileName, n);
  e->flags = win_flags(f->FileAttributes, f->ReparsePointTag);
  e->size = (f->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 0 : (u64)f->EndOfFile.QuadPart;
  e->modified = win_time(f->LastWriteTime.QuadPart);
  e->created = win_time(f->CreationTime.QuadPart);
  e->accessed = win_time(f->LastAccessTime.QuadPart);
  memcpy(&e->id, f->FileId.Identifier, sizeof e->id);  // NTFS: the 64-bit file reference
}

static void win_entry_full(EntrySink& sink, const FILE_FULL_DIR_INFO* f) {
  usize n = f->FileNameLength / sizeof(wchar_t);
  if (win_dots(f->FileName, n)) return;
  Entry* e = win_add(sink, f->FileName, n);
  e->flags = win_flags(f->FileAttributes, f->EaSize);  // EaSize holds the reparse tag of reparse points
  e->size = (f->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 0 : (u64)f->EndOfFile.QuadPart;
  e->modified = win_time(f->LastWriteTime.QuadPart);
  e->created = win_time(f->CreationTime.QuadPart);
  e->accessed = win_time(f->LastAccessTime.QuadPart);
}

static void win_entry_find(EntrySink& sink, const WIN32_FIND_DATAW* f) {
  usize n = wcslen(f->cFileName);
  if (win_dots(f->cFileName, n)) return;
  Entry* e = win_add(sink, f->cFileName, n);
  e->flags = win_flags(f->dwFileAttributes, f->dwReserved0);
  e->size = (f->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 0 : ((u64)f->nFileSizeHigh << 32 | f->nFileSizeLow);
  e->modified = win_time(f->ftLastWriteTime);
  e->created = win_time(f->ftCreationTime);
  e->accessed = win_time(f->ftLastAccessTime);
}

static bool dir_read(DirReader* r, EntrySink& sink, OsResult* res) {
  WinDir* d = (WinDir*)r->os;
  if (d->h == INVALID_HANDLE_VALUE) return false;
  if (d->method == kWinListFind) {
    // As many entries as a read of the other methods would bring (the buffer holds one at a time).
    WIN32_FIND_DATAW* f = (WIN32_FIND_DATAW*)r->buf;
    u32 want = ((r->reads == 0 && r->first) ? r->first : r->cap) / 128;
    r->reads++;
    for (u32 i = 0; i < want; i++) {
      if (d->first_pending) {
        d->first_pending = false;
      } else if (!FindNextFileW(d->h, f)) {
        DWORD e = GetLastError();
        if (e != ERROR_NO_MORE_FILES) win_fail(res, e);
        return false;
      }
      win_entry_find(sink, f);
    }
    return true;
  }
  DWORD size = (r->reads == 0 && r->first) ? r->first : min(r->cap, d->chunk);
  FILE_INFO_BY_HANDLE_CLASS cls = d->method == kWinListExtd ? FileIdExtdDirectoryInfo : FileFullDirectoryInfo;
  if (!GetFileInformationByHandleEx(d->h, cls, r->buf, size)) {
    DWORD e = GetLastError();
    if (e == ERROR_NO_MORE_FILES) return false;
    if (r->reads == 0 && (e == ERROR_INVALID_PARAMETER || e == ERROR_INVALID_LEVEL || e == ERROR_NOT_SUPPORTED ||
                          e == ERROR_INVALID_FUNCTION)) {
      // A file, not a folder? Else a file system without this information class.
      FILE_BASIC_INFO bi;
      if (GetFileInformationByHandleEx(d->h, FileBasicInfo, &bi, sizeof bi) && !(bi.FileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        res->error = Error::NotDir;
        res->code = ERROR_DIRECTORY;
        return false;
      }
      if (d->method == kWinListExtd) {
        d->method = kWinListFull;
        return dir_read(r, sink, res);
      }
    }
    return win_fail(res, e);
  }
  r->reads++;
  for (u8* p = r->buf;;) {
    DWORD next;
    if (d->method == kWinListExtd) {
      const FILE_ID_EXTD_DIR_INFO* f = (const FILE_ID_EXTD_DIR_INFO*)p;
      win_entry_extd(sink, f);
      next = f->NextEntryOffset;
    } else {
      const FILE_FULL_DIR_INFO* f = (const FILE_FULL_DIR_INFO*)p;
      win_entry_full(sink, f);
      next = f->NextEntryOffset;
    }
    if (!next) break;
    p += next;
  }
  return true;
}

static void dir_close(DirReader* r) {
  WinDir* d = (WinDir*)r->os;
  if (d->h == INVALID_HANDLE_VALUE) return;
  if (d->method == kWinListFind) FindClose(d->h);
  else CloseHandle(d->h);
  d->h = INVALID_HANDLE_VALUE;
}

// The folder itself (FILE_FLAG_OPEN_REPARSE_POINT), shared for reading and writing but not for
// deleting: while the walk holds it, nobody renames it, deletes it or puts a link in its place, so
// the paths below it name what the walk listed (ancestors held the same way above). A link or a
// junction there is refused, not followed; other reparse points (cloud files) are folders to walk.
static bool dir_open_at(DirReader* r, DirReader*, Str, Str path, OsResult* res) {
  WinDir* d = (WinDir*)r->os;
  *d = {};
  d->h = INVALID_HANDLE_VALUE;
  d->method = kWinListExtd;
  ArenaScope scope(scratch());
  wchar_t* w = win_path(scratch(), path);
  d->chunk = wcsncmp(w, L"\\\\?\\UNC\\", 8) == 0 ? kWinListChunkRemote : kWinListChunk;
  HANDLE h = CreateFileW(w, FILE_LIST_DIRECTORY | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return win_fail(res);
  FILE_ATTRIBUTE_TAG_INFO tag;
  if (!GetFileInformationByHandleEx(h, FileAttributeTagInfo, &tag, sizeof tag)) {
    DWORD e = GetLastError();
    CloseHandle(h);
    return win_fail(res, e);
  }
  if ((tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(tag.ReparseTag)) {
    CloseHandle(h);
    res->error = Error::Invalid;
    res->code = ERROR_REPARSE_POINT_ENCOUNTERED;
    return false;
  }
  if (!(tag.FileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
    CloseHandle(h);
    return win_fail(res, ERROR_DIRECTORY);
  }
  d->h = h;
  return true;
}

// The folders above are held open (dir_open_at): the path names the entry the walk listed.
static bool os_remove_at(DirReader*, Str, Str path, const Entry& e, OsResult* res) { return os_remove(path, e, res); }

// Handles cost next to nothing, and each one held keeps its folder in place: walks hold them all.
static DirPark dir_park(DirReader*, OsResult*) { return DirPark::NotNeeded; }
static bool dir_parked(const DirReader*) { return false; }
static bool dir_unpark(DirReader*, DirReader*, OsResult*) { return true; }

static bool os_stat(Arena& a, Str path, Entry* e, OsResult* res) {
  *e = Entry{};
  path = fs_trim_end(path);
  bool root = path.len() <= fs_root_len(path);
  // A root has no name to match; its own '?' ("\\?\D:\") is no wildcard.
  if (!root)
    for (char c : path_name(path))
      if (c == '*' || c == '?') {  // FindFirstFile would take them as wildcards
        res->error = Error::InvalidName;
        return false;
      }
  Arena& tmp = scratch();
  usize mark = tmp.pos;
  wchar_t* w = win_path(tmp, path);
  WIN32_FIND_DATAW fd;
  HANDLE h = root ? INVALID_HANDLE_VALUE : FindFirstFileExW(w, FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
  if (h == INVALID_HANDLE_VALUE) {
    DWORD err = GetLastError();
    WIN32_FILE_ATTRIBUTE_DATA ad;
    // A root ("C:\", "\\server\share") has no entry in a parent folder.
    if (!root || !GetFileAttributesExW(w, GetFileExInfoStandard, &ad)) {
      if (root) err = GetLastError();
      arena_reset(tmp, mark);
      return win_fail(res, err);
    }
    arena_reset(tmp, mark);
    e->flags = win_flags(ad.dwFileAttributes, 0);
    e->modified = win_time(ad.ftLastWriteTime);
    e->created = win_time(ad.ftCreationTime);
    e->accessed = win_time(ad.ftLastAccessTime);
    Str n = fs_copy(a, path);
    e->name_ptr = n.ptr;
    e->name_len = (u32)n.len();
    return true;
  }
  FindClose(h);
  arena_reset(tmp, mark);
  Str n = win_utf8(a, fd.cFileName, wcslen(fd.cFileName));
  e->name_ptr = n.ptr;
  e->name_len = (u32)n.len();
  e->flags = win_flags(fd.dwFileAttributes, fd.dwReserved0);
  e->size = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 0 : ((u64)fd.nFileSizeHigh << 32 | fd.nFileSizeLow);
  e->modified = win_time(fd.ftLastWriteTime);
  e->created = win_time(fd.ftCreationTime);
  e->accessed = win_time(fd.ftLastAccessTime);
  return true;
}

// os_stat returns FindFirstFile's long name, not the spelling used for lookup.
static bool os_exact_name(Str path, const Entry& stat) { return stat.name() == path_name(path); }

// The volume serial number and file id of the file h has open.
static bool win_file_id(HANDLE h, FILE_ID_INFO* id) {
  if (!GetFileInformationByHandleEx(h, FileIdInfo, id, sizeof *id)) {
    BY_HANDLE_FILE_INFORMATION bi;  // no 128-bit ids (before Windows 8, some file systems): the 64-bit index
    if (!GetFileInformationByHandle(h, &bi)) return false;
    *id = {};
    id->VolumeSerialNumber = bi.dwVolumeSerialNumber;
    u64 index = ((u64)bi.nFileIndexHigh << 32) | bi.nFileIndexLow;
    memcpy(id->FileId.Identifier, &index, sizeof index);
  }
#ifdef IW_TEST_FS_FILE_ID
  IW_TEST_FS_FILE_ID(h, id);
#endif
  return true;
}

// The identity of the folder h has open (none where the file system has no file ids).
static DirectoryIdentity win_handle_identity(HANDLE h) {
  FILE_ID_INFO id;
  if (!win_file_id(h, &id)) return {};
  DirectoryIdentity key{.volume = id.VolumeSerialNumber};
  memcpy(&key.object_low, id.FileId.Identifier, sizeof(u64));
  memcpy(&key.object_high, id.FileId.Identifier + sizeof(u64), sizeof(u64));
  return key.available() ? key : DirectoryIdentity{};
}

static DirectoryIdentity dir_identity(const DirReader* r) {
  const WinDir* d = (const WinDir*)r->os;
  // A FindFirstFile search handle is not a directory handle. Do not reopen its path.
  if (d->method == kWinListFind || d->h == INVALID_HANDLE_VALUE) return {};
  return win_handle_identity(d->h);
}

// win_file_id where the file system has ids (some report zeros).
static bool win_known_id(HANDLE h, FILE_ID_INFO* id) {
  static const FILE_ID_128 none = {};
  return win_file_id(h, id) && id->VolumeSerialNumber && memcmp(&id->FileId, &none, sizeof none) != 0;
}

// Whether the file h has open is on a network share.
static bool win_handle_remote(HANDLE h) {
  FILE_REMOTE_PROTOCOL_INFO remote;
  return GetFileInformationByHandleEx(h, FileRemoteProtocolInfo, &remote, sizeof remote);
}

// Whether the folder h has open (at path, a watch's, a listing's or an operation's) is on a network
// share, whatever its path says (a link on C: may lead to one). Decided once, where it is opened:
// such a folder is matched by its path only, as a share that hangs must not hold the watcher
// thread or an operation up.
static bool win_folder_remote(HANDLE h, [[maybe_unused]] Str path) {
  bool remote = win_handle_remote(h);
#ifdef IW_TEST_FS_REMOTE
  IW_TEST_FS_REMOTE(path, &remote);
#endif
  return remote;
}

// The device of the local volume the file h has open is on ("\Device\HarddiskVolume3",
// "\Device\HarddiskVolumeShadowCopy2"), into out; empty for a file on a network share (one server
// reaches the same files under several names) or when unknown.
static ObjectDevice win_volume_device(HANDLE h, wchar_t* out, usize cap) {
  out[0] = 0;
  if (win_handle_remote(h)) return ObjectDevice::Remote;
  ArenaScope scope(scratch());
  DWORD want = GetFinalPathNameByHandleW(h, nullptr, 0, FILE_NAME_OPENED | VOLUME_NAME_NT);
  wchar_t* nt = arena_array<wchar_t>(scratch(), (usize)want + 1);
  DWORD n = want ? GetFinalPathNameByHandleW(h, nt, want + 1, FILE_NAME_OPENED | VOLUME_NAME_NT) : 0;
  if (!n || n > want) return ObjectDevice::None;
  // "\Device\Name\the\path": the first two components.
  usize end = 0, seps = 0;
  while (end < n && !(nt[end] == L'\\' && ++seps == 3)) end++;
  if (seps < 2 || end >= cap) return ObjectDevice::None;
  memcpy(out, nt, end * sizeof(wchar_t));
  out[end] = 0;
#ifdef IW_TEST_FS_VOLUME_DEVICE
  IW_TEST_FS_VOLUME_DEVICE(h, out, cap);
#endif
  return out[0] ? ObjectDevice::Local : ObjectDevice::None;
}

// Whether two files are one: the same volume serial number and file id, and the same device where
// both are on local volumes (sector clones, shadow copies and mounted copies of a disk keep serial
// numbers and file ids, but each is a device of its own).
static bool win_same_identity(const FILE_ID_INFO& a, const wchar_t* device_a, const FILE_ID_INFO& b, const wchar_t* device_b) {
  if (a.VolumeSerialNumber != b.VolumeSerialNumber || memcmp(&a.FileId, &b.FileId, sizeof a.FileId) != 0) return false;
  return !device_a[0] || !device_b[0] || wcscmp(device_a, device_b) == 0;
}

// The item at path itself (a link, not its target) or, follow, what links there lead to; opened
// for its attributes only, every kind of sharing allowed.
static HANDLE win_open_item(Str path, bool follow) {
  ArenaScope scope(scratch());
  return CreateFileW(win_path(scratch(), path), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                     OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | (follow ? 0 : FILE_FLAG_OPEN_REPARSE_POINT), nullptr);
}

static ObjectIdentity os_object_identity(Str path, bool need_device = true) {
  ObjectIdentity oid;
  HANDLE h = win_open_item(path, false);
  if (h == INVALID_HANDLE_VALUE) return oid;
  FILE_ID_INFO id;
  if (win_file_id(h, &id)) {
    oid.volume = id.VolumeSerialNumber;
    memcpy(&oid.object_low, id.FileId.Identifier, sizeof oid.object_low);
    memcpy(&oid.object_high, id.FileId.Identifier + sizeof oid.object_low, sizeof oid.object_high);
    bool has_id = oid.object_low != 0 || oid.object_high != 0;
    if (has_id && need_device) {
      wchar_t dev[128] = {};
      oid.device_kind = win_volume_device(h, dev, IW_COUNT(dev));
      if (oid.device_kind == ObjectDevice::Local) {
        u64 hdev = hash_bytes(dev, wcslen(dev) * sizeof(wchar_t));
        oid.device = hdev ? hdev : 1;
        oid.valid = true;
      } else if (oid.device_kind == ObjectDevice::Remote) {
        oid.valid = true;
      }
      // If a local volume device query fails, leave oid.valid = false so revalidation fails closed.
    } else {
      oid.valid = has_id;
    }
  }
  CloseHandle(h);
  return oid;
}

static bool os_stat_identity(Arena& a, Str path, Entry* e, ObjectIdentity* oid, OsResult* res) {
  // Opening the item updates its cached directory entry on Windows. Read metadata after
  // closing the identity handle, particularly for a folder whose children just moved.
  ObjectIdentity id = os_object_identity(path, oid != nullptr);
  if (!os_stat(a, path, e, res)) return false;
  e->id = id.object_low;
  if (oid) *oid = id;
  return true;
}

bool write_file(Str path, Slice<const u8> data) {
  if (path.empty()) return false;
  ArenaScope scope(scratch());
  HANDLE f = CreateFileW(win_path(scratch(), path), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  bool ok = true;
  for (usize at = 0; ok && at < data.len;) {
    DWORD put = 0, n = (DWORD)min<usize>(data.len - at, 1u << 30);
    ok = WriteFile(f, data.data + at, n, &put, nullptr) && put == n;
    at += put;
  }
  return CloseHandle(f) && ok;
}

static bool os_same_file(Str a, Str b, bool follow_a, bool follow_b) {
  HANDLE ha = win_open_item(a, follow_a);
  if (ha == INVALID_HANDLE_VALUE) return false;
  HANDLE hb = win_open_item(b, follow_b);
  bool same = false;
  FILE_ID_INFO x, y;
  if (hb != INVALID_HANDLE_VALUE && win_file_id(ha, &x) && win_file_id(hb, &y) &&
      x.VolumeSerialNumber == y.VolumeSerialNumber && memcmp(&x.FileId, &y.FileId, sizeof x.FileId) == 0) {
    wchar_t da[128] = {}, db[128] = {};
    win_volume_device(ha, da, IW_COUNT(da));
    win_volume_device(hb, db, IW_COUNT(db));
    same = win_same_identity(x, da, y, db);
  }
  CloseHandle(ha);
  if (hb != INVALID_HANDLE_VALUE) CloseHandle(hb);
  return same;
}

// Windows lists stored names (os_stat too): dst finds src's own entry when it has its stored name.
static Str os_stored_leaf(Arena&, Str, const Entry& e) { return e.name(); }

static bool os_same_entry(Str src, const Entry& se, Str dst, const Entry& de) {
  return de.name() == se.name() && os_same_file(src, dst, false);
}

// GetFinalPathNameByHandleW of h: "\\?\C:\..." or "\\?\UNC\server\share\...", links resolved.
static Str win_handle_path(Arena& a, HANDLE h) {
  Str r;
  DWORD n = GetFinalPathNameByHandleW(h, nullptr, 0, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
  if (n) {
    wchar_t* w = arena_array<wchar_t>(a, n + 1);  // not scratch with a scope: a may be scratch
    DWORD got = GetFinalPathNameByHandleW(h, w, n + 1, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (got && got <= n) r = win_utf8(a, w, got);
  }
  return r;
}

static Str os_real_path(Arena& a, Str path) {
  HANDLE h;
  {
    ArenaScope scope(scratch());
    h = CreateFileW(win_path(scratch(), path), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  }
  if (h == INVALID_HANDLE_VALUE) return {};
  Str r = win_handle_path(a, h);
  CloseHandle(h);
  return r;
}

// The final path (win_handle_path) of the folder with identity id on the volume of the file hint
// has open (empty: gone, or the file system opens nothing by id, as FAT). Opened by its id, never
// by a path: one may lead elsewhere since (a junction removed) or to a share that hangs.
static Str win_id_path(Arena& a, HANDLE hint, const DirectoryIdentity& id) {
  FILE_ID_DESCRIPTOR d = {};
  d.dwSize = sizeof d;
  if (!id.object_high) {  // NTFS: the 64-bit file reference
    d.Type = FileIdType;
    d.FileId.QuadPart = (LONGLONG)id.object_low;
  } else {
    d.Type = ExtendedFileIdType;
    memcpy(d.ExtendedFileId.Identifier, &id.object_low, sizeof(u64));
    memcpy(d.ExtendedFileId.Identifier + sizeof(u64), &id.object_high, sizeof(u64));
  }
  HANDLE h = OpenFileById(hint, &d, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                          FILE_FLAG_BACKUP_SEMANTICS);
  if (h == INVALID_HANDLE_VALUE) return {};
  Str r = win_handle_path(a, h);
  CloseHandle(h);
  return r;
}

// ---------------------------------------------------------------------------------------------
// Watching: one completion port, one thread for every watch.

static constexpr DWORD kWinWatchBuffer = 64 << 10;  // the most a network share takes
static constexpr ULONG_PTR kWinWatchStop = 1;        // completion key of stop requests (no Watch lives at 1)
static constexpr ULONG_PTR kWinWatchPause = 2;       // an operation pauses the watches below its folders (WinPause)
static constexpr ULONG_PTR kWinWatchResume = 3;      // ... and has them go on after it
static constexpr DWORD kWinWatchFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                         FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
                                         FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;

struct WinWatch {
  Watch* w = nullptr;
  HANDLE dir = INVALID_HANDLE_VALUE;
  OVERLAPPED ov = {};
  u8* buf = nullptr;
  bool extended = true;    // FILE_NOTIFY_EXTENDED_INFORMATION records
  BOOL subtree = FALSE;    // recursive: names are paths below the folder
  bool pending = false;    // a read is outstanding
  bool stop_seen = false;  // the stop request arrived
  bool has_from = false;   // a rename's old name waits for the new one
  bool remote = false;     // its folder is on a network share (win_folder_remote, where it opens)
  String from;
  WinWatch *prev = nullptr, *next = nullptr;  // in g_fs_win_watch.open
  // Paused for an operation (win_watch_pause): its folder closed until the operation is done.
  bool paused = false;
  bool moved = false;             // the operation moved its folder: Moved once it opens again
  WinPause* paused_by = nullptr;  // the operation, until it is done
  u32 paused_folder = 0;          // the operation's folder at or above it
  String paused_rel;              // its path below that folder
};

static struct {
  FsMutex lock;
  HANDLE port;
  bool tried;
  decltype(&ReadDirectoryChangesExW) rdcex;  // null before Windows 10 1709
  // Under lock: the watches whose folder may be open (win_watch_wait_closed), and their closes.
  WinWatch* open;
  FsCond closed;
} g_fs_win_watch;

static void win_watch_main();

static bool win_watch_init() {
  fs_lock(g_fs_win_watch.lock);
  if (!g_fs_win_watch.tried) {
    g_fs_win_watch.tried = true;
    win_sym(GetModuleHandleW(L"kernel32.dll"), "ReadDirectoryChangesExW", &g_fs_win_watch.rdcex);
    g_fs_win_watch.port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
    if (g_fs_win_watch.port) thread_start([] { win_watch_main(); }, "fs watcher");
  }
  bool ok = g_fs_win_watch.port != nullptr;
  fs_unlock(g_fs_win_watch.lock);
  return ok;
}

static bool win_watch_issue(WinWatch* ww) {
  ww->ov = {};
  ww->pending = true;
  BOOL ok = FALSE;
  if (ww->extended && g_fs_win_watch.rdcex) {
    ok = g_fs_win_watch.rdcex(ww->dir, ww->buf, kWinWatchBuffer, ww->subtree, kWinWatchFilter, nullptr, &ww->ov, nullptr,
                              ReadDirectoryNotifyExtendedInformation);
    if (!ok && (GetLastError() == ERROR_INVALID_FUNCTION || GetLastError() == ERROR_INVALID_PARAMETER ||
                GetLastError() == ERROR_NOT_SUPPORTED))
      ww->extended = false;
    else if (!ok)
      ww->pending = false;
    if (ok || !ww->pending) return ok;
  }
  ww->extended = false;
  ok = ReadDirectoryChangesW(ww->dir, ww->buf, kWinWatchBuffer, ww->subtree, kWinWatchFilter, nullptr, &ww->ov, nullptr);
  ww->pending = ok;
  return ok;
}

static void watch_os_start(Watch* w);

// Windows refuses to rename or remove a folder while something below it is open, and a stopped
// watch keeps its folder open until the watcher thread gets to the stop. Operations wait for that
// (win_watch_wait_closed); the watches whose folder may be open are listed for them.
static void win_watch_list(WinWatch* ww) {
  fs_lock(g_fs_win_watch.lock);
  ww->next = g_fs_win_watch.open;
  if (ww->next) ww->next->prev = ww;
  g_fs_win_watch.open = ww;
  fs_unlock(g_fs_win_watch.lock);
}

// Closes ww's folder (if open) and takes ww off the list (if on it).
static void win_watch_close(WinWatch* ww) {
  if (ww->dir != INVALID_HANDLE_VALUE) CloseHandle(ww->dir);
  ww->dir = INVALID_HANDLE_VALUE;
  fs_lock(g_fs_win_watch.lock);
  if (ww->prev) ww->prev->next = ww->next;
  else if (g_fs_win_watch.open == ww) g_fs_win_watch.open = ww->next;
  if (ww->next) ww->next->prev = ww->prev;
  ww->prev = ww->next = nullptr;
  fs_wake_all(g_fs_win_watch.closed);
  fs_unlock(g_fs_win_watch.lock);
}

// Operation worker: waits until no stopped watch keeps a folder at or below one of paths open.
static void win_watch_wait_closed(Slice<const Str> paths) {
  fs_lock(g_fs_win_watch.lock);
  for (;;) {
    bool open = false;
    for (WinWatch* ww = g_fs_win_watch.open; ww && !open; ww = ww->next)
      if (fs_load(&ww->w->state) == kWatchStopped)
        for (Str p : paths)
          if (fs_inside(ww->w->path.str(), p)) {
            open = true;
            break;
          }
    if (!open) break;
#ifdef IW_TEST_FS_OP_WAITS_FOR_WATCH
    IW_TEST_FS_OP_WAITS_FOR_WATCH();
#endif
    fs_wait(g_fs_win_watch.closed, g_fs_win_watch.lock);
  }
  fs_unlock(g_fs_win_watch.lock);
}

// An operation's pause of our watches at or below the folders it takes (win_op_pause). Its worker
// fills folders before the watcher thread sees it; the flags are under g_fs_win_watch.lock.
struct WinPauseFolder {
  String path;  // as the operation names it, no separator at the end
  String real;  // its final path, links resolved (empty: unknown, or on a share)
  FILE_ID_INFO id = {};     // its volume serial number and file id, if has_id
  bool has_id = false;
  wchar_t device[64] = {};  // its volume's device (empty: unknown, or on a share)
  String moved_to;  // after the operation: where it went (empty: it stayed, or it went away)
  // The operation worker's only: the folder kept open while it looks listings up from it by
  // identity (win_op_wait_listings), with has_id and real.
  HANDLE open = INVALID_HANDLE_VALUE;
};

struct WinPause {
  Array<WinPauseFolder> folders;
  Array<WinWatch*> paused;  // watcher thread
  bool any = false;         // it paused some
  bool ready = false;       // the watcher thread paused what it found
  bool resumed = false;     // the watcher thread had them go on
  bool abandoned = false;   // the worker stopped waiting: the watcher thread frees it
};

// Watcher thread: a paused watch finished.
static void win_pause_forget(WinPause* p, WinWatch* ww) {
  for (u32 i = 0; i < p->paused.len; i++)
    if (p->paused[i] == ww) {
      p->paused.remove_swap(i);
      break;
    }
  ww->paused_by = nullptr;
}

// Watcher thread: nothing is outstanding and nothing more comes for w.
static void win_watch_finish(Watch* w) {
  WinWatch* ww = (WinWatch*)w->os;
  if (WinPause* p = ww->paused_by) win_pause_forget(p, ww);
  win_watch_close(ww);
  heap_free(ww->buf);
  heap_delete(ww);
  w->os = nullptr;
  watch_post_released(w);
}

// Watcher thread: the watch cannot go on (its folder went away, a read failed).
static void win_watch_lost(Watch* w) {
  WinWatch* ww = (WinWatch*)w->os;
  ww->pending = false;
  while (fs_load(&w->state) == kWatchStarting) SwitchToThread();  // the starter is a few instructions from done
  if (fs_cas(&w->state, (u32)kWatchRunning, (u32)kWatchStopped)) {
    watch_push(w, ChangeKind::Gone, {});
    win_watch_finish(w);
  } else if (ww->stop_seen) {
    win_watch_finish(w);
  }
  // Otherwise a stop request is on its way: it finishes the watch.
}

static void win_watch_flush_from(Watch* w) {
  WinWatch* ww = (WinWatch*)w->os;
  if (!ww->has_from) return;
  ww->has_from = false;
  watch_push(w, ChangeKind::Removed, ww->from.str());
}

// The entry of a change, looked up (changes without extended information).
static bool win_watch_info(Watch* w, Str name, Entry* e) {
  OsResult r;
  return os_stat(scratch(), path_join(scratch(), w->path.str(), name), e, &r);
}

static void win_watch_parse(Watch* w, DWORD bytes) {
  WinWatch* ww = (WinWatch*)w->os;
  ArenaScope scope(scratch());
  for (DWORD at = 0; at < bytes;) {
    DWORD next, action, name_bytes;
    const wchar_t* wname;
    Entry info;
    bool have = false;
    if (ww->extended) {
      // Records are 4-byte aligned (NextEntryOffset), the struct wants 8: copy its fixed part out.
      FILE_NOTIFY_EXTENDED_INFORMATION head;
      memcpy(&head, ww->buf + at, offsetof(FILE_NOTIFY_EXTENDED_INFORMATION, FileName));
      const FILE_NOTIFY_EXTENDED_INFORMATION* f = &head;
      next = f->NextEntryOffset;
      action = f->Action;
      name_bytes = f->FileNameLength;
      wname = (const wchar_t*)(ww->buf + at + offsetof(FILE_NOTIFY_EXTENDED_INFORMATION, FileName));
      info.flags = win_flags(f->FileAttributes, f->ReparsePointTag);
      info.size = (f->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 0 : (u64)f->FileSize.QuadPart;
      info.modified = win_time(f->LastModificationTime.QuadPart);
      info.created = win_time(f->CreationTime.QuadPart);
      info.accessed = win_time(f->LastAccessTime.QuadPart);
      info.id = (u64)f->FileId.QuadPart;
      have = true;
    } else {
      const FILE_NOTIFY_INFORMATION* f = (const FILE_NOTIFY_INFORMATION*)(ww->buf + at);
      next = f->NextEntryOffset;
      action = f->Action;
      name_bytes = f->FileNameLength;
      wname = f->FileName;
    }
    Str name = win_utf8(scratch(), wname, name_bytes / sizeof(wchar_t));
    bool info_ok = have || (action != FILE_ACTION_REMOVED && action != FILE_ACTION_RENAMED_OLD_NAME && win_watch_info(w, name, &info));
    if (action != FILE_ACTION_RENAMED_NEW_NAME) win_watch_flush_from(w);
    switch (action) {
      case FILE_ACTION_ADDED:
        if (info_ok) watch_push(w, ChangeKind::Added, name, &info);
        break;
      case FILE_ACTION_REMOVED: watch_push(w, ChangeKind::Removed, name); break;
      case FILE_ACTION_MODIFIED:
        if (info_ok) watch_push(w, ChangeKind::Modified, name, &info);
        break;
      case FILE_ACTION_RENAMED_OLD_NAME:
        ww->from.clear();
        ww->from.append(name);
        ww->has_from = true;
        break;
      case FILE_ACTION_RENAMED_NEW_NAME:
        if (ww->has_from) {
          ww->has_from = false;
          if (info_ok) watch_push(w, ChangeKind::Renamed, name, &info, ww->from.str());
          else watch_push(w, ChangeKind::Removed, ww->from.str());
        } else if (info_ok) {
          watch_push(w, ChangeKind::Added, name, &info);
        }
        break;
    }
    if (!next) break;
    at += next;
  }
}

// The rest of path below dir (fs_inside): empty for dir itself.
static Str fs_below(Str path, Str dir) {
  path = fs_trim_end(path);
  Str rest = sub(path, min(fs_trim_end(dir).len(), path.len()));
  while (rest.len() && fs_is_sep(rest[0])) rest = sub(rest, 1);
  return rest;
}

// Watcher thread: the folder of p at or above ww's folder (-1: none), and the rest of ww's path
// below it. By path, then by identity (the folder itself by another path; on the same device: a
// mounted copy of the disk keeps the ids), then by final path (a folder below it by another path: a
// junction, a subst drive). From ww's own open folder, never its path; on a share by path only.
static i32 win_pause_match(const WinPause* p, WinWatch* ww, Str* rel) {
  Str path = ww->w->path.str();
  for (u32 i = 0; i < p->folders.len; i++)
    if (fs_inside(path, p->folders[i].path.str())) {
      *rel = fs_below(path, p->folders[i].path.str());
      return (i32)i;
    }
  if (ww->remote) return -1;
#ifdef IW_TEST_FS_PAUSE_LOOKUP
  IW_TEST_FS_PAUSE_LOOKUP(path);
#endif
  FILE_ID_INFO id;
  bool has_id = win_known_id(ww->dir, &id);
  wchar_t device[64] = {};
  bool device_read = false;
  for (u32 i = 0; i < p->folders.len; i++) {
    const WinPauseFolder& f = p->folders[i];
    if (!has_id || !f.has_id || !win_same_identity(id, L"", f.id, L"")) continue;  // the device only when the ids match
    if (!device_read) win_volume_device(ww->dir, device, IW_COUNT(device));
    device_read = true;
    if (win_same_identity(id, device, f.id, f.device)) {
      *rel = {};
      return (i32)i;
    }
  }
  Str real;
  bool tried = false;
  for (u32 i = 0; i < p->folders.len; i++) {
    const WinPauseFolder& f = p->folders[i];
    if (!f.real.len() || (has_id && f.has_id && id.VolumeSerialNumber != f.id.VolumeSerialNumber)) continue;
    if (!tried) real = win_handle_path(scratch(), ww->dir);
    tried = true;
    if (real.len() && fs_inside(real, f.real.str())) {
      *rel = fs_below(real, f.real.str());
      return (i32)i;
    }
  }
  return -1;
}

// Watcher thread: opens a paused watch's folder again, where the operation moved it or where it
// was, and has the app list it again: what changed while it was closed went unseen.
static void win_watch_reopen(Watch* w) {
  WinWatch* ww = (WinWatch*)w->os;
  ww->paused = false;
  bool moved = ww->moved;
  ww->moved = false;
  win_watch_list(ww);  // listed before the folder opens and the stop checked after (watch_os_start)
  if (fs_load(&w->state) == kWatchStopped) return;  // its stop request is on its way: it finishes w
  {
    ArenaScope scope(scratch());
    ww->dir = CreateFileW(win_path(scratch(), w->path.str()), FILE_LIST_DIRECTORY,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                          FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
  }
  if (ww->dir != INVALID_HANDLE_VALUE) ww->remote = win_folder_remote(ww->dir, w->path.str());
  if (ww->dir == INVALID_HANDLE_VALUE || !CreateIoCompletionPort(ww->dir, g_fs_win_watch.port, (ULONG_PTR)w, 0) ||
      !win_watch_issue(ww)) {
    win_watch_lost(w);  // the folder went away (deleted, trashed): Gone
    return;
  }
  if (moved) watch_push(w, ChangeKind::Moved, w->path.str());
  else watch_push(w, ChangeKind::Rescan, {});
}

// Watcher thread: the watches p paused go on, where p's folders went (moved_to) or where they were.
static void win_watch_restart(WinPause* p) {
  for (WinWatch* ww : p->paused) {
    ww->paused_by = nullptr;
    Watch* w = ww->w;
    if (fs_load(&w->state) == kWatchStopped) continue;  // its stop request finishes it
    Str moved_to = p->folders[ww->paused_folder].moved_to.str();
    if (moved_to.len()) {
      ArenaScope scope(scratch());
      Str to = path_join(scratch(), moved_to, ww->paused_rel.str());
      if (to != w->path.str()) {
        fs_lock(g_fs_win_watch.lock);  // operations read the paths of watches under it
        w->path.clear();
        w->path.append(to);
        fs_unlock(g_fs_win_watch.lock);
        ww->moved = true;
      }
    }
    if (!ww->pending) win_watch_reopen(w);  // otherwise once its read comes back
  }
  p->paused.clear();
}

// Watcher thread: closes the folders of our running watches at or below p's folders; they stay
// paused until the operation is done (win_watch_resume).
static void win_watch_pause(WinPause* p) {
  Array<WinWatch*> running;
  fs_lock(g_fs_win_watch.lock);
  bool abandoned = p->abandoned;
  if (!abandoned)
    for (WinWatch* ww = g_fs_win_watch.open; ww; ww = ww->next)
      if (fs_load(&ww->w->state) == kWatchRunning && ww->dir != INVALID_HANDLE_VALUE) running.push(ww);
  fs_unlock(g_fs_win_watch.lock);
  if (abandoned) {
    heap_delete(p);
    return;
  }
  for (WinWatch* ww : running) {
    ArenaScope scope(scratch());
    Str rel;
    i32 folder = win_pause_match(p, ww, &rel);
    if (folder < 0) continue;
    win_watch_close(ww);  // ends its read too: the read's completion finds it paused
    ww->paused = true;
    ww->paused_by = p;
    ww->paused_folder = (u32)folder;
    ww->paused_rel.clear();
    ww->paused_rel.append(rel);
    ww->has_from = false;
    p->paused.push(ww);
  }
  fs_lock(g_fs_win_watch.lock);
  abandoned = p->abandoned;
  if (!abandoned) {
    p->any = p->paused.len != 0;
    p->ready = true;
    fs_wake_all(g_fs_win_watch.closed);
  }
  fs_unlock(g_fs_win_watch.lock);
  if (abandoned) {  // the operation went on without them: they go on as they were
    win_watch_restart(p);
    heap_delete(p);
  }
}

// Watcher thread: the operation is done (win_op_resume).
static void win_watch_resume(WinPause* p) {
  win_watch_restart(p);
  fs_lock(g_fs_win_watch.lock);
  p->resumed = true;
  bool abandoned = p->abandoned;
  fs_wake_all(g_fs_win_watch.closed);
  fs_unlock(g_fs_win_watch.lock);
  if (abandoned) heap_delete(p);
}

static void win_watch_main() {
  for (;;) {
    DWORD bytes = 0;
    ULONG_PTR key = 0;
    OVERLAPPED* ov = nullptr;
    BOOL ok = GetQueuedCompletionStatus(g_fs_win_watch.port, &bytes, &key, &ov, INFINITE);
    if (key == kWinWatchStop) {
      Watch* w = (Watch*)ov;
      WinWatch* ww = (WinWatch*)w->os;
      ww->stop_seen = true;
      if (!ww->pending) win_watch_finish(w);
      else win_watch_close(ww);  // ends the read too: its completion (gated in tests) finishes w
      continue;
    }
    if (key == kWinWatchPause || key == kWinWatchResume) {
      if (key == kWinWatchPause) win_watch_pause((WinPause*)ov);
      else win_watch_resume((WinPause*)ov);
      continue;
    }
    if (!ov) continue;
    Watch* w = (Watch*)key;
    WinWatch* ww = (WinWatch*)w->os;
    DWORD err = ok ? ERROR_SUCCESS : GetLastError();
    fs_test_watch_gate();
    ww->pending = false;
    if (fs_load(&w->state) == kWatchStopped) {
      // Stopping: no more reads. The stop request finishes the watch if it has not come yet.
      if (ww->stop_seen) win_watch_finish(w);
      continue;
    }
    if (ww->paused) {
      // Its folder was closed for an operation, which ended the read: it opens again after that.
      if (!ww->paused_by) win_watch_reopen(w);
      continue;
    }
    if (err != ERROR_SUCCESS && err != ERROR_NOTIFY_ENUM_DIR) {
      win_watch_lost(w);
      continue;
    }
    if (err == ERROR_NOTIFY_ENUM_DIR || bytes == 0) {
      ww->has_from = false;
      watch_push(w, ChangeKind::Rescan, {});  // the buffer overflowed: changes were lost
    } else {
      win_watch_parse(w, bytes);
    }
    if (!win_watch_issue(ww)) win_watch_lost(w);
  }
}

static void watch_os_start(Watch* w) {
  if (!win_watch_init()) {
    watch_start_failed(w);
    return;
  }
  WinWatch* ww = heap_new<WinWatch>();
  ww->w = w;
  // Listed before the folder opens and the stop checked after: an operation started after the stop
  // finds ww listed, or the folder is not opened at all.
  win_watch_list(ww);
  if (fs_load(&w->state) != kWatchStopped) {
    ArenaScope scope(scratch());
    ww->dir = CreateFileW(win_path(scratch(), w->path.str()), FILE_LIST_DIRECTORY,
                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                          FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
  }
  if (ww->dir == INVALID_HANDLE_VALUE || !CreateIoCompletionPort(ww->dir, g_fs_win_watch.port, (ULONG_PTR)w, 0)) {
    win_watch_close(ww);
    heap_delete(ww);
    watch_start_failed(w);
    return;
  }
  ww->remote = win_folder_remote(ww->dir, w->path.str());  // the watcher thread reads it once w runs
  ww->subtree = w->recursive;
  ww->buf = (u8*)heap_alloc(kWinWatchBuffer);
  w->os = ww;
  // The first read before the watch counts as started: changes from here on are kept.
  if (!win_watch_issue(ww)) {
    win_watch_close(ww);
    heap_free(ww->buf);
    heap_delete(ww);
    w->os = nullptr;
    watch_start_failed(w);
    return;
  }
  if (!watch_started(w)) watch_os_stop(w);  // stopped while starting: the watcher thread undoes it
}

static void watch_os_stop(Watch* w) { PostQueuedCompletionStatus(g_fs_win_watch.port, 0, kWinWatchStop, (OVERLAPPED*)w); }

// ---------------------------------------------------------------------------------------------
// Operations on folders we have open (#384)
//
// Windows refuses to rename, move or remove a folder while something below it is open, and our
// watches and listings keep their folders open. Rename, Move, Trash and Delete pause the watches
// at or below the folders they take (the watcher thread closes their folders, and opens them
// again after the operation, where the folders went) and wait for the listings reading there to
// end, up to kOpPauseWaitNs (a slow share may hold on longer): such a listing's end, and then the
// Moved its watch kept, come before the operation's on_done. Their worker pays two uncontended
// locks when none of ours is open.

static constexpr u64 kOpPauseWaitNs = 2000000000ull;

// The bound of each wait. Tests that run it out on purpose shorten it (IW_TEST_FS_OP_WAIT_NS) and
// count the waits that ran out (IW_TEST_FS_OP_WAIT_RAN_OUT: listings, pause or resume).
static u64 win_op_wait_ns() {
#ifdef IW_TEST_FS_OP_WAIT_NS
  return IW_TEST_FS_OP_WAIT_NS(kOpPauseWaitNs);
#else
  return kOpPauseWaitNs;
#endif
}

static struct {
  FsMutex lock;
  FsCond closed;
  WinReading* head;  // the listings registered (listing_run)
  u64 seq;           // the last registration
} g_fs_win_reading;

static void win_reading_add(WinReading* r) {
  fs_lock(g_fs_win_reading.lock);
  r->seq = ++g_fs_win_reading.seq;
  r->prev = nullptr;
  r->next = g_fs_win_reading.head;
  if (r->next) r->next->prev = r;
  g_fs_win_reading.head = r;
  fs_unlock(g_fs_win_reading.lock);
}

static void win_reading_remove(WinReading* r) {
  fs_lock(g_fs_win_reading.lock);
  if (r->prev) r->prev->next = r->next;
  else g_fs_win_reading.head = r->next;
  if (r->next) r->next->prev = r->prev;
  fs_wake_all(g_fs_win_reading.closed);
  fs_unlock(g_fs_win_reading.lock);
}

static void win_reading_opened(WinReading* n, const DirReader* r, const DirectoryIdentity* known) {
  const WinDir* d = (const WinDir*)r->os;
  if (d->method == kWinListFind || d->h == INVALID_HANDLE_VALUE || win_folder_remote(d->h, n->path)) return;
  DirectoryIdentity id = known ? *known : win_handle_identity(d->h);
  if (!id.available()) return;
  fs_lock(g_fs_win_reading.lock);
  n->id = id;
  fs_unlock(g_fs_win_reading.lock);
}

// Waits on c (m locked) until woken or past deadline (time_ns); false: past it.
static bool win_wait_until(FsCond& c, FsMutex& m, u64 deadline) {
  u64 now = time_ns();
  if (now >= deadline) return false;
  u64 ms = (deadline - now + 999999) / 1000000;
  SleepConditionVariableSRW(&c.cv, &m.srw, (DWORD)min<u64>(ms, 0xFFFFFFFEull), 0);
  return true;
}

// Whether path is a folder itself, not a link to one (renaming a link moves nothing below it).
static bool win_is_folder(Str path) {
  ArenaScope scope(scratch());
  DWORD a = GetFileAttributesW(win_path(scratch(), path));
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) && !(a & FILE_ATTRIBUTE_REPARSE_POINT);
}

// Whether the item at path (not what a link leads to) opens for access, every sharing allowed.
static bool win_can_open(Str path, DWORD access) {
  ArenaScope scope(scratch());
  HANDLE h = CreateFileW(win_path(scratch(), path), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  CloseHandle(h);
  return true;
}

// Operation worker: waits, until deadline, for our listings reading p's folders or folders below
// them to close them and post their end. Past it, held names one still open, and held_in the folder
// of p it reads in or below. Below: by path, or (a junction, a subst drive) by the final path of the
// folder a listing has open, looked up by its identity from p's folder, never by the listing's path
// (it may lead elsewhere since, or to a share that hangs). Listings on shares go by path only. Waited
// for too, perhaps needlessly: a listing on the folder's volume that cannot be looked up there (FAT
// opens nothing by id), and one on a mounted copy of it (the same serial number and ids). Listings on
// local volumes end soon, and a wait moves nothing.
static void win_op_wait_listings(Op* op, const WinPause* p, u64 deadline) {
  ArenaScope scope(scratch());
  struct Reading {
    u64 seq;
    Str path;
    DirectoryIdentity id;                // available: its folder is open on a local volume
    const WinPauseFolder* in = nullptr;  // the folder of p it reads in or below
  };
  Array<Reading> all, below;
  fs_lock(g_fs_win_reading.lock);
  for (WinReading* n = g_fs_win_reading.head; n; n = n->next) all.push({n->seq, fs_copy(scratch(), n->path), n->id});
  fs_unlock(g_fs_win_reading.lock);
  for (Reading& r : all) {
    for (const WinPauseFolder& f : p->folders)
      if (!r.in && fs_inside(r.path, f.path.str())) r.in = &f;
    Str real;
    const WinPauseFolder* looked = nullptr;  // real is the listing's folder on this one's volume
    for (const WinPauseFolder& f : p->folders) {
      if (r.in || !r.id.available() || f.open == INVALID_HANDLE_VALUE || r.id.volume != f.id.VolumeSerialNumber) continue;
      if (!looked || wcscmp(looked->device, f.device) != 0) {
#ifdef IW_TEST_FS_PAUSE_LOOKUP
        IW_TEST_FS_PAUSE_LOOKUP(r.path);
#endif
        real = win_id_path(scratch(), f.open, r.id);
        looked = &f;
      }
      if (!real.len() || fs_inside(real, f.real.str())) r.in = &f;
    }
    if (r.in) below.push(r);
  }
  if (!below.len) return;
  fs_lock(g_fs_win_reading.lock);
  for (;;) {
    const Reading* open = nullptr;
    for (const Reading& r : below) {
      for (WinReading* n = g_fs_win_reading.head; n && !open; n = n->next)
        if (n->seq == r.seq) open = &r;
      if (open) break;
    }
    if (!open) break;
#ifdef IW_TEST_FS_OP_WAITS_FOR_WATCH
    IW_TEST_FS_OP_WAITS_FOR_WATCH();
#endif
    if (!win_wait_until(g_fs_win_reading.closed, g_fs_win_reading.lock, deadline)) {
      if (!op->result.held.len()) {
        op->result.held = fs_copy(op->arena, open->path);
        op->held_in = fs_copy(op->arena, open->in->path.str());
      }
#ifdef IW_TEST_FS_OP_WAIT_RAN_OUT
      IW_TEST_FS_OP_WAIT_RAN_OUT(listings);
#endif
      break;
    }
  }
  fs_unlock(g_fs_win_reading.lock);
}

static WinPause* win_op_pause(Op* op) {
  const OpOptions& o = op->opts;
  bool takes = o.kind == OpKind::Rename || o.kind == OpKind::Move || o.kind == OpKind::Trash || o.kind == OpKind::Delete;
  if (!takes || !o.sources.len || (o.kind == OpKind::Rename && o.sources.len != 1)) return nullptr;
  fs_lock(g_fs_win_watch.lock);
  bool watching = false;
  for (WinWatch* ww = g_fs_win_watch.open; ww && !watching; ww = ww->next) watching = fs_load(&ww->w->state) == kWatchRunning;
  HANDLE port = g_fs_win_watch.port;
  fs_unlock(g_fs_win_watch.lock);
  fs_lock(g_fs_win_reading.lock);
  bool reading = g_fs_win_reading.head != nullptr;
  fs_unlock(g_fs_win_reading.lock);
  if (!watching && !reading) return nullptr;
  WinPause* p = heap_new<WinPause>();
  for (Str src : o.sources) {
    src = fs_trim_end(src);
    if (o.kind == OpKind::Rename && path_name(src) == o.target) continue;  // nothing moves
    if (!win_is_folder(src)) continue;
    WinPauseFolder& f = p->folders.emplace();
    f.path.append(src);
    HANDLE h = win_open_item(src, false);
    if (h != INVALID_HANDLE_VALUE && !win_folder_remote(h, src)) {
      ArenaScope scope(scratch());
      f.has_id = win_known_id(h, &f.id);
      if (f.has_id) win_volume_device(h, f.device, IW_COUNT(f.device));
      f.real.append(win_handle_path(scratch(), h));
      if (reading && f.has_id && f.real.len()) {  // listings are looked up from it
        f.open = h;
        h = INVALID_HANDLE_VALUE;
      }
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
  if (!p->folders.len) {
    heap_delete(p);
    return nullptr;
  }
  u64 deadline = time_ns() + win_op_wait_ns();
  // The watcher thread pauses the watches meanwhile.
  bool posted = watching && PostQueuedCompletionStatus(port, 0, kWinWatchPause, (OVERLAPPED*)p);
  if (reading) win_op_wait_listings(op, p, deadline);
  for (WinPauseFolder& f : p->folders)
    if (f.open != INVALID_HANDLE_VALUE) {  // before the operation takes it
      CloseHandle(f.open);
      f.open = INVALID_HANDLE_VALUE;
    }
  bool any = false;
  if (posted) {
    fs_lock(g_fs_win_watch.lock);
    while (!p->ready && win_wait_until(g_fs_win_watch.closed, g_fs_win_watch.lock, deadline)) {
    }
    if (p->ready) {
      any = p->any;
    } else {
      // The watcher thread is busy (or held): the operation goes on, and the watcher thread frees
      // p once it gets to it. A watch below may refuse the operation: held names it.
      p->abandoned = true;
#ifdef IW_TEST_FS_OP_WAIT_RAN_OUT
      IW_TEST_FS_OP_WAIT_RAN_OUT(pause);
#endif
      for (WinWatch* ww = g_fs_win_watch.open; ww && !op->result.held.len(); ww = ww->next)
        if (fs_load(&ww->w->state) == kWatchRunning)
          for (const WinPauseFolder& f : p->folders)
            if (fs_inside(ww->w->path.str(), f.path.str())) {
              op->result.held = fs_copy(op->arena, ww->w->path.str());
              op->held_in = fs_copy(op->arena, f.path.str());
              break;
            }
      fs_unlock(g_fs_win_watch.lock);
      return nullptr;
    }
    fs_unlock(g_fs_win_watch.lock);
  }
  if (any) return p;
  heap_delete(p);  // nothing paused: the watcher thread is done with it
  return nullptr;
}

static void win_op_resume(Op* op, WinPause* p) {
  if (!p) return;
  for (WinPauseFolder& f : p->folders) {
    if (op->opts.kind == OpKind::Rename && op->result.done) f.moved_to.append(fs_trim_end(op->result.path));
    if (op->opts.kind == OpKind::Move)
      for (const OpPlaced& placed : op->placed)
        if (placed.source.len() && fs_same_path(placed.source, f.path.str())) {
          f.moved_to.append(fs_trim_end(placed.path));
          break;
        }
  }
  while (!PostQueuedCompletionStatus(g_fs_win_watch.port, 0, kWinWatchResume, (OVERLAPPED*)p)) Sleep(1);
  // on_done comes after the watches go on: a change made then is seen.
  u64 deadline = time_ns() + win_op_wait_ns();
  fs_lock(g_fs_win_watch.lock);
  while (!p->resumed && win_wait_until(g_fs_win_watch.closed, g_fs_win_watch.lock, deadline)) {
  }
  bool resumed = p->resumed;
  if (!resumed) {
    p->abandoned = true;  // the watcher thread frees it once done
#ifdef IW_TEST_FS_OP_WAIT_RAN_OUT
    IW_TEST_FS_OP_WAIT_RAN_OUT(resume);
#endif
  }
  fs_unlock(g_fs_win_watch.lock);
  if (resumed) heap_delete(p);
}

static void win_op_explain(Op* op) {
  OpResult& r = op->result;
  OpKind k = op->opts.kind;
  bool takes = k == OpKind::Rename || k == OpKind::Move || k == OpKind::Trash || k == OpKind::Delete;
  if (!takes || r.error != Error::AccessDenied || !r.error_path.len()) return;
  Str path = r.error_path;
  if (!win_is_folder(path) || !win_can_open(path, DELETE)) return;
  // Where it goes must take it too (renamed: its own parent).
  Str into;
  if (k == OpKind::Rename) {
    into = path_parent(path);
  } else if (k == OpKind::Move && !op_per_item(op->opts)) {
    into = op->opts.target;
  } else if (k == OpKind::Move) {
    for (usize i = 0; i < op->opts.sources.len && !into.len(); i++)
      if (fs_same_path(op->opts.sources[i], path)) into = path_parent(op->opts.targets[i]);
    if (!into.len()) return;
  }
  if (into.len() && !win_can_open(into, FILE_ADD_SUBDIRECTORY)) return;
  r.error = Error::OpenBelow;
}

// The waits of an operation for something open below a folder it renames to let go: the first, then
// each as long as all before it, up to the last (win_op_wait_ns in all, with the checks after them:
// op_rename_again).
static constexpr u64 kOpRefusedFirstNs = 10000000ull, kOpRefusedLastNs = 200000000ull;

static bool win_op_refused_below(Op* op, Str src, Str dst, const OsResult& r, bool* cancelled) {
  // Not in the folder where one of our listings did not let go: the operation waited for it already.
  // Its other folders wait (a move of A and B, our listing in A held: B waits for another program).
  if (r.error != Error::AccessDenied || (op->held_in.len() && fs_inside(src, op->held_in))) return false;
  // As win_op_explain: the folder itself (not a link) would go, and where it goes takes a folder.
  if (!win_is_folder(src) || !win_can_open(src, DELETE) || !win_can_open(path_parent(dst), FILE_ADD_SUBDIRECTORY)) return false;
  u64 bound = win_op_wait_ns();
  if (op->refused_ns >= bound) return false;
#ifdef IW_TEST_FS_OP_REFUSED_BELOW
  IW_TEST_FS_OP_REFUSED_BELOW(op, src);
#endif
  u64 start = time_ns();
  u64 wait = min(max(op->refused_ns, kOpRefusedFirstNs), min(kOpRefusedLastNs, bound - op->refused_ns));
#ifdef IW_TEST_FS_OP_REFUSED_WAIT_NS
  wait = IW_TEST_FS_OP_REFUSED_WAIT_NS(wait);
#endif
  u64 until = start + wait;
  fs_lock(op->lock);
  while (!fs_load(&op->cancel)) {
#ifdef IW_TEST_FS_OP_REFUSED_SLEEP
    IW_TEST_FS_OP_REFUSED_SLEEP(op);
#endif
    if (!win_wait_until(op->cond, op->lock, until)) break;
  }
  fs_unlock(op->lock);
  op->refused_ns += time_ns() - start;
  *cancelled = op_cancelled(op);
  return !*cancelled;
}

// ---------------------------------------------------------------------------------------------
// Operations

static bool os_create_dir(Str path, OsResult* res) {
  ArenaScope scope(scratch());
  if (!CreateDirectoryW(win_path(scratch(), path), nullptr)) return win_fail(res);
  return true;
}

// Replaces to with from in one step: FileRenameInfoEx with POSIX semantics (to may be open, with
// sharing for delete, by others) and read-only targets taken as they are; on the item itself, so
// a link at either end is renamed or replaced, never followed. false with ERROR_INVALID_PARAMETER
// where the system or the file system lacks it (before Windows 10 1809, FAT, some shares).
static bool win_rename_replace(const wchar_t* from, const wchar_t* to, DWORD* err) {
  HANDLE h = CreateFileW(from, DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    *err = GetLastError();
    return false;
  }
  constexpr DWORD kReplace = 0x1, kPosix = 0x2, kIgnoreReadonly = 0x40;  // FILE_RENAME_FLAG_*
  usize n = wcslen(to);
  usize size = offsetof(FILE_RENAME_INFO, FileName) + (n + 1) * sizeof(wchar_t);
  ArenaScope scope(scratch());
  FILE_RENAME_INFO* info = (FILE_RENAME_INFO*)arena_alloc_zero(scratch(), size, alignof(FILE_RENAME_INFO));
  info->Flags = kReplace | kPosix | kIgnoreReadonly;
  info->FileNameLength = (DWORD)(n * sizeof(wchar_t));
  memcpy(info->FileName, to, (n + 1) * sizeof(wchar_t));
  bool ok = SetFileInformationByHandle(h, FileRenameInfoEx, info, (DWORD)size);
  *err = ok ? ERROR_SUCCESS : GetLastError();
  CloseHandle(h);
  return ok;
}

static bool os_rename(Str from, Str to, bool replace, OsResult* res) {
  ArenaScope scope(scratch());
  wchar_t* f = win_path(scratch(), from);
  wchar_t* t = win_path(scratch(), to);
  if (!replace) {
    if (!MoveFileExW(f, t, 0)) return win_fail(res);
    return true;
  }
  DWORD err;
  if (win_rename_replace(f, t, &err)) return true;
  if (err != ERROR_INVALID_PARAMETER && err != ERROR_NOT_SUPPORTED && err != ERROR_INVALID_FUNCTION) return win_fail(res, err);
  // Without FileRenameInfoEx: MoveFileExW, which refuses a read-only target. Its attribute is
  // cleared for the rename (on the target itself, not through a link) and put back if it fails.
  if (MoveFileExW(f, t, MOVEFILE_REPLACE_EXISTING)) return true;
  err = GetLastError();
  if (err != ERROR_ACCESS_DENIED) return win_fail(res, err);
  HANDLE h = CreateFileW(t, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  FILE_BASIC_INFO bi;
  if (h == INVALID_HANDLE_VALUE || !GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof bi) ||
      !(bi.FileAttributes & FILE_ATTRIBUTE_READONLY)) {
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return win_fail(res, err);
  }
  FILE_BASIC_INFO writable = bi;
  writable.FileAttributes &= ~(DWORD)FILE_ATTRIBUTE_READONLY;
  if (!writable.FileAttributes) writable.FileAttributes = FILE_ATTRIBUTE_NORMAL;
  SetFileInformationByHandle(h, FileBasicInfo, &writable, sizeof writable);
  CloseHandle(h);
  if (MoveFileExW(f, t, MOVEFILE_REPLACE_EXISTING)) return true;
  err = GetLastError();
  h = CreateFileW(t, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                  FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    SetFileInformationByHandle(h, FileBasicInfo, &bi, sizeof bi);
    CloseHandle(h);
  }
  return win_fail(res, err);
}

static DWORD CALLBACK win_copy_progress(LARGE_INTEGER, LARGE_INTEGER done, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE,
                                        HANDLE, LPVOID ctx) {
  Op* op = (Op*)ctx;
  op_copied(op, (u64)done.QuadPart);
  return op_cancelled(op) ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

static bool os_copy_file(Op* op, Str from, Str to, OsResult* res) {
  ArenaScope scope(scratch());
  wchar_t* f = win_path(scratch(), from);
  wchar_t* t = win_path(scratch(), to);
  // Never over something (a link there would be written through); a link at from is copied as a
  // link. Cancelling deletes the partial copy, which is ours.
  DWORD flags = COPY_FILE_FAIL_IF_EXISTS | COPY_FILE_COPY_SYMLINK | COPY_FILE_ALLOW_DECRYPTED_DESTINATION;
  if (!CopyFileExW(f, t, win_copy_progress, op, nullptr, flags)) return win_fail(res);
  return true;
}

// The reparse data of a link or junction (at most 16 KB).
static DWORD win_reparse(const wchar_t* path, u8* buf, OsResult* res) {
  HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return win_fail(res), 0;
  DWORD got = 0;
  BOOL ok = DeviceIoControl(h, FSCTL_GET_REPARSE_POINT, nullptr, 0, buf, MAXIMUM_REPARSE_DATA_BUFFER_SIZE, &got, nullptr);
  DWORD err = GetLastError();
  CloseHandle(h);
  if (!ok) return win_fail(res, err), 0;
  return got;
}

// Writes reparse data onto an existing empty folder or file.
static bool win_set_reparse(const wchar_t* path, const u8* data, DWORD size, OsResult* res) {
  HANDLE h = CreateFileW(path, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT,
                         nullptr);
  if (h == INVALID_HANDLE_VALUE) return win_fail(res);
  DWORD got = 0;
  BOOL ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, (void*)data, size, nullptr, 0, &got, nullptr);
  DWORD err = GetLastError();
  CloseHandle(h);
  if (!ok) return win_fail(res, err);
  return true;
}

static bool win_reparse_stamp(const u8* data, DWORD size, u64* stamp, OsResult* res) {
  if (size < 4) {
    res->error = Error::Io;
    return false;
  }
  DWORD tag;
  memcpy(&tag, data, 4);
  if (tag == IO_REPARSE_TAG_SYMLINK) {
    if (size < 20) {
      res->error = Error::Io;
      return false;
    }
    u16 sub_off, sub_len;
    u32 flags;
    memcpy(&sub_off, data + 8, 2);
    memcpy(&sub_len, data + 10, 2);
    memcpy(&flags, data + 16, 4);
    if (20u + (u32)sub_off + (u32)sub_len > size || (sub_len % sizeof(wchar_t)) != 0) {
      res->error = Error::Io;
      return false;
    }
    // Hash SubstituteName and Flags (including SYMLINK_FLAG_RELATIVE), not PrintName:
    // Windows resolves SubstituteName + Flags while PrintName is display text only.
    u64 h = hash_combine(hash_of((u32)tag), hash_of(flags));
    *stamp = hash_combine(h, hash_bytes(data + 20 + sub_off, sub_len));
    return true;
  }
  *stamp = hash_bytes(data, size);
  return true;
}

static bool win_symlink_target(Arena& a, const u8* data, DWORD size, wchar_t** out_target, OsResult* res) {
  // The layout: tag, data length, reserved, substitute offset and length, print offset and length, flags, names.
  u16 sub_off, sub_len, print_off, print_len;
  u32 flags;
  memcpy(&sub_off, data + 8, 2);
  memcpy(&sub_len, data + 10, 2);
  memcpy(&print_off, data + 12, 2);
  memcpy(&print_len, data + 14, 2);
  memcpy(&flags, data + 16, 4);
  const u8* names = data + 20;
  bool use_sub = sub_len > 0;
  u16 off = use_sub ? sub_off : print_off, len = use_sub ? sub_len : print_len;
  if (20u + (u32)off + (u32)len > size || (len % sizeof(wchar_t)) != 0) {
    res->error = Error::Io;
    return false;
  }
  usize n = len / sizeof(wchar_t);
  wchar_t* target = arena_array<wchar_t>(a, n + 1);
  memcpy(target, names + off, len);
  target[n] = 0;
  if (use_sub && (flags & 1u) == 0 && n > 4 && wcsncmp(target, L"\\??\\", 4) == 0) {
    if (n > 8 && wcsncmp(target + 4, L"UNC\\", 4) == 0) {
      target += 6;
      target[0] = L'\\';
      target[1] = L'\\';
    } else if (n > 5 && ((target[4] >= L'A' && target[4] <= L'Z') || (target[4] >= L'a' && target[4] <= L'z')) &&
               target[5] == L':') {
      target += 4;
    } else {
      target[1] = L'\\';
    }
  }
  *out_target = target;
  return true;
}

static bool os_link_stamp(DirReader*, Str, Str path, u64* stamp, OsResult* res) {
  ArenaScope scope(scratch());
  u8* data = (u8*)arena_alloc(scratch(), MAXIMUM_REPARSE_DATA_BUFFER_SIZE, 8);
  DWORD size = win_reparse(win_path(scratch(), path), data, res);
  if (!size) return false;
  return win_reparse_stamp(data, size, stamp, res);
}

static bool os_copy_link(Str from, Str to, const Entry& e, OsResult* res, u64* stamp) {
  ArenaScope scope(scratch());
  wchar_t* f = win_path(scratch(), from);
  wchar_t* t = win_path(scratch(), to);
  u8* data = (u8*)arena_alloc(scratch(), MAXIMUM_REPARSE_DATA_BUFFER_SIZE, 8);
  DWORD size = win_reparse(f, data, res);
  if (!size) return false;
  DWORD tag;
  memcpy(&tag, data, 4);
  if (tag == IO_REPARSE_TAG_SYMLINK && size >= 20) {
    // CreateSymbolicLinkW, so developer mode (unprivileged links) is enough.
    wchar_t* target = nullptr;
    if (!win_symlink_target(scratch(), data, size, &target, res)) return false;
    DWORD link_flags = SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE | (e.is_dir() ? SYMBOLIC_LINK_FLAG_DIRECTORY : 0);
    if (!CreateSymbolicLinkW(t, target, link_flags)) return win_fail(res);
    if (stamp && !os_link_stamp(nullptr, {}, to, stamp, res)) {
      if (e.is_dir()) RemoveDirectoryW(t);
      else DeleteFileW(t);
      return false;
    }
    return true;
  }
  // Junctions (and other folder reparse points): the same data on a new empty folder.
  if (!e.is_dir()) {
    res->error = Error::Unsupported;
    return false;
  }
  if (!CreateDirectoryW(t, nullptr)) return win_fail(res);
  if (!win_set_reparse(t, data, size, res)) {
    RemoveDirectoryW(t);
    return false;
  }
  if (stamp) *stamp = hash_bytes(data, size);
  return true;
}

static FILETIME win_filetime(i64 unix_ns) {
  u64 ft = unix_ns ? (u64)(unix_ns / 100 + 116444736000000000ll) : 0;
  return {(DWORD)ft, (DWORD)(ft >> 32)};
}

static void os_copy_dir_times(Str to, const Entry& e) {
  ArenaScope scope(scratch());
  wchar_t* t = win_path(scratch(), to);
  HANDLE h = CreateFileW(t, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  FILETIME c = win_filetime(e.created), a = win_filetime(e.accessed), m = win_filetime(e.modified);
  SetFileTime(h, e.created ? &c : nullptr, e.accessed ? &a : nullptr, e.modified ? &m : nullptr);
  CloseHandle(h);
  if (e.flags & (EntryHidden | EntrySystem)) {
    DWORD attrs = GetFileAttributesW(t);
    if (attrs != INVALID_FILE_ATTRIBUTES)
      SetFileAttributesW(t, attrs | ((e.flags & EntryHidden) ? FILE_ATTRIBUTE_HIDDEN : 0) | ((e.flags & EntrySystem) ? FILE_ATTRIBUTE_SYSTEM : 0));
  }
}

// Deletes the item h has open (DELETE access). POSIX semantics: the name goes now even if someone
// has the file open; read-only files too.
static bool win_delete_open(HANDLE h, u32 flags, OsResult* res) {
  FILE_DISPOSITION_INFO_EX ex = {FILE_DISPOSITION_FLAG_DELETE | FILE_DISPOSITION_FLAG_POSIX_SEMANTICS |
                                 FILE_DISPOSITION_FLAG_IGNORE_READONLY_ATTRIBUTE};
  bool ok = SetFileInformationByHandle(h, FileDispositionInfoEx, &ex, sizeof ex);
  DWORD err = ok ? ERROR_SUCCESS : GetLastError();
  if (!ok && (err == ERROR_INVALID_PARAMETER || err == ERROR_NOT_SUPPORTED || err == ERROR_INVALID_FUNCTION)) {
    // Older systems and file systems without POSIX deletion (FAT): clear read-only, then delete.
    if (flags & EntryReadonly) {
      FILE_BASIC_INFO bi;
      if (GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof bi)) {
        bi.FileAttributes &= ~(DWORD)FILE_ATTRIBUTE_READONLY;
        if (!bi.FileAttributes) bi.FileAttributes = FILE_ATTRIBUTE_NORMAL;
        SetFileInformationByHandle(h, FileBasicInfo, &bi, sizeof bi);
      }
    }
    FILE_DISPOSITION_INFO d = {TRUE};
    ok = SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d);
    err = ok ? ERROR_SUCCESS : GetLastError();
  }
  if (!ok) return win_fail(res, err);
  return true;
}

static bool os_remove(Str path, const Entry& e, OsResult* res) {
  ArenaScope scope(scratch());
  wchar_t* w = win_path(scratch(), path);
  HANDLE h = CreateFileW(w, DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return win_fail(res);
  bool ok = win_delete_open(h, e.flags, res);
  CloseHandle(h);
  return ok;
}

// The entry of the item h has open, from the item itself: NTFS updates a folder's entry for a file
// (its size and times as listings show them) only when the last handle that wrote to it closes.
static bool win_open_entry(HANDLE h, Entry* e) {
  FILE_BASIC_INFO bi;
  FILE_STANDARD_INFO si;
  FILE_ATTRIBUTE_TAG_INFO ti;
  FILE_ID_INFO id;
  if (!GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof bi) || !GetFileInformationByHandleEx(h, FileStandardInfo, &si, sizeof si))
    return false;
  if (!GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof ti)) ti.ReparseTag = 0;
  *e = Entry{};
  e->flags = win_flags(bi.FileAttributes, (bi.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ? ti.ReparseTag : 0);
  e->size = (bi.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 0 : (u64)si.EndOfFile.QuadPart;
  e->modified = win_time(bi.LastWriteTime.QuadPart);
  e->created = win_time(bi.CreationTime.QuadPart);
  e->accessed = win_time(bi.LastAccessTime.QuadPart);
  if (win_file_id(h, &id)) memcpy(&e->id, id.FileId.Identifier, sizeof e->id);  // as listings have it (win_entry_extd)
  return true;
}

// Opened without sharing writes: a process that has the file open for writing (appending since the
// copy, with its folder's entry unchanged until it closes) fails the open (Busy), and none can open
// it for writing until it is gone. Size, time and id come from the file itself, and the delete goes
// through the same handle.
static bool os_remove_unchanged(DirReader*, Str, Str path, const Entry& was, const Entry&, OsResult* res) {
  ArenaScope scope(scratch());
  HANDLE h = CreateFileW(win_path(scratch(), path), DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return win_fail(res);
  Entry now;
  bool ok = win_open_entry(h, &now);
  if (!ok) {
    win_fail(res);
  } else if (!fs_unchanged(was, now)) {
    ok = false;
    res->error = Error::Busy;
    res->code = 0;
  } else {
    ok = win_delete_open(h, now.flags, res);
  }
  CloseHandle(h);
  return ok;
}

static u64 os_file_id(Str path) {
  HANDLE h = win_open_item(path, false);
  if (h == INVALID_HANDLE_VALUE) return 0;
  FILE_ID_INFO id;
  u64 r = 0;
  if (win_file_id(h, &id)) memcpy(&r, id.FileId.Identifier, sizeof r);
  CloseHandle(h);
  return r;
}

// Removes the name at path (a link of a file with others, read-only or not).
static void win_remove_name(const wchar_t* path) {
  HANDLE h = CreateFileW(path, DELETE | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                         nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  OsResult gone;
  win_delete_open(h, EntryReadonly, &gone);
  CloseHandle(h);
}

// GetKernelObjectSecurity, from advapi32 on first use (nothing at startup).
using WinGetSecurity = BOOL(WINAPI*)(HANDLE, SECURITY_INFORMATION, PSECURITY_DESCRIPTOR, DWORD, LPDWORD);
static WinGetSecurity win_get_security() {
  static WinGetSecurity fn;
  static bool tried;
  if (!fs_load(&tried)) {
    WinGetSecurity f = nullptr;
    win_sym(LoadLibraryW(L"advapi32.dll"), "GetKernelObjectSecurity", &f);
    fs_store(&fn, f);
    fs_store(&tried, true);
  }
  return fs_load(&fn);
}

// The DACL of the item h has open, as the system stores it (a self-relative security descriptor
// of the DACL alone); 0 when it cannot be read or does not fit.
static DWORD win_dacl_of(HANDLE h, u8* buf, DWORD cap) {
  auto get = win_get_security();
  DWORD need = 0;
  if (!get || !get(h, DACL_SECURITY_INFORMATION, (PSECURITY_DESCRIPTOR)buf, cap, &need)) return 0;
  return need && need <= cap ? need : 0;
}

// Whether the file h has open (attributes attrs) carries what only ReplaceFileW gives a copy: a
// DACL other than the one the copy at tmp got from their folder (stored entries carry no
// "inherited" mark for files made with CreateFileW, so they are compared whole), alternate data
// streams, an object id, compression or encryption. Attributes and the creation time a copy can
// simply take (win_take_basic).
static bool win_needs_merge(HANDLE h, DWORD attrs, const wchar_t* tmp) {
  if (attrs & (FILE_ATTRIBUTE_COMPRESSED | FILE_ATTRIBUTE_ENCRYPTED)) return true;
  alignas(8) u8 buf[1024];
  if (GetFileInformationByHandleEx(h, FileStreamInfo, buf, sizeof buf)) {
    const FILE_STREAM_INFO* s = (const FILE_STREAM_INFO*)buf;
    if (s->NextEntryOffset || s->StreamNameLength != 14 || memcmp(s->StreamName, L"::$DATA", 14) != 0) return true;
  } else if (GetLastError() == ERROR_MORE_DATA) {
    return true;
  }
  FILE_OBJECTID_BUFFER oid;
  DWORD got = 0;
  if (DeviceIoControl(h, FSCTL_GET_OBJECT_ID, nullptr, 0, &oid, sizeof oid, &got, nullptr)) return true;
  DWORD n = win_dacl_of(h, buf, sizeof buf);
  if (!n) return true;
  HANDLE th = CreateFileW(tmp, READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                          FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (th == INVALID_HANDLE_VALUE) return true;
  alignas(8) u8 mine[1024];
  DWORD m = win_dacl_of(th, mine, sizeof mine);
  CloseHandle(th);
  return m != n || memcmp(buf, mine, n) != 0;
}

// What the copy never takes from the file it replaces: a reparse point and sparseness (their own
// controls set them, and a file system may refuse the whole call over them), and the state of a
// placeholder (offline, recalls: the copy's data is all here). A pin (always keep on this device,
// or free up space) is the user's choice and stays.
static constexpr DWORD kWinNotTaken = FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_OFFLINE |
                                      FILE_ATTRIBUTE_RECALL_ON_OPEN | FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS;

// The copy at path takes the target's attributes (but kWinNotTaken) and creation time (its own write
// times stay).
static void win_take_basic(const wchar_t* path, const FILE_BASIC_INFO& target) {
  HANDLE h = CreateFileW(path, FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  FILE_BASIC_INFO bi;
  if (GetFileInformationByHandleEx(h, FileBasicInfo, &bi, sizeof bi)) {
    bi.CreationTime = target.CreationTime;
    DWORD attrs = target.FileAttributes & ~kWinNotTaken;
    bi.FileAttributes = attrs ? attrs : FILE_ATTRIBUTE_NORMAL;
    SetFileInformationByHandle(h, FileBasicInfo, &bi, sizeof bi);
  }
  CloseHandle(h);
}

// Whether os_replace_copy puts the copy in the place of the item h has open (attributes attrs) as it
// is, keeping nothing of it: a folder, a link (as win_flags tells them), and unless links_only any
// other reparse point.
static bool win_replaced_as_is(HANDLE h, DWORD attrs, bool links_only) {
  if (attrs & FILE_ATTRIBUTE_DIRECTORY) return true;
  if (!(attrs & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
  FILE_ATTRIBUTE_TAG_INFO ti;
  if (!links_only || !GetFileInformationByHandleEx(h, FileAttributeTagInfo, &ti, sizeof ti)) return true;
  return win_flags(attrs, ti.ReparseTag) & (EntryLink | EntryJunction);
}

// What dst carries beyond its data: attributes and the creation time the copy takes before the
// plain swap (op_replace). A DACL other than the copy's, streams or an object id only
// ReplaceFileW carries over (win_needs_merge), but dst is missing while it renames (polled during
// replaces: missing a quarter of the time), and it costs about 10 ms against 1.3 ms. So it replaces
// a temporary hard link of dst, and the merged copy takes dst's place in one rename (never
// missing: polled 0 times in 600k). dst stays open meanwhile, deleting shared: nobody can open it
// denying deletion and strand the link. ReplaceFileW refuses read-only files and cannot merge into
// one: dst and the copy lose the attribute for the swap, and the copy gets it back from dst. Where
// it cannot go that way (no hard links on the volume, ReplaceFileW failing), the plain swap follows.
// A link at dst is replaced as it is (nothing of it is kept), and so is any other reparse point
// unless links_only (a save): there a cloud placeholder or a deduplicated file is a file like any.
// On either swap the copy takes neither a reparse point nor a placeholder's state (kWinNotTaken),
// but it keeps a pin.
static bool os_replace_copy(Str tmp, Str dst, bool links_only, OsResult* r) {
  ArenaScope scope(scratch());
  wchar_t* d = win_path(scratch(), dst);
  wchar_t* t = win_path(scratch(), tmp);
  HANDLE hold = CreateFileW(d, DELETE | READ_CONTROL | FILE_READ_ATTRIBUTES | FILE_WRITE_ATTRIBUTES,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (hold == INVALID_HANDLE_VALUE) return op_replace(tmp, dst, r);  // gone, or held without delete sharing (Busy)
  FILE_BASIC_INFO bi;
  if (!GetFileInformationByHandleEx(hold, FileBasicInfo, &bi, sizeof bi) || win_replaced_as_is(hold, bi.FileAttributes, links_only)) {
    CloseHandle(hold);
    return op_replace(tmp, dst, r);
  }
  if (!win_needs_merge(hold, bi.FileAttributes, t)) {
    CloseHandle(hold);
    win_take_basic(t, bi);
    return op_replace(tmp, dst, r);
  }
  Str lnk;
  wchar_t* l = nullptr;
  for (u32 attempt = 0; attempt < 8 && !l; attempt++) {
    lnk = op_temp_path(path_parent(dst));
    wchar_t* w = win_path(scratch(), lnk);
    if (CreateHardLinkW(w, d, nullptr)) l = w;
    else if (GetLastError() != ERROR_ALREADY_EXISTS) break;
  }
  if (!l) {
    CloseHandle(hold);
    win_take_basic(t, bi);
    return op_replace(tmp, dst, r);
  }
  bool readonly = bi.FileAttributes & FILE_ATTRIBUTE_READONLY;
  if (readonly) {
    FILE_BASIC_INFO writable = bi;
    writable.FileAttributes &= ~(DWORD)FILE_ATTRIBUTE_READONLY;
    if (!writable.FileAttributes) writable.FileAttributes = FILE_ATTRIBUTE_NORMAL;
    SetFileInformationByHandle(hold, FileBasicInfo, &writable, sizeof writable);
  }
  DWORD tattrs = GetFileAttributesW(t);
  if (tattrs != INVALID_FILE_ATTRIBUTES && (tattrs & FILE_ATTRIBUTE_READONLY)) SetFileAttributesW(t, tattrs & ~(DWORD)FILE_ATTRIBUTE_READONLY);
  if (!ReplaceFileW(l, t, nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS | REPLACEFILE_IGNORE_ACL_ERRORS, nullptr, nullptr)) {
    win_remove_name(l);
    if (readonly) SetFileInformationByHandle(hold, FileBasicInfo, &bi, sizeof bi);
    CloseHandle(hold);
    win_take_basic(t, bi);
    return op_replace(tmp, dst, r);
  }
  DWORD la = GetFileAttributesW(l);
  if (la != INVALID_FILE_ATTRIBUTES) {
    DWORD want = (la & ~kWinNotTaken) | (readonly ? FILE_ATTRIBUTE_READONLY : 0);
    if (want != la) SetFileAttributesW(l, want ? want : FILE_ATTRIBUTE_NORMAL);
  }
  bool ok = os_rename(lnk, dst, true, r);
  if (!ok) win_remove_name(l);  // the merged copy; dst as it was
  if (readonly) {
    // Replaced, the old file may live on under other hard links: read-only again there too.
    FILE_BASIC_INFO attrs = {};
    attrs.FileAttributes = bi.FileAttributes;
    SetFileInformationByHandle(hold, FileBasicInfo, &attrs, sizeof attrs);
  }
  CloseHandle(hold);
  return ok;
}

// The recycle bin through IFileOperation. Each item's new location comes back in PostDeleteItem.
// An item the recycle bin cannot take (a volume without one, too big for it) has no
// TSF_DELETE_RECYCLE_IF_POSSIBLE in PreDeleteItem: answering E_ABORT keeps it, where the shell would
// otherwise delete it for good without a word (FOF_NOCONFIRMATION). It fails with Unsupported; the
// abort cancels the rest of that batch, which goes again without it.
static constexpr DWORD kWinRecycleIfPossible = 0x80;  // TSF_DELETE_RECYCLE_IF_POSSIBLE

enum : u8 { kWinTrashPending, kWinTrashDone, kWinTrashFailed };

struct WinTrashSink final : IFileOperationProgressSink {
  Op* op = nullptr;
  Slice<const Str> sources;  // long-path forms, as the shell reports them
  u8* state = nullptr;       // kWinTrash* per source
  u32 next = 0;              // the source the next top-level result belongs to, when paths do not tell

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IFileOperationProgressSink)) {
      *out = static_cast<IFileOperationProgressSink*>(this);
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return 2; }  // lives on the stack of the operation
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE StartOperations() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE FinishOperations(HRESULT) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PreRenameItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PostRenameItem(DWORD, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PreMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PostMoveItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PreCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PostCopyItem(DWORD, IShellItem*, IShellItem*, LPCWSTR, HRESULT, IShellItem*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PreDeleteItem(DWORD flags, IShellItem* item) override {
    if (op_cancelled(op)) return E_ABORT;
    if (flags & kWinRecycleIfPossible) return S_OK;
    ArenaScope scope(scratch());
    u32 i = index_of(item_path(item), false);
    if (i < sources.len && state[i] == kWinTrashPending) {
      state[i] = kWinTrashFailed;
      op_failed(op, Error::Unsupported, op->opts.sources[i]);
    }
    return E_ABORT;
  }
  HRESULT STDMETHODCALLTYPE PostDeleteItem(DWORD, IShellItem* item, HRESULT hr, IShellItem* created) override {
    ArenaScope scope(scratch());
    u32 i = index_of(item_path(item), true);
    if (i >= sources.len || state[i] != kWinTrashPending) return S_OK;
    next = i + 1;
    if (SUCCEEDED(hr)) {
      state[i] = kWinTrashDone;
      op_trashed(op, i, created ? item_path(created) : Str());
      op->result.done++;
      op_advance(op, 1, 0);
    } else if (hr != E_ABORT && hr != COPYENGINE_E_USER_CANCELLED) {  // aborted: it goes again (or was refused)
      state[i] = kWinTrashFailed;
      OsResult r;
      r.error = hr == HRESULT_FROM_WIN32(ERROR_ACCESS_DENIED) ? Error::AccessDenied
                : hr == HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION) ? Error::Busy
                                                                    : Error::Io;
      r.code = (u32)hr;
      op_failed(op, r, op->opts.sources[i]);
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE PreNewItem(DWORD, IShellItem*, LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PostNewItem(DWORD, IShellItem*, LPCWSTR, LPCWSTR, DWORD, HRESULT, IShellItem*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE UpdateProgress(UINT, UINT) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE ResetTimer() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE PauseTimer() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE ResumeTimer() override { return S_OK; }

  // The source an item is: by path; else (by_order) the next one still pending, since the shell
  // works through them in order. Items inside a source folder are not sources.
  u32 index_of(Str path, bool by_order) {
    for (u32 i = 0; i < sources.len; i++)
      if (sources[i].len() && fs_same_path(sources[i], path)) return i;
    for (u32 i = 0; i < sources.len; i++)
      if (sources[i].len() && fs_inside(path, sources[i])) return (u32)sources.len;
    if (!by_order) return (u32)sources.len;
    for (u32 i = next; i < sources.len; i++)
      if (state[i] == kWinTrashPending) return i;
    return (u32)sources.len;
  }

  static Str item_path(IShellItem* item) {
    PWSTR p = nullptr;
    if (!item || FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &p)) || !p) return {};
    Str s = win_utf8(scratch(), p, wcslen(p));
    g_fs_win_api.CoTaskMemFree(p);
    return s;
  }
};

// The plain Win32 form of a path (the shell does not take \\?\ paths), long names for 8.3 ones.
static wchar_t* win_shell_path(Arena& a, Str path) {
  wchar_t* w = win_path(a, path);
  wchar_t* plain = w;
  if (wcsncmp(w, L"\\\\?\\UNC\\", 8) == 0) {
    plain = w + 6;
    plain[0] = L'\\';
  } else if (wcsncmp(w, L"\\\\?\\", 4) == 0) {
    plain = w + 4;
  }
  DWORD n = GetLongPathNameW(plain, nullptr, 0);
  if (!n) return plain;
  wchar_t* full = arena_array<wchar_t>(a, n);
  DWORD got = GetLongPathNameW(plain, full, n);
  return got && got < n ? full : plain;
}

static void os_trash(Op* op) {
  Slice<const Str> sources = op->opts.sources;
  OsResult fail;
  fail.error = Error::Unsupported;
  if (!win_api()) {
    for (Str s : sources) op_failed(op, fail, s);
    return;
  }
  HRESULT co = g_fs_win_api.CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  ArenaScope scope(scratch());
  Str* longs = arena_array<Str>(scratch(), sources.len);
  wchar_t** wides = arena_array<wchar_t*>(scratch(), sources.len);
  u8* state = arena_array<u8>(scratch(), sources.len);
  for (usize i = 0; i < sources.len; i++) {
    wides[i] = win_shell_path(scratch(), sources[i]);
    longs[i] = win_utf8(scratch(), wides[i], wcslen(wides[i]));
    state[i] = kWinTrashPending;
  }
  // A batch per round: a refused item aborts what follows it, which goes again in the next.
  for (u32 round = 0; round <= sources.len && !op_cancelled(op); round++) {
    IFileOperation* fo = nullptr;
    HRESULT hr = g_fs_win_api.CoCreateInstance(__uuidof(FileOperation), nullptr, CLSCTX_ALL, __uuidof(IFileOperation), (void**)&fo);
    if (FAILED(hr)) {
      fail.code = (u32)hr;
      for (usize i = 0; i < sources.len; i++)
        if (state[i] == kWinTrashPending) {
          state[i] = kWinTrashFailed;
          op_failed(op, fail, sources[i]);
        }
      break;
    }
    WinTrashSink sink;
    sink.op = op;
    sink.sources = {longs, sources.len};
    sink.state = state;
    fo->SetOperationFlags(FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOFX_RECYCLEONDELETE);
    DWORD cookie = 0;
    fo->Advise(&sink, &cookie);
    u32 queued = 0;
    for (usize i = 0; i < sources.len; i++) {
      if (state[i] != kWinTrashPending) continue;
      IShellItem* item = nullptr;
      HRESULT ih = g_fs_win_api.SHCreateItemFromParsingName(wides[i], nullptr, __uuidof(IShellItem), (void**)&item);
      if (SUCCEEDED(ih)) ih = fo->DeleteItem(item, nullptr);
      if (item) item->Release();
      if (FAILED(ih)) {
        OsResult r;
        r.error = ih == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || ih == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND) ? Error::NotFound : Error::Io;
        r.code = (u32)ih;
        state[i] = kWinTrashFailed;
        op_failed(op, r, sources[i]);
      } else {
        queued++;
      }
    }
    if (queued) fo->PerformOperations();
    fo->Unadvise(cookie);
    fo->Release();
    bool pending = false;
    for (usize i = 0; i < sources.len; i++) pending |= state[i] == kWinTrashPending;
    if (!queued || !pending) break;
  }
  if (!op_cancelled(op))
    for (usize i = 0; i < sources.len; i++)
      if (state[i] == kWinTrashPending) op_failed(op, Error::Io, sources[i]);  // the shell never said
  if (SUCCEEDED(co)) g_fs_win_api.CoUninitialize();
}
static bool os_restore(Str trashed, Str original, bool replace, OsResult* res) {
  ArenaScope scope(scratch());
  // The folder it came from may be gone: make it again.
  Str parent = path_parent(original);
  if (parent.len()) {
    Entry pe;
    OsResult pr;
    if (!os_stat(scratch(), parent, &pe, &pr)) {
      Str dirs[64];
      u32 n = 0;
      for (Str p = parent; p.len() && n < IW_COUNT(dirs); p = path_parent(p)) {
        if (os_stat(scratch(), p, &pe, &pr)) break;
        dirs[n++] = p;
      }
      while (n) os_create_dir(dirs[--n], &pr);
    }
  }
  wchar_t* f = win_path(scratch(), trashed);
  wchar_t* t = win_path(scratch(), original);
  // A rename, the recycle bin being on the item's volume. Copying is allowed only where nothing is
  // replaced (MoveFileEx would copy over the existing item before the original is safe).
  if (!os_rename(trashed, original, replace, res)) {
    if (replace || !res->cross_device) return false;
    if (!MoveFileExW(f, t, MOVEFILE_COPY_ALLOWED)) return win_fail(res);
    *res = {};
  }
  // The recycle bin keeps "$I..." next to each "$R..." item (its original path and date).
  Str name = path_name(trashed);
  if (name.len() > 2 && name[0] == '$' && name[1] == 'R') {
    String info;
    info.append(path_parent(trashed));
    info.append('\\');
    info.append("$I");
    info.append(sub(name, 2));
    DeleteFileW(win_path(scratch(), info.str()));
  }
  return true;
}

// ---------------------------------------------------------------------------------------------
// Volumes, places and type names

static Slice<const Volume> os_volumes(Arena& a) {
  DWORD mask = GetLogicalDrives();
  Volume* out = arena_array<Volume>(a, 26);
  usize n = 0;
  wchar_t windir[MAX_PATH];
  UINT wl = GetWindowsDirectoryW(windir, MAX_PATH);
  wchar_t system = wl ? (wchar_t)(windir[0] & ~0x20) : 0;
  DWORD old_mode = 0;
  SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &old_mode);  // no "insert a disk" boxes
  for (int i = 0; i < 26; i++) {
    if (!(mask & (1u << i))) continue;
    wchar_t root[4] = {(wchar_t)(L'A' + i), L':', L'\\', 0};
    UINT type = GetDriveTypeW(root);
    if (type == DRIVE_NO_ROOT_DIR || type == DRIVE_UNKNOWN) continue;
    Volume& v = out[n++];
    v = Volume{};
    char p[4] = {(char)('A' + i), ':', '\\', 0};
    v.path = fs_copy(a, Str(p, 3));
    v.kind = type == DRIVE_FIXED       ? VolumeKind::Fixed
             : type == DRIVE_REMOVABLE ? VolumeKind::Removable
             : type == DRIVE_REMOTE    ? VolumeKind::Network
             : type == DRIVE_CDROM     ? VolumeKind::Optical
             : type == DRIVE_RAMDISK   ? VolumeKind::Ram
                                       : VolumeKind::Unknown;
    if (root[0] == system) v.flags |= VolumeSystem;
    wchar_t label[MAX_PATH + 1] = {}, fsname[MAX_PATH + 1] = {};
    DWORD serial = 0, maxlen = 0, fsflags = 0;
    if (GetVolumeInformationW(root, label, MAX_PATH + 1, &serial, &maxlen, &fsflags, fsname, MAX_PATH + 1)) {
      v.flags |= VolumeReady;
      v.label = win_utf8(a, label, wcslen(label));
      v.fs = win_utf8(a, fsname, wcslen(fsname));
      if (fsflags & FILE_READ_ONLY_VOLUME) v.flags |= VolumeReadonly;
    }
    ULARGE_INTEGER avail, total, free;
    if (GetDiskFreeSpaceExW(root, &avail, &total, &free)) {
      v.total = total.QuadPart;
      v.free = free.QuadPart;
      v.available = avail.QuadPart;
    }
    if (type == DRIVE_REMOTE) {
      wchar_t remote[MAX_PATH * 2];
      DWORD len = (DWORD)IW_COUNT(remote);
      wchar_t drive[3] = {root[0], L':', 0};
      // mpr.dll only for network drives, loaded the first time one shows up.
      static DWORD(WINAPI * get_connection)(LPCWSTR, LPWSTR, LPDWORD) = nullptr;
      static bool tried = false;
      if (!tried) {
        tried = true;
        win_sym(LoadLibraryW(L"mpr.dll"), "WNetGetConnectionW", &get_connection);
      }
      if (get_connection && get_connection(drive, remote, &len) == NO_ERROR) v.device = win_utf8(a, remote, wcslen(remote));
    }
  }
  SetThreadErrorMode(old_mode, nullptr);
  return {out, n};
}

// Volume notifications: a hidden top-level window on its own thread (volume WM_DEVICECHANGE goes to
// top-level windows only), registered for volume interfaces too, with a timer for drive letters no
// device stands behind (subst, net use).
enum : u32 { kWinVolumesPaused, kWinVolumesStarting, kWinVolumesReady, kWinVolumesFailed, kWinVolumesShutdown };
static struct {
  FsMutex lock;
  Thread* thread;
  HANDLE wake;   // protected with thread, state and generation; worker borrows a copy until join
  u32 state;
  u64 generation;
  HWND hwnd;     // atomic: current notification window (tests send it messages)
  DWORD drives;  // atomic: the thread's last GetLogicalDrives
} g_win_volumes;

struct WinVolumeLock {
  WinVolumeLock() { fs_lock(g_win_volumes.lock); }
  ~WinVolumeLock() { fs_unlock(g_win_volumes.lock); }
};

#ifdef IW_TEST_FS_VOLUME_WATCH
static void (*win_test_shutdown_published)();
static DWORD (WINAPI *win_volume_mask)() = GetLogicalDrives;
static decltype(&SetTimer) win_volume_timer = SetTimer;
static decltype(&RegisterDeviceNotificationW) win_volume_notify = RegisterDeviceNotificationW;
#else
static IW_INLINE DWORD win_volume_mask() { return GetLogicalDrives(); }
static IW_INLINE UINT_PTR win_volume_timer(HWND h, UINT_PTR id, UINT ms, TIMERPROC proc) { return SetTimer(h, id, ms, proc); }
static IW_INLINE HDEVNOTIFY win_volume_notify(HANDLE h, void* filter, DWORD flags) { return RegisterDeviceNotificationW(h, filter, flags); }
#endif

static LRESULT CALLBACK win_volumes_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_DEVICECHANGE) {
    if ((wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEREMOVECOMPLETE) && lp) {
      DWORD type = ((const DEV_BROADCAST_HDR*)lp)->dbch_devicetype;
      if (type == DBT_DEVTYP_VOLUME || type == DBT_DEVTYP_DEVICEINTERFACE) volumes_changed();
    }
    return TRUE;
  }
  if (msg == WM_TIMER) {
    DWORD now = win_volume_mask();
    if (now != fs_load(&g_win_volumes.drives)) {
      fs_store(&g_win_volumes.drives, now);
      volumes_changed();
    }
    return 0;
  }
  return DefWindowProcW(h, msg, wp, lp);
}

static bool win_complete_volume_start(u64 generation, u32 state) {
  WinVolumeLock lock;
  if (g_win_volumes.generation != generation || g_win_volumes.state != kWinVolumesStarting) return false;
  fs_store(&g_win_volumes.state, state);
  return true;
}

static void win_volume_worker(HANDLE wake) {
  WNDCLASSW wc = {};
  wc.lpfnWndProc = win_volumes_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"iw.fs.volumes";
  ATOM cls = 0;
  HWND h = nullptr;
  HDEVNOTIFY notify = nullptr;
  auto close_window = [&] {
    if (notify) UnregisterDeviceNotification(notify);
    if (h) DestroyWindow(h);  // also removes its timer
    notify = nullptr;
    h = nullptr;
    fs_store(&g_win_volumes.hwnd, HWND{});
  };
  for (;;) {
    DWORD result = MsgWaitForMultipleObjectsEx(1, &wake, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    if (result == WAIT_OBJECT_0) {
      u32 state;
      u64 generation;
      {
        WinVolumeLock lock;
        state = g_win_volumes.state;
        generation = g_win_volumes.generation;
      }
      if (state == kWinVolumesShutdown) break;
      if (state == kWinVolumesStarting) {
        if (!h) {
          if (!cls) cls = RegisterClassW(&wc);
          if (cls) h = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, nullptr);
          if (h) {
            DEV_BROADCAST_DEVICEINTERFACE_W filter = {};
            filter.dbcc_size = sizeof filter;
            filter.dbcc_devicetype = DBT_DEVTYP_DEVICEINTERFACE;
            filter.dbcc_classguid = {0x53f5630d, 0xb6bf, 0x11d0, {0x94, 0xf2, 0x00, 0xa0, 0xc9, 0x1e, 0xfb, 0x8b}};  // GUID_DEVINTERFACE_VOLUME
            notify = win_volume_notify(h, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
          }
          if (!notify || !win_volume_timer(h, 1, 1000, nullptr)) {
            close_window();
            win_complete_volume_start(generation, kWinVolumesFailed);
            continue;
          }
          fs_store(&g_win_volumes.drives, win_volume_mask());
          fs_store(&g_win_volumes.hwnd, h);
        }
        // A mapping between subscribe and registration is already in the new baseline.
        // Refresh even if a quick pause/start reused the old window.
        if (win_complete_volume_start(generation, kWinVolumesReady)) volumes_changed();
      } else if (state == kWinVolumesPaused) {
        close_window();
      }
    } else if (result == WAIT_OBJECT_0 + 1) {
      MSG m;
      if (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
        DispatchMessageW(&m);
      }
    } else IW_CHECK(false && "volume watch wait failed");
  }
  close_window();
  if (cls) UnregisterClassW(wc.lpszClassName, wc.hInstance);
}

// Caller holds the lifecycle lock, including the wake against concurrent handle detachment.
static void win_volume_state(u32 state) {
  fs_store(&g_win_volumes.state, state);
  SetEvent(g_win_volumes.wake);
}

static void win_pause_volume_watch() {
  WinVolumeLock lock;
  if (g_win_volumes.thread) win_volume_state(kWinVolumesPaused);
}

static void win_stop_volume_worker() {
  Thread* thread;
  HANDLE wake;
  {
    WinVolumeLock lock;
    fs_store(&g_win_volumes.state, u32(kWinVolumesShutdown));
#ifdef IW_TEST_FS_VOLUME_WATCH
    if (win_test_shutdown_published) win_test_shutdown_published();
#endif
    thread = g_win_volumes.thread;
    wake = g_win_volumes.wake;
    g_win_volumes.thread = nullptr;
    g_win_volumes.wake = nullptr;
    if (thread) SetEvent(wake);
  }
  if (thread) {
    thread_join(thread);
    CloseHandle(wake);
  }
}

static bool os_watch_volumes() {
  // The CRT may run exit callbacks on another thread. Never take its exit-table lock under ours.
  static bool cleanup_registered;  // only the UI thread subscribes
  if (!cleanup_registered) {
    if (atexit(win_stop_volume_worker) != 0) return false;
    cleanup_registered = true;
  }
  WinVolumeLock lock;
  u32 state = g_win_volumes.state;
  if (state == kWinVolumesShutdown) return false;
  if (state == kWinVolumesReady || state == kWinVolumesStarting) return true;
  if (!g_win_volumes.thread) {
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wake) return false;
    g_win_volumes.wake = wake;
    g_win_volumes.thread = thread_start([wake] { win_volume_worker(wake); }, "fs volumes");
  }
  ++g_win_volumes.generation;
  win_volume_state(kWinVolumesStarting);
  return true;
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
  if (!win_api()) return {};
  REFKNOWNFOLDERID id = k == PlaceKind::Pictures ? FOLDERID_Pictures : k == PlaceKind::Music ? FOLDERID_Music : FOLDERID_Videos;
  PWSTR p = nullptr;
  Str r;
  if (SUCCEEDED(g_fs_win_api.SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &p)) && p) r = win_utf8(a, p, wcslen(p));
  if (p) g_fs_win_api.CoTaskMemFree(p);
  return r;
}

// The registry's name for the type of ext ("Text Document"), empty when none is registered.
static Str os_type_name(Arena& a, Str ext) {
  if (!win_api() || !g_fs_win_api.AssocQueryStringW) return {};
  wchar_t dotted[64];
  dotted[0] = L'.';
  usize n = 1 + win_to_utf16(ext.ptr, min<usize>(ext.len(), 60), dotted + 1);
  dotted[n] = 0;
  wchar_t name[256];
  DWORD len = (DWORD)IW_COUNT(name);
  constexpr DWORD kIgnoreUnknown = 0x400;  // ASSOCF_INIT_IGNOREUNKNOWN: fail instead of "XYZ File"
  constexpr int kFriendlyDocName = 3;      // ASSOCSTR_FRIENDLYDOCNAME
  if (FAILED(g_fs_win_api.AssocQueryStringW(kIgnoreUnknown, kFriendlyDocName, dotted, nullptr, name, &len)) || len <= 1) return {};
  return win_utf8(a, name, wcslen(name));
}

// ---------------------------------------------------------------------------------------------
// Whole files (save_file, read_file)

// All of data from the handle's position: ERROR_SUCCESS, or the error that stopped it (a write
// that takes nothing counts as a full disk).
static DWORD win_write_all(HANDLE h, Slice<const u8> data) {
  for (usize at = 0; at < data.len;) {
    DWORD put = 0, n = (DWORD)min<usize>(data.len - at, 1u << 30);
    if (!WriteFile(h, data.data + at, n, &put, nullptr)) return GetLastError();
    if (!put) return ERROR_HANDLE_DISK_FULL;
    at += put;
  }
  return ERROR_SUCCESS;
}

static bool os_file_entry(Str path, Entry* e, u32* names, OsResult* res) {
  HANDLE h = win_open_item(path, false);
  if (h == INVALID_HANDLE_VALUE) return win_fail(res);
  FILE_STANDARD_INFO si;
  bool ok = win_open_entry(h, e) && GetFileInformationByHandleEx(h, FileStandardInfo, &si, sizeof si);
  if (ok) *names = si.NumberOfLinks;
  else win_fail(res);
  CloseHandle(h);
  return ok;
}

static bool os_write_new(Str tmp, Slice<const u8> data, bool, OsResult* res) {
  ArenaScope scope(scratch());
  HANDLE h = CreateFileW(win_path(scratch(), tmp), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_HIDDEN, nullptr);
  if (h == INVALID_HANDLE_VALUE) return win_fail(res);
  DWORD err = win_write_all(h, data);
  if (!err && !FlushFileBuffers(h)) err = GetLastError();
  if (err) {
    OsResult gone;
    win_delete_open(h, 0, &gone);
  }
  CloseHandle(h);
  return err ? win_fail(res, err) : true;
}

// Without write sharing: a program writing to the file fails the open (Busy), and none can start
// until this write is done.
static bool os_write_in_place(Str path, Slice<const u8> data, const Entry* expect, bool* changed, OsResult* res) {
  ArenaScope scope(scratch());
  HANDLE h = CreateFileW(win_path(scratch(), path), GENERIC_WRITE | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return win_fail(res);
  Entry now;
  DWORD err = win_open_entry(h, &now) ? ERROR_SUCCESS : GetLastError();
  if (!err && expect && !fs_unchanged(*expect, now)) {
    CloseHandle(h);
    *changed = true;
    return file_fail(res, Error::Busy);
  }
  if (!err) err = win_write_all(h, data);
  FILE_END_OF_FILE_INFO eof = {};
  eof.EndOfFile.QuadPart = (LONGLONG)data.len;
  if (!err && !SetFileInformationByHandle(h, FileEndOfFileInfo, &eof, sizeof eof)) err = GetLastError();
  if (!err && !FlushFileBuffers(h)) err = GetLastError();
  CloseHandle(h);
  return err ? win_fail(res, err) : true;
}

// An open for writing its data, closed at once (nothing written, so no time changes): refused only
// where the DACL or the integrity label denies it. No backup semantics, which would let a process
// with the backup privilege past the DACL. A sharing violation says nothing of the rights (a program
// holds the file without sharing writing), and does not stop the rename.
static bool os_may_write(Str path, OsResult* res) {
  ArenaScope scope(scratch());
  HANDLE h = CreateFileW(win_path(scratch(), path), FILE_WRITE_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
  if (h != INVALID_HANDLE_VALUE) {
    CloseHandle(h);
    return true;
  }
  DWORD err = GetLastError();
  return err == ERROR_ACCESS_DENIED ? win_fail(res, err) : true;
}

// The temporary shows from here on, hidden or a system file only as dst was: os_replace_copy gives
// it dst's attributes (all but kWinNotTaken) where it can, these also where it merges.
static bool os_save_swap(Str tmp, Str dst, bool existed, OsResult* res) {
  {
    ArenaScope scope(scratch());
    wchar_t* t = win_path(scratch(), tmp);
    DWORD attrs = GetFileAttributesW(t);
    if (attrs == INVALID_FILE_ATTRIBUTES) return win_fail(res);
    attrs &= ~(DWORD)FILE_ATTRIBUTE_HIDDEN;
    DWORD was = existed ? GetFileAttributesW(win_path(scratch(), dst)) : INVALID_FILE_ATTRIBUTES;
    if (was != INVALID_FILE_ATTRIBUTES) attrs |= was & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
    if (!SetFileAttributesW(t, attrs ? attrs : FILE_ATTRIBUTE_NORMAL)) return win_fail(res);
  }
  return existed ? os_replace_copy(tmp, dst, true, res) : os_rename(tmp, dst, false, res);
}

static bool os_read_file(Arena& a, Str path, Entry* e, Slice<const u8>* data, OsResult* res) {
  HANDLE h;
  {
    ArenaScope scope(scratch());
    h = CreateFileW(win_path(scratch(), path), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                    FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  }
  if (h == INVALID_HANDLE_VALUE) return win_fail(res);
  bool ok = false;
  if (!win_open_entry(h, e)) {
    win_fail(res);
  } else if (e->is_dir()) {
    file_fail(res, Error::Invalid);
  } else if (e->size >= kFsWholeFileMax) {
    file_fail(res, Error::Unsupported);
  } else {
    u8* buf = (u8*)arena_alloc(a, (usize)e->size + 1, 1);
    usize got = 0;
    ok = true;
    while (ok && got < e->size) {
      DWORD n = 0;
      if (!ReadFile(h, buf + got, (DWORD)min<u64>(e->size - got, 1u << 30), &n, nullptr)) ok = win_fail(res);
      else if (!n) break;  // shorter since the entry was taken
      got += n;
    }
    if (ok) *data = {buf, got};
  }
  CloseHandle(h);
  return ok;
}

}  // namespace iw::fs
