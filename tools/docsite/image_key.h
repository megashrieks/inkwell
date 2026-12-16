#pragma once
// The keys of the docs' images (#392). docshot renders an image again when its key changes and
// keeps it otherwise. A key mixes the image's code part, which docsite plan computes from the page
// (shot_code_key, in the image's row of gen/shots.inc), with what it renders with: the sources the
// library, docshot and the page's unit were compiled from, as tools/build_jobs.ps1 records them
// (<Out>\jobs\<object>.deps, a path per line), and the system's fonts.
#include "base/base.h"

#if !IW_OS_WINDOWS
#error "the image keys read the disk through Win32 (build.bat docs)"
#endif
#include <stdlib.h>
#include <windows.h>

namespace iw::image_key {

// The stamps of the files read so far, by the hash of their paths: a header is read once for all
// the pages that include it.
struct Stamps {
  HashMap<u64, u64> files;
};

// A file's path and content, hashed. A missing file has a stamp too, so creating it changes the key.
inline u64 file_stamp(Stamps& st, Str path) {
  u64 id = hash_of(path);
  if (const u64* have = st.files.find(id)) return *have;
  Array<u8> data;
  u64 h = file_read(path, &data) ? hash_bytes(data.data, data.len, id) : hash_combine(id, hash_of(Str("missing")));
  st.files.set(id, h);
  return h;
}

// docsite plan's own files, which an image's code part covers: a page's unit and gen/shots.inc
// change with the line numbers of the page's fences, which do not change the images.
inline bool generated(Str path) { return find(path, "\\gen\\pages\\") >= 0 || ends_with(path, "\\gen\\shots.inc"); }

// The stamps of the files a deps file lists, but docsite plan's, mixed in order. False when it
// cannot be read: its object was never compiled.
inline bool deps_stamp(Stamps& st, Str deps, u64& out) {
  Array<u8> data;
  if (!file_read(deps, &data)) return false;
  Str text((const char*)data.data, data.len);
  u64 h = hash_of(Str("deps"));
  for (usize at = 0; at < text.len();) {
    isize nl = find(text, '\n', at);
    usize end = nl < 0 ? text.len() : (usize)nl;
    Str line = sub(text, at, end - at);
    at = end + 1;
    if (line.len() && line[line.len() - 1] == '\r') line = sub(line, 0, line.len() - 1);
    if (line.len() && !generated(line)) h = hash_combine(h, file_stamp(st, line));
  }
  out = h;
  return true;
}

// The fonts the text renders with, which text/fonts.cpp finds in %WINDIR%\Fonts: the name, size and
// time of each file there, in any order.
inline u64 fonts_stamp() {
  const char* windir = getenv("WINDIR");
  String pattern(windir && *windir ? cstr(windir) : Str("C:\\Windows"));
  pattern.append("\\Fonts\\*");
  WIN32_FIND_DATAW data;
  HANDLE find_handle;
  {
    ArenaScope scope(scratch());
    find_handle = FindFirstFileExW(utf8_to_wide(scratch(), pattern.str()), FindExInfoBasic, &data, FindExSearchNameMatch, nullptr,
                                   FIND_FIRST_EX_LARGE_FETCH);
  }
  u64 sum = 0;
  if (find_handle == INVALID_HANDLE_VALUE) return hash_of(Str("no fonts"));
  do {
    if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    u64 h = hash_bytes(data.cFileName, wcslen(data.cFileName) * sizeof(wchar_t));
    h = hash_combine(h, (u64)data.nFileSizeHigh << 32 | data.nFileSizeLow);
    h = hash_combine(h, (u64)data.ftLastWriteTime.dwHighDateTime << 32 | data.ftLastWriteTime.dwLowDateTime);
    sum += h;
  } while (FindNextFileW(find_handle, &data));
  FindClose(find_handle);
  return hash_u64(sum);
}

// The bundled static font faces docshot loads for Generic::Sans (Inter) and Generic::Mono
// (JetBrains Mono), in weights 400/500/600/700, so docsite screenshots match the site's web fonts
// without relying on locally installed fonts or synthetic bold.
inline constexpr Str kDocshotFonts[] = {
    "tools/docsite/assets/fonts/Inter-Regular.ttf",
    "tools/docsite/assets/fonts/Inter-Medium.ttf",
    "tools/docsite/assets/fonts/Inter-SemiBold.ttf",
    "tools/docsite/assets/fonts/Inter-Bold.ttf",
    "tools/docsite/assets/fonts/JetBrainsMono-Regular.ttf",
    "tools/docsite/assets/fonts/JetBrainsMono-Medium.ttf",
    "tools/docsite/assets/fonts/JetBrainsMono-SemiBold.ttf",
    "tools/docsite/assets/fonts/JetBrainsMono-Bold.ttf",
};

// The part of every key that is the same for all the images: the deps of the library and of docshot
// (library_deps, docshot_deps), the bundled docshot fonts, and the system fallback fonts. False
// when a deps file cannot be read.
inline bool env_stamp(Stamps& st, Str library_deps, Str docshot_deps, u64& out) {
  u64 library = 0, own = 0;
  if (!deps_stamp(st, library_deps, library) || !deps_stamp(st, docshot_deps, own)) return false;
  u64 h = hash_combine(hash_combine(library, own), fonts_stamp());
  for (Str path : kDocshotFonts) h = hash_combine(h, file_stamp(st, path));
  out = h;
  return true;
}

// An image's key: its code part, env (the library's and docshot's deps and the fonts), page (the
// deps of its page's unit) and the mode.
inline u64 key(u64 code, u64 env, u64 page, bool dark) {
  return hash_combine(hash_combine(hash_combine(code, env), page), dark ? 2 : 1);
}

// keys.txt, in the images' folder: a line per image, its path there and its key in 16 hex digits,
// "recipes/recipes/address-light.png 0123456789abcdef". read_keys keeps the lines it can read, by
// the hash of the path.
inline void read_keys(Str text, HashMap<u64, u64>& keys) {
  for (usize at = 0; at < text.len();) {
    isize nl = find(text, '\n', at);
    usize end = nl < 0 ? text.len() : (usize)nl;
    Str line = sub(text, at, end - at);
    at = end + 1;
    if (line.len() && line[line.len() - 1] == '\r') line = sub(line, 0, line.len() - 1);
    if (line.len() < 18 || line[line.len() - 17] != ' ') continue;
    u64 k = 0;
    bool hex = true;
    for (char ch : sub(line, line.len() - 16)) {
      u32 d = ch >= '0' && ch <= '9' ? (u32)(ch - '0') : ch >= 'a' && ch <= 'f' ? (u32)(ch - 'a' + 10) : 16;
      hex = hex && d < 16;
      k = k << 4 | (d & 15);
    }
    if (hex) keys.set(hash_of(sub(line, 0, line.len() - 17)), k);
  }
}

inline void write_key(String& out, Str path, u64 k) {
  out.append(path);
  out.appendf(" %016llx\n", (unsigned long long)k);
}

}  // namespace iw::image_key
