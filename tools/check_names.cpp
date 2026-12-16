// Archive-safe source audit. Run at the source root; never follow links out of the tree.
#include "base/base.cpp"
#include "codec/inflate.cpp"
#include <stdio.h>
#if !IW_OS_WINDOWS
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#endif

namespace name_check {
using namespace iw;
struct Notice { Str path; u64 first, block; u32 count; bool required; bool found = false; };
#include "name_policy.inc"

constexpr u64 seed = 14695981039346656037ull;
u64 feed(u64 key, char c) { return (key ^ (u8)c) * 1099511628211ull; }
u64 key(Str s, u64 value = seed) { for (char c : s) value = feed(value, c); return value; }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }
bool lower(char c) { return c >= 'a' && c <= 'z'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool letter(char c) { return upper(c) || lower(c); }
bool blocked(u64 k, bool caps) {
  if (k == 0x026f7568983161e0ull && !caps) return false;  // ordinary lowercase noun
  usize lo = 0, hi = IW_COUNT(blocked_keys);
  while (lo < hi) {
    usize m = (lo + hi) / 2;
    if (blocked_keys[m] < k) lo = m + 1;
    else hi = m;
  }
  return lo < IW_COUNT(blocked_keys) && blocked_keys[lo] == k;
}

struct Tokens {
  struct Run { u64 hash; usize length; bool caps; };
  Run runs[4];
  int n = 0;
  bool add(Str word, bool plural) {
    if (word.len() > 24) { n = 0; return false; }
    if (n == 4) { memmove(runs, runs + 1, 3 * sizeof(Run)); --n; }
    runs[n++] = {seed, 0, false};
    for (int j = 0; j < n; ++j) {
      Run& r = runs[j];
      for (usize i = 0; i < word.len(); ++i) {
        char c = word[i];
        if (plural && i + 1 == word.len() && (c == 's' || c == 'S') && blocked(r.hash, r.caps)) return true;
        r.caps |= upper(c);
        r.hash = feed(r.hash, upper(c) ? char(c + 32) : c);
      }
      r.length += word.len();
      if ((j == n - 1 || r.length >= 6) && blocked(r.hash, r.caps)) return true;
    }
    return false;
  }
  bool scan(Str s) {
    for (usize i = 0; i < s.len();) {
      char c = s[i];
      if (!letter(c) && !digit(c)) {
        if (c != ' ' && c != '\t' && c != '-' && c != '_' && c != '.') n = 0;
        ++i;
        continue;
      }
      usize start = i++;
      while (i < s.len() && (letter(s[i]) || digit(s[i]))) {
        char a = s[i - 1], b = s[i];
        if (digit(a) != digit(b) || (upper(b) && (lower(a) || (i + 1 < s.len() && lower(s[i+1]))))) break;
        ++i;
      }
      if (add(sub(s, start, i-start), i < s.len() && s[i] == '\'')) return true;
    }
    return false;
  }
};

unsigned errors = 0, files = 0;
Array<String> ignored_dirs, ignored_suffixes;
void error(Str path, usize line, const char* msg) {
  fprintf(stderr, "%.*s:%zu: %s\n", (int)path.len(), path.ptr, line, msg);
  ++errors;
}
Str next_line(Str data, usize& at) {
  usize begin = at;
  while (at < data.len() && data[at] != '\r' && data[at] != '\n') ++at;
  Str line = sub(data, begin, at - begin);
  if (at < data.len() && data[at] == '\r') ++at;
  if (at < data.len() && data[at] == '\n') ++at;
  return line;
}
// The archive contains its ignore file. Support the patterns used there; fail
// visibly if a future rule needs other semantics rather than silently ignoring it.
bool read_ignores() {
  Array<u8> bytes;
  if (!file_read(".gitignore", &bytes)) return false;
  Str data((const char*)bytes.data, bytes.len);
  for (usize at = 0; at < data.len();) {
    Str rule = next_line(data, at);
    if (!rule.len() || rule[0] == '#') continue;
    bool dir = ends_with(rule, "/"), suffix = starts_with(rule, "*.");
    Str literal = dir ? sub(rule, 0, rule.len()-1) : suffix ? sub(rule,1) : Str();
    if (!literal.len() || find(literal,'/') >= 0 || find(literal,'*') >= 0 || find(literal,'?') >= 0 ||
        find(literal,'[') >= 0 || literal[0] == '!') return false;
    (dir ? ignored_dirs : ignored_suffixes).push(String(literal));
  }
  return true;
}
bool block_matches(Notice& n, Str data, usize at) {
  u64 k = seed;
  for (u32 i = 0; i < n.count; ++i) {
    if (at >= data.len()) return false;
    if (i) k = feed(k, '\n');
    k = key(next_line(data, at), k);
  }
  return k == n.block;
}
// Continue a phrase only across adjacent comment lines; never across path components.
Str comment_body(Str line, bool& comment) {
  usize i = 0;
  while (i < line.len() && (line[i] == ' ' || line[i] == '\t')) ++i;
  Str rest = sub(line, i);
  usize skip = starts_with(rest, "//") ? 2 : starts_with(rest, "/*") ? 2 :
               starts_with(rest, "#") || starts_with(rest, "*") ? 1 : 0;
  comment = skip != 0;
  return skip ? sub(rest, skip) : line;
}
void scan_text(Str path, Str data) {
  Notice* relevant[64]; u32 nr = 0;
  for (Notice& n : notices) if (n.path == path) { IW_CHECK(nr < IW_COUNT(relevant)); relevant[nr++] = &n; }
  Tokens t{};
  bool previous = false;
  for (usize at = 0, number = 1; at < data.len(); ++number) {
    usize begin = at;
    Str line = next_line(data, at);
    bool exempt = false;
    if (nr) {
      u64 k = key(line);
      for (u32 i = 0; i < nr; ++i) {
        Notice& n = *relevant[i];
        if (n.first != k || n.found || !block_matches(n, data, begin)) continue;
        n.found = exempt = true;
        for (u32 j = 1; j < n.count; ++j) { next_line(data, at); ++number; }
        break;
      }
    }
    if (exempt) { previous = false; t.n = 0; continue; }
    bool comment;
    Str body = comment_body(line, comment);
    if (!previous || !comment || body.empty()) t.n = 0;
    previous = comment;
    if (t.scan(body)) { error(path, number, "restricted name"); t.n = 0; }
  }
}
// BOM-less UTF-16 with ASCII text has zero bytes in one lane. Keep decoding
// the whole buffer; bytes of non-ASCII code units must not form ASCII tokens.
bool utf16(Str raw, bool& be, usize& skip) {
  skip = 0;
  if (starts_with(raw, "\xff\xfe") || starts_with(raw, "\xfe\xff")) {
    be = (u8)raw[0] == 0xfe; skip = 2; return true;
  }
  usize even = 0, odd = 0, pairs = raw.len() / 2;
  for (usize i = 0; i < pairs; ++i) { even += !raw[2*i]; odd += !raw[2*i+1]; }
  be = even > odd;
  return pairs && (even || odd) && even != odd;
}
bool is_sfnt(Str raw) {
  if (raw.len() < 28) return false;
  if (!starts_with(raw, Str("\x00\x01\x00\x00", 4)) && !starts_with(raw, "OTTO")) return false;
  u32 num_tables = ((u32)(u8)raw[4] << 8) | (u32)(u8)raw[5];
  if (num_tables == 0 || raw.len() < 12 + (usize)num_tables * 16) return false;
  for (u32 i = 0; i < 4; ++i) {
    u8 c = (u8)raw[12 + i];
    if (c < 0x20 || c > 0x7e) return false;
  }
  return true;
}
void file(Str path) {
  ++files;
  Array<u8> bytes;
  if (!file_read(path, &bytes)) { error(path, 0, "cannot read file"); return; }
  Str raw((const char*)bytes.data, bytes.len);
  if (raw.empty()) return;
  // Binary image and font fixtures can be recognized by their content, not an unchecked suffix.
  if (starts_with(raw, "\x89PNG\r\n\x1a\n") || starts_with(raw, "\xff\xd8\xff") ||
      starts_with(raw, Str("wOF2\x00\x01\x00\x00", 8)) || starts_with(raw, "wOF2OTTO") ||
      is_sfnt(raw))
    return;
  // Compressed text fixtures (zlib streams): audit what they inflate to.
  if (raw.len() > 2 && ((u8)raw[0] & 0x0f) == 8 && ((u8)raw[0] * 256u + (u8)raw[1]) % 31 == 0) {
    Array<u8> text;
    Slice<const u8> in(bytes.data, bytes.len);
    if (codec::zlib_inflate(in, &text, 64u << 20) == codec::InflateError::None) {
      scan_text(path, Str((const char*)text.data, text.len));
      return;
    }
  }
  if (memchr(raw.ptr, 0, raw.len()) || starts_with(raw, "\xff\xfe") || starts_with(raw, "\xfe\xff")) {
    bool be; usize skip;
    if (!utf16(raw, be, skip)) {
      error(path, 0, "unrecognized binary or ambiguous text encoding");
      return;
    }
    if (raw.len() % 2) { error(path, 0, "truncated UTF-16"); return; }
    String text;
    for (usize i = skip; i < raw.len(); i += 2) {
      u16 cp = (u8)raw[i + be] | (u16)((u8)raw[i + !be] << 8);
      char buf[4]; u32 size = utf8_encode(cp, buf);
      text.append(Str(buf, size));
    }
    scan_text(path, text.str());
  } else scan_text(path, starts_with(raw, "\xef\xbb\xbf") ? sub(raw, 3) : raw);
}

void walk(Str dir);
void entry(Str dir, Str name, bool folder, bool link) {
  if (name == "." || name == ".." || name == ".git") return;
  if (folder) for (const String& n : ignored_dirs) if (name == n.str()) return;
  for (const String& s : ignored_suffixes) if (ends_with(name,s.str())) return;
  String path(dir);
  if (dir.len()) path.append('/');
  path.append(name);
  if (Tokens{}.scan(name)) error(path.str(), 0, "restricted path component");
  if (link) return;
  if (folder) walk(path.str()); else file(path.str());
}
void walk(Str dir) {
#if IW_OS_WINDOWS
  String pattern(dir);
  if (dir.len()) pattern.append('/');
  pattern.append('*');
  ArenaScope scope(scratch());
  WIN32_FIND_DATAW data;
  HANDLE h = FindFirstFileW(utf8_to_wide(scratch(), pattern.str()), &data);
  if (h == INVALID_HANDLE_VALUE) { if (GetLastError()!=ERROR_FILE_NOT_FOUND) error(pattern.str(),0,"cannot enumerate"); return; }
  do {
    char name[4 * MAX_PATH];
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data.cFileName, -1, name, sizeof name, nullptr, nullptr);
    if (!n) { error(pattern.str(),0,"invalid filename"); continue; }
    entry(dir, Str(name, n-1), data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY, data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT);
  } while (FindNextFileW(h, &data));
  if (GetLastError() != ERROR_NO_MORE_FILES) error(pattern.str(),0,"directory read failed");
  FindClose(h);
#else
  String path(dir.len() ? dir : Str("."));
  DIR* d = opendir(path.c_str());
  if (!d) { error(path.str(),0,"cannot enumerate"); return; }
  for (;;) {
    errno = 0;
    dirent* e = readdir(d);
    if (!e) { if (errno) error(path.str(),0,"directory read failed"); break; }
    struct stat st{};
    if (fstatat(dirfd(d), e->d_name, &st, AT_SYMLINK_NOFOLLOW)) { error(cstr(e->d_name),0,"cannot stat"); continue; }
    entry(dir,cstr(e->d_name),S_ISDIR(st.st_mode),!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode));
  }
  closedir(d);
