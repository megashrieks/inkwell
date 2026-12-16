#pragma once
// Editor's persisted settings (<Config>/inkwell-editor/settings.txt): the theme id and mode
// (light, dark or system), one key=value pair per line. Missing or unknown values fall back to
// Inkwell and system mode. Also the first-frame window background color and the --theme / --mode
// CLI option parser.
#include "base/base.h"
#include "platform/fs.h"
#include "platform/platform.h"
#include "ui/theme.h"

#include "../theme_flags.h"

#include <string.h>
#if IW_OS_WINDOWS
// Declared directly to avoid pulling windows.h macros (near, far, IN, OUT) into headers.
extern "C" {
__declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();
__declspec(dllimport) int __stdcall MoveFileExW(const wchar_t* existing, const wchar_t* replacement, unsigned long flags);
__declspec(dllimport) int __stdcall DeleteFileW(const wchar_t* path);
}
#else
#include <stdio.h>
#include <unistd.h>
#endif

namespace editor_app {

// Inkwell (ui::themes()[0]): Editor's default theme when no setting is saved or a saved id is unknown.
inline const ui::ThemeRow* default_theme() { return &ui::themes()[0]; }

struct Settings {
  const ui::ThemeRow* theme = default_theme();
  ui::ThemeMode mode = ui::ThemeMode::System;
};

// Where the settings live: <Config>/inkwell-editor/settings.txt, empty when the OS has no config folder.
inline Str settings_dir(Arena& a) {
  const Str base = platform::known_folder(a, platform::Folder::Config);
  return base.len() ? fs::path_join(a, base, "inkwell-editor") : Str();
}

inline Str settings_path(Arena& a) {
  const Str dir = settings_dir(a);
  return dir.len() ? fs::path_join(a, dir, "settings.txt") : Str();
}

// Serializes settings as key=value lines ("theme=<id>\nmode=light|dark|system\n").
inline String settings_text(const Settings& s) {
  const ui::ThemeRow* row = s.theme ? s.theme : default_theme();
  String out;
  out.append("theme=");
  out.append(cstr(row->id));
  out.append("\nmode=");
  out.append(ui::theme_mode_name(s.mode));
  out.append('\n');
  return out;
}

inline Str settings_trim(Str s) {
  usize start = 0, end = s.len();
  while (start < end && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r')) ++start;
  while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r')) --end;
  return sub(s, start, end - start);
}

// Parses settings text into out (starting from defaults). Unknown keys are ignored; an unknown
// theme id falls back to Inkwell; an unknown mode leaves system mode.
inline void settings_parse(Str text, Settings* out) {
  *out = Settings{};
  for (usize i = 0; i < text.len();) {
    const isize nl = find(text, '\n', i);
    const usize end = nl < 0 ? text.len() : (usize)nl;
    const Str line = settings_trim(sub(text, i, end - i));
    i = end + 1;
    if (!line.len() || line[0] == '#') continue;
    const isize eq = find(line, '=');
    if (eq <= 0) continue;
    const Str key = settings_trim(sub(line, 0, (usize)eq));
    const Str val = settings_trim(sub(line, (usize)eq + 1));
    if (key == "theme") {
      const ui::ThemeRow* found = ui::theme_find(val);
      out->theme = found ? found : default_theme();
    } else if (key == "mode") {
      ui::ThemeMode m;
      if (ui::theme_mode_parse(val, &m)) out->mode = m;
    }
  }
}

// Reads settings.txt into out; resets out to defaults when the file is missing or unreadable.
inline bool settings_load(Str path, Settings* out) {
  *out = Settings{};
  if (!path.len()) return false;
  Array<u8> data;
  if (!file_read(path, &data)) return false;
  settings_parse({(const char*)data.data, data.len}, out);
  return true;
}

// Atomically replaces path via a sibling temp file, creating missing parent folders recursively
// so both fresh nested config paths and externally deleted settings folders recover cleanly.
inline bool settings_file_replace(Str path, const void* data, usize size) {
  if (!path.len()) return false;
  String stage(path);
#if IW_OS_WINDOWS
  stage.appendf(".%lu.new", GetCurrentProcessId());
#else
  stage.appendf(".%ld.new", (long)getpid());
#endif
  bool ok = file_write(stage.str(), data, size);
  if (!ok) {
    const Str dir = fs::path_parent(path);
    if (dir.len() && dir_create(dir)) ok = file_write(stage.str(), data, size);
  }
#if IW_OS_WINDOWS
  ArenaScope scope(scratch());
  const wchar_t* from = utf8_to_wide(scratch(), stage.str());
  const wchar_t* to = utf8_to_wide(scratch(), path);
  constexpr unsigned long kReplaceExisting = 1;  // MOVEFILE_REPLACE_EXISTING
  ok = ok && from && to && MoveFileExW(from, to, kReplaceExisting);
  if (!ok && from) DeleteFileW(from);
#else
  String to(path);
  ok = ok && rename(stage.c_str(), to.c_str()) == 0;
  if (!ok) unlink(stage.c_str());
#endif
  return ok;
}

// The window's color before its first frame: the active theme's background token (light or dark
// according to the resolved mode, including single-mode themes), so the window does not flash.
inline Color window_background(const ui::Theme& t) {
  const ui::ThemeRow& r = t.row();
  const Slice<const u32> colors = ui::theme_palette(t.dark(r) ? r.dark : r.light);
  return rgb(colors.len ? colors[0] : 0xFFFFFFu);
}

// One --theme or --mode CLI option (both debug and release builds, matching Files).
enum class ThemeFlag : u8 { Other, Ok, Bad };

inline ThemeFlag parse_theme_flag(Slice<const char* const> args, usize& i, const ui::ThemeRow*& theme, ui::ThemeMode& mode,
                                  bool& mode_set, String& err) {
  const char* a = args[i];
  const bool value = i + 1 < args.len;
  if (strcmp(a, "--theme") == 0) {
    if (!value) {
      err.append("--theme needs a theme id");
      return ThemeFlag::Bad;
    }
    const Str id = cstr(args[++i]);
    const ui::ThemeRow* found = ui::theme_find(id);
    if (!found) {
      ui::flags::unknown_theme(id, err);
      return ThemeFlag::Bad;
    }
    theme = found;
    return ThemeFlag::Ok;
  }
  if (strcmp(a, "--mode") == 0) {
    if (!value) {
      err.append("--mode needs light, dark or system");
      return ThemeFlag::Bad;
    }
    const Str v = cstr(args[++i]);
    if (!ui::theme_mode_parse(v, &mode)) {
      err.appendf("unknown mode \"%.*s\" (use --mode light, dark or system)", (int)v.len(), v.ptr);
      return ThemeFlag::Bad;
    }
    mode_set = true;
    return ThemeFlag::Ok;
  }
  return ThemeFlag::Other;
}

}  // namespace editor_app
