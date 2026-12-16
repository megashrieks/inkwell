// The docs site's theme table (tools/theme_table.h): writes or checks tools/docsite/themes.js.
//   theme_table --write tools\docsite\themes.js   after src/ui/themes_data.inc changes
//   theme_table --check tools\docsite\themes.js   exits 1 and prints the first differing line when the
//                                                 file is not what --write would write
// build.bat and build.sh run the check from the repo root, next to check_names. The table comes from
// the compiler (themes_data.inc is included below), so there is no parser to drift from the library's.
#include "base/base.cpp"
#include "theme_table.h"
#include <stdio.h>

namespace iw::ui::themes_data {
#include "ui/themes_data.inc"
}  // namespace iw::ui::themes_data

namespace iw::theme_table {

static_assert(ui::themes_data::kNoPalette == ui::kNoPalette);

// As ui::theme_palette: a row's 37 colors, empty past the table.
static Slice<const u32> palette(u16 row) {
  if (row >= IW_COUNT(ui::themes_data::kThemePalettes)) return {};
  return {ui::themes_data::kThemePalettes[row], IW_COUNT(ui::themes_data::kThemePaletteTokens)};
}

static int run(int argc, char** argv) {
  const Str flag = argc == 3 ? cstr(argv[1]) : Str();
  const bool write = flag == "--write";
  if (!write && flag != "--check") {
    fprintf(stderr, "usage: theme_table --write|--check tools\\docsite\\themes.js\n");
    return 2;
  }
  const Str path = cstr(argv[2]);
  String want;
  write_js(want, {ui::themes_data::kThemePaletteTokens, IW_COUNT(ui::themes_data::kThemePaletteTokens)}, palette,
           {ui::themes_data::kThemeRows, IW_COUNT(ui::themes_data::kThemeRows)});
  if (write) {
    if (!file_write(path, want.str().ptr, want.len())) {
      fprintf(stderr, "theme_table: cannot write %s\n", argv[2]);
      return 1;
    }
    printf("theme_table: wrote %s (%zu bytes)\n", argv[2], want.len());
    return 0;
  }
  Array<u8> bytes;
  if (!file_read(path, &bytes)) {
    fprintf(stderr, "theme_table: cannot read %s; run %s --write %s\n", argv[2], argv[0], argv[2]);
    return 1;
  }
  Str have_line, want_line;
  const u32 line = first_difference(Str((const char*)bytes.data, bytes.len), want.str(), &have_line, &want_line);
  if (!line) {
    printf("theme_table: %s matches src/ui/themes_data.inc (%zu themes, %zu rows, %zu bytes)\n", argv[2],
           IW_COUNT(ui::themes_data::kThemeRows), IW_COUNT(ui::themes_data::kThemePalettes), want.len());
    return 0;
  }
  // A checkout that turned the LF line ends into CR LF differs at line 1 by the CR alone.
  const bool cr = have_line.len() && have_line[have_line.len() - 1] == '\r';
  if (cr) have_line = sub(have_line, 0, have_line.len() - 1);
  // A row is 229 bytes: the lines show from 40 bytes before the first differing one.
  usize col = 0;
  while (col < have_line.len() && col < want_line.len() && have_line[col] == want_line[col]) ++col;
  const usize from = col > 40 ? col - 40 : 0;
  const Str have_part = sub(have_line, from, 120), want_part = sub(want_line, from, 120);
  const char* cut = from ? "..." : "";
  fprintf(stderr, "theme_table: %s differs from src/ui/themes_data.inc at line %u, column %zu%s\n", argv[2], line, col + 1,
          cr ? " (its lines end in CR LF; .gitattributes checks it out with LF)" : "");
  fprintf(stderr, "  file:     %s%.*s\n  expected: %s%.*s\n", cut, (int)have_part.len(), have_part.ptr, cut, (int)want_part.len(),
          want_part.ptr);
  fprintf(stderr, "run %s --write %s\n", argv[0], argv[2]);
  return 1;
}

}  // namespace iw::theme_table

int main(int argc, char** argv) { return iw::theme_table::run(argc, argv); }