#endif
}
bool self_test() {
  bool be; usize skip;
  Tokens wrapped{};
  Notice exact{"", key(" first"), key(" first\nsecond "), 2, true};
  return !Tokens{}.scan("otp_input/otp_input.h") && !Tokens{}.scan("vault") &&
         block_matches(exact, " first\r\nsecond \r\n", 0) &&
         !block_matches(exact, "first\nsecond \n", 0) &&
         !block_matches(exact, " first\n", 0) &&
         Tokens{}.scan("Lu" "cide2") && Tokens{}.scan("Son" "ners'") &&
         !wrapped.scan(" Visual Studio") && wrapped.scan(" Code") &&
         utf16(Str("a\0b\0",4),be,skip) && !be && !skip &&
         utf16(Str("\0a\0b",4),be,skip) && be && !skip;
}
}  // namespace name_check

int main() {
  using namespace name_check;
  if (!self_test()) { fprintf(stderr, "Name check self-test failed\n"); return 1; }
  u64 t = time_ns();
  if (!read_ignores()) { fprintf(stderr, "Cannot read or interpret source .gitignore\n"); return 1; }
  walk({});
  for (auto& n : notices) if (n.required && !n.found) error(n.path,0,"required attribution missing or changed");
  printf("Name check: %u files, %u violations, %.1f ms\n", files, errors, ms_since(t));
  return errors ? 1 : 0;
}
