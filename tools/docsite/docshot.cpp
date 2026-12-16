// docshot (#392): renders the images of the docs' fences, a row of gen/shots.inc each, in light and
// dark, into the folder given:
//   build\docs\docshot.exe build\site\img      the last job of build.bat docs (docsite plan --site)
// It links the debug units of the pages with images, which hold the fences' functions, with the
// library. A row's images are <folder>/<row's file>-light.png and -dark.png; an image whose key
// (image_key.h) is the one keys.txt keeps for it, and whose PNG is there, is not rendered again.
#include "../../apps/screenshot.h"
#include "codec/deflate.h"
#include "codec/png.h"
#include "image_key.h"

#include <stdio.h>

// An image of gen/shots.inc, which docsite plan writes.
struct ShotRow {
  const char* file;                         // under the folder, without the mode: "recipes/recipes/address"
  const iw::ui::Node* (*const* fns)();      // the functions of the page's images
  iw::u32 fn;                               // this one's, in fns
  const char* state;                               // a screenshot state ("focus=#freq-week"), or ""
  iw::u32 width, height;                           // the screen
  iw::u32 box;                                     // width=, the function's box; 0 fits the box to it
  bool screen;                                     // screen: the whole screen, not the frame
  iw::u64 code;                                    // docsite's part of the key (shot_code_key)
  const char* deps;                                // the deps file of the page's debug unit
  const char* src;                                 // the page and its fence's line, for the errors
  iw::u32 line;
};

#include "shots.inc"

