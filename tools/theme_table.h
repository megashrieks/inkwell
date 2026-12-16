#pragma once
// The docs site's theme table, tools/docsite/themes.js: the one formatter that tools/theme_table.cpp
// writes and checks the committed file with, and that tests/test_themes.cpp spot-checks. Its input
// is the library's table (src/ui/themes_data.inc), so the site lists the themes the apps show.
//
//   self.IW_THEMES = {
//     tokens: ["background","foreground",...,"code"],
//     rows: [
//       "f4f1e9192e2afffcf5...",
//       ...
//     ],
//     themes: [
//       ["inkwell","Inkwell",0,0,1],
//       ["blue","Blue",0,57,58],
//       ["graphite-lime","Graphite Lime",1,-1,114],
//       ...
//     ]
//   };
//
// tokens names the 37 palette columns. A row is one mode of a theme: its 37 colors, 6 lowercase hex
// digits each in tokens order, so token i is row.substr(i * 6, 6) (row 57, Blue light, has primary
// "2563eb" at token 6). A theme is [id, name, group, light row, dark row]: group 0 has both modes,
// 1 dark only and 2 light only, and -1 is the mode a theme lacks (Graphite Lime has no light row).
#include "base/base.h"
#include "ui/theme.h"

namespace iw::theme_table {

constexpr Str kRegenerate =
    "build\\debug\\theme_table.exe --write tools\\docsite\\themes.js after build.bat (build.sh: build/debug/theme_table)";

// A JavaScript string literal: " and \ escaped, control characters as \u00XX.
inline void append_quoted(String& out, Str s) {
  out.append('"');
  for (char c : s) {
    if (c == '"' || c == '\\') out.append('\\');
    if ((u8)c < 0x20) out.appendf("\\u%04x", (u32)(u8)c);
    else out.append(c);
  }
  out.append('"');
}

// Appends themes.js: tokens names the palette columns, palette(row) gives a row's colors (empty
// past the last row) and themes the themes in table order. tools/theme_table.cpp passes the table
// it includes; tests pass ui::theme_palette_tokens(), ui::theme_palette and ui::themes().
inline void write_js(String& out, Slice<const char* const> tokens, Slice<const u32> (*palette)(u16 row),
                     Slice<const ui::ThemeRow> themes) {
  out.append("// Generated from src/ui/themes_data.inc by tools/theme_table.cpp; do not edit. Regenerate: ");
  out.append(kRegenerate);
  out.append("\nself.IW_THEMES = {\n  tokens: [");
  for (usize i = 0; i < tokens.len; ++i) {
    if (i) out.append(',');
    append_quoted(out, cstr(tokens[i]));
  }
  out.append("],\n  rows: [\n");
  u32 rows = 0;
  while (rows < ui::kNoPalette && palette((u16)rows).len) ++rows;
  for (u32 r = 0; r < rows; ++r) {
    out.append("    \"");
    for (u32 color : palette((u16)r)) out.appendf("%06x", color & 0xFFFFFF);
    out.append(r + 1 < rows ? Str("\",\n") : Str("\"\n"));
  }
  out.append("  ],\n  themes: [\n");
  for (usize i = 0; i < themes.len; ++i) {
    const ui::ThemeRow& t = themes[i];
    out.append("    [");
    append_quoted(out, cstr(t.id));
    out.append(',');
    append_quoted(out, cstr(t.name));
    out.appendf(",%u,%d,%d]%s\n", (u32)t.group, t.light == ui::kNoPalette ? -1 : (i32)t.light,
                t.dark == ui::kNoPalette ? -1 : (i32)t.dark, i + 1 < themes.len ? "," : "");
  }
  out.append("  ]\n};\n");
}

// The first line (from 1) where have and want differ, with the 2 lines (without "\n"; empty past
// the end); 0 when they are equal. "a\nb\n" against "a\nc\n" is line 2, "b" against "c".
inline u32 first_difference(Str have, Str want, Str* have_line, Str* want_line) {
  if (have == want) return 0;
  u32 line = 1;
  usize start = 0;
  for (usize i = 0; i < have.len() && i < want.len() && have[i] == want[i]; ++i)
    if (have[i] == '\n') ++line, start = i + 1;
  auto line_at = [start](Str s) {
    usize end = start;
    while (end < s.len() && s[end] != '\n') ++end;
    return sub(s, start, end - start);
  };
  *have_line = line_at(have);
  *want_line = line_at(want);
  return line;
}

}  // namespace iw::theme_table
