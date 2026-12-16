#include <dlfcn.h>

namespace iw::text::native_shape {
namespace {
// The small stable C ABI used here is optional at runtime. No development package or link dependency.
struct Blob;
struct Face;
struct HbFont;
struct Buffer;
struct Info { u32 glyph, mask, cluster, reserved[2]; };
struct Position { i32 advance_x, advance_y, offset_x, offset_y; u32 reserved; };
struct Feature { u32 tag, value, start, end; };
struct Hb {
  Blob* (*blob_create)(const char*, unsigned, int, void*, void(*)(void*));
  void (*blob_destroy)(Blob*);
  Face* (*face_create)(Blob*, unsigned);
  void (*face_destroy)(Face*);
  HbFont* (*font_create)(Face*);
  void (*font_destroy)(HbFont*);
  void (*ot_font_set_funcs)(HbFont*);
  Buffer* (*buffer_create)();
  void (*buffer_destroy)(Buffer*);
  void (*buffer_add_utf32)(Buffer*, const u32*, int, unsigned, int);
  void (*buffer_set_script)(Buffer*, u32);
  void (*buffer_set_direction)(Buffer*, int);
  void (*shape)(HbFont*, Buffer*, const Feature*, unsigned);
  Info* (*buffer_get_glyph_infos)(Buffer*, unsigned*);
  Position* (*buffer_get_glyph_positions)(Buffer*, unsigned*);
  int (*buffer_allocation_successful)(Buffer*);
  void* lib = nullptr;
  bool ready = false;
  Hb() {
    lib = dlopen("libharfbuzz.so.0", RTLD_LOCAL | RTLD_LAZY);
    if (!lib) return;
#define IW_HB(name) if (!(name = reinterpret_cast<decltype(name)>(dlsym(lib, "hb_" #name)))) { dlclose(lib); return; }
    IW_HB(blob_create); IW_HB(blob_destroy); IW_HB(face_create); IW_HB(face_destroy);
    IW_HB(font_create); IW_HB(font_destroy); IW_HB(ot_font_set_funcs);
    IW_HB(buffer_create); IW_HB(buffer_destroy); IW_HB(buffer_add_utf32);
    IW_HB(buffer_set_script); IW_HB(buffer_set_direction); IW_HB(shape);
    IW_HB(buffer_get_glyph_infos); IW_HB(buffer_get_glyph_positions); IW_HB(buffer_allocation_successful);
#undef IW_HB
    ready = true;
  }
  // Cached native faces may be released during static destruction; keep a successful load alive.
};

}  // namespace

bool run(FaceHandle& h, const ShapeChar* chars, u32 n, u32 script, bool rtl, const ShapeParams& p,
         Arena& a, Array<Glyph>* out) {
  if (!n) return false;
  static Hb hb;
  if (!hb.ready) return false;
  const Font& f = *h.font;
  auto* font = static_cast<HbFont*>(h.object);
  if (!font) {
    Blob* blob = hb.blob_create((const char*)f.data, f.size, 1 /* read-only */, nullptr, nullptr);
    Face* face = hb.face_create(blob, h.index);
    font = hb.font_create(face);
    hb.ot_font_set_funcs(font);
    hb.face_destroy(face);
    hb.blob_destroy(blob);
    h.object = font;
    h.release = [](void* obj) { hb.font_destroy(static_cast<HbFont*>(obj)); };
  }
  Buffer* buffer = hb.buffer_create();
  u32* s = arena_array<u32>(a, n);
  for (u32 j = 0; j < n; j++) s[j] = chars[j].cp;
  hb.buffer_add_utf32(buffer, s, (int)n, 0, (int)n);
  hb.buffer_set_direction(buffer, rtl ? 5 /* RTL */ : 4 /* LTR */);
  // OT 'deva' -> ISO 15924 'Deva'; N'Ko's tags differ.
  u32 iso = script == ot_tag('n', 'k', 'o', ' ') ? ot_tag('N', 'k', 'o', 'o') : script & ~(1u << 29);
  hb.buffer_set_script(buffer, iso);
  Feature settings[] = {{ot_tag('k','e','r','n'), !!(p.features & FeatureKern), 0, ~0u},
      {ot_tag('l','i','g','a'), !!(p.features & FeatureLiga) && !p.letter_spacing, 0, ~0u},
      {ot_tag('t','n','u','m'), !!(p.features & FeatureTnum), 0, ~0u}};
  hb.shape(font, buffer, settings, IW_COUNT(settings));
  unsigned len = 0, positions = 0;
  Info* info = hb.buffer_get_glyph_infos(buffer, &len);
  Position* pos = hb.buffer_get_glyph_positions(buffer, &positions);
  bool ok = info && pos && len && len == positions && hb.buffer_allocation_successful(buffer);
  f32 scale = font_scale(f, p.size);
  u32 g0 = out->len;
  for (u32 j = 0; ok && j < len; j++) {
    // A right to left buffer comes out in visual order: read backwards, logical order.
    u32 k = rtl ? len - 1 - j : j;
    if (info[k].glyph >= f.num_glyphs || info[k].cluster >= n) { ok = false; break; }
    Glyph g{.id = (u16)info[k].glyph, .advance = pos[k].advance_x * scale, .ch = info[k].cluster};
    glyph_offset_add(g, pos[k].offset_x * scale, -pos[k].offset_y * scale);
    out->push(g);
  }
  if (!ok) out->len = g0;
  hb.buffer_destroy(buffer);
  return ok;
}
}  // namespace iw::text::native_shape