namespace iw::docshot {

using namespace iw::ui;

static void put32(Array<u8>& o, u32 v) {
  u8 b[4] = {(u8)(v >> 24), (u8)(v >> 16), (u8)(v >> 8), (u8)v};
  o.append(b, 4);
}

static void chunk(Array<u8>& o, const char* type, const u8* data, u32 n) {
  put32(o, n);
  usize at = o.len;
  o.append((const u8*)type, 4);
  if (n) o.append(data, n);
  put32(o, platform::util::crc32(o.data + at, n + 4));
}

static u8 paeth(u8 a, u8 b, u8 c) {
  int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
  return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

// The capture's PNG (stored, not compressed) written small: padded to an even size, so the page
// shows it at exactly half its pixels, then each row with the filter that leaves the smallest sum
// of absolute residuals, and deflate at level 9.
static bool save_compressed(Str path, Slice<const u8> stored, String& err) {
  codec::Image img;
  codec::PngError e = codec::png_decode(stored, &img);
  if (e != codec::PngError::None) {
    err.appendf("the capture is not a PNG (%s)", codec::png_error_name(e));
    return false;
  }
  // The last column and row repeat: the screen's background.
  u32 sw = (u32)img.w, sh = (u32)img.h, w = (sw + 1) & ~1u, h = (sh + 1) & ~1u, stride = w * 4;
  Array<u8> px;
  px.resize((usize)stride * h);
  for (u32 y = 0; y < h; y++)
    for (u32 x = 0; x < w; x++)
      memcpy(px.data + (usize)y * stride + x * 4, img.rgba.data + ((usize)min(y, sh - 1) * sw + min(x, sw - 1)) * 4, 4);
  Array<u8> raw, row, best_row;
  row.resize(stride);
  best_row.resize(stride);
  for (u32 y = 0; y < h; y++) {
    const u8* cur = px.data + (usize)y * stride;
    const u8* up = y ? cur - stride : nullptr;
    u64 best = ~0ull;
    u8 best_filter = 0;
    for (u8 f = 0; f < 5; f++) {
      u64 sum = 0;
      for (u32 i = 0; i < stride; i++) {
        u8 a = i >= 4 ? cur[i - 4] : 0, b = up ? up[i] : 0, c = i >= 4 && up ? up[i - 4] : 0;
        u8 pred = f == 0 ? 0 : f == 1 ? a : f == 2 ? b : f == 3 ? (u8)((a + b) / 2) : paeth(a, b, c);
        row[i] = (u8)(cur[i] - pred);
        sum += row[i] < 128 ? row[i] : 256 - row[i];
      }
      if (sum < best) {
        best = sum;
        best_filter = f;
        memcpy(best_row.data, row.data, stride);
      }
    }
    raw.push(best_filter);
    raw.append(best_row.data, stride);
  }
  Array<u8> z;
  z.push(0x78);
  z.push(0xda);
  codec::deflate(raw.slice(), &z, 9);
  put32(z, platform::util::adler32(raw.data, raw.len));
  Array<u8> o;
  static constexpr u8 kSignature[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
  o.append(kSignature, 8);
  u8 ihdr[13] = {
      (u8)(w >> 24), (u8)(w >> 16), (u8)(w >> 8), (u8)w, (u8)(h >> 24), (u8)(h >> 16), (u8)(h >> 8), (u8)h, 8, 6, 0, 0, 0};
  chunk(o, "IHDR", ihdr, 13);
  chunk(o, "IDAT", z.data, (u32)z.len);
  chunk(o, "IEND", nullptr, 0);
  isize slash = -1;
  for (usize i = 0; i < path.len(); i++)
    if (path[i] == '/') slash = (isize)i;
  if ((slash > 0 && !dir_create(sub(path, 0, (usize)slash))) || !file_write(path, o.data, o.len)) {
    err.appendf("cannot write %.*s", (int)path.len(), path.ptr);
    return false;
  }
  return true;
}

struct FrameProps {
  const Node* (*fn)();
  Str box;  // width= as a length ("480px"); empty when the fence has none
};

// The fence's function in the box the capture crops to, with a margin of the screen around it. The
// box fits the function, or with width= has that width, for a function that fills its parent, as a
// bar of w-[60%] does.
static Node* Frame(const FrameProps& p) {
  const Node* fn = p.fn();
  if (p.box.len()) fn = div("w-(--docshot-box)", fn)->var("--docshot-box", p.box);
  return div("w-fit p-3", fn)->test_id("docshot");
}

// Loads the bundled Inter (Generic::Sans) and JetBrains Mono (Generic::Mono) static faces onto a
// system FontCollection so symbols, arrows, emoji, and CJK continue to resolve via system fallback.
static text::FontCollection* load_docshot_fonts(String& err) {
  text::FontCollection* fc = text::fonts_create_system();
  for (Str path : image_key::kDocshotFonts) {
    text::Generic fam = starts_with(path, "tools/docsite/assets/fonts/JetBrainsMono")
                            ? text::Generic::Mono
                            : text::Generic::Sans;
    if (!text::fonts_add(fc, fam, false, path)) {
      err.appendf("cannot load bundled font %.*s", (int)path.len(), path.ptr);
      text::fonts_destroy(fc);
      return nullptr;
    }
  }
  Str sans = text::fonts_family_name(fc, text::Generic::Sans);
  Str mono = text::fonts_family_name(fc, text::Generic::Mono);
  if (sans != "Inter" || mono != "JetBrains Mono") {
    err.appendf("unexpected bundled font families: sans='%.*s', mono='%.*s'",
                (int)sans.len(), sans.ptr, (int)mono.len(), mono.ptr);
    text::fonts_destroy(fc);
    return nullptr;
  }
  return fc;
}

// The capture of a row, as the gallery's --screenshot does it: the debug library on the CPU canvas,
// at scale 2, in the row's state. It crops to the frame, or with screen keeps the whole screen, where
// an open dialog shows over the page outside the frame.
static bool render(const ShotRow& r, bool dark, Str path, text::FontCollection* fonts, String& err) {
  capture::Options o;
  o.width = r.width;
  o.height = r.height;
  o.scale = 2;
  o.mode = dark ? ThemeMode::Dark : ThemeMode::Light;
  o.fonts = fonts;
  if (!r.screen) o.element = "docshot";
  o.state = cstr(r.state);
  const Node* (*fn)() = r.fns[r.fn];
  ArenaScope scope(scratch());
  Slice<const u8> png;
  String box;
  if (r.box) box.appendf("%upx", r.box);
  // The screen's teardown can report an error after a capture that returned true.
  bool ok = capture::render_png(o, scratch(), png, err, [&](testing::Screen& s) { s.mount(Frame, FrameProps{fn, box.str()}); });
  if (!ok || err.len()) {
    if (!err.len()) err.append("the capture failed");
    return false;
  }
  return save_compressed(path, png, err);
}

static bool exists(Str path) {
  ArenaScope scope(scratch());
  return GetFileAttributesW(utf8_to_wide(scratch(), path)) != INVALID_FILE_ATTRIBUTES;
}

static void delete_file(Str path) {
  ArenaScope scope(scratch());
  DeleteFileW(utf8_to_wide(scratch(), path));
}

static int run(Str folder) {
  String dir(folder);
  for (u32 i = 0; i < dir.len(); i++)
    if (dir.buf.data[i] == '\\') dir.buf.data[i] = '/';
  image_key::Stamps st;
  u64 env = 0;
  if (!image_key::env_stamp(st, cstr(kLibraryDeps), cstr(kDocshotDeps), env)) {
    printf("docshot: cannot read %s or %s, the files the library and docshot compile from: build.bat docs writes them\n",
           kLibraryDeps, kDocshotDeps);
    return 1;
  }
  String font_err;
  text::FontCollection* fonts = load_docshot_fonts(font_err);
  if (!fonts) {
    printf("docshot: %s\n", font_err.c_str());
    return 1;
  }
  String keys_path, keys, rel, path;
  keys_path.appendf("%s/keys.txt", dir.c_str());
  HashMap<u64, u64> old;
  Array<u8> data;
  if (file_read(keys_path.str(), &data)) image_key::read_keys(Str((const char*)data.data, data.len), old);
  u32 rendered = 0, kept = 0, failed = 0;
  for (const ShotRow& r : kRows) {
    u64 page = 0;
    if (!image_key::deps_stamp(st, cstr(r.deps), page)) {
      printf("%s(%u): docshot: cannot read %s, the files the page's unit compiles from\n", r.src, r.line, r.deps);
      failed += 2;
      continue;
    }
    for (u32 mode = 0; mode < 2; mode++) {
      bool dark = mode == 1;
      rel.clear();
      rel.appendf("%s-%s.png", r.file, dark ? "dark" : "light");
      path.clear();
      path.appendf("%s/%s", dir.c_str(), rel.c_str());
      u64 k = image_key::key(r.code, env, page, dark);
      const u64* had = old.find(hash_of(rel.str()));
      if (had && *had == k && exists(path.str())) {
        kept++;
        image_key::write_key(keys, rel.str(), k);
        continue;
      }
      String err;
      if (!render(r, dark, path.str(), fonts, err)) {
        printf("%s(%u): docshot: %s (%s)\n", r.src, r.line, err.c_str(), rel.c_str());
        delete_file(path.str());
        failed++;
        continue;
      }
      rendered++;
      image_key::write_key(keys, rel.str(), k);
    }
  }
  text::fonts_destroy(fonts);
  if (!dir_create(dir.str()) || !file_write(keys_path.str(), keys.c_str(), keys.len())) {
    printf("docshot: cannot write %s\n", keys_path.c_str());
    failed++;
  }
  printf("docshot: %u images rendered, %u kept, %u failed\n", rendered, kept, failed);
  return failed ? 1 : 0;
}

}  // namespace iw::docshot

int main(int argc, char** argv) {
  if (argc != 2) {
    fprintf(stderr, "usage: docshot <folder>\n");
    return 2;
  }
  return iw::docshot::run(iw::cstr(argv[1]));
}
