#pragma once
// Shared private validation, CBDT strike-index cache, and per-glyph lookup helpers for supported
// color tables (COLR v0 + CPAL, sbix v1 PNG strikes, CBLC/CBDT v3 PNG strikes). Kept in sync with
// ColrLayers::find, sbix::lookup, and cbdt::Lookup.
#include "text/colr_v0_private.h"
#include "text/font.h"
#include "text/internal/cbdt.h"
#include "text/internal/sbix.h"

namespace iw::text::cbdt {

// Lazily prepares and caches the validated CBLC strike bitmap directly on Font so shaping,
// fallback, and atlas rasterization share a single index for both collection and standalone fonts.
struct Cache {
  static Lookup get(const Font& f) {
    if (!(f.color & ColorCbdt) || !f.data) return Lookup(nullptr, 0, nullptr, 0, 0);
    if (!f.cbdt_ready) {
      Lookup built(f.data + f.cblc, f.cblc_len, f.data + f.cbdt, f.cbdt_len, f.num_glyphs);
      f.cbdt_strikes = built.strike_count();
      u32 words = (f.cbdt_strikes + 63) / 64;
      if (words) {
        f.cbdt_valid.resize(words);
        memcpy(f.cbdt_valid.data, built.valid_bits(), words * sizeof(u64));
      }
      f.cbdt_ready = true;
      return built;
    }
    return Lookup(f.data + f.cblc, f.data + f.cbdt, f.cbdt_len, f.num_glyphs, f.cbdt_strikes, f.cbdt_valid.data,
                  f.cbdt_valid.len);
  }
};

}  // namespace iw::text::cbdt

namespace iw::text::detail {

constexpr u16 kMaxColrLayers = 256;

inline u16 color_be16(const u8* p) { return (u16)((u32)p[0] << 8 | p[1]); }
inline u32 color_be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

// Validates that COLR + CPAL carry usable v0 layer records and palette 0 (matching ColrLayers::find).
inline bool valid_colr_v0(Slice<const u8> colr, Slice<const u8> cpal) {
  if (colr.len < 14 || cpal.len < 12) return false;
  u16 colr_ver = color_be16(colr.data), cpal_ver = color_be16(cpal.data);
  if (colr_ver > 1 || cpal_ver > 1) return false;
  u32 header = colr_ver ? 34u : 14u;
  u32 bases = color_be16(colr.data + 2), layer_count = color_be16(colr.data + 12);
  u32 base_at = color_be32(colr.data + 4), layer_at = color_be32(colr.data + 8);
  if (!bases || !layer_count || colr.len < header || base_at < header || layer_at < header) return false;
  if (base_at > colr.len || 6u * bases > colr.len - base_at) return false;
  if (layer_at > colr.len || 4u * layer_count > colr.len - layer_at) return false;

  u32 entries = color_be16(cpal.data + 2), palettes = color_be16(cpal.data + 4);
  u32 colors = color_be16(cpal.data + 6), color_at = color_be32(cpal.data + 8);
  if (!entries || !palettes || !colors) return false;
  if (2u * palettes > cpal.len - 12 || color_at < 12u + 2u * palettes) return false;
  if (color_at > cpal.len || 4u * colors > cpal.len - color_at) return false;
  u32 start = color_be16(cpal.data + 12);
  return start <= colors && entries <= colors - start;
}

// Validates an sbix v1 table directory (matching sbix::lookup).
inline bool valid_sbix(Slice<const u8> table) {
  if (table.len < 8 || color_be16(table.data) != 1) return false;
  u16 flags = color_be16(table.data + 2);
  u32 count = color_be32(table.data + 4);
  if ((flags != 1 && flags != 3) || !count || count > sbix::kMaxStrikes || count > (table.len - 8) / 4) return false;
  u32 min_off = 8u + 4u * count;
  for (u32 i = 0; i < count; ++i) {
    u32 start = color_be32(table.data + 8 + 4 * i);
    if (start < min_off || start >= table.len) return false;
  }
  return true;
}

// Validates CBLC/CBDT v3 headers and at least one horizontal 32-bit strike (matching cbdt::Lookup).
inline bool valid_cbdt(Slice<const u8> cblc, Slice<const u8> cbdt) {
  if (cblc.len < 8 || cbdt.len < 4) return false;
  if (color_be32(cblc.data) != 0x00030000u || color_be32(cbdt.data) != 0x00030000u) return false;
  u32 strikes = color_be32(cblc.data + 4);
  if (!strikes || strikes > 1024 || strikes > (cblc.len - 8) / 48) return false;
  u32 min_off = 8u + strikes * 48u;
  for (u32 i = 0; i < strikes; ++i) {
    const u8* s = cblc.data + 8 + i * 48;
    if (!s[44] || !s[45] || s[46] != 32 || s[47] != 1) continue;
    u32 off = color_be32(s), sz = color_be32(s + 4), sub_count = color_be32(s + 8);
    if (off < min_off || off > cblc.len || sz > cblc.len - off) continue;
    if (sub_count && sub_count <= sz / 8 && sub_count <= 4096) return true;
  }
  return false;
}

// True when f holds a supported color glyph entry (COLR v0 layers, sbix PNG, or CBDT v3 PNG) for gid.
inline bool font_has_color_glyph(const Font& f, u16 gid, u16 ppem = 16) {
  if (!f.color || !gid || gid >= f.num_glyphs) return false;
  if (f.color & ColorLayers) {
    ColrLayers layers =
        ColrLayers::find({f.data + f.colr, f.colr_len}, {f.data + f.cpal, f.cpal_len}, f.num_glyphs, gid, 0, kMaxColrLayers);
    ColrLayer layer;
    if (layers.next({}, &layer)) return true;
  }
  u16 query_ppem = ppem ? ppem : (u16)16;
  constexpr u8 kPngSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
  if (f.color & ColorSbix) {
    sbix::BitmapView v = sbix::lookup(f.data + f.sbix, f.sbix_len, f.num_glyphs, gid, query_ppem);
    if (v.data && v.tag == ot_tag('p', 'n', 'g', ' ') && v.size >= sizeof kPngSig && memcmp(v.data, kPngSig, sizeof kPngSig) == 0)
      return true;
  }
  if (f.color & ColorCbdt) {
    cbdt::Lookup index = cbdt::Cache::get(f);
    if (index.lookup(gid, query_ppem).png) return true;
  }
  return false;
}

}  // namespace iw::text::detail
