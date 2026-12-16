// Cascade (see cascade.h). Sections: interning, custom properties and value evaluation, selector
// matching, computing a style from the winning declarations, the resolution cache, the tree walk.
#include "ui/cascade.h"
#include "ui/diagnostics_internal.h"
#include "ui/layout.h"
#include "ui/paint.h"
#include "text/bidi.h"

namespace iw::ui {

namespace detail {
struct ScreenSinkEntry {
  const Document* doc;
  UnknownClassSink sink;
};
static thread_local Array<ScreenSinkEntry> screen_sinks;

void set_unknown_class_sink(const Document* doc, UnknownClassSink sink) {
  if (sink) {
    screen_sinks.push({doc, sink});
    return;
  }
  for (u32 i = 0; i < screen_sinks.len; i++) {
    if (screen_sinks[i].doc != doc) continue;
    screen_sinks.remove_swap(i);
    if (!screen_sinks.len) screen_sinks.release();
    return;
  }
}

static UnknownClassSink* unknown_class_sink(const Document* doc) {
  for (auto& entry : screen_sinks) if (entry.doc == doc) return &entry.sink;
  return nullptr;
}

static bool dir_auto_control(const Element* el) { return el->tag == Tag::Input || el->tag == Tag::TextArea; }

// The first strong character of s: DirAutoLtr, DirAutoRtl or DirAutoNeutral. ASCII letters are the
// only strong characters below U+0080.
static u8 dir_auto_text(Str s) {
  for (usize i = 0, n = s.len(); i < n;) {
    u8 b = (u8)s[i];
    if (b < 0x80) {
      i++;
      if ((u32)((b | 0x20) - 'a') < 26u) return DirAutoLtr;
      continue;
    }
    u32 cp;
    i += utf8_decode(s.ptr + i, n - i, &cp);
    text::BidiClass c = text::char_bidi_class(cp);
    if (c == text::BidiClass::L) return DirAutoLtr;
    if (c == text::BidiClass::R || c == text::BidiClass::AL) return DirAutoRtl;
  }
  return DirAutoNeutral;
}

// The walk behind dir_auto: el's text and its descendants' in tree order until a strong character,
// not entering descendants with their own dir attribute or text controls.
static u8 dir_auto_scan(const Element* root) {
  if (dir_auto_control(root)) return DirAutoNeutral;
  const Element* e = root;
  while (e) {
    if (e == root || (!dir_auto_control(e) && !find_attr(e, "dir"))) {
      if (e->tag == Tag::Text && e->text.len())
        if (u8 d = dir_auto_text(e->text); d != DirAutoNeutral) return d;
      if (e->first) {
        e = e->first;
        continue;
      }
    }
    while (e != root && !e->next) e = e->parent;
    if (e == root) break;
    e = e->next;
  }
  return DirAutoNeutral;
}

// The cached result while the style module keeps it (StyleTrack::flags), else a walk.
u8 dir_auto(const Element* el) {
  if (u32 f = (el->style_track.flags & kStyleFlagDirAuto) >> kStyleFlagDirAutoShift) return (u8)f;
  return dir_auto_scan(el);
}
}  // namespace detail

namespace cascade_impl {

// ---------------------------------------------------------------------------------------------
// Memory. Interned objects (styles, shadow lists, scopes, custom property lists and their texts,
// lists of contributed rules, pseudo-element styles) are heap blocks behind a header: their intern
// chain and a reference count. References come from elements (style, style_scope, pseudo), from the
// cache (its keys and values) and from other objects (a scope holds its base scope and its custom
// property list, a list its texts, a style its shadows...). Nothing is freed while a resolution
// runs: a sweep (resolve_styles above the memory budget, or style_sweep) evicts the cache entries
// not used since the previous sweep, then frees what nothing references. The memory of styles and
// pseudo-element styles, whose addresses other modules compare, goes one sweep later
// (style_generation).

Arena g_style_arena;  // process lifetime: parsed theme values

enum ObjKind : u8 {
  KindPseudo, KindScope, KindVars, KindRules, KindStyle, KindShadow, KindScrollbar, KindText, KindGradient, KindObjectPosition, KindCount
};

struct Obj {
  Obj* next;  // intern chain (same hash)
  u64 hash;
  u32 refs;
  u32 bytes;    // the allocation, header included
  u8 kind;
  bool pinned;  // never freed (default_style, root_scope, the public intern functions)
  bool local = false;  // element-owned numeric style, never a resolution cache key
  u8 pad;
  u32 hit_key;  // styles: hit_key()
};
static_assert(sizeof(Obj) == 32, "objects follow their header at 16-byte alignment");

struct ObjTable {
  HashMap<u64, Obj*> map;
  u32 count = 0;
  usize bytes = 0;
};

// Process lifetime (no destructors at exit: what they hold stays reachable for leak checkers).
[[clang::no_destroy]] ObjTable g_objs[KindCount];
[[clang::no_destroy]] Array<Obj*> g_quarantine;  // freed styles and pseudo-element styles, released by the next sweep
usize g_quarantine_bytes = 0;
u32 g_generation = 0;      // style_generation()

IW_INLINE Obj* obj_of(const void* p) { return (Obj*)p - 1; }

// memcpy for possibly empty sources (an empty Str may have a null pointer).
IW_INLINE void copy_bytes(void* dst, const void* src, usize n) {
  if (n) memcpy(dst, src, n);
}
IW_INLINE void retain(const void* p) {
  if (p) obj_of(p)->refs++;
}
IW_INLINE void release(const void* p) {
  if (!p) return;
  Obj* o = obj_of(p);
  IW_ASSERT(o->refs > 0);
  o->refs--;
}

// Allocates an object and adds it to the intern table of its kind.
void* obj_new(u8 kind, usize size, u64 hash) {
  Obj* o = (Obj*)heap_alloc_zero(sizeof(Obj) + size);
  o->hash = hash;
  o->bytes = (u32)(sizeof(Obj) + size);
  o->kind = kind;
  ObjTable& t = g_objs[kind];
  Obj*& head = t.map.get_or_add(hash);
  o->next = head;
  head = o;
  t.count++;
  t.bytes += o->bytes;
  return o + 1;
}

template<typename F> void* obj_find(u8 kind, u64 hash, F&& same) {
  Obj* const* head = g_objs[kind].map.find(hash);
  for (Obj* o = head ? *head : nullptr; o; o = o->next)
    if (same((const void*)(o + 1))) return o + 1;
  return nullptr;
}

void obj_unlink(Obj* o) {
  ObjTable& t = g_objs[o->kind];
  Obj** head = t.map.find(o->hash);
  IW_ASSERT(head);
  Obj** p = head;
  while (*p != o) p = &(*p)->next;
  *p = o->next;
  if (!*head) t.map.remove(o->hash);
  t.count--;
  t.bytes -= o->bytes;
}

// Interning. Styles are compared and hashed as bytes, so they are first copied field by field into
// zeroed memory (padding bytes are not copied by assignments, and -0.0 becomes 0.0).

IW_INLINE f32 cf(f32 v) { return v + 0.0f; }

void canon_len(Length& d, const Length& s) {
  d.px = cf(s.px);
  d.pct = cf(s.pct);
  d.kind = s.kind;
  d.zero_pct = s.zero_pct;
}

void canon_text(TextStyle& d, const TextStyle& s) {
  d.color = s.color;
  d.family = s.family;
  d.weight = s.weight;
  d.italic = s.italic;
  d.tabular_nums = s.tabular_nums;
  d.align = s.align;
  d.transform = s.transform;
  d.white_space = s.white_space;
  d.word_break = s.word_break;
  d.overflow_wrap = s.overflow_wrap;
  d.direction = s.direction;
  d.size = cf(s.size);
  d.line_height = cf(s.line_height);
  d.line_height_ratio = cf(s.line_height_ratio);
  d.letter_spacing = cf(s.letter_spacing);
  d.decoration_lines = s.decoration_lines;
  d.decoration_style = s.decoration_style;
  d.decoration_color = s.decoration_color;
  d.decoration_thickness = cf(s.decoration_thickness);
  d.underline_offset = cf(s.underline_offset);
  d.placeholder = s.placeholder;
  d.selection_bg = s.selection_bg;
  d.selection_fg = s.selection_fg;
  d.fill = s.fill;
  d.stroke = s.stroke;
  d.stroke_width = cf(s.stroke_width);
  d.caret = s.caret;
  d.accent = s.accent;
  d.border_collapse = s.border_collapse;
  d.caption_bottom = s.caption_bottom;
  d.list_type = s.list_type;
  d.list_inside = s.list_inside;
  d.text_box_edge = s.text_box_edge;
  d.border_spacing_x = cf(s.border_spacing_x);
  d.border_spacing_y = cf(s.border_spacing_y);
}
static_assert(sizeof(TextStyle) == 84, "TextStyle changed: update canon_text()");

void canon_style(Style& d, const Style& s) {
  const LayoutStyle& l = s.layout;
  LayoutStyle& o = d.layout;
  o.display = l.display;
  o.position = l.position;
  o.box_sizing = l.box_sizing;
  o.flex_direction = l.flex_direction;
  o.flex_wrap = l.flex_wrap;
  o.justify_content = l.justify_content;
  o.align_items = l.align_items;
  o.align_self = l.align_self;
  o.align_content = l.align_content;
  o.justify_items = l.justify_items;
  o.justify_self = l.justify_self;
  o.overflow_x = l.overflow_x;
  o.overflow_y = l.overflow_y;
  o.grid_auto_flow = l.grid_auto_flow;
  o.table_fixed = l.table_fixed;
  o.vertical_align = l.vertical_align;
  o.list_item = l.list_item;
  canon_len(o.width, l.width);
  canon_len(o.height, l.height);
  canon_len(o.min_width, l.min_width);
  canon_len(o.min_height, l.min_height);
  canon_len(o.max_width, l.max_width);
  canon_len(o.max_height, l.max_height);
  o.aspect_ratio = cf(l.aspect_ratio);
  for (u32 i = 0; i < 4; i++) {
    canon_len(o.inset[i], l.inset[i]);
    canon_len(o.margin[i], l.margin[i]);
    canon_len(o.padding[i], l.padding[i]);
    o.border[i] = cf(l.border[i]);
  }
  canon_len(o.gap_row, l.gap_row);
  canon_len(o.gap_column, l.gap_column);
  o.flex_grow = cf(l.flex_grow);
  o.flex_shrink = cf(l.flex_shrink);
  canon_len(o.flex_basis, l.flex_basis);
  o.order = l.order;
  o.grid_template_columns = l.grid_template_columns;
  o.grid_template_rows = l.grid_template_rows;
  o.grid_auto_columns = l.grid_auto_columns;
  o.grid_auto_rows = l.grid_auto_rows;
  o.grid_column_start = l.grid_column_start;
  o.grid_column_end = l.grid_column_end;
  o.grid_row_start = l.grid_row_start;
  o.grid_row_end = l.grid_row_end;
  canon_text(d.text, s.text);
  d.cursor = s.cursor;
  d.visibility = s.visibility;
  d.pointer_events = s.pointer_events;
  d.background = s.background;
  for (u32 i = 0; i < 4; i++) d.border_color[i] = s.border_color[i], d.radius[i] = cf(s.radius[i]);
  d.border_style = s.border_style;
  d.shadows = s.shadows;
  d.gradient = s.gradient;
  d.opacity = cf(s.opacity);
  d.outline_style = s.outline_style;
  d.outline_width = cf(s.outline_width);
  d.outline_offset = cf(s.outline_offset);
  d.outline_color = s.outline_color;
  d.has_transform = s.has_transform;
  canon_len(d.transform.translate_x, s.transform.translate_x);
  canon_len(d.transform.translate_y, s.transform.translate_y);
  d.transform.scale_x = cf(s.transform.scale_x);
  d.transform.scale_y = cf(s.transform.scale_y);
  d.transform.rotate = cf(s.transform.rotate);
  d.transform.skew_x = cf(s.transform.skew_x);
  d.transform.skew_y = cf(s.transform.skew_y);
  canon_len(d.transform.origin_x, s.transform.origin_x);
  canon_len(d.transform.origin_y, s.transform.origin_y);
  d.z_index = s.z_index;
  d.z_auto = s.z_auto;
  d.isolate = s.isolate;
  d.clip_all = s.clip_all;
  d.user_select = s.user_select;
  d.text_overflow = s.text_overflow;
  d.line_clamp = s.line_clamp;
  d.text_box_trim = s.text_box_trim;
  d.touch_action = s.touch_action;
  d.field_sizing_content = s.field_sizing_content;
  d.object_fit = s.object_fit;
  d.object_position = s.object_position;
  d.bg_position = s.bg_position;
  d.bg_clip_text = s.bg_clip_text;
  d.scroll_fade = s.scroll_fade;
  d.blur = cf(s.blur);
  d.backdrop_blur = cf(s.backdrop_blur);
  d.transition_props = s.transition_props;
  d.transition_ms = cf(s.transition_ms);
  d.transition_delay_ms = cf(s.transition_delay_ms);
  d.transition_easing = s.transition_easing;
  const Animation& a = s.animation;
  Animation& b = d.animation;
  b.name = a.name;
  b.fill = a.fill;
  b.iterations = a.iterations;
  b.duration_ms = cf(a.duration_ms);
  b.delay_ms = cf(a.delay_ms);
  b.easing = a.easing;
  b.opacity = cf(a.opacity);
  b.scale = cf(a.scale);
  b.rotate = cf(a.rotate);
  canon_len(b.translate_x, a.translate_x);
  canon_len(b.translate_y, a.translate_y);
  b.direction = a.direction;
  d.scrollbar = s.scrollbar;
}

const ScrollbarStyle* scrollbar_intern(const ScrollbarStyle& sa) {
  alignas(ScrollbarStyle) u8 bytes[sizeof(ScrollbarStyle)] = {};
  ScrollbarStyle& sd = *(ScrollbarStyle*)bytes;
  sd.gutter = sa.gutter;
  for (u32 st = 0; st < 3; st++) {
    sd.size[st][0] = cf(sa.size[st][0]);
    sd.size[st][1] = cf(sa.size[st][1]);
    sd.thumb[st] = sa.thumb[st];
    sd.track[st] = sa.track[st];
  }
  sd.corner = sa.corner;
  sd.thumb_set = sa.thumb_set;
  sd.hidden = sa.hidden;
  sd.show = sa.show;
  sd.thumb_radius = cf(sa.thumb_radius);
  sd.track_radius = cf(sa.track_radius);
  for (u32 i = 0; i < 4; i++) sd.padding[i] = cf(sa.padding[i]), sd.margin[i] = cf(sa.margin[i]);
  sd.min_thumb = cf(sa.min_thumb);
  sd.fade_ms = cf(sa.fade_ms);
  sd.delay_ms = cf(sa.delay_ms);
  u64 h = hash_bytes(bytes, sizeof bytes);
  void* p = obj_find(KindScrollbar, h, [&](const void* hit) { return !memcmp(hit, bytes, sizeof bytes); });
  if (!p) memcpy(p = obj_new(KindScrollbar, sizeof bytes, h), bytes, sizeof bytes);
  return (const ScrollbarStyle*)p;
}
// The style contract grows additively: a new field must be added to canon_style() (and computed
// in finalize()), or styles differing only in it would be merged.
static_assert(sizeof(Style) == 712, "Style changed: update canon_style()");
static_assert(sizeof(ScrollbarStyle) == 108, "ScrollbarStyle changed: update scrollbar_intern()");

// What hit testing reads beyond the layout inputs (s canonical: padding zeroed): the shape,
// visibility and pointer-events of the box, its transform and its stacking.
struct HitInputs {
  f32 radius[4];
  Transform transform;
  i32 z_index;
  u8 flags[6];
};
void hit_inputs(const Style& s, HitInputs* k) {
  memset(k, 0, sizeof *k);
  memcpy(k->radius, s.radius, sizeof k->radius);
  if (s.has_transform) k->transform = s.transform;
  k->z_index = s.z_index;
  k->flags[0] = (u8)s.visibility;
  k->flags[1] = (u8)s.pointer_events;
  k->flags[2] = s.has_transform;
  k->flags[3] = s.z_auto;
  k->flags[4] = s.clip_all;
  k->flags[5] = s.opacity < 1 || s.has_transform || s.isolate || s.blur > 0 || s.backdrop_blur > 0;  // a context
}
// Their hash: different keys, different inputs (equal keys are compared field by field).
u32 hit_key(const Style& s) {
  HitInputs k;
  hit_inputs(s, &k);
  return (u32)hash_bytes(&k, sizeof k);
}

void retain_style_parts(const Style& s) {
  retain(s.scrollbar);
  retain(s.shadows);
  retain(s.gradient);
  retain(s.object_position);
  retain(s.bg_position);
}

void release_style_parts(const Style& s) {
  release(s.scrollbar);
  release(s.shadows);
  release(s.gradient);
  release(s.object_position);
  release(s.bg_position);
}

const Style* style_intern(const Style& s) {
  alignas(Style) u8 buf[sizeof(Style)];
  memset(buf, 0, sizeof buf);
  canon_style(*(Style*)buf, s);
  u64 h = hash_bytes(buf, sizeof buf);
  if (void* hit = obj_find(KindStyle, h, [&](const void* p) { return memcmp(p, buf, sizeof buf) == 0; }))
    return (const Style*)hit;
  Style* out = (Style*)obj_new(KindStyle, sizeof(Style), h);
  memcpy((void*)out, buf, sizeof buf);
  obj_of(out)->hit_key = hit_key(*out);
  retain_style_parts(*out);
  return out;
}

// Alternate private snapshots: transitions can compare against the previous computed style.
// Neither the live number nor the resulting style is a global intern or memo-table entry.
const Style* numeric_style(Element* el, detail::NumericData& data, const Style& s) {
  alignas(Style) u8 bytes[sizeof(Style)] = {};
  canon_style(*(Style*)bytes, s);
  const Style* old = computed_style(el);
  if (old && memcmp(old, bytes, sizeof bytes) == 0) return old;
  const Style*& slot = data.styles[old && old == data.styles[0] ? 1 : 0];
  if (!slot) {
    Obj* o = (Obj*)heap_alloc_zero(sizeof(Obj) + sizeof(Style));
    o->local = true;
    o->bytes = sizeof(Obj) + sizeof(Style);
    data.snapshot_bytes += o->bytes;
    slot = (Style*)(o + 1);
  } else {
    IW_ASSERT(obj_of(slot)->refs == 0);
    release_style_parts(*slot);
  }
  memcpy((void*)slot, bytes, sizeof bytes);
  obj_of(slot)->hit_key = hit_key(*slot);
  retain_style_parts(*slot);
  // Two updates before layout/paint may reuse the address they last saw.
  layout_style_updated(el);
  paint_style_updated(el);
  return slot;
}

const ShadowList* shadows_intern(const Shadow* layers, u32 count) {
  if (count == 0) return nullptr;
  ArenaScope scope(scratch());
  usize n = count * sizeof(Shadow);
  Shadow* c = (Shadow*)arena_alloc_zero(scratch(), n, alignof(Shadow));
  for (u32 i = 0; i < count; i++) {
    c[i].x = cf(layers[i].x), c[i].y = cf(layers[i].y), c[i].blur = cf(layers[i].blur);
    c[i].spread = cf(layers[i].spread), c[i].color = layers[i].color, c[i].inset = layers[i].inset;
    c[i].source = layers[i].source;
  }
  u64 h = hash_bytes(c, n, count);
  if (void* hit = obj_find(KindShadow, h, [&](const void* p) {
        const ShadowList* l = (const ShadowList*)p;
        return l->count == count && memcmp(l->layers, c, n) == 0;
      }))
    return (const ShadowList*)hit;
  ShadowList* list = (ShadowList*)obj_new(KindShadow, sizeof(ShadowList) + n, h);
  Shadow* stored = (Shadow*)(list + 1);
  memcpy((void*)stored, c, n);
  list->layers = stored;
  list->count = (u16)count;
  return list;
}

// Gradients compare and hash as bytes too: the fields and stops are copied into zeroed memory.
const Gradient* gradient_intern(const Gradient& g) {
  ArenaScope scope(scratch());
  usize n = sizeof(Gradient) + g.count * sizeof(ColorStop);
  u8* buf = (u8*)arena_alloc_zero(scratch(), n, alignof(Gradient));
  Gradient* c = (Gradient*)buf;
  c->kind = g.kind, c->space = g.space, c->hue = g.hue, c->corner = g.corner, c->angle = cf(g.angle);
  c->circle = g.circle, c->extent = g.extent;
  canon_len(c->radius_x, g.radius_x);
  canon_len(c->radius_y, g.radius_y);
  canon_len(c->center_x, g.center_x);
  canon_len(c->center_y, g.center_y);
  canon_len(c->size_x, g.size_x);
  canon_len(c->size_y, g.size_y);
  c->above = g.above;
  c->repeat = g.repeat;
  c->count = g.count;
  ColorStop* stops = (ColorStop*)(buf + sizeof(Gradient));
  for (u32 i = 0; i < g.count; i++) {
    stops[i].color = g.stops[i].color;
    canon_len(stops[i].pos, g.stops[i].pos);
    stops[i].exact = g.stops[i].exact;
    if (g.stops[i].exact)
      for (u32 k = 0; k < 3; k++) stops[i].oklab[k] = cf(g.stops[i].oklab[k]);
  }
  u64 h = hash_bytes(buf, n, g.count);  // with stops null: interned ones point at their own copy
  usize at = offsetof(Gradient, stops), after = at + sizeof(const ColorStop*);
  if (void* hit = obj_find(KindGradient, h, [&](const void* p) {
        const u8* o = (const u8*)p;
        return ((const Gradient*)p)->count == g.count && memcmp(o, buf, at) == 0 &&
               memcmp(o + after, buf + after, n - after) == 0;
      }))
    return (const Gradient*)hit;
  Gradient* out = (Gradient*)obj_new(KindGradient, n, h);
  memcpy((void*)out, buf, n);
  out->stops = (const ColorStop*)(out + 1);
  retain(out->above);
  return out;
}

}  // namespace cascade_impl

const Style* intern_style(const Style& s) {
  const Style* r = cascade_impl::style_intern(s);
  cascade_impl::obj_of(r)->pinned = true;
  return r;
}

const ShadowList* intern_shadows(const Shadow* layers, u32 count) {
  const ShadowList* r = cascade_impl::shadows_intern(layers, count);
  if (r) cascade_impl::obj_of(r)->pinned = true;
  return r;
}

const Style* default_style() {
  static const Style* s = intern_style(Style{});
  return s;
}

namespace cascade_impl {

// A custom property value (CSS text), interned: lists of them compare by pointer. It keeps its
// parsed forms (in its own memory: the pointers stay valid while lookups add other texts) and the
// custom properties it reads (values that use var() resolve where they are used).
struct VarText {
  u32 len;
  u16 nrefs;
  bool color_tried, color_ok, length_tried;
  ColorVal color;
  const Expr* length;
  ClassMemory memory;  // what parsing it allocated
  // The characters (null-terminated) follow, then the ids of the custom properties it reads.
  const char* chars() const { return (const char*)(this + 1); }
  const u16* refs() const { return (const u16*)align_up((uintptr_t)(chars() + len + 1), alignof(u16)); }
};

IW_INLINE VarText* text_of(Str s) { return (VarText*)s.ptr - 1; }

Str text_intern(Str s) {
  u64 h = s.len() ? hash_bytes(s.ptr, s.len()) : 0;
  if (void* hit = obj_find(KindText, h, [&](const void* p) {
        const VarText* t = (const VarText*)p;
        return t->len == s.len() && memcmp(t->chars(), s.ptr, s.len()) == 0;
      }))
    return Str(((const VarText*)hit)->chars(), s.len());
  u16 refs[64];
  u32 nrefs;
  css_text_var_refs(s, refs, &nrefs, IW_COUNT(refs));
  VarText* t = (VarText*)obj_new(KindText, sizeof(VarText) + s.len() + 2 + nrefs * sizeof(u16), h);
  t->len = (u32)s.len();
  t->nrefs = (u16)nrefs;
  char* chars = (char*)(t + 1);
  copy_bytes(chars, s.ptr, s.len());
  chars[s.len()] = 0;
  copy_bytes((void*)t->refs(), refs, nrefs * sizeof(u16));
  return Str(chars, s.len());
}

// A list of custom properties sorted by id whose values are interned texts: an element's own
// (StyleScope::vars, its inline ones in cache keys) or the values an element reads from its
// ancestors (cache keys). The ScopeVars follow the header.
struct VarList {
  u32 count;
  bool tokens;  // sets inkwell ui theme tokens
  u64 bloom;    // var_bloom_bit() of the other ids
  const ScopeVar* items() const { return (const ScopeVar*)(this + 1); }
};
static_assert(sizeof(VarList) == 16, "ScopeVars follow at 8-byte alignment");

IW_INLINE const VarList* varlist_of(const ScopeVar* v) { return (const VarList*)v - 1; }
IW_INLINE void vars_retain(const ScopeVar* v) {
  if (v) retain(varlist_of(v));
}
IW_INLINE void vars_release(const ScopeVar* v) {
  if (v) release(varlist_of(v));
}

const ScopeVar* vars_intern(const ScopeVar* vars, u32 count) {
  if (count == 0) return nullptr;
  u64 h = hash_u64(count);
  for (u32 i = 0; i < count; i++) h = hash_combine(h, hash_combine(vars[i].id, (u64)(uintptr_t)vars[i].value.ptr));
  if (void* hit = obj_find(KindVars, h, [&](const void* p) {
        const VarList* l = (const VarList*)p;
        if (l->count != count) return false;
        for (u32 i = 0; i < count; i++)
          if (l->items()[i].id != vars[i].id || l->items()[i].value.ptr != vars[i].value.ptr) return false;
        return true;
      }))
    return ((const VarList*)hit)->items();
  VarList* l = (VarList*)obj_new(KindVars, sizeof(VarList) + count * sizeof(ScopeVar), h);
  l->count = count;
  ScopeVar* items = (ScopeVar*)(l + 1);
  for (u32 i = 0; i < count; i++) {
    items[i] = vars[i];
    retain(text_of(vars[i].value));
    if (var_token(vars[i].id) >= 0) l->tokens = true;
    else l->bloom |= var_bloom_bit(vars[i].id);
  }
  return items;
}

// Scopes are interned without `base` (derived: the scope without custom properties) and `hash`.
const StyleScope* scope_intern(const StyleScope& s) {
  alignas(StyleScope) u8 buf[sizeof(StyleScope)];
  memset(buf, 0, sizeof buf);
  StyleScope* c = (StyleScope*)buf;
  canon_text(c->text, s.text);
  c->cursor = s.cursor;
  c->visibility = s.visibility;
  c->pointer_events = s.pointer_events;
  c->dark = s.dark;
  c->rtl = s.rtl;
  c->fill_current = s.fill_current;
  c->stroke_current = s.stroke_current;
  c->dark_class = s.dark_class;
  c->clipped_text = s.clipped_text;
  c->var_count = s.var_count;
  c->vars = s.vars;
  constexpr usize kKeyBytes = offsetof(StyleScope, base);
  u64 h = hash_bytes(buf, kKeyBytes);
  if (void* hit = obj_find(KindScope, h, [&](const void* p) { return memcmp(p, buf, kKeyBytes) == 0; }))
    return (const StyleScope*)hit;
  StyleScope* out = (StyleScope*)obj_new(KindScope, sizeof(StyleScope), h);
  memcpy((void*)out, buf, sizeof buf);
  out->hash = h;
  if (out->vars || out->dark_class) {
    StyleScope b = *out;
    b.vars = nullptr;
    b.var_count = 0;
    b.dark_class = false;
    out->base = scope_intern(b);
    retain(out->base);
    vars_retain(out->vars);
  } else {
    out->base = out;
  }
  return out;
}
static_assert(sizeof(StyleScope) == 120, "StyleScope changed: update scope_intern()");

// The scope above the root: Style{} text values, light theme, no custom properties.
const StyleScope* root_scope() {
  static const StyleScope* s = [] {
    StyleScope r;
    r.text = TextStyle();
    const StyleScope* x = scope_intern(r);
    obj_of(x)->pinned = true;
    return x;
  }();
  return s;
}

// The contributed rules an element matched (a cache key part), with the sets owning them.
struct RuleList {
  u32 count;
  u32 pad;
  // The rules follow, then their sets.
  const Rule* const* rules() const { return (const Rule* const*)(this + 1); }
  const ClassSet* const* sets() const { return (const ClassSet* const*)(rules() + count); }
};

const RuleList* rules_intern(const Rule* const* rules, const ClassSet* const* sets, u32 n) {
  if (n == 0) return nullptr;
  u64 h = hash_bytes(rules, n * sizeof(const Rule*), n);
  if (void* hit = obj_find(KindRules, h, [&](const void* p) {
        const RuleList* l = (const RuleList*)p;
        return l->count == n && memcmp(l->rules(), rules, n * sizeof(const Rule*)) == 0;
      }))
    return (const RuleList*)hit;
  RuleList* l = (RuleList*)obj_new(KindRules, sizeof(RuleList) + 2 * n * sizeof(void*), h);
  l->count = n;
  memcpy((void*)l->rules(), rules, n * sizeof(const Rule*));
  memcpy((void*)l->sets(), sets, n * sizeof(const ClassSet*));
  for (u32 i = 0; i < n; i++) classes_retain(sets[i]);
  return l;
}

u64 hash_str(Str s) { return s.len() ? hash_bytes(s.ptr, s.len()) : 0; }

// ::before / ::after / ::marker styles, with copies of their content texts.
const PseudoStyles* pseudo_intern(const Style* before, const Style* after, const Style* marker, Str before_content,
                                  Str after_content, Str marker_content) {
  u64 h = hash_combine(hash_combine((u64)(uintptr_t)before, (u64)(uintptr_t)after),
                       hash_combine(hash_str(before_content), hash_str(after_content)));
  h = hash_combine(h, hash_combine((u64)(uintptr_t)marker, hash_str(marker_content)));
  if (void* hit = obj_find(KindPseudo, h, [&](const void* p) {
        const PseudoStyles* x = (const PseudoStyles*)p;
        return x->before == before && x->after == after && x->marker == marker && x->before_content == before_content &&
               x->after_content == after_content && x->marker_content == marker_content;
      }))
    return (const PseudoStyles*)hit;
  usize texts = before_content.len() + after_content.len() + marker_content.len() + 3;
  PseudoStyles* p = (PseudoStyles*)obj_new(KindPseudo, sizeof(PseudoStyles) + texts, h);
  char* text = (char*)(p + 1);
  auto copy = [&](Str s) {
    copy_bytes(text, s.ptr, s.len());
    text[s.len()] = 0;
    Str out(text, s.len());
    text += s.len() + 1;
    return out;
  };
  p->before = before;
  p->after = after;
  p->marker = marker;
  p->before_content = copy(before_content);
  p->after_content = copy(after_content);
  p->marker_content = copy(marker_content);
  retain(before);
  retain(after);
  retain(marker);
  return p;
}

// ---------------------------------------------------------------------------------------------
// Custom properties. An element's own (its [--x:...] classes and --x attributes) are its frame:
// StyleScope::vars. Lookups go up the frames of its ancestors (the walk keeps them on a stack), then
// to the theme: a token's color from the document's dark palette row below an element with the
// class `dark`, from its light row otherwise (Document::palette), radius from ui_tokens(), then the
// compiler's theme variables.

struct Frame {
  const ScopeVar* vars;
  u32 count;
  bool dark;    // the element has the class `dark`: lookups of tokens with a .dark value stop here
  bool tokens;  // sets theme tokens
  u64 bloom;    // var_bloom_bit() of the other ids it sets
};

struct VarEnv {
  // The numeric channel belongs only to the element resolving a layout property.
  const ScopeVar* own = nullptr;  // the element's own (sorted by id)
  u32 own_count = 0;
  bool own_dark = false;
  const Frame* frames = nullptr;  // its ancestors' (nearest last)
  u32 nframes = 0;
  const detail::NumericData* numeric = nullptr;
};

const ScopeVar* find_var(const ScopeVar* vars, u32 n, u16 id) {
  u32 lo = 0, hi = n;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    if (vars[mid].id == id) return &vars[mid];
    if (vars[mid].id < id) lo = mid + 1;
    else hi = mid;
  }
  return nullptr;
}

// A custom property value: an interned text an element set (obj), or a static default. A token's
// palette default also points at its color (0xRRGGBB), so colors skip parsing its text.
struct VarRef {
  Str text;
  VarText* obj = nullptr;
  const u32* palette = nullptr;
};

// The palette rows of the document being resolved (Document::palette, set by resolve_styles): the
// light slot, then the dark one. The cascade is single-threaded and every lookup runs inside
// resolve_styles.
u16 g_palette[2] = {0, 1};

// A token's default: radius (token 0, which has no dark value) from ui_tokens(), a color from the
// light or dark palette row.
VarRef token_default(const ThemeToken* tok, i32 t, bool dark) {
  if (t == 0) return {cstr(tok->light)};
  u16 row = g_palette[dark ? 1 : 0];
  return {detail::theme_palette_text(row, (u32)t - 1), nullptr, &theme_palette(row)[(u32)t - 1]};
}

// The CSS text of a custom property; empty when it is not defined.
VarRef lookup_var(const VarEnv& env, u16 id) {
  if (const ScopeVar* v = find_var(env.own, env.own_count, id)) return {v->value, text_of(v->value)};
  i32 t = var_token(id);
  const ThemeToken* tok = t >= 0 ? &ui_tokens()[(u32)t] : nullptr;
  bool dark_token = tok && tok->dark;
  if (env.own_dark && dark_token) return token_default(tok, t, true);
  u64 bit = tok ? 0 : var_bloom_bit(id);
  for (u32 k = env.nframes; k-- > 0;) {
    const Frame& f = env.frames[k];
    if (tok ? f.tokens : (f.bloom & bit) != 0)
      if (const ScopeVar* v = find_var(f.vars, f.count, id)) return {v->value, text_of(v->value)};
    if (f.dark && dark_token) return token_default(tok, t, true);
  }
  if (tok) return token_default(tok, t, false);
  return {theme_variable(var_name(id))};
}

// Parsed theme defaults (static texts), cached by address.
struct StaticParsed {
  bool color_tried = false, color_ok = false, length_tried = false;
  ColorVal color;
  const Expr* length = nullptr;
};

StaticParsed& static_parsed(Str text) {
  static HashMap<const char*, StaticParsed*> m;
  StaticParsed*& p = m.get_or_add(text.ptr);
  if (!p) p = arena_new<StaticParsed>(g_style_arena);
  return *p;
}

const ColorVal* var_color(VarRef v) {
  if (VarText* t = v.obj) {
    if (!t->color_tried) {
      t->color_tried = true;
      ClassMemory* saved = classes_memory_target(&t->memory);
      t->color_ok = css_parse_color(v.text, &t->color);
      classes_memory_target(saved);
    }
    return t->color_ok ? &t->color : nullptr;
  }
  StaticParsed& p = static_parsed(v.text);
  if (!p.color_tried) {
    p.color_tried = true;
    p.color_ok = css_parse_color(v.text, &p.color);
  }
  return p.color_ok ? &p.color : nullptr;
}

const Expr* var_length(VarRef v) {
  if (v.palette) return nullptr;  // a color: no length, and no parse entry per palette text
  if (VarText* t = v.obj) {
    if (!t->length_tried) {
      t->length_tried = true;
      ClassMemory* saved = classes_memory_target(&t->memory);
      t->length = css_parse_length(v.text);
      classes_memory_target(saved);
    }
    return t->length;
  }
  StaticParsed& p = static_parsed(v.text);
  if (!p.length_tried) {
    p.length_tried = true;
    p.length = css_parse_length(v.text);
  }
  return p.length;
}

// ---------------------------------------------------------------------------------------------
// Value evaluation

// Set while computing a style when a value used vw / vh, also through var(): the result then
// depends on the viewport (the cache key gets it, the element re-resolves on viewport changes).
bool g_viewport_used = false;

struct EvalCtx {
  const VarEnv* env;
  f32 font_size;  // em
  V2 viewport;    // vw, vh
};

bool lin_finite(const LinLen& v) {
  return __builtin_isfinite(v.px) && __builtin_isfinite(v.em) && __builtin_isfinite(v.vw) && __builtin_isfinite(v.vh) &&
         __builtin_isfinite(v.pct);
}

bool easing_finite(Easing e) {
  return __builtin_isfinite(e.x1) && __builtin_isfinite(e.y1) && __builtin_isfinite(e.x2) && __builtin_isfinite(e.y2);
}

// Evaluates a length / number expression. Returns false when it is invalid (missing variables
// without fallback, type mismatches, non-finite results): the declaration is then ignored.
bool eval_expr(const Expr* e, const EvalCtx& ctx, LinLen* out, bool* number, u32 depth = 0) {
  if (!e || depth > 16) return false;
  switch (e->op) {
    case ExprOp::Const:
      if (!lin_finite(e->len)) return false;
      *out = e->len;
      *number = e->number;
      return true;
    case ExprOp::Var: {
      if (ctx.env->numeric)
        for (const auto& v : ctx.env->numeric->values) {
          if (v.id != e->var) continue;
          if (!__builtin_isfinite(v.value)) return false;
          *out = {.pct = v.value, .percent_term = true};
          *number = false;
          return true;
        }
      VarRef text = lookup_var(*ctx.env, e->var);
      if (!text.text.empty()) {
        const Expr* v = var_length(text);
        if (v && eval_expr(v, ctx, out, number, depth + 1)) return true;
      }
      return e->a && eval_expr(e->a, ctx, out, number, depth + 1);
    }
    case ExprOp::Add:
    case ExprOp::Sub: {
      LinLen a, b;
      bool na, nb;
      if (!eval_expr(e->a, ctx, &a, &na, depth + 1) || !eval_expr(e->b, ctx, &b, &nb, depth + 1)) return false;
      f32 s = e->op == ExprOp::Add ? 1.f : -1.f;
      if (na != nb) {
        // A bare 0 mixes with lengths.
        if (nb && b.px == 0) return (*out = a, *number = na), true;
        if (na && a.px == 0) {
          LinLen r = lin_scale(b, s);
          if (!lin_finite(r)) return false;
          return (*out = r, *number = false), true;
        }
        return false;
      }
      LinLen r = lin_add(a, b, s);
      if (!lin_finite(r)) return false;
      *out = r;
      *number = na;
      return true;
    }
    case ExprOp::Mul: {
      LinLen a, b;
      bool na, nb;
      if (!eval_expr(e->a, ctx, &a, &na, depth + 1) || !eval_expr(e->b, ctx, &b, &nb, depth + 1)) return false;
      if (!na && !nb) return false;
      f32 k = na ? a.px : b.px;
      LinLen v = na ? b : a;
      LinLen r = lin_scale(v, k);
      if (!lin_finite(r)) return false;
      *out = r;
      *number = na && nb;
      return true;
    }
    case ExprOp::Div: {
      LinLen a, b;
      bool na, nb;
      if (!eval_expr(e->a, ctx, &a, &na, depth + 1) || !eval_expr(e->b, ctx, &b, &nb, depth + 1)) return false;
      if (!nb || b.px == 0) return false;
      f32 k = 1 / b.px;
      if (!__builtin_isfinite(k)) return false;
      LinLen r = lin_scale(a, k);
      if (!lin_finite(r)) return false;
      *out = r;
      *number = na;
      return true;
    }
    case ExprOp::Min:
    case ExprOp::Max:
    case ExprOp::Clamp: {
      // Resolved in px: percentages cannot be compared without layout, so they keep the first
      // argument (an approximation, counted by nothing: rare in practice).
      const Expr* args[3] = {e->a, e->b, e->c};
      u32 n = e->op == ExprOp::Clamp ? 3 : 2;
      LinLen v[3];
      bool num[3];
      for (u32 i = 0; i < n; i++)
        if (!eval_expr(args[i], ctx, &v[i], &num[i], depth + 1)) return false;
      f32 px[3];
      bool resolvable = true;
      for (u32 i = 0; i < n; i++) {
        if (v[i].pct != 0) resolvable = false;
        if (v[i].vw != 0 || v[i].vh != 0) g_viewport_used = true;
        px[i] = v[i].px + v[i].em * ctx.font_size + v[i].vw * ctx.viewport.x * 0.01f + v[i].vh * ctx.viewport.y * 0.01f;
        if (!__builtin_isfinite(px[i])) return false;
      }
      if (!resolvable) return (*out = v[0], *number = num[0]), true;
      f32 r = e->op == ExprOp::Min ? min(px[0], px[1]) : e->op == ExprOp::Max ? max(px[0], px[1])
                                                                                : max(px[0], min(px[1], px[2]));
      if (!__builtin_isfinite(r)) return false;
      *out = {.px = r, .percent_term = v[0].percent_term || v[1].percent_term || (n == 3 && v[2].percent_term)};
      *number = num[0];
      return true;
    }
  }
  return false;
}

// A LinLen in px against the element's font size and the viewport (percentages stay).
bool resolve_length(LinLen v, f32 font_size, V2 viewport, Length* out) {
  if (!lin_finite(v)) return false;
  if (v.vw != 0 || v.vh != 0) g_viewport_used = true;
  f32 px = v.px + v.em * font_size + v.vw * viewport.x * 0.01f + v.vh * viewport.y * 0.01f;
  if (!__builtin_isfinite(px)) return false;
  *out = {px, v.pct, LenKind::Fixed, v.pct == 0 && v.percent_term};
  return true;
}

// Resolves a color value. current: the element's color. exact, when given, receives the color's
// exact color id (ColorVal::var of fixed colors), 0 for none. Returns false when it is invalid at
// computed value time (an undefined variable without fallback).
bool resolve_color(const ColorVal& v, const EvalCtx& ctx, Color current, Color* out, f32 utility_alpha = 1, u32 depth = 0,
                   u16* exact = nullptr) {
  if (depth > 16) return false;
  f32 alpha = v.alpha;
  Color c;
  if (exact) *exact = 0;
  switch (v.kind) {
    case ColorKind::Fixed:
      c = v.fixed;
      if (exact) *exact = v.var;
      break;
    case ColorKind::Current: c = current; break;
    case ColorKind::Var: {
      VarRef text = lookup_var(*ctx.env, v.var);
      if (text.palette) {  // a token's palette default: opaque, no exact color id
        c = rgb(*text.palette);
        break;
      }
      const ColorVal* parsed_color = text.text.empty() ? nullptr : var_color(text);
      if (!parsed_color || !resolve_color(*parsed_color, ctx, current, &c, 1, depth + 1, exact)) {
        if (!v.fallback || !resolve_color(*v.fallback, ctx, current, &c, 1, depth + 1, exact)) return false;
      }
      break;
    }
    case ColorKind::Mix: {
      Color a, b;
      if (!resolve_color(v.fallback[0], ctx, current, &a, 1, depth + 1) ||
          !resolve_color(v.fallback[1], ctx, current, &b, 1, depth + 1))
        return false;
      c = v.var == 1 ? mix_srgb(a, b, v.mix) : mix_oklab(a, b, v.mix);
      break;
    }
    case ColorKind::VarAlpha: {
      // color-mix(in oklab, color var(--x), transparent): --x must be a percentage. Its fallback
      // applies only when it is undefined; anything else invalidates the declaration.
      if (!resolve_color(v.fallback[0], ctx, current, &c, 1, depth + 1, exact)) return false;
      VarRef text = lookup_var(*ctx.env, v.var);
      if (text.text.empty()) {
        if (v.mix < 0) return false;
        alpha *= v.mix;
        break;
      }
      const Expr* e = var_length(text);
      LinLen lv;
      bool number;
      if (!e || !eval_expr(e, ctx, &lv, &number, depth + 1) || number || lv.px != 0 || lv.em != 0 || lv.vw != 0 ||
          lv.vh != 0)
        return false;
      alpha *= clamp(lv.pct * 0.01f, 0.f, 1.f);
      break;
    }
    default:
      return false;
  }
  if (v.utility_alpha) alpha *= utility_alpha;
  if (alpha < 1) c.a = (u8)(c.a * clamp(alpha, 0.f, 1.f) + 0.5f);
  *out = c;
  return true;
}

// ---------------------------------------------------------------------------------------------
// Matching

// StyleTrack::watch bits besides the State bits: what other elements' rules test on an element.
constexpr u32 kWatchStates = 0xFFFFu;        // State bits
constexpr u32 kWatchAttrs = 1u << 31;        // attributes (custom properties are not: no selector tests them)
constexpr u32 kWatchDescendants = 1u << 30;  // its descendants or children (group-has-*, group-empty)
constexpr u32 kWatchDescBySib = 1u << 29;    // ... tested by following siblings (peer-has-*)
constexpr u32 kWatchPosition = 1u << 28;     // its position among its siblings (an nth-child on a relative)
constexpr u32 kWatchClasses = 1u << 27;      // its class string (group / peer markers, [class*=...])

enum Role : u8 { RoleSubject, RoleAncestor, RoleSibling, RoleDescendant };

struct MatchCtx {
  const Document* doc;
  const ResolveOptions* opt;
  Element* subject;
  bool subject_dark;
  bool subject_rtl;
  u32 index = 0, count = 0;  // the subject's position among its siblings (0-based), known by the walk
  bool position_known = false;
  // The subject's own :has() results (bit: Cond::a - 1): known from its previous resolution while
  // nothing below it changed, and recorded for the next one.
  u32 has_known = 0, has_bits = 0;
  u32 has_scans = 0;
  // Out: what the subject's style depends on.
  u32 self_state = 0;
  u32 flags = 0;  // StyleFlagDep*
};

// The compiled classes of an element (which holds a reference). The tree marks an element
// DirtyStyle when its classes change, so a clean element's set is current; a dirty one compares its
// class string.
const ClassSet* classes_of(Element* el, const Document* doc) {
  const ClassSet* s = el->class_set;
  if (s && !(el->dirty & DirtyStyle)) return s;
  const bool changed = !s || s->source != el->classes;
  bool fresh = false;
  if (changed) {
    const ClassSet* now = detail::compile_element_classes(el->classes, fresh);
    if ((el->style_track.flags & StyleFlagContainer) && (!s || s->container_name != now->container_name))
      el->style_track.flags |= StyleFlagContainerRenamed;
    classes_retain(now);
    if (s) classes_release(s);
    el->class_set = s = now;
    el->style_track.has_known = 0;  // cached :has() results are by the old set's numbering
  }
  bool report_binding = changed;
#if IW_DEBUG
  report_binding |= el->report_class_owner;
  el->report_class_owner = false;
#endif
  if (report_binding && s->unknown) {
    if (auto* sink = detail::unknown_class_sink(doc)) {
      (*sink)(el, s);
    } else if (detail::unknown_class_logging()) {
      bool report = fresh;
      String owner;
#if IW_DEBUG
      if (el->owner) {
        report = detail::first_unknown_classes(el->owner, s->source);
        if (report) detail::append_element_attribution(owner, el);
      }
#endif
      if (report) detail::report_unknown_classes(s, owner.str());
    }
  }
  return s;
}

// A class token test. `hash` is the token's classes hash (Cond::bits of Class conditions): the
// set's token bloom filter rejects most misses without comparing strings.
bool has_class(Element* el, Str name, u32 hash, const Document* doc) {
  const ClassSet* s = classes_of(el, doc);
  if (!(s->token_bloom & (1ull << (hash & 63)))) return false;
  for (u32 i = 0; i < s->token_count; i++)
    if (s->tokens[i] == name) return true;
  return false;
}

bool attr_value(Element* el, Str name, Str* out) {
  if (name == "class") return (*out = el->classes), true;
  const Attr* a = find_attr(el, name);
  if (!a) return false;
  *out = a->value;
  return true;
}

char lower_ascii(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

bool str_eq(Str a, Str b, bool nocase) {
  if (!nocase) return a == b;
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++)
    if (lower_ascii(a[i]) != lower_ascii(b[i])) return false;
  return true;
}

bool attr_matches(Str v, AttrOp op, Str want, bool nocase) {
  switch (op) {
    case AttrOp::Exists: return true;
    case AttrOp::Equals: return str_eq(v, want, nocase);
    case AttrOp::Includes:
      for (usize i = 0; i < v.len();) {
        while (i < v.len() && v[i] == ' ') i++;
        usize s = i;
        while (i < v.len() && v[i] != ' ') i++;
        if (i > s && str_eq(sub(v, s, i - s), want, nocase)) return true;
      }
      return false;
    case AttrOp::DashMatch:
      return str_eq(v, want, nocase) || (v.len() > want.len() && v[want.len()] == '-' && str_eq(sub(v, 0, want.len()), want, nocase));
    case AttrOp::Prefix: return !want.empty() && v.len() >= want.len() && str_eq(sub(v, 0, want.len()), want, nocase);
    case AttrOp::Suffix: return !want.empty() && v.len() >= want.len() && str_eq(sub(v, v.len() - want.len()), want, nocase);
    case AttrOp::Substring:
      if (want.empty() || want.len() > v.len()) return false;
      for (usize i = 0; i + want.len() <= v.len(); i++)
        if (str_eq(sub(v, i, want.len()), want, nocase)) return true;
      return false;
  }
  return false;
}

bool is_dark(Element* el, const Document* doc) {
  for (Element* e = el; e; e = e->parent)
    if (classes_of(e, doc)->dark) return true;
  return false;
}

// 1-based position of el among its siblings (of the same tag when of_type), from the start or end.
u32 sibling_position(Element* el, bool from_end, bool of_type, const MatchCtx& m) {
  if (!of_type && el == m.subject && m.position_known) return from_end ? m.count - m.index : m.index + 1;
  u32 n = 1;
  for (Element* s = from_end ? el->next : el->prev; s; s = from_end ? s->next : s->prev)
    if (!of_type || s->tag == el->tag) n++;
  return n;
}

bool nth_matches(i32 a, i32 b, u32 pos) {
  i64 p = (i64)pos;
  if (a == 0) return p == (i64)b;
  i64 d = p - (i64)b;
  i64 aa = (i64)a;
  return d % aa == 0 && d / aa >= 0;
}

// Content-box width of the nearest query container above el (named when name is set).
bool container_width(Element* el, Str name, f32* width) {
  for (Element* c = el->parent; c; c = c->parent) {
    if (!(c->style_track.flags & StyleFlagContainer)) continue;
    if (!name.empty() && (!c->class_set || c->class_set->container_name != name)) continue;
    *width = detail::layout_query_width(c);
    return true;
  }
  return false;
}

bool match_list(Element* el, const SelList* list, MatchCtx& m, Role role, bool any_relative_desc);
bool match_compound(Element* el, const Compound& c, MatchCtx& m, Role role);

// Records that the subject's style tests `el` (state bits, attributes, descendants, position) in
// the given role.
void watch(Element* el, u32 bits, Role role, MatchCtx& m) {
  if (role == RoleSubject) {
    m.self_state |= bits & kWatchStates;
    return;
  }
  if (role == RoleDescendant) {
    // Tested by an ancestor's :has(): kept apart, so a change that only group-* or peer-*
    // dependents test does not rescan the ancestors' subtrees.
    el->style_track.watch_anc |= bits;
    el->style_track.flags |= StyleFlagWatchedByAnc;
    m.flags |= StyleFlagDepDescendants;
    return;
  }
  el->style_track.watch |= bits;
  if (role == RoleAncestor) el->style_track.flags |= StyleFlagWatchedByDesc, m.flags |= StyleFlagDepAncestors;
  else el->style_track.flags |= StyleFlagWatchedBySib, m.flags |= StyleFlagDepSiblings;
}

bool match_cond(Element* el, const Cond& c, MatchCtx& m, Role role) {
  switch (c.kind) {
    case CondKind::State:
      watch(el, c.bits, role, m);
      return (el->state & c.bits) == c.bits;
    case CondKind::NotState:
      watch(el, c.bits, role, m);
      return (el->state & c.bits) == 0;
    case CondKind::Attr: {
      watch(el, c.name == "class" ? kWatchClasses : kWatchAttrs, role, m);
      Str v;
      return attr_value(el, c.name, &v) && attr_matches(v, (AttrOp)c.op, c.value, c.flags & 1);
    }
    case CondKind::Class:
      watch(el, kWatchClasses, role, m);
      return has_class(el, c.name, c.bits, m.doc);
    case CondKind::Tag: return el->tag == c.tag;
    case CondKind::Nth:
      // On a relative (the owner of [&:first-child_x], an ancestor or sibling) the position is
      // watched: a change of its sibling list re-resolves the dependents.
      if (role == RoleSubject) {
        m.flags |= StyleFlagDepPosition;
      } else {
        watch(el, kWatchPosition, role, m);
        el->style_track.flags |= StyleFlagPositionWatched;
      }
      return nth_matches(c.a, c.b, sibling_position(el, c.op & 1, c.op & 2, m));
    case CondKind::Empty:
      // The subject re-resolves when its children change (the tree marks it dirty); a relative's
      // children are watched like :has().
      if (role != RoleSubject) watch(el, role == RoleSibling ? kWatchDescBySib : kWatchDescendants, role, m);
      return el->first == nullptr;
    case CondKind::Self: return true;
    case CondKind::Not: return !match_list(el, c.list, m, role, false);
    case CondKind::Is: return match_list(el, c.list, m, role, false);
    case CondKind::Has: {
      // The subject's own :has() re-resolves when its descendants change (walk: the path loop).
      // :has() on a relative (group-has-*, peer-has-*) makes the relative's subtree changes
      // recheck its dependents.
      if (role == RoleSubject) m.flags |= StyleFlagDepDescendants;
      else watch(el, role == RoleSibling ? kWatchDescBySib : kWatchDescendants, role, m);
      // The subject's results over its subtree are cached (the watches they set stay in place).
      u32 bit = 0;
      if (role == RoleSubject && el == m.subject && c.a > 0 && c.a <= 32) {
        bit = 1u << (c.a - 1);
        for (u32 i = 0; i < c.list->count && bit; i++)
          if (c.list->items[i].relative && c.list->items[i].lead != Combinator::Descendant &&
              c.list->items[i].lead != Combinator::Child)
            bit = 0;  // :has(+ x), :has(~ x) test siblings
        if (m.has_known & bit) return (m.has_bits & bit) != 0;
      }
      m.has_scans++;
      bool r = match_list(el, c.list, m, role, true);
      if (bit) m.has_known |= bit, m.has_bits |= r ? bit : 0;
      return r;
    }
    // On the subject, `dark` and `dir` come from the inherited scope and the element's own class /
    // attribute, which are part of the cache key; a change there re-resolves the subtree anyway.
    case CondKind::Dark:
      if (el == m.subject) return m.subject_dark;
      m.flags |= StyleFlagDepAncestors;
      return is_dark(el, m.doc);
    case CondKind::Dir:
      if (el == m.subject) return m.subject_rtl == (c.num == 1);
      m.flags |= StyleFlagDepAncestors;
      return detail::is_rtl(el) == (c.num == 1);
    case CondKind::Media: {
      V2 vp = m.doc->viewport;
      switch ((MediaFeature)c.op) {
        case MediaFeature::MinWidth: m.flags |= StyleFlagDepViewport; return vp.x >= c.num;
        case MediaFeature::MaxWidth: m.flags |= StyleFlagDepViewport; return vp.x < c.num;
        case MediaFeature::Portrait: m.flags |= StyleFlagDepViewport; return (vp.y >= vp.x) == (c.num == 1);
        case MediaFeature::ReducedMotion: m.flags |= StyleFlagDepMedia; return m.opt->media.reduced_motion == (c.num == 1);
        case MediaFeature::CoarsePointer: m.flags |= StyleFlagDepMedia; return m.opt->media.coarse_pointer == (c.num == 1);
        case MediaFeature::Never: return false;
      }
      return false;
    }
    case CondKind::Container: {
      m.flags |= StyleFlagDepContainer;
      f32 w;
      if (!container_width(el, c.name, &w)) return false;
      return c.op == 0 ? w >= c.num : w < c.num;
    }
    case CondKind::Never: return false;
  }
  return false;
}

bool match_compound(Element* el, const Compound& c, MatchCtx& m, Role role) {
  for (u32 i = 0; i < c.count; i++)
    if (!match_cond(el, c.conds[i], m, role)) return false;
  return true;
}

// Does `el` match parts[0..idx] of cx, with parts[idx] on el? anchor (relative selectors): the
// element parts[0] must relate to through cx.lead.
bool match_complex_at(Element* el, const Complex& cx, i32 idx, MatchCtx& m, Role role, Element* anchor) {
  if (!match_compound(el, cx.parts[idx], m, role)) return false;
  if (idx == 0) {
    if (!anchor) return true;
    switch (cx.lead) {
      case Combinator::Descendant:
        for (Element* p = el->parent; p; p = p->parent)
          if (p == anchor) return true;
        return false;
      case Combinator::Child: return el->parent == anchor;
      case Combinator::Next: return el->prev == anchor;
      case Combinator::Subsequent:
        for (Element* s = el->prev; s; s = s->prev)
          if (s == anchor) return true;
        return false;
    }
    return false;
  }
  Combinator comb = cx.combs[idx - 1];
  // The dependency exists even when there is no such relative now (a first child can get
  // previous siblings when the children are reordered).
  if (role != RoleDescendant)
    m.flags |= comb == Combinator::Next || comb == Combinator::Subsequent ? StyleFlagDepSiblings : StyleFlagDepAncestors;
  switch (comb) {
    case Combinator::Descendant:
      for (Element* p = el->parent; p; p = p->parent) {
        if (anchor && p == anchor) return false;
        if (match_complex_at(p, cx, idx - 1, m, role == RoleDescendant ? role : RoleAncestor, anchor)) return true;
      }
      return false;
    case Combinator::Child:
      return el->parent && el->parent != anchor &&
             match_complex_at(el->parent, cx, idx - 1, m, role == RoleDescendant ? role : RoleAncestor, anchor);
    case Combinator::Next:
      return el->prev && match_complex_at(el->prev, cx, idx - 1, m, role == RoleDescendant ? role : RoleSibling, anchor);
    case Combinator::Subsequent:
      for (Element* s = el->prev; s; s = s->prev)
        if (match_complex_at(s, cx, idx - 1, m, role == RoleDescendant ? role : RoleSibling, anchor)) return true;
      return false;
  }
  return false;
}

// :has(): some element related to `el` matches the relative selector.
bool match_has(Element* el, const Complex& cx, MatchCtx& m) {
  Combinator lead = cx.relative ? cx.lead : Combinator::Descendant;
  i32 last = (i32)cx.count - 1;
  if (lead == Combinator::Child && cx.count == 1) {
    for (Element* c = el->first; c; c = c->next)
      if (match_compound(c, cx.parts[0], m, RoleDescendant)) return true;
    return false;
  }
  if (lead == Combinator::Next || lead == Combinator::Subsequent) {
    for (Element* s = el->next; s; s = lead == Combinator::Next ? nullptr : s->next)
      if (match_complex_at(s, cx, last, m, RoleDescendant, el)) return true;
    // Subjects deeper in the following siblings' subtrees (": has(+ a b)") are not searched.
    return false;
  }
  // Descendants, depth first.
  Element* e = el->first;
  while (e) {
    if (match_complex_at(e, cx, last, m, RoleDescendant, el)) return true;
    if (e->first) {
      e = e->first;
      continue;
    }
    while (e && e != el && !e->next) e = e->parent;
    if (!e || e == el) break;
    e = e->next;
  }
  return false;
}

bool match_list(Element* el, const SelList* list, MatchCtx& m, Role role, bool has) {
  if (!list) return false;
  for (u32 i = 0; i < list->count; i++) {
    const Complex& cx = list->items[i];
    if (has) {
      if (match_has(el, cx, m)) return true;
    } else if (match_complex_at(el, cx, (i32)cx.count - 1, m, role, nullptr)) {
      return true;
    }
  }
  return false;
}

// A contributed rule (path from its owner to the target): does it style `target`?
bool match_contributed(Element* target, Element* owner, const Rule& r, MatchCtx& m) {
  // The last hop is on the target; earlier hops walk back toward the owner.
  struct Walker {
    const Rule& r;
    Element* owner;
    MatchCtx& m;
    bool at(Element* el, i32 hop) {
      if (!match_compound(el, r.path[hop], m, hop == (i32)r.path_len - 1 ? RoleSubject : RoleAncestor)) return false;
      Combinator comb = r.path_combs[hop];
      if (hop == 0) {
        switch (comb) {
          case Combinator::Child: return el->parent == owner;
          case Combinator::Descendant:
            for (Element* p = el->parent; p; p = p->parent)
              if (p == owner) return true;
            return false;
          case Combinator::Next: return el->prev == owner;
          case Combinator::Subsequent:
            for (Element* s = el->prev; s; s = s->prev)
              if (s == owner) return true;
            return false;
        }
        return false;
      }
      switch (comb) {
        case Combinator::Child: return el->parent && el->parent != owner && at(el->parent, hop - 1);
        case Combinator::Descendant:
          for (Element* p = el->parent; p && p != owner; p = p->parent)
            if (at(p, hop - 1)) return true;
          return false;
        case Combinator::Next: return el->prev && at(el->prev, hop - 1);
        case Combinator::Subsequent:
          for (Element* s = el->prev; s; s = s->prev)
            if (at(s, hop - 1)) return true;
          return false;
      }
      return false;
    }
  };
  Walker w{r, owner, m};
  if (!w.at(target, (i32)r.path_len - 1)) return false;
  // The owner's conditions (hover:[&_svg]:..., [&:first-child[data-selected=true]_button]:...),
  // with the owner as the element `&` stands for: its darkness and direction come from its scope
  // (resolved before its descendants), its position from its sibling list (not the target's).
  MatchCtx saved = m;
  m.subject = owner;
  m.subject_dark = owner->style_scope ? owner->style_scope->dark : is_dark(owner, m.doc);
  m.subject_rtl = owner->style_scope ? owner->style_scope->rtl : detail::is_rtl(owner);
  m.position_known = false;
  bool ok = match_compound(owner, r.owner, m, RoleAncestor);
  m.subject = saved.subject;
  m.subject_dark = saved.subject_dark;
  m.subject_rtl = saved.subject_rtl;
  m.position_known = saved.position_known;
  return ok;
}

// ---------------------------------------------------------------------------------------------
// Computing a style: the winning declaration of each property, then computed values.

struct Winners {
  const Decl* win[kPropCount];
  struct Custom {
    u16 id;
    const Decl* d;
  } custom[48];
  u32 ncustom = 0;
  bool rtl;
  u64 set[(kPropCount + 63) / 64];

  explicit Winners(bool target_rtl) : rtl(target_rtl) {
    memset(set, 0, sizeof set);
  }
  bool has(Prop p) const { return set[(u32)p >> 6] & (1ull << ((u32)p & 63)); }
  bool has_scrollbar() const {
    constexpr u32 first = (u32)Prop::ScrollbarWidth, last = (u32)Prop::ScrollbarGutter;
    for (u32 i = first / 64; i <= last / 64; ++i) {
      u64 mask = (i == first / 64 ? ~0ull << (first % 64) : ~0ull) &
                 (i == last / 64 ? ~0ull >> (63 - last % 64) : ~0ull);
      if (set[i] & mask) return true;
    }
    return false;
  }
  const Decl* get(Prop p) const { return has(p) ? win[(u32)p] : nullptr; }
  // The property a logical declaration compiled for left to right sets in a right to left element.
  static Prop mirrored(Prop p) {
    switch (p) {
      case Prop::InsetLeft: return Prop::InsetRight;
      case Prop::InsetRight: return Prop::InsetLeft;
      case Prop::MarginLeft: return Prop::MarginRight;
      case Prop::MarginRight: return Prop::MarginLeft;
      case Prop::PaddingLeft: return Prop::PaddingRight;
      case Prop::PaddingRight: return Prop::PaddingLeft;
      case Prop::BorderLeftWidth: return Prop::BorderRightWidth;
      case Prop::BorderRightWidth: return Prop::BorderLeftWidth;
      case Prop::BorderLeftColor: return Prop::BorderRightColor;
      case Prop::BorderRightColor: return Prop::BorderLeftColor;
      case Prop::RadiusTopLeft: return Prop::RadiusTopRight;
      case Prop::RadiusTopRight: return Prop::RadiusTopLeft;
      case Prop::RadiusBottomLeft: return Prop::RadiusBottomRight;
      case Prop::RadiusBottomRight: return Prop::RadiusBottomLeft;
      default: return p;
    }
  }
  void apply(const Decl& d) {
    if (d.prop == Prop::Custom) {
      for (u32 i = 0; i < ncustom; i++)
        if (custom[i].id == d.var) return (void)(custom[i].d = &d);
      if (ncustom < IW_COUNT(custom)) custom[ncustom++] = {d.var, &d};
      return;
    }
    u32 p = (u32)(rtl && (d.flags & DeclInline) ? mirrored(d.prop) : d.prop);
    win[p] = &d;
    set[p >> 6] |= 1ull << (p & 63);
  }
  void apply_rule(const Rule& r) {
    for (u32 i = 0; i < r.decl_count; i++) apply(r.decls[i]);
  }
};

// Inputs of a style computation besides the winners.
struct ComputeIn {
  Tag tag = Tag::Div;
  bool root = false;
  const StyleScope* parent = nullptr;
  const Style* parent_style = nullptr;  // for `inherit` on properties that do not inherit
  V2 viewport;
  bool dark = false;        // inside .dark (or it)
  bool dark_class = false;  // has the class `dark` (redeclares the theme tokens)
  bool hidden_attr = false; // [hidden]: display none !important
  // The text direction the element's dir attribute sets: DirAutoUnknown (none: inherited),
  // DirAutoLtr, DirAutoRtl, or DirAutoNeutral (dir="auto" on a text control: each paragraph's own).
  u8 dir = detail::DirAutoUnknown;
  bool rtl = false;         // the element's box direction is right to left (MatchCtx::subject_rtl)
  Slice<const Attr> attrs;  // inline custom properties (--x attributes)
  detail::NumericData* numeric = nullptr;
  const Frame* frames = nullptr;  // the custom properties of the ancestors (nearest last)
  u32 nframes = 0;
};

struct ComputeOut {
  Style style;
  StyleScope scope;
  bool container = false;
};

struct Computer {
  const ComputeIn& in;
  const Winners& w;
  VarEnv env;
  EvalCtx ctx;
  const TextStyle& pt;  // the parent's inherited text

  Computer(const ComputeIn& i, const Winners& wn) : in(i), w(wn), pt(i.parent->text) {}

  f32 num(Prop p, f32 def) const {
    const Decl* d = w.get(p);
    if (!d) return def;
    if (d->kind == DeclKind::Number) return __builtin_isfinite(d->num) ? d->num : def;
    if (d->kind == DeclKind::Expr) {
      LinLen v;
      bool number;
      if (eval_expr(d->expr, ctx, &v, &number) && number) return v.px;
    }
    return def;
  }
  // A <number> or <percentage> as a factor (opacity).
  f32 factor(Prop p, f32 def) const {
    const Decl* d = w.get(p);
    if (d && d->kind == DeclKind::Expr) {
      LinLen v;
      bool number;
      if (!eval_expr(d->expr, ctx, &v, &number)) return def;
      if (number) return v.px;
      return v.px == 0 && v.em == 0 && v.vw == 0 && v.vh == 0 ? v.pct * 0.01f : def;
    }
    return num(p, def);
  }
  // px from a number or a length expression without percentages (blur radii, ring widths,
  // text decoration offsets, stroke widths).
  f32 len_px(Prop p, f32 def, f32 font_size) const {
    const Decl* d = w.get(p);
    if (!d) return def;
    if (d->kind == DeclKind::Number) return __builtin_isfinite(d->num) ? d->num : def;
    LinLen v;
    if (d->kind == DeclKind::Length) {
      v = d->len;
    } else if (d->kind == DeclKind::Expr) {
      bool number;
      EvalCtx c = ctx;
      c.font_size = font_size;
      if (!eval_expr(d->expr, c, &v, &number)) return def;
      if (number) return v.px;
    } else {
      return def;
    }
    Length r;
    return v.pct != 0 || !resolve_length(v, font_size, in.viewport, &r) ? def : r.px;
  }
  // The text a CssVar declaration stands for: the variable's value, or its fallback.
  Str var_text(const Decl* d) const {
    Str t = lookup_var(env, d->var).text;
    return t.empty() ? d->text : t;
  }
  // A <time> declaration in ms: numbers, or variables holding times.
  bool time(const Decl* d, f32* ms) const {
    if (!d) return false;
    if (d->kind == DeclKind::Number) return __builtin_isfinite(d->num) && (*ms = d->num, true);
    f32 v;
    if (d->kind == DeclKind::CssVar && css_parse_time(var_text(d), &v) && __builtin_isfinite(v)) return (*ms = v), true;
    return false;
  }
  f32 time(Prop p, f32 def) const {
    f32 ms;
    return time(w.get(p), &ms) ? ms : def;
  }
  bool easing(const Decl* d, Easing* out) const {
    if (!d) return false;
    if (d->kind == DeclKind::Easing) return easing_finite(d->easing) && (*out = d->easing, true);
    Easing e;
    if (d->kind == DeclKind::CssVar && css_parse_easing(var_text(d), &e) && easing_finite(e)) return (*out = e), true;
    return false;
  }
  // Angles in degrees (numbers, or variables holding angles).
  f32 angle(Prop p, f32 def) const {
    const Decl* d = w.get(p);
    f32 deg;
    if (d && d->kind == DeclKind::CssVar) return css_parse_angle(var_text(d), &deg) && __builtin_isfinite(deg) ? deg : def;
    return num(p, def);
  }
  u8 kw(Prop p, u8 def) const {
    const Decl* d = w.get(p);
    return d && d->kind == DeclKind::Keyword ? d->kw : def;
  }
  // A LinLen value of a Length / Expr declaration (em against font_size).
  bool lin(const Decl* d, LinLen* out, f32 font_size) const {
    if (!d) return false;
    if (d->kind == DeclKind::Length) return lin_finite(d->len) && (*out = d->len, true);
    if (d->kind == DeclKind::Expr) {
      bool number;
      EvalCtx c = ctx;
      c.font_size = font_size;
      if (!eval_expr(d->expr, c, out, &number)) return false;
      return !number || out->px == 0;
    }
    return false;
  }
  // A Length property: keywords, lengths and expressions; `def` when unset or invalid.
  Length length(Prop p, Length def, Length parent_value, f32 font_size) const {
    const Decl* d = w.get(p);
    if (!d) return def;
    if (d->kind == DeclKind::Inherit) return parent_value;
    if (d->kind == DeclKind::Initial) return def;
    if (d->kind == DeclKind::Length && d->kw != (u8)LenKind::Fixed) return {0, 0, (LenKind)d->kw};
    LinLen v;
    Length r;
    if (!lin(d, &v, font_size) || !resolve_length(v, font_size, in.viewport, &r)) return def;
    return r;
  }
  // A px value (borders, outline, radii): percentages are dropped.
  f32 px(Prop p, f32 def, f32 parent_value, f32 font_size) const {
    const Decl* d = w.get(p);
    if (!d) return def;
    if (d->kind == DeclKind::Number) return __builtin_isfinite(d->num) ? d->num : def;
    if (d->kind == DeclKind::Inherit) return parent_value;
    if (d->kind == DeclKind::Initial) return def;
    LinLen v;
    Length r;
    if (!lin(d, &v, font_size) || !resolve_length(v, font_size, in.viewport, &r)) return def;
    return r.px;
  }
  // A color property. current: the element's color. inherit_value: the parent's value. exact: as
  // resolve_color's.
  Color color(Prop p, Color def, Color current, Color inherit_value, bool* set = nullptr, f32 utility_alpha = 1,
              u16* exact = nullptr) const {
    const Decl* d = w.get(p);
    if (set) *set = false;
    if (exact) *exact = 0;
    if (!d) return def;
    if (d->kind == DeclKind::Inherit) return inherit_value;
    if (d->kind == DeclKind::Initial || d->kind != DeclKind::Color) return def;
    if (d->color.kind == ColorKind::Inherit) return inherit_value;
    Color c;
    if (!resolve_color(d->color, ctx, current, &c, utility_alpha, 0, exact)) return def;
    if (set) *set = true;
    return c;
  }
  bool is_current(Prop p) const {
    const Decl* d = w.get(p);
    return d && d->kind == DeclKind::Color && d->color.kind == ColorKind::Current;
  }
};

// The space-x / divide-y patterns: value * reverse, or value * (1 - reverse).
f32 reverse_factor(const Decl& d, const Winners& w) {
  if (!(d.flags & (DeclSpaceStart | DeclSpaceEnd | DeclDivideStart | DeclDivideEnd))) return 1;
  const Decl* r = w.get((Prop)d.var);
  f32 rev = r && r->kind == DeclKind::Number && __builtin_isfinite(r->num) ? r->num : 0;
  return (d.flags & (DeclSpaceStart | DeclDivideStart)) ? rev : 1 - rev;
}

void insertion_sort_vars(ScopeVar* v, u32 n);

u8 ws_collapse(WhiteSpace ws) {
  switch (ws) {
    case WhiteSpace::Pre:
    case WhiteSpace::PreWrap: return 1;
    case WhiteSpace::PreLine: return 2;
    case WhiteSpace::BreakSpaces: return 3;
    default: return 0;
  }
}
u8 ws_nowrap(WhiteSpace ws) { return ws == WhiteSpace::NoWrap || ws == WhiteSpace::Pre ? 1 : 0; }
WhiteSpace ws_compose(u8 collapse, u8 nowrap) {
  switch (collapse) {
    case 1: return nowrap ? WhiteSpace::Pre : WhiteSpace::PreWrap;
    case 2: return nowrap ? WhiteSpace::NoWrap : WhiteSpace::PreLine;
    case 3: return WhiteSpace::BreakSpaces;
    default: return nowrap ? WhiteSpace::NoWrap : WhiteSpace::Normal;
  }
}

u16 bolder(u16 w) { return w < 350 ? 400 : w < 550 ? 700 : 900; }
u16 lighter(u16 w) { return w < 550 ? 100 : w < 750 ? 400 : 700; }

// Scrollbars (not inherited: `inherit` takes the parent's values). Thicknesses and colors of the
// hovered and active states fall back to the state below (active to hovered to normal); an unset
// thumb color keeps the paint context's default (ScrollbarStyle::thumb_set). The gutters layout
// reserves (LayoutStyle) follow from the normal thicknesses and the margins across the scrollbars.
void compute_scrollbars(const Computer& cx, const Winners& w, const Style& P, Color color, f32 size, Style& s) {
  ScrollbarStyle sb;
  static constexpr ScrollbarStyle defaults{};
  const ScrollbarStyle& pb = P.scrollbar ? *P.scrollbar : defaults;
  const Prop width_props[3] = {Prop::ScrollbarWidth, Prop::ScrollbarWidthHover, Prop::ScrollbarWidthActive};
  const Prop size_props[3][2] = {{Prop::ScrollbarSizeX, Prop::ScrollbarSizeY},
                                 {Prop::ScrollbarSizeXHover, Prop::ScrollbarSizeYHover},
                                 {Prop::ScrollbarSizeXActive, Prop::ScrollbarSizeYActive}};
  const Prop thumb_props[3] = {Prop::ScrollbarThumb, Prop::ScrollbarThumbHover, Prop::ScrollbarThumbActive};
  const Prop track_props[3] = {Prop::ScrollbarTrack, Prop::ScrollbarTrackHover, Prop::ScrollbarTrackActive};
  u8 width_kw = KwScrollbarAuto;
  for (u32 st = 0; st < 3; st++) {
    const Decl* wd = w.get(width_props[st]);
    bool kw = wd && wd->kind == DeclKind::Keyword;
    if (st == 0 && kw) width_kw = wd->kw;
    f32 kw_size = kw && wd->kw == KwScrollbarThin ? kScrollbarThinSize : kScrollbarAutoSize;
    for (u32 a = 0; a < 2; a++) {
      f32 below = st == 0 || kw ? kw_size : sb.size[st - 1][a];
      sb.size[st][a] = max(0.f, cx.px(size_props[st][a], below, pb.size[st][a], size));
    }
    // Colors: `inherit` takes the parent's (and whether its thumb was set).
    auto inherits = [&](Prop p) {
      const Decl* d = w.get(p);
      return d && d->inherits();
    };
    Color thumb_below = st ? sb.thumb[st - 1] : Color{};
    bool set;
    sb.thumb[st] = cx.color(thumb_props[st], thumb_below, color, pb.thumb[st], &set);
    bool set_below = st && (sb.thumb_set & (1u << (st - 1)));
    if (inherits(thumb_props[st])) set = (pb.thumb_set & (1u << st)) != 0;
    else if (!set) set = set_below;
    if (set) sb.thumb_set |= (u8)(1u << st);
    Color track_below = st ? sb.track[st - 1] : Color{};
    sb.track[st] = cx.color(track_props[st], track_below, color, pb.track[st]);
  }
  sb.corner = cx.color(Prop::ScrollbarCorner, Color{}, color, pb.corner);
  sb.thumb_radius = max(0.f, cx.px(Prop::ScrollbarThumbRadius, sb.thumb_radius, pb.thumb_radius, size));
  sb.track_radius = max(0.f, cx.px(Prop::ScrollbarTrackRadius, sb.track_radius, pb.track_radius, size));
  for (u32 i = 0; i < 4; i++) {
    sb.padding[i] = max(0.f, cx.px((Prop)((u32)Prop::ScrollbarPaddingTop + i), sb.padding[i], pb.padding[i], size));
    sb.margin[i] = max(0.f, cx.px((Prop)((u32)Prop::ScrollbarMarginTop + i), sb.margin[i], pb.margin[i], size));
  }
  sb.min_thumb = max(0.f, cx.px(Prop::ScrollbarThumbMin, sb.min_thumb, pb.min_thumb, size));
  sb.show = (ScrollbarShow)cx.kw(Prop::ScrollbarShow, (u8)sb.show);
  sb.fade_ms = max(0.f, cx.num(Prop::ScrollbarDuration, sb.fade_ms));
  sb.delay_ms = max(0.f, cx.num(Prop::ScrollbarDelay, sb.delay_ms));
  // Hidden: scrollbar-none hides both, scrollbar-x-* / -y-* decide their axis when present.
  bool none = width_kw == KwScrollbarNone;
  const Decl* hx = w.get(Prop::ScrollbarHideX);
  const Decl* hy = w.get(Prop::ScrollbarHideY);
  bool hide_x = hx && hx->kind == DeclKind::Keyword ? hx->kw != 0 : none;
  bool hide_y = hy && hy->kind == DeclKind::Keyword ? hy->kw != 0 : none;
  sb.hidden = (u8)((hide_x ? 1 : 0) | (hide_y ? 2 : 0));
  // Gutters (scroll containers only, so other elements keep equal layout styles).
  LayoutStyle& l = s.layout;
  auto scroll_axis = [](Overflow o) { return o == Overflow::Hidden || o == Overflow::Scroll || o == Overflow::Auto; };
  ScrollbarGutter g = (ScrollbarGutter)cx.kw(Prop::ScrollbarGutter, (u8)ScrollbarGutter::Overlay);
  if (g != ScrollbarGutter::Overlay && (scroll_axis(l.overflow_x) || scroll_axis(l.overflow_y))) {
    sb.gutter = g;
  }
  s.scrollbar = scrollbar_intern(sb);
}

// The custom properties an element sets (its frame): its own winners, then inline --x attributes.
void element_vars(const ComputeIn& in, const Winners& w, const ScopeVar** vars, u16* count) {
  u32 inline_n = 0;
  for (const Attr& a : in.attrs) inline_n += starts_with(a.name, "--");
  *vars = nullptr;
  *count = 0;
  if (w.ncustom == 0 && inline_n == 0) return;
  ArenaScope scope(scratch());
  ScopeVar* list = arena_array<ScopeVar>(scratch(), w.ncustom + inline_n);
  u32 n = 0;
  auto put = [&](u16 id, Str value) {
    for (u32 i = 0; i < n; i++)
      if (list[i].id == id) return (void)(list[i].value = value);
    list[n++] = {id, value};
  };
  for (u32 i = 0; i < w.ncustom; i++) put(w.custom[i].id, text_intern(w.custom[i].d->text));
  for (const Attr& a : in.attrs)
    if (starts_with(a.name, "--")) put(var_id(a.name), text_intern(a.value));
  insertion_sort_vars(list, n);
  *vars = vars_intern(list, n);
  *count = (u16)n;
}

// ---------------------------------------------------------------------------------------------
// Gradients: background-image's CSS text (the compiler's composition, an arbitrary value) parsed where
// it is used, its var() included.

Str gradient_trim(Str s) {
  while (s.len() && (s[0] == ' ' || s[0] == '\t' || s[0] == '\n')) s = sub(s, 1);
  while (s.len() && (s[s.len() - 1] == ' ' || s[s.len() - 1] == '\t' || s[s.len() - 1] == '\n')) s = {s.ptr, s.len() - 1};
  return s;
}

// var(--name[, fallback]): the name's id and the fallback (empty when none).
bool gradient_var(Str t, u16* id, Str* fallback) {
  if (!starts_with(t, "var(") || t[t.len() - 1] != ')') return false;
  Str in = sub(t, 4, t.len() - 5);
  isize comma = find(in, ',');
  Str name = gradient_trim(comma < 0 ? in : sub(in, 0, (usize)comma));
  if (!starts_with(name, "--")) return false;
  *id = var_id(name);
  *fallback = comma < 0 ? Str() : gradient_trim(sub(in, (usize)comma + 1));
  return true;
}

// s split at top-level separators (commas, or runs of spaces when sep is ' ').
u32 gradient_split(Str s, char sep, Str* out, u32 max) {
  u32 n = 0;
  i32 depth = 0;
  usize start = 0;
  for (usize i = 0; i <= s.len(); i++) {
    char c = i < s.len() ? s[i] : sep;
    if (c == '(') depth++;
    else if (c == ')' && depth > 0) depth--;
    if (depth || c != sep) continue;
    Str part = gradient_trim(sub(s, start, i - start));
    start = i + 1;
    if (part.empty() && sep == ' ') continue;
    if (n == max) return max + 1;
    out[n++] = part;
  }
  return n;
}

// A stop's exact color (resolve_color's exact id).
void set_exact(ColorStop* s, u16 exact) {
  s->exact = exact != 0;
  if (exact) {
    const f32* lab = color_exact(exact);
    for (u32 k = 0; k < 3; k++) s->oklab[k] = lab[k];
  }
}

// A gradient being parsed: the prelude, then the stops.
struct GradientParse {
  const Computer& cx;
  f32 size;     // font size (em)
  Color color;  // currentColor
  Gradient g;
  ColorStop stops[12];
  u32 n = 0;
  bool space_set = false;
  bool legacy = true;  // only legacy sRGB colors (hex, rgb(), hsl(), names): CSS interpolates those in sRGB by default

  void kind(GradientKind k) {
    g.kind = k;
    if (k == GradientKind::Conic) g.angle = 0;  // from 0deg (linear: to bottom)
  }
  // A length or percentage (lengths in px).
  bool length(Str v, Length* out) const {
    ClassMemory mem;
    ClassMemory* saved = classes_memory_target(&mem);
    const Expr* e = css_parse_length(v);
    classes_memory_target(saved);
    LinLen lv;
    bool number = false, ok = e && eval_expr(e, cx.ctx, &lv, &number) && (!number || lv.px == 0);
    classes_memory_free(&mem);
    return ok && resolve_length(lv, size, cx.in.viewport, out);
  }
  bool color_of(Str v, ColorStop* out) {
    ClassMemory mem;
    ClassMemory* saved = classes_memory_target(&mem);
    ColorVal cv;
    bool ok = css_parse_color(v, &cv);
    classes_memory_target(saved);
    u16 exact = 0;
    ok = ok && resolve_color(cv, cx.ctx, color, &out->color, 1, 0, &exact);
    classes_memory_free(&mem);
    set_exact(out, exact);
    if (ok && !(starts_with(v, "#") || starts_with(v, "rgb") || starts_with(v, "hsl") || (v[0] >= 'a' && v[0] <= 'z' &&
                                                                                     find(v, '(') < 0)))
      legacy = false;  // oklch(), oklab(), lab(), color(), var()...
    return ok;
  }
  // in <space> [<hue method> hue]: the words after "in".
  bool method(Str* w, u32 nw) {
    if (nw == 0) return false;
    struct {
      const char* name;
      ColorSpace space;
    } spaces[] = {{"srgb", ColorSpace::Srgb},       {"srgb-linear", ColorSpace::SrgbLinear}, {"oklab", ColorSpace::Oklab},
                  {"oklch", ColorSpace::Oklch},     {"hsl", ColorSpace::Hsl},                {"lab", ColorSpace::Oklab},
                  {"lch", ColorSpace::Oklch},       {"hwb", ColorSpace::Hsl},                {"xyz", ColorSpace::SrgbLinear},
                  {"xyz-d50", ColorSpace::SrgbLinear}, {"xyz-d65", ColorSpace::SrgbLinear}, {"display-p3", ColorSpace::Srgb},
                  {"a98-rgb", ColorSpace::Srgb},    {"prophoto-rgb", ColorSpace::Srgb},      {"rec2020", ColorSpace::Srgb}};
    bool found = false;
    for (auto& s : spaces)
      if (w[0] == cstr(s.name)) g.space = s.space, found = true;
    if (!found) return false;
    space_set = true;
    if (nw == 1) return true;
    if (nw != 3 || w[2] != "hue") return false;
    struct {
      const char* name;
      HueMethod hue;
    } hues[] = {{"shorter", HueMethod::Shorter}, {"longer", HueMethod::Longer}, {"increasing", HueMethod::Increasing},
                {"decreasing", HueMethod::Decreasing}};
    for (auto& h : hues)
      if (w[1] == cstr(h.name)) return (g.hue = h.hue), true;
    return false;
  }
  // at <position>: one or two keywords or lengths.
  bool position(Str* w, u32 nw) {
    if (nw == 0 || nw > 2) return false;
    Length x = len_pct(50), y = len_pct(50);
    auto kw = [](Str v, Length* out, bool* vertical) {
      if (v == "left" || v == "top") *out = len_pct(0);
      else if (v == "right" || v == "bottom") *out = len_pct(100);
      else if (v == "center") *out = len_pct(50);
      else return false;
      *vertical = v == "top" || v == "bottom";
      return true;
    };
    bool v0 = false, v1 = false;
    Length a, b;
    if (!kw(w[0], &a, &v0) && !length(w[0], &a)) return false;
    if (nw == 1) {
      (v0 ? y : x) = a;
    } else {
      if (!kw(w[1], &b, &v1) && !length(w[1], &b)) return false;
      if (v0 || (w[1] == "left" || w[1] == "right")) swap(a, b);  // y first
      x = a, y = b;
    }
    g.center_x = x, g.center_y = y;
    return true;
  }
  // The prelude of the gradient's kind; false when the argument is not one (a color stop).
  bool prelude(Str arg) {
    Str w[12];
    u32 nw = gradient_split(arg, ' ', w, IW_COUNT(w));
    if (nw == 0 || nw > IW_COUNT(w)) return false;
    u32 i = 0;
    bool any = false;
    while (i < nw) {
      if (w[i] == "in") {
        u32 k = i + 1;
        while (k < nw && w[k] != "to" && w[k] != "at" && w[k] != "from") k++;
        if (!method(w + i + 1, k - i - 1)) return false;
        i = k;
      } else if (g.kind == GradientKind::Linear && w[i] == "to") {
        u8 corner = 0;
        u32 k = i + 1;
        for (; k < nw && k < i + 3; k++) {
          u8 bit = w[k] == "top" ? 1 : w[k] == "right" ? 2 : w[k] == "bottom" ? 4 : w[k] == "left" ? 8 : 0;
          if (!bit || (corner & bit)) break;
          corner |= bit;
        }
        if (k == i + 1 || (corner & 5) == 5 || (corner & 10) == 10) return false;
        static const f32 kSide[9] = {0, 0, 90, 0, 180, 0, 0, 0, 270};
        if (corner == 1 || corner == 2 || corner == 4 || corner == 8) g.angle = kSide[corner];
        else g.corner = corner;
        i = k;
      } else if (g.kind == GradientKind::Conic && w[i] == "from" && i + 1 < nw) {
        f32 deg;
        if (!css_parse_angle(w[i + 1], &deg) || !__builtin_isfinite(deg)) return false;
        g.angle = deg;
        i += 2;
      } else if (g.kind != GradientKind::Linear && w[i] == "at") {
        u32 k = i + 1;
        while (k < nw && w[k] != "in") k++;
        if (!position(w + i + 1, k - i - 1)) return false;
        i = k;
      } else if (g.kind == GradientKind::Linear) {
        f32 deg;
        if (!css_parse_angle(w[i], &deg) || !__builtin_isfinite(deg)) return false;
        g.angle = deg;
        i++;
      } else if (g.kind == GradientKind::Radial && (w[i] == "circle" || w[i] == "ellipse")) {
        g.circle = w[i] == "circle";
        i++;
      } else if (g.kind == GradientKind::Radial) {
        struct {
          const char* name;
          RadialExtent e;
        } extents[] = {{"closest-side", RadialExtent::ClosestSide}, {"closest-corner", RadialExtent::ClosestCorner},
                       {"farthest-side", RadialExtent::FarthestSide}, {"farthest-corner", RadialExtent::FarthestCorner}};
        bool found = false;
        for (auto& e : extents)
          if (w[i] == cstr(e.name)) g.extent = e.e, found = true;
        if (found) {
          i++;
        } else {
          Length l;
          if (!length(w[i], &l)) return false;  // a color stop
          (g.extent == RadialExtent::Explicit ? g.radius_y : g.radius_x) = l;
          if (g.extent != RadialExtent::Explicit) g.radius_y = l;
          g.extent = RadialExtent::Explicit;
          i++;
        }
      } else {
        return false;
      }
      any = true;
    }
    return any;
  }
  // <color> [<position> [<position>]], or a lone position (a transition hint: ignored).
  bool stop(Str arg) {
    Str w[4];
    u32 nw = gradient_split(arg, ' ', w, IW_COUNT(w));
    if (nw == 0 || nw > 3) return false;
    ColorStop c;
    if (!color_of(w[0], &c)) {
      Length l;
      return nw == 1 && length(w[0], &l);
    }
    for (u32 k = 0; k < (nw == 1 ? 1u : nw - 1); k++) {
      if (n == IW_COUNT(stops)) return true;
      ColorStop& s = stops[n++];
      s = c;
      s.pos = len_auto();
      if (nw == 1) continue;
      f32 deg;
      if (g.kind == GradientKind::Conic && css_parse_angle(w[k + 1], &deg)) {
        if (!__builtin_isfinite(deg)) return false;
        s.pos = len_pct(deg / 3.6f);
      } else if (!length(w[k + 1], &s.pos)) return false;
    }
    return true;
  }
  // Comma separated arguments: a prelude first, then stops.
  bool args(Str text, bool prelude_only = false) {
    Str a[24];
    u32 na = gradient_split(text, ',', a, IW_COUNT(a));
    if (na == 0 || na > IW_COUNT(a)) return false;
    u32 i = prelude(a[0]) ? 1 : 0;
    if (prelude_only && i == 0) return false;
    for (; i < na; i++)
      if (!stop(a[i])) return false;
    return true;
  }
  const Gradient* finish() {
    if (n == 0) return nullptr;
    if (!space_set) g.space = legacy ? ColorSpace::Srgb : ColorSpace::Oklab;
    g.stops = stops;
    g.count = (u16)n;
    return gradient_intern(g);
  }
};

// background-image: the compiler's gradient composition (a Composed declaration), a gradient written
// out (bg-[linear-gradient(...)]), none, or the parent's (inherit).
const Gradient* background_gradient(const Computer& cx, const Winners& w, const Style& parent, Color color, f32 size) {
  const Decl* d = w.get(Prop::BackgroundImage);
  if (!d) return nullptr;
  if (d->kind == DeclKind::Inherit) return parent.gradient;
  GradientParse p{cx, size, color};
  p.g.size_x = cx.length(Prop::BackgroundSizeX, len_auto(), len_auto(), size);
  p.g.size_y = cx.length(Prop::BackgroundSizeY, len_auto(), len_auto(), size);
  p.g.repeat = (BgRepeat)cx.kw(Prop::BackgroundRepeat, 0);
  // var(--x) texts stand for the variable's value.
  auto text_of_value = [&](Str t) {
    u16 id;
    Str fallback;
    if (gradient_var(t, &id, &fallback)) {
      Str v = lookup_var(cx.env, id).text;
      return v.empty() ? fallback : v;
    }
    return t;
  };
  if (d->kind == DeclKind::Text) {
    Str t = gradient_trim(d->text);
    static const struct {
      const char* fn;
      GradientKind kind;
    } kinds[] = {{"linear-gradient(", GradientKind::Linear}, {"radial-gradient(", GradientKind::Radial},
                 {"conic-gradient(", GradientKind::Conic}};
    const Gradient* above = nullptr;
    for (usize start = 0; start < t.len();) {
      usize end = start;
      u32 depth = 0;
      for (; end < t.len(); end++) {
        char c = t[end];
        if (c == '(') depth++;
        if (c == ')') {
          if (!depth) return nullptr;
          depth--;
        }
        if (!depth && c == ',') break;
      }
      Str image = gradient_trim(sub(t, start, end - start));
      GradientParse layer{cx, size, color};
      layer.g = p.g;
      layer.g.above = above;
      above = nullptr;
      for (auto& k : kinds) {
        Str fn = cstr(k.fn);
        if (!starts_with(image, fn) || image.len() <= fn.len() || image[image.len() - 1] != ')') continue;
        layer.kind(k.kind);
        if (layer.args(sub(image, fn.len(), image.len() - fn.len() - 1))) above = layer.finish();
        break;
      }
      if (!above || depth || end + 1 == t.len()) return nullptr;
      start = end + 1;
    }
    return above;
  }
  if (d->kind != DeclKind::Composed || d->kw == KwNone) return nullptr;
  p.kind(d->kw == KwImageRadial ? GradientKind::Radial : d->kw == KwImageConic ? GradientKind::Conic : GradientKind::Linear);
  u8 mode = cx.kw(Prop::UtilityGradientStops, 0);
  if (mode == 0) {  // no stop colors: linear-gradient(var(--iw-gradient-stops, <fallback>))
    Str fallback = text_of_value(gradient_trim(d->text));
    return !fallback.empty() && p.args(fallback) ? p.finish() : nullptr;
  }
  if (mode == KwStopsVia && cx.kw(Prop::UtilityGradientViaStops, 0) != 1) return nullptr;
  const Decl* pd = w.get(Prop::UtilityGradientPosition);
  Str position = !pd ? Str() : pd->kind == DeclKind::Text ? pd->text : pd->kind == DeclKind::CssVar ? cx.var_text(pd) : Str();
  if (position.empty() || !p.args(position, true)) return nullptr;
  // the compiler's palette is oklch(): no longer legacy colors.
  p.legacy = false;
  bool via = cx.kw(Prop::UtilityGradientViaStops, 0) == 1;
  struct {
    Prop color, pos;
    f32 def;
  } utility[3] = {{Prop::UtilityGradientFrom, Prop::UtilityGradientFromPosition, 0},
             {Prop::UtilityGradientVia, Prop::UtilityGradientViaPosition, 50},
             {Prop::UtilityGradientTo, Prop::UtilityGradientToPosition, 100}};
  for (u32 k = 0; k < 3; k++) {
    if (k == 1 && !via) continue;
    if (p.n == IW_COUNT(p.stops)) break;
    ColorStop& s = p.stops[p.n++];
    u16 exact;
    s.color = cx.color(utility[k].color, Color{}, color, Color{}, nullptr, 1, &exact);
    set_exact(&s, exact);
    s.pos = cx.length(utility[k].pos, len_pct(utility[k].def), len_pct(utility[k].def), size);
  }
  return p.finish();
}

void compute(const ComputeIn& in, const Winners& w, ComputeOut* out) {  Computer cx(in, w);
  const StyleScope& ps = *in.parent;
  const TextStyle& pt = ps.text;
  const Style& P = in.parent_style ? *in.parent_style : *default_style();

  // Custom properties, then the font size (em), then the color (currentColor).
  const ScopeVar* vars;
  u16 nvars;
  element_vars(in, w, &vars, &nvars);
  cx.env = {vars, nvars, in.dark_class, in.frames, in.nframes};
  cx.ctx = {&cx.env, pt.size, in.viewport};

  f32 size = pt.size;
  if (const Decl* d = w.get(Prop::FontSize)) {
    LinLen v;
    if (d->kind == DeclKind::Initial) size = 16;
    else if (d->kind != DeclKind::Inherit && cx.lin(d, &v, pt.size)) {
      if (v.vw != 0 || v.vh != 0) g_viewport_used = true;
      f32 next = v.px + (v.em + v.pct * 0.01f) * pt.size + v.vw * in.viewport.x * 0.01f + v.vh * in.viewport.y * 0.01f;
      if (__builtin_isfinite(next)) size = next;
    }
  }
  cx.ctx.font_size = size;
  Color color = cx.color(Prop::Color, pt.color, pt.color, pt.color);

  Style& s = out->style;
  s = Style();
  TextStyle& t = s.text;
  t = pt;
  t.size = size;
  t.color = color;
  s.cursor = (CursorKind)cx.kw(Prop::Cursor, (u8)ps.cursor);
  s.visibility = (Visibility)cx.kw(Prop::Visibility, (u8)ps.visibility);
  s.pointer_events = (PointerEvents)cx.kw(Prop::PointerEvents, (u8)ps.pointer_events);

  // Text.
  t.family = (FontFamily)cx.kw(Prop::FontFamily, (u8)pt.family);
  if (const Decl* d = w.get(Prop::FontWeight)) {
    if (d->kind == DeclKind::Number && __builtin_isfinite(d->num)) t.weight = (u16)clamp(d->num, 1.f, 1000.f);
    else if (d->kind == DeclKind::Keyword) t.weight = d->kw == KwBolder ? bolder(pt.weight) : d->kw == KwLighter ? lighter(pt.weight) : pt.weight;
    else if (d->kind == DeclKind::Initial) t.weight = 400;
  }
  t.italic = cx.kw(Prop::FontStyle, pt.italic) != 0;
  t.tabular_nums = cx.kw(Prop::FontVariantNumeric, pt.tabular_nums) != 0;
  t.align = (TextAlign)cx.kw(Prop::TextAlign, (u8)pt.align);
  t.transform = (TextTransform)cx.kw(Prop::TextTransform, (u8)pt.transform);
  t.white_space = ws_compose(cx.kw(Prop::WhiteSpaceCollapse, ws_collapse(pt.white_space)),
                             cx.kw(Prop::TextWrapMode, ws_nowrap(pt.white_space)));
  t.word_break = (WordBreak)cx.kw(Prop::WordBreak, (u8)pt.word_break);
  t.overflow_wrap = (OverflowWrap)cx.kw(Prop::OverflowWrap, (u8)pt.overflow_wrap);
  if (in.dir)
    t.direction = in.dir == detail::DirAutoRtl       ? text::Direction::Rtl
                  : in.dir == detail::DirAutoNeutral ? text::Direction::Auto
                                                     : text::Direction::Ltr;
  // Line height: a number inherits as the number, a length as px.
  {
    f32 ratio = pt.line_height_ratio, lh = pt.line_height;
    const Decl* d = w.get(Prop::LineHeight);
    if (d && d->kind == DeclKind::VarOr) {
      const Decl* utility = w.get(Prop::UtilityLeading);
      if (utility) {
        d = utility;
      } else {
        if (__builtin_isfinite(d->num) && __builtin_isfinite(size * d->num)) ratio = d->num, lh = 0;
        d = nullptr;
      }
    }
    if (d) {
      LinLen v;
      Length r;
      bool number;
      if (d->kind == DeclKind::Number) {
        if (__builtin_isfinite(d->num) && __builtin_isfinite(size * d->num)) ratio = d->num;
      } else if (d->kind == DeclKind::Initial) {
        ratio = 1.2f;
      } else if (d->kind == DeclKind::Length) {
        if (resolve_length(d->len, size, in.viewport, &r)) ratio = 0, lh = r.px;
      } else if (d->kind == DeclKind::Expr && eval_expr(d->expr, cx.ctx, &v, &number)) {
        if (number) {
          if (__builtin_isfinite(size * v.px)) ratio = v.px;
        } else if (resolve_length(v, size, in.viewport, &r)) {
          ratio = 0, lh = r.px;
        }
      }
    }
    if (ratio > 0) {
      f32 scaled = size * ratio;
      if (__builtin_isfinite(scaled)) {
        t.line_height_ratio = ratio;
        t.line_height = scaled;
      } else {
        t.line_height_ratio = 0;
        t.line_height = size;
      }
    } else {
      t.line_height_ratio = ratio;
      t.line_height = lh;
    }
  }
  if (const Decl* d = w.get(Prop::LetterSpacing)) {
    LinLen v;
    Length r;
    if (d->kind == DeclKind::Initial) t.letter_spacing = 0;
    else if (d->kind != DeclKind::Inherit && cx.lin(d, &v, size) && resolve_length(v, size, in.viewport, &r))
      t.letter_spacing = r.px;
  }
  // Decorations propagate: an element adds its own lines to its ancestors'.
  if (const Decl* d = w.get(Prop::TextDecorationLine)) {
    if (d->kind == DeclKind::Keyword && d->kw != DecorationNone) {
      t.decoration_lines = (u8)(pt.decoration_lines | d->kw);
      t.decoration_color = cx.color(Prop::TextDecorationColor, color, color, color);
      t.decoration_style = (LineStyle)cx.kw(Prop::TextDecorationStyle, (u8)LineStyle::Solid);
      t.decoration_thickness = cx.len_px(Prop::TextDecorationThickness, 0, size);
    }
  }
  t.underline_offset = cx.len_px(Prop::TextUnderlineOffset, pt.underline_offset, size);
  // SVG paint: currentColor stays current for descendants (they re-resolve it).
  bool fill_set, stroke_set;
  t.fill = cx.color(Prop::Fill, ps.fill_current ? color : pt.fill, color, pt.fill, &fill_set);
  bool fill_current = fill_set ? cx.is_current(Prop::Fill) : ps.fill_current;
  Color stroke_default = ps.stroke_current ? color : pt.stroke;
  bool stroke_current = ps.stroke_current;
  if (in.tag == Tag::Icon && !ps.stroke_current) stroke_default = color, stroke_current = true;  // stroke="currentColor"
  t.stroke = cx.color(Prop::Stroke, stroke_default, color, pt.stroke, &stroke_set);
  if (stroke_set) stroke_current = cx.is_current(Prop::Stroke);
  else if (in.tag == Tag::Icon) stroke_current = true;
  t.stroke_width = cx.len_px(Prop::StrokeWidth, pt.stroke_width, size);
  t.caret = cx.color(Prop::CaretColor, pt.caret, color, pt.caret);
  t.accent = cx.color(Prop::AccentColor, pt.accent, color, pt.accent);
  t.border_collapse = cx.kw(Prop::BorderCollapse, pt.border_collapse) != 0;
  t.caption_bottom = cx.kw(Prop::CaptionSide, pt.caption_bottom) != 0;
  t.border_spacing_x = max(0.0f, cx.len_px(Prop::BorderSpacingX, pt.border_spacing_x, size));
  t.border_spacing_y = max(0.0f, cx.len_px(Prop::BorderSpacingY, pt.border_spacing_y, size));
  t.list_type = (ListStyleType)cx.kw(Prop::ListStyleType, (u8)pt.list_type);
  t.list_inside = cx.kw(Prop::ListStylePosition, pt.list_inside) != 0;
  t.text_box_edge = (TextBoxEdge)cx.kw(Prop::TextBoxEdge, (u8)pt.text_box_edge);
  t.selection_bg = cx.color(Prop::SelectionBackground, pt.selection_bg, color, pt.selection_bg);
  t.selection_fg = cx.color(Prop::SelectionColor, pt.selection_fg, color, pt.selection_fg);
  t.placeholder = cx.color(Prop::PlaceholderColor, with_alpha(color, color.a / 255.f * 0.5f), color, pt.placeholder);

  // Layout.
  cx.env.numeric = in.numeric;
  LayoutStyle& l = s.layout;
  const LayoutStyle& pl = P.layout;
  {
    u8 dv = cx.kw(Prop::Display, (u8)l.display);
    l.display = (Display)(dv & (u8)~KwListItem);
    l.list_item = (dv & KwListItem) != 0;
  }
  l.table_fixed = cx.kw(Prop::TableLayout, 0) != 0;
  if (const Decl* d = w.get(Prop::VerticalAlign)) {
    if (d->kind == DeclKind::Keyword) l.vertical_align = (VerticalAlign)d->kw;
    else if (d->kind == DeclKind::Inherit) l.vertical_align = pl.vertical_align;
  }
  l.position = (Position)cx.kw(Prop::Position, (u8)l.position);
  l.box_sizing = (BoxSizing)cx.kw(Prop::BoxSizing, (u8)l.box_sizing);
  l.flex_direction = (FlexDirection)cx.kw(Prop::FlexDirection, (u8)l.flex_direction);
  l.flex_wrap = (FlexWrap)cx.kw(Prop::FlexWrap, (u8)l.flex_wrap);
  l.justify_content = (Align)cx.kw(Prop::JustifyContent, (u8)l.justify_content);
  l.align_items = (Align)cx.kw(Prop::AlignItems, (u8)l.align_items);
  l.align_self = (Align)cx.kw(Prop::AlignSelf, (u8)l.align_self);
  l.align_content = (Align)cx.kw(Prop::AlignContent, (u8)l.align_content);
  l.justify_items = (Align)cx.kw(Prop::JustifyItems, (u8)l.justify_items);
  l.justify_self = (Align)cx.kw(Prop::JustifySelf, (u8)l.justify_self);
  l.overflow_x = (Overflow)cx.kw(Prop::OverflowX, (u8)l.overflow_x);
  l.overflow_y = (Overflow)cx.kw(Prop::OverflowY, (u8)l.overflow_y);
  l.grid_auto_flow = (GridFlow)cx.kw(Prop::GridAutoFlow, (u8)l.grid_auto_flow);
  l.width = cx.length(Prop::Width, l.width, pl.width, size);
  l.height = cx.length(Prop::Height, l.height, pl.height, size);
  l.min_width = cx.length(Prop::MinWidth, l.min_width, pl.min_width, size);
  l.min_height = cx.length(Prop::MinHeight, l.min_height, pl.min_height, size);
  l.max_width = cx.length(Prop::MaxWidth, l.max_width, pl.max_width, size);
  l.max_height = cx.length(Prop::MaxHeight, l.max_height, pl.max_height, size);
  if (const Decl* d = w.get(Prop::AspectRatio); d && d->kind == DeclKind::CssVar) {
    f32 ratio;
    if (css_parse_ratio(cx.var_text(d), &ratio) && __builtin_isfinite(ratio)) l.aspect_ratio = ratio;
  } else {
    l.aspect_ratio = cx.num(Prop::AspectRatio, l.aspect_ratio);
  }
  for (u32 i = 0; i < 4; i++) {
    l.inset[i] = cx.length((Prop)((u32)Prop::InsetTop + i), l.inset[i], pl.inset[i], size);
    l.padding[i] = cx.length((Prop)((u32)Prop::PaddingTop + i), l.padding[i], pl.padding[i], size);
    Prop mp = (Prop)((u32)Prop::MarginTop + i);
    const Decl* md = w.get(mp);
    LinLen v;
    Length r;
    if (md && (md->flags & (DeclSpaceStart | DeclSpaceEnd)) && cx.lin(md, &v, size) &&
        resolve_length(lin_scale(v, reverse_factor(*md, w)), size, in.viewport, &r))
      l.margin[i] = r;
    else l.margin[i] = cx.length(mp, l.margin[i], pl.margin[i], size);
  }
  l.gap_row = cx.length(Prop::RowGap, l.gap_row, pl.gap_row, size);
  l.gap_column = cx.length(Prop::ColumnGap, l.gap_column, pl.gap_column, size);
  l.flex_grow = cx.num(Prop::FlexGrow, l.flex_grow);
  l.flex_shrink = cx.num(Prop::FlexShrink, l.flex_shrink);
  l.flex_basis = cx.length(Prop::FlexBasis, l.flex_basis, pl.flex_basis, size);
  l.order = (i32)clamp(cx.num(Prop::Order, (f32)l.order), -2147483648.0f, 2147483520.0f);
  const TrackList** tracks[4] = {&l.grid_template_columns, &l.grid_template_rows, &l.grid_auto_columns, &l.grid_auto_rows};
  const Prop track_props[4] = {Prop::GridTemplateColumns, Prop::GridTemplateRows, Prop::GridAutoColumns, Prop::GridAutoRows};
  for (u32 i = 0; i < 4; i++)
    if (const Decl* d = w.get(track_props[i]); d && d->kind == DeclKind::Tracks) *tracks[i] = d->tracks;
  GridLine* lines[4] = {&l.grid_column_start, &l.grid_column_end, &l.grid_row_start, &l.grid_row_end};
  const Prop line_props[4] = {Prop::GridColumnStart, Prop::GridColumnEnd, Prop::GridRowStart, Prop::GridRowEnd};
  for (u32 i = 0; i < 4; i++)
    if (const Decl* d = w.get(line_props[i]); d && d->kind == DeclKind::Line) *lines[i] = d->line;

  // Borders: width 0 when the style is none or hidden.
  {
    const Decl* d = w.get(Prop::BorderStyle);
    LineStyle bs = LineStyle::Solid;
    if (d && d->kind == DeclKind::Keyword) bs = (LineStyle)d->kw;
    else if (d && d->kind == DeclKind::VarOr) bs = (LineStyle)cx.kw(Prop::UtilityBorderStyle, d->kw);
    s.border_style = bs;
    for (u32 i = 0; i < 4; i++) {
      Prop bp = (Prop)((u32)Prop::BorderTopWidth + i);
      const Decl* bd = w.get(bp);
      f32 bw = 0;
      LinLen v;
      Length r;
      if (bd && (bd->flags & (DeclDivideStart | DeclDivideEnd)) && cx.lin(bd, &v, size) &&
          resolve_length(lin_scale(v, reverse_factor(*bd, w)), size, in.viewport, &r))
        bw = r.px;
      else bw = cx.px(bp, 0, pl.border[i], size);
      l.border[i] = (bs == LineStyle::None || bs == LineStyle::Hidden) ? 0 : max(bw, 0.f);
      s.border_color[i] = cx.color((Prop)((u32)Prop::BorderTopColor + i), color, color, P.border_color[i]);
    }
  }
  cx.env.numeric = nullptr;
  s.background = cx.color(Prop::BackgroundColor, Color{}, color, P.background);
  s.gradient = background_gradient(cx, w, P, color, size);
  s.bg_clip_text = cx.kw(Prop::BackgroundClip, 0) == 1;
  for (u32 i = 0; i < 4; i++) {
    Prop rp = (Prop)((u32)Prop::RadiusTopLeft + i);
    const Decl* rd = w.get(rp);
    LinLen v;
    if (rd && rd->kind != DeclKind::Inherit && rd->kind != DeclKind::Initial && cx.lin(rd, &v, size) && v.pct >= 50) s.radius[i] = 1e9f;
    else s.radius[i] = max(cx.px(rp, 0, P.radius[i], size), 0.f);
  }
  s.opacity = clamp(cx.factor(Prop::Opacity, 1), 0.f, 1.f);
  // Resolve only the decoration winners. With no matched declaration this is the same
  // one winner-word test as for an outline alone, including for a plain text or list style.
  {
    LineStyle os = LineStyle::None;
    constexpr u32 outline = (u32)Prop::OutlineStyle, fade = (u32)Prop::ScrollFade;
    static_assert(outline / 64 == fade / 64);
    constexpr u64 outline_bit = 1ull << (outline % 64), fade_bit = 1ull << (fade % 64);
    if (u64 matched = w.set[outline / 64] & (outline_bit | fade_bit)) {
      if (matched & outline_bit) {
        const Decl& d = *w.win[outline];
        if (d.kind == DeclKind::Keyword) os = (LineStyle)d.kw;
        else if (d.kind == DeclKind::VarOr) os = (LineStyle)cx.kw(Prop::UtilityOutlineStyle, d.kw);
      }
      if ((matched & fade_bit) && w.win[fade]->kind == DeclKind::Keyword) {
        u8 edges = w.win[fade]->kw;
        if (edges == kFadeStart || edges == kFadeEnd)
          edges = 1 << ((edges == kFadeStart) != in.rtl ? SideLeft : SideRight);
        if (l.overflow_x == Overflow::Visible || l.overflow_x == Overflow::Clip) edges &= ~((1 << SideLeft) | (1 << SideRight));
        if (l.overflow_y == Overflow::Visible || l.overflow_y == Overflow::Clip) edges &= ~((1 << SideTop) | (1 << SideBottom));
        if (l.display != Display::Contents) s.scroll_fade = edges;
      }
    }
    s.outline_style = os;
    s.outline_width = os == LineStyle::None ? 0 : cx.px(Prop::OutlineWidth, 3, P.outline_width, size);
    s.outline_offset = cx.px(Prop::OutlineOffset, 0, P.outline_offset, size);
    s.outline_color = cx.color(Prop::OutlineColor, color, color, P.outline_color);
  }
  // Box shadow: the compiler's inset-shadow, inset-ring, ring-offset, ring, shadow composition.
  if (const Decl* d = w.get(Prop::BoxShadow); d && d->kind == DeclKind::Composed) {
    Shadow layers[16];
    u32 n = 0;
    auto add_list = [&](Prop list_prop, Prop color_prop, Prop alpha_prop, u8 source) {
      const Decl* ld = w.get(list_prop);
      if (!ld || ld->kind != DeclKind::Shadows) return;
      const Decl* cd = w.get(color_prop);
      f32 alpha = cx.num(alpha_prop, 1);
      for (u32 i = 0; i < ld->shadows.count && n < IW_COUNT(layers); i++) {
        const ShadowLayer& sl = ld->shadows.layers[i];
        if (!(__builtin_isfinite(sl.x) && __builtin_isfinite(sl.y) && __builtin_isfinite(sl.blur) &&
              __builtin_isfinite(sl.spread)))
          continue;
        Shadow& sh = layers[n];
        sh = Shadow();
        sh.x = sl.x, sh.y = sl.y, sh.blur = sl.blur, sh.spread = sl.spread, sh.inset = sl.inset;
        sh.source = source;
        Color c;
        bool ok = false;
        if (sl.replaceable && cd && cd->kind == DeclKind::Color) ok = resolve_color(cd->color, cx.ctx, color, &c, alpha);
        if (!ok) ok = resolve_color(sl.color, cx.ctx, color, &c);
        if (!ok || c.a == 0) continue;
        sh.color = c;
        n++;
      }
    };
    auto add_ring = [&](f32 spread, Prop color_prop, Color def, bool inset, u8 source) {
      if (n >= IW_COUNT(layers)) return;
      Color c = cx.color(color_prop, def, color, def);
      if (c.a == 0 || spread == 0) return;
      Shadow& sh = layers[n++];
      sh = Shadow();
      sh.spread = spread;
      sh.color = c;
      sh.inset = inset;
      sh.source = source;
    };
    bool ring_inset = cx.kw(Prop::UtilityRingInset, KwNone) == KwInset;
    f32 offset = cx.len_px(Prop::UtilityRingOffsetWidth, 0, size);
    add_list(Prop::UtilityInsetShadow, Prop::UtilityInsetShadowColor, Prop::UtilityInsetShadowAlpha, ShadowFromInsetShadow);
    if (w.get(Prop::UtilityInsetRingShadow))
      add_ring(cx.len_px(Prop::UtilityInsetRingShadow, 0, size), Prop::UtilityInsetRingColor, color, true, ShadowFromInsetRing);
    if (w.get(Prop::UtilityRingOffsetShadow))
      add_ring(offset, Prop::UtilityRingOffsetColor, rgb(0xFFFFFF), ring_inset, ShadowFromRingOffset);
    if (w.get(Prop::UtilityRingShadow)) {
      f32 spread = cx.len_px(Prop::UtilityRingShadow, 0, size) + offset;
      if (__builtin_isfinite(spread)) add_ring(spread, Prop::UtilityRingColor, color, ring_inset, ShadowFromRing);
    }
    add_list(Prop::UtilityShadow, Prop::UtilityShadowColor, Prop::UtilityShadowAlpha, ShadowFromShadow);
    s.shadows = shadows_intern(layers, n);
  } else if (d && d->kind == DeclKind::Inherit) {
    s.shadows = P.shadows;
  }
  // Transforms.
  Transform& tf = s.transform;
  if (const Decl* d = w.get(Prop::Translate); d && d->kind == DeclKind::Composed) {
    LinLen v;
    Length r;
    if (cx.lin(w.get(Prop::UtilityTranslateX), &v, size) && resolve_length(v, size, in.viewport, &r)) tf.translate_x = r;
    if (cx.lin(w.get(Prop::UtilityTranslateY), &v, size) && resolve_length(v, size, in.viewport, &r)) tf.translate_y = r;
  }
  if (const Decl* d = w.get(Prop::Scale); d && d->kind == DeclKind::Composed) {
    tf.scale_x = cx.factor(Prop::UtilityScaleX, 1);
    tf.scale_y = cx.factor(Prop::UtilityScaleY, 1);
  }
  if (w.get(Prop::Rotate)) tf.rotate = cx.angle(Prop::Rotate, 0);
  if (const Decl* d = w.get(Prop::Transform); d && d->kind == DeclKind::Composed) {
    tf.skew_x = cx.angle(Prop::UtilitySkewX, 0);
    tf.skew_y = cx.angle(Prop::UtilitySkewY, 0);
  }
  // origin-(--x): the variable holds a CSS position, "x y" or "y x" keywords or lengths, or one
  // value (the other axis centered). Each axis decl parses it and keeps its own coordinate.
  auto origin_from_var = [&](const Decl* d, bool want_x) {
    Str text = lookup_var(cx.env, d->expr->var).text;
    Str parts[2];
    u32 np = 0;
    for (usize i = 0; i < text.len() && np < 2;) {
      while (i < text.len() && text[i] == ' ') i++;
      usize st = i;
      while (i < text.len() && text[i] != ' ') i++;
      if (i > st) parts[np++] = sub(text, st, i - st);
    }
    Length x = len_pct(50), y = len_pct(50);
    auto value = [&](Str v, bool horizontal, Length* out_len) {
      if (v == "center") *out_len = len_pct(50);
      else if (v == (horizontal ? Str("left") : Str("top"))) *out_len = len_pct(0);
      else if (v == (horizontal ? Str("right") : Str("bottom"))) *out_len = len_pct(100);
      else {
        // A part of the value: parsed into memory freed right after.
        ClassMemory mem;
        ClassMemory* saved = classes_memory_target(&mem);
        const Expr* e = css_parse_length(v);
        classes_memory_target(saved);
        LinLen lv;
        Length r;
        bool number;
        if (e && eval_expr(e, cx.ctx, &lv, &number) && resolve_length(lv, size, in.viewport, &r)) *out_len = r;
        classes_memory_free(&mem);
      }
    };
    if (np == 1) {
      if (parts[0] == "top" || parts[0] == "bottom") value(parts[0], false, &y);
      else value(parts[0], true, &x);
    } else if (np == 2) {
      Str a = parts[0], b = parts[1];
      if (a == "top" || a == "bottom" || b == "left" || b == "right") swap(a, b);
      value(a, true, &x), value(b, false, &y);
    }
    return want_x ? x : y;
  };
  auto origin = [&](Prop p, Length cur, Length parent) {
    const Decl* d = w.get(p);
    if (d && d->flags == 1 && d->kind == DeclKind::Expr && d->expr->op == ExprOp::Var)
      return origin_from_var(d, p == Prop::TransformOriginX);
    return cx.length(p, cur, parent, size);
  };
  tf.origin_x = origin(Prop::TransformOriginX, tf.origin_x, P.transform.origin_x);
  tf.origin_y = origin(Prop::TransformOriginY, tf.origin_y, P.transform.origin_y);
  s.has_transform = tf.translate_x.px != 0 || tf.translate_x.pct != 0 || tf.translate_y.px != 0 ||
                    tf.translate_y.pct != 0 || tf.scale_x != 1 || tf.scale_y != 1 || tf.rotate != 0 || tf.skew_x != 0 ||
                    tf.skew_y != 0;
  if (const Decl* d = w.get(Prop::ZIndex)) {
    LinLen v;
    bool number;
    // Saturated to the i32 range: z-[2147483647] (the overlay root's) is the largest.
    auto z_int = [](f32 n) -> i32 {
      if (!(n > -2147483648.0f)) return n != n ? 0 : -0x7FFFFFFF - 1;
      return n >= 2147483520.0f ? 0x7FFFFFFF : (i32)n;
    };
    if (d->kind == DeclKind::Number) s.z_index = z_int(d->num), s.z_auto = false;
    else if (d->kind == DeclKind::Expr && eval_expr(d->expr, cx.ctx, &v, &number) && number) s.z_index = z_int(v.px), s.z_auto = false;
  }
  s.isolate = cx.kw(Prop::Isolation, 0) == 1;
  s.clip_all = cx.kw(Prop::ClipPath, 0) == 1;
  s.user_select = (UserSelect)cx.kw(Prop::UserSelect, (u8)UserSelect::Auto);
  s.text_overflow = (TextOverflow)cx.kw(Prop::TextOverflow, (u8)TextOverflow::Clip);
  s.line_clamp = (u8)clamp(cx.num(Prop::LineClamp, 0), 0.f, 255.f);
  s.text_box_trim = (TextBoxTrim)cx.kw(Prop::TextBoxTrim, (u8)TextBoxTrim::None);
  s.touch_action = (TouchAction)min<u8>(cx.kw(Prop::TouchAction, (u8)TouchAction::Auto), (u8)TouchAction::PanY);
  s.field_sizing_content = cx.kw(Prop::FieldSizing, 0) == 1;
  s.object_fit = (ObjectFit)min<u8>(cx.kw(Prop::ObjectFit, (u8)ObjectFit::Fill), (u8)ObjectFit::ScaleDown);
  auto position = [&](Prop xp, Prop yp, Length initial, Length parent_x, Length parent_y) -> const ObjectPosition* {
    if (w.get(xp) || w.get(yp)) {
      Length x = cx.length(xp, initial, parent_x, size), y = cx.length(yp, initial, parent_y, size);
      if (x == initial && y == initial) return nullptr;
      ObjectPosition pos;
      memset((void*)&pos, 0, sizeof pos);
      canon_len(pos.x, x);
      canon_len(pos.y, y);
      u64 h = hash_bytes(&pos, sizeof pos);
      void* p = obj_find(KindObjectPosition, h, [&](const void* hit) { return memcmp(hit, &pos, sizeof pos) == 0; });
      if (!p) memcpy(p = obj_new(KindObjectPosition, sizeof pos, h), &pos, sizeof pos);
      return (const ObjectPosition*)p;
    }
    return nullptr;
  };
  s.object_position = position(Prop::ObjectPositionX, Prop::ObjectPositionY, len_pct(50), len_pct(50), len_pct(50));
  s.bg_position = position(Prop::BackgroundPositionX, Prop::BackgroundPositionY, len_pct(0), P.bg_x(), P.bg_y());
  if (const Decl* d = w.get(Prop::Filter); d && d->kind == DeclKind::Composed) s.blur = cx.len_px(Prop::UtilityBlur, 0, size);
  if (const Decl* d = w.get(Prop::BackdropFilter); d && d->kind == DeclKind::Composed) s.backdrop_blur = cx.len_px(Prop::UtilityBackdropBlur, 0, size);
  // Transitions: var(--iw-duration, 150ms), var(--iw-ease, default).
  if (const Decl* d = w.get(Prop::TransitionProperty); d && d->kind == DeclKind::Number) memcpy(&s.transition_props, &d->num, 4);
  if (const Decl* d = w.get(Prop::TransitionDuration)) {
    if (d->kind == DeclKind::VarOr) {
      if (!cx.time(w.get(Prop::UtilityDuration), &s.transition_ms) && __builtin_isfinite(d->num)) s.transition_ms = d->num;
    } else {
      cx.time(d, &s.transition_ms);
    }
  }
  s.transition_delay_ms = cx.time(Prop::TransitionDelay, 0);
  if (const Decl* d = w.get(Prop::TransitionTiming)) {
    if (d->kind == DeclKind::VarOr) {
      if (!cx.easing(w.get(Prop::UtilityEase), &s.transition_easing) && easing_finite(d->easing)) s.transition_easing = d->easing;
    } else {
      cx.easing(d, &s.transition_easing);
    }
  }
  // Animations (animation presets reads --iw-animation-*, --iw-duration, --iw-ease).
  if (const Decl* d = w.get(Prop::Animation); d && d->kind == DeclKind::Keyword) {
    Animation& a = s.animation;
    a.name = (AnimationName)d->kw;
    bool utility_vars = d->flags & 1;
    a.duration_ms = __builtin_isfinite(d->num) ? d->num : 0;
    a.iterations = d->var;
    a.easing = kEaseCss;
    cx.easing(w.get(Prop::AnimationTiming), &a.easing);
    if (utility_vars) {
      if (!cx.time(w.get(Prop::UtilityAnimationDuration), &a.duration_ms)) cx.time(w.get(Prop::UtilityDuration), &a.duration_ms);
      cx.easing(w.get(Prop::UtilityEase), &a.easing);
      a.delay_ms = cx.time(Prop::UtilityAnimationDelay, 0);
      a.iterations = (u16)clamp(cx.num(Prop::UtilityAnimationIterations, a.iterations), 0.f, 65535.f);
    }
    cx.time(w.get(Prop::AnimationDuration), &a.duration_ms);
    cx.time(w.get(Prop::AnimationDelay), &a.delay_ms);
    if (const Decl* e = w.get(Prop::AnimationIterations); e && e->kind == DeclKind::Number && __builtin_isfinite(e->num))
      a.iterations = (u16)clamp(e->num, 0.f, 65535.f);
    // fill-mode-* and direction-* set the property and animation presets's variable (which its
    // animate-* shorthands read).
    a.fill = (AnimationFill)cx.kw(Prop::AnimationFill, utility_vars ? cx.kw(Prop::UtilityAnimationFill, 0) : 0);
    a.direction = (AnimationDirection)cx.kw(Prop::AnimationDirection, utility_vars ? cx.kw(Prop::UtilityAnimationDirection, 0) : 0);
    bool enter = a.name == AnimationName::Enter, exit = a.name == AnimationName::Exit;
    if (enter || exit) {
      a.opacity = cx.num(enter ? Prop::UtilityEnterOpacity : Prop::UtilityExitOpacity, 1);
      a.scale = cx.num(enter ? Prop::UtilityEnterScale : Prop::UtilityExitScale, 1);
      a.rotate = cx.num(enter ? Prop::UtilityEnterRotate : Prop::UtilityExitRotate, 0);
      LinLen v;
      Length r;
      if (cx.lin(w.get(enter ? Prop::UtilityEnterTranslateX : Prop::UtilityExitTranslateX), &v, size) &&
          resolve_length(v, size, in.viewport, &r))
        a.translate_x = r;
      if (cx.lin(w.get(enter ? Prop::UtilityEnterTranslateY : Prop::UtilityExitTranslateY), &v, size) &&
          resolve_length(v, size, in.viewport, &r))
        a.translate_y = r;
    }
    if (a.name == AnimationName::None) s.animation = Animation();
  }
  if (w.has_scrollbar()) compute_scrollbars(cx, w, P, color, size, s);
  if (in.hidden_attr) l.display = Display::None;
  out->container = cx.kw(Prop::ContainerType, KwNone) != KwNone;

  // What the children inherit.
  StyleScope& sc = out->scope;
  sc = StyleScope();
  sc.text = t;
  sc.clipped_text = ps.clipped_text || s.bg_clip_text;
  sc.cursor = s.cursor;
  sc.visibility = s.visibility;
  sc.pointer_events = s.pointer_events;
  sc.dark = in.dark;
  sc.rtl = in.rtl;
  sc.fill_current = fill_current;
  sc.stroke_current = in.tag == Tag::Icon ? false : stroke_current;
  sc.dark_class = in.dark_class;
  sc.vars = vars;
  sc.var_count = nvars;
}

// ---------------------------------------------------------------------------------------------
// The resolution cache: everything that determines an element's style maps to the result.

struct CacheKey {
  const StyleScope* parent;   // the parent's scope without custom properties (StyleScope::base)
  const Style* parent_style;  // only for class sets with `inherit` on non-inherited properties
  const ClassSet* set;
  const ClassSet* ua;
  u64 own[2];       // matched own rules (bit i: rules[i])
  u64 layers;       // matched UA rules (bits 0..31), base * (32..47), base body (48..63)
  const RuleList* contrib;      // matched contributed rules
  const ScopeVar* inline_vars;  // --x attributes
  const ScopeVar* reads;        // what it reads of the custom properties its ancestors set, with the values
  f32 vw, vh;       // only when values use viewport units
  u32 flags;        // root, dark, dark class, hidden, direction, viewport, palette row
  u32 typeset;      // matching defaults from the fixed Typeset sheet, independent of owner identity
};
static_assert(sizeof(CacheKey) == 96, "CacheKey must have no padding");

bool operator==(const CacheKey& a, const CacheKey& b) { return memcmp(&a, &b, sizeof(CacheKey)) == 0; }
u64 hash_of(const CacheKey& k) { return hash_bytes(&k, sizeof k); }

struct CacheVal {
  const Style* style;
  const StyleScope* scope;
  const PseudoStyles* pseudo;
  u32 used;       // sweep epoch of the last use (entries unused since the previous sweep go)
  bool container;
  bool viewport;  // the result used vw / vh (through var() values, found while computing)
  bool marker;    // no result: look again with the viewport in the key
};

HashMap<CacheKey, CacheVal>& cache() {
  [[clang::no_destroy]] static HashMap<CacheKey, CacheVal> c;
  return c;
}
bool g_cache_bypass = false;  // style_cache_bypass
u32 g_epoch = 1;              // sweeps + 1

// The references a cache entry holds.
void cache_refs(const CacheKey& k, const CacheVal& v, bool add) {
  auto obj = [&](const void* p) { add ? retain(p) : release(p); };
  auto set = [&](const ClassSet* s) {
    if (s) add ? classes_retain(s) : classes_release(s);
  };
  obj(k.parent);
  obj(k.parent_style);
  set(k.set);
  set(k.ua);
  obj(k.contrib);
  if (k.inline_vars) obj(varlist_of(k.inline_vars));
  if (k.reads) obj(varlist_of(k.reads));
  obj(v.style);
  obj(v.scope);
  obj(v.pseudo);
}

void cache_put(const CacheKey& k, CacheVal v) {
  v.used = g_epoch;
  bool added;
  CacheVal& slot = cache().get_or_add(k, &added);
  if (!added) cache_refs(k, slot, false);
  cache_refs(k, v, true);
  slot = v;
}

// Base layers live for the process. Compile each native tag default only on its first use.
struct Layers {
  const ClassSet* tag[(u32)Tag::Count] = {};
  const ClassSet* all;
  const ClassSet* body;

  const ClassSet* for_tag(Tag t) {
    const ClassSet*& slot = tag[(u32)t];
    if (!slot) classes_retain(slot = classes_compile(tag_default_classes(t)));
    return slot;
  }
};

Layers& layers() {
  static Layers l = [] {
    Layers x;
    classes_retain(x.all = classes_compile(kBaseClassesAll));
    classes_retain(x.body = classes_compile(kBaseClassesBody));
    return x;
  }();
  return l;
}

// Rules in cascade order: (important, specificity, the compiler's order).
bool rule_before(const Rule* a, const Rule* b) {
  if (a->important != b->important) return !a->important;
  if (a->specificity != b->specificity) return a->specificity < b->specificity;
  return compare_rules(*a, *b) < 0;
}

void insertion_sort_vars(ScopeVar* v, u32 n) {
  for (u32 i = 1; i < n; i++) {
    ScopeVar x = v[i];
    u32 j = i;
    while (j > 0 && v[j - 1].id > x.id) v[j] = v[j - 1], j--;
    v[j] = x;
  }
}

struct MatchedStyle {
  CacheVal val;
  u32 flags, self_state, has_known, has_bits;
  u64 reads_bloom;
};

struct ThemeMatch {
  const ClassSet* set;
  const StyleScope* parent;
  const Style* parent_style;
  Tag tag;
  u32 state;
  MatchedStyle result;
};

struct Walk {
  Document* doc;
  const ResolveOptions* opt;
  ResolveStats st;
  Array<Element*>* contrib_owners;  // ancestors whose rules style descendants
  Array<Frame>* frames;             // ancestors that set custom properties (or have the class `dark`)
  u64 frames_bloom = 0;             // var_bloom_bit() of the custom properties they set
  bool frames_tokens = false;       // some set theme tokens
  u32 has_depth = 0;  // ancestors on the path whose :has() tests their descendants (own or group-has-*)
  bool again = false;
  // Bulk matches share one variable/contributed-rule environment.
  // No per-element storage and no pointers retained across walks.
  bool share_theme = false;
  bool palette_changed = false;  // new palette rows (Document::palette): every element re-resolves
  enum class Memo : u8 { Local, Batch, Global } memo = Memo::Local;
  u32 theme_count = 0, theme_next = 0;
  ThemeMatch themes[8];
};

enum Recheck : u32 {
  RecheckAll = 1,        // re-resolve every element (contributed rules may have changed)
  RecheckAncDeps = 2,    // re-resolve elements whose rules test ancestors
  RecheckViewport = 4,   // viewport-dependent elements
  RecheckMedia = 8,      // media preference dependent elements
  RecheckContainer = 16, // container query dependent elements
  RecheckChildList = 32, // children testing their position or siblings (the child list may have changed)
};

// Which children an element has, in which order: a change is an insertion, removal or move.
u32 child_signature(const Element* el) {
  u64 h = hash_u64(el->child_count + 1);
  for (const Element* c = el->first; c; c = c->next) h = hash_combine(h, (u64)(uintptr_t)c);
  return (u32)(h ^ (h >> 32)) | 1;
}

// The attributes selectors can test (not the custom properties: --x attributes).
u32 attrs_hash(const Element* el) {
  u64 h = 0;
  for (const Attr& a : el->attrs())
    if (!starts_with(a.name, "--"))
      h = hash_combine(h, hash_combine(hash_bytes(a.name.ptr, a.name.len()), hash_bytes(a.value.ptr, a.value.len())));
  return (u32)(h ^ (h >> 32)) | 1;
}

Frame frame_of(const StyleScope* sc) {
  const VarList* vl = sc->vars ? varlist_of(sc->vars) : nullptr;
  return {sc->vars, sc->var_count, sc->dark_class, vl && vl->tokens, vl ? vl->bloom : 0};
}

const PseudoStyles* compute_pseudo(const Style* style, const StyleScope* scope, const Rule* const* rules, u32 n,
                                   const ComputeIn& base) {
  const Style* out[3] = {};
  Str content[3];
  // The pseudo-elements are inside the element: its custom properties are their nearest frame.
  Frame* frames = arena_array<Frame>(scratch(), base.nframes + 1);
  for (u32 i = 0; i < base.nframes; i++) frames[i] = base.frames[i];
  frames[base.nframes] = frame_of(scope);
  for (u32 k = 0; k < 3; k++) {
    Pseudo want = k == 0 ? Pseudo::Before : k == 1 ? Pseudo::After : Pseudo::Marker;
    Winners* w = arena_new<Winners>(scratch(), scope->rtl);
    bool any = false;
    for (u32 i = 0; i < n; i++)
      if (rules[i]->pseudo == want) w->apply_rule(*rules[i]), any = true;
    // A list item always has a ::marker (the user agent's ::marker rules).
    if (!any && !(k == 2 && style->layout.list_item)) continue;
    ComputeIn in = base;
    in.tag = Tag::Span;
    in.root = false;
    in.parent = scope;
    in.parent_style = style;
    in.dark_class = false;
    in.hidden_attr = false;
    in.attrs = {};
    in.dir = detail::DirAutoUnknown;
    in.numeric = nullptr;
    in.frames = frames;
    in.nframes = base.nframes + 1;
    ComputeOut* co = arena_new<ComputeOut>(scratch());
    // ::before / ::after are inline boxes unless a display utility says otherwise.
    Decl inline_display;
    inline_display.prop = Prop::Display;
    inline_display.kind = DeclKind::Keyword;
    inline_display.kw = (u8)Display::Inline;
    if (!w->get(Prop::Display)) w->apply(inline_display);
    compute(in, *w, co);
    if (k == 2) {
      // Only the font properties, the color, white-space and content apply to ::marker (CSS Lists
      // 3). The user agent's ::marker rules: tabular numbers, white-space: pre, no text-transform;
      // the item's text decorations do not reach it.
      Style* ms = arena_new<Style>(scratch());
      *ms = Style();
      ms->layout.display = Display::Inline;
      ms->text = co->style.text;
      ms->text.tabular_nums = true;
      ms->text.white_space = WhiteSpace::Pre;
      ms->text.transform = TextTransform::None;
      ms->text.decoration_lines = DecorationNone;
      ms->cursor = co->style.cursor;
      ms->visibility = co->style.visibility;
      ms->pointer_events = co->style.pointer_events;
      out[k] = style_intern(*ms);
    } else {
      out[k] = style_intern(co->style);
    }
    if (const Decl* c = w->get(Prop::Content); c && c->kind == DeclKind::Text) content[k] = c->text;
  }
  if (!out[0] && !out[1] && !out[2]) return nullptr;
  return pseudo_intern(out[0], out[1], out[2], content[0], content[1], content[2]);
}

// Did a style change what layout reads: the layout block, text metrics, or the text layout's
// clamp, ellipsis and box trim (they change a text's measured size) and form fields' sizing.
bool layout_inputs_changed(const Style* old, const Style* now) {
  if (!old || !now) return true;
  if (memcmp(&old->layout, &now->layout, sizeof(LayoutStyle)) != 0) return true;
  if (old->scrollbar != now->scrollbar) {
    auto mode = [](const Style* s) { return s->scrollbar ? s->scrollbar->gutter : ScrollbarGutter::Overlay; };
    if (mode(old) != mode(now)) return true;
    if (mode(now) != ScrollbarGutter::Overlay &&
        (old->scrollbar->gutter_size(0) != now->scrollbar->gutter_size(0) ||
         old->scrollbar->gutter_size(1) != now->scrollbar->gutter_size(1))) return true;
  }
  if (old->line_clamp != now->line_clamp || old->text_overflow != now->text_overflow ||
      old->field_sizing_content != now->field_sizing_content || old->text_box_trim != now->text_box_trim)
    return true;
  const TextStyle &a = old->text, &b = now->text;
  return a.size != b.size || a.line_height != b.line_height || a.weight != b.weight || a.family != b.family ||
         a.italic != b.italic || a.letter_spacing != b.letter_spacing || a.white_space != b.white_space ||
         a.word_break != b.word_break || a.overflow_wrap != b.overflow_wrap || a.transform != b.transform ||
         a.tabular_nums != b.tabular_nums || a.direction != b.direction ||
         (now->text_box_trim != TextBoxTrim::None && a.text_box_edge != b.text_box_edge) ||
         (now->layout.list_item && (a.list_type != b.list_type || a.list_inside != b.list_inside)) ||
         (now->layout.display == Display::TableCaption && a.caption_bottom != b.caption_bottom) ||
         ((now->layout.display == Display::Table || now->layout.display == Display::InlineTable) &&
          (a.border_collapse != b.border_collapse || a.border_spacing_x != b.border_spacing_x ||
           a.border_spacing_y != b.border_spacing_y));
}

// Did a style with the same layout inputs change what hit testing (paint.cpp: HitTester, the
// stacking order) reads? Colors, shadows, the cursor and the like do not move what is under the
// pointer. The keys style_intern computed tell most changes apart; equal keys (a color change, or
// a 32-bit collision) compare the inputs themselves.
bool hit_inputs_changed(const Style* old, const Style* now) {
  if (obj_of(old)->hit_key != obj_of(now)->hit_key) return true;
  // Field by field, as hit_inputs() reads them (cheaper than building both: every color change of
  // a theme switch comes here).
  const Style &a = *old, &b = *now;
  auto context = [](const Style& s) { return s.opacity < 1 || s.has_transform || s.isolate || s.blur > 0 || s.backdrop_blur > 0; };
  return memcmp(a.radius, b.radius, sizeof a.radius) != 0 || a.z_index != b.z_index || a.visibility != b.visibility ||
         a.pointer_events != b.pointer_events || a.has_transform != b.has_transform || a.z_auto != b.z_auto ||
         a.clip_all != b.clip_all || context(a) != context(b) ||
         (a.has_transform && memcmp(&a.transform, &b.transform, sizeof a.transform) != 0);
}

// Did a style change where the element paints relative to its ancestors, or the stacking context
// or containing block it paints in? Paint leaves changed subtrees off screen out of date on their
// last bounds (paint.cpp: Updater::deferrable), which such changes invalidate. old null: new.
bool placement_changed(const Style* old, const Style* now) {
  const LayoutStyle& b = now->layout;
  if (!old) return b.position != Position::Static || now->has_transform;
  const LayoutStyle& a = old->layout;
  if (a.position != b.position || old->has_transform != now->has_transform || old->z_auto != now->z_auto ||
      old->z_index != now->z_index)
    return true;
  if (now->has_transform && memcmp(&old->transform, &now->transform, sizeof(Transform)) != 0) return true;
  if (b.position != Position::Static && memcmp(a.inset, b.inset, sizeof a.inset) != 0) return true;
  bool was = old->opacity < 1 || old->isolate || old->blur > 0 || old->backdrop_blur > 0;
  return was != (now->opacity < 1 || now->isolate || now->blur > 0 || now->backdrop_blur > 0);
}

bool same_pseudo(const PseudoStyles* a, const PseudoStyles* b) {
  if (a == b) return true;
  if (!a || !b) return false;
  return a->before == b->before && a->after == b->after && a->marker == b->marker &&
         a->before_content == b->before_content && a->after_content == b->after_content &&
         a->marker_content == b->marker_content;
}

// A ::before / ::after / ::marker box appears, disappears, or changes its content or layout inputs.
bool pseudo_layout_changed(const PseudoStyles* a, const PseudoStyles* b) {
  const Style* sa[3] = {a ? a->before : nullptr, a ? a->after : nullptr, a ? a->marker : nullptr};
  const Style* sb[3] = {b ? b->before : nullptr, b ? b->after : nullptr, b ? b->marker : nullptr};
  Str ca[3] = {a ? a->before_content : Str(), a ? a->after_content : Str(), a ? a->marker_content : Str()};
  Str cb[3] = {b ? b->before_content : Str(), b ? b->after_content : Str(), b ? b->marker_content : Str()};
  for (u32 k = 0; k < 3; k++) {
    if (!sa[k] != !sb[k] || ca[k] != cb[k]) return true;
    if (sa[k] && sa[k] != sb[k] && layout_inputs_changed(sa[k], sb[k])) return true;
  }
  return false;
}

// Adds id to a list of custom property ids, with what its default value reads (when it is not set,
// its default applies, and that resolves where it is used too).
void add_read(Array<u16>& ids, u16 id) {
  for (u16 x : ids)
    if (x == id) return;
  ids.push(id);
  Str defaults[2];
  u32 nd = var_default_texts(id, defaults);
  for (u32 k = 0; k < nd; k++) {
    u16 refs[64];
    u32 nr;
    css_text_var_refs(defaults[k], refs, &nr, IW_COUNT(refs));
    for (u32 i = 0; i < nr; i++) add_read(ids, refs[i]);
  }
}

// What an element reads of the custom properties its ancestors set, with their values: the part of
// the cache key that makes a result depend on the variables an element reads rather than on every
// variable set above it. lists: the ids its rules read (closed over their defaults' reads). A value
// found above adds what it reads (values resolve where they are used).
const ScopeVar* read_values(const Walk& wk, const u16* const* lists, const u32* counts, u32 nlists) {
  static Array<u16> work;
  static Array<ScopeVar> found;
  work.clear();
  found.clear();
  for (u32 l = 0; l < nlists; l++)
    for (u32 i = 0; i < counts[l]; i++) {
      u16 id = lists[l][i];
      bool dup = false;
      for (u16 x : work) dup |= x == id;
      if (!dup) work.push(id);
    }
  VarEnv env;
  env.frames = wk.frames->data;
  env.nframes = wk.frames->len;
  for (u32 i = 0; i < work.len; i++) {
    u16 id = work[i];
    if (var_token(id) >= 0 ? !wk.frames_tokens : !(wk.frames_bloom & var_bloom_bit(id))) continue;  // set by no frame
    VarRef r = lookup_var(env, id);
    if (!r.obj) continue;  // a theme default, or the .dark value of a token below an element with the class `dark`
    found.push({id, r.text});
    for (u32 k = 0; k < r.obj->nrefs; k++) add_read(work, r.obj->refs()[k]);
  }
  if (!found.len) return nullptr;
  insertion_sort_vars(found.data, found.len);
  return vars_intern(found.data, found.len);
}

// The index walks pass for children visited from a dirty list (their position is not counted):
// structural conditions count siblings when they are tested.
constexpr u32 kUnknownIndex = ~0u;

// StyleTrack::pos of an element, counted.
u32 sibling_pos(const Element* el) {
  u32 before = 0, after = 0;
  for (const Element* s = el->prev; s; s = s->prev) before++;
  for (const Element* s = el->next; s; s = s->next) after++;
  return min<u32>(before, 0xFFFF) | (min<u32>(after, 0xFFFF) << 16);
}

MatchedStyle match_style(Walk& wk, Element* el, const ClassSet* set, const StyleScope* pscope,
                         const Style* pstyle, u32 index, u32 count) {
  ArenaScope scope(scratch());
  wk.st.resolved++;
  Layers& lay = layers();
  StyleTrack& tr = el->style_track;
  const ClassSet* ua = lay.for_tag(el->tag);
  bool root = el->parent == nullptr;
  MatchCtx m{};
  m.doc = wk.doc;
  m.opt = wk.opt;
  m.subject = el;
  m.subject_dark = pscope->dark || set->dark;
  const Attr* dir = find_attr(el, "dir");
  // The direction dir sets (ComputeIn::dir). dir="auto" takes its text's (detail::dir_auto, cached
  // in tr.flags; the resolution's prepass finds it again after changes below), else the parent's.
  u8 dir_code = detail::DirAutoUnknown;
  bool auto_cached = false;
  if (dir) {
    if (dir->value == "rtl") dir_code = detail::DirAutoRtl;
    else if (dir->value != "auto") dir_code = detail::DirAutoLtr;
    else if (detail::dir_auto_control(el)) dir_code = detail::DirAutoNeutral;
    else {
      u32 f = (tr.flags & kStyleFlagDirAuto) >> kStyleFlagDirAutoShift;
      u8 found = f ? (u8)f : detail::dir_auto_scan(el);
      tr.flags = (tr.flags & ~kStyleFlagDirAuto) | ((u32)found << kStyleFlagDirAutoShift);
      wk.doc->style_dir_auto = auto_cached = true;
      dir_code = found != detail::DirAutoNeutral ? found : pscope->rtl ? detail::DirAutoRtl : detail::DirAutoLtr;
    }
  }
  if (!auto_cached) tr.flags &= ~kStyleFlagDirAuto;
  m.subject_rtl = dir_code == detail::DirAutoRtl || (dir_code != detail::DirAutoLtr && pscope->rtl);
  m.index = index, m.count = count, m.position_known = index != kUnknownIndex;
  // Its :has() results stand while nothing below it changed: every change below marks the path
  // DirtyStyleBelow, the walk flags what it finds later (StyleFlagHasStale), and the child list
  // (inserted, removed or moved children) is compared.
  if (el->style && !(el->dirty & DirtyStyleBelow) && !(tr.flags & StyleFlagHasStale) &&
      (tr.flags & StyleFlagDepDescendants) && tr.kids && tr.kids == child_signature(el)) {
    m.has_known = tr.has_known;
    m.has_bits = tr.has_bits;
  }

  CacheKey key;
  memset(&key, 0, sizeof key);
  key.parent = pscope->base;
  key.set = set;
  key.ua = ua;
  bool cacheable = set->rule_count <= 128;
  for (u32 i = 0; i < set->rule_count; i++)
    if (match_compound(el, set->rules[i].owner, m, RoleSubject) && i < 128) key.own[i >> 6] |= 1ull << (i & 63);
  for (u32 i = 0; i < ua->rule_count && i < 32; i++)
    if (match_compound(el, ua->rules[i].owner, m, RoleSubject)) key.layers |= 1ull << i;
  for (u32 i = 0; i < lay.all->rule_count && i < 16; i++)
    if (match_compound(el, lay.all->rules[i].owner, m, RoleSubject)) key.layers |= 1ull << (32 + i);
  if (root)
    for (u32 i = 0; i < lay.body->rule_count && i < 16; i++)
      if (match_compound(el, lay.body->rules[i].owner, m, RoleSubject)) key.layers |= 1ull << (48 + i);
  // Rules contributed by ancestors (and the sets contributing them: what those rules read).
  const Rule* contrib[64];
  const ClassSet* contrib_sets[64];
  const ClassSet* contributors[IW_COUNT(contrib) + 1];  // author sets plus a possible Typeset-only owner
  const Rule* typeset = nullptr;
  u32 layer_deps = set->deps | ua->deps;
  // The target reads a matched rule's declarations, not the owner's other utilities.
  auto add_rule_deps = [&](const ClassSet* owner, const Rule& rule) {
    if (rule.viewport_units) layer_deps |= DepViewportUnits;
    if (!(owner->deps & DepParentStyle) || (layer_deps & DepParentStyle)) return;
    for (u32 k = 0; k < rule.decl_count; k++) {
      const Decl& d = rule.decls[k];
      if (!prop_inherited(d.prop) &&
          (d.kind == DeclKind::Inherit || (d.kind == DeclKind::Color && d.color.kind == ColorKind::Inherit))) {
        layer_deps |= DepParentStyle;
        return;
      }
    }
  };
  u32 ncontrib = 0, ncontributors = 0;
  for (Element* owner : *wk.contrib_owners) {
    const ClassSet* os = owner->class_set;
    bool any = false;
    if (!typeset && os->author_contrib_count != os->contrib_count) {
      typeset = os->contrib + os->author_contrib_count;
      const u32 defaults = os->contrib_count - os->author_contrib_count;
      for (u32 i = 0; i < defaults; ++i)
        if (match_compound(el, typeset[i].path[0], m, RoleSubject)) {
          key.typeset |= 1u << i;
          add_rule_deps(os, typeset[i]);
        }
      any = key.typeset != 0;
    }
    for (u32 i = 0; i < os->author_contrib_count; i++)
      if (match_contributed(el, owner, os->contrib[i], m) && ncontrib < IW_COUNT(contrib)) {
        contrib_sets[ncontrib] = os;
        contrib[ncontrib++] = &os->contrib[i];
        add_rule_deps(os, os->contrib[i]);
        any = true;
      }
    bool known = false;
    for (u32 k = 0; k < ncontributors; k++) known |= contributors[k] == os;
    if (any && !known) contributors[ncontributors++] = os;
  }
  if (wk.contrib_owners->len) m.flags |= StyleFlagDepAncestors;
  wk.st.has_scans += m.has_scans;
  key.contrib = rules_intern(contrib, contrib_sets, ncontrib);
  // Custom properties: the inline ones, then what the element reads of those its ancestors set.
  static Array<u16> inline_reads;
  inline_reads.clear();
  u32 ninline = 0;
  for (const Attr& a : el->attrs()) ninline += starts_with(a.name, "--");
  if (ninline) {
    ScopeVar* iv = arena_array<ScopeVar>(scratch(), ninline);
    u32 k = 0;
    for (const Attr& a : el->attrs())
      if (starts_with(a.name, "--")) iv[k++] = {var_id(a.name), text_intern(a.value)};
    insertion_sort_vars(iv, k);
    key.inline_vars = vars_intern(iv, k);
    for (u32 i = 0; i < k; i++) {
      const VarText* t = text_of(iv[i].value);
      for (u32 r = 0; r < t->nrefs; r++) add_read(inline_reads, t->refs()[r]);
    }
  }
  u64 reads_bloom = set->var_bloom | ua->var_bloom | lay.all->var_bloom | (root ? lay.body->var_bloom : 0);
  for (u32 k = 0; k < ncontributors; k++) reads_bloom |= contributors[k]->contrib_var_bloom;
  for (u16 id : inline_reads) reads_bloom |= var_bloom_bit(id);
  if (wk.frames->len && (wk.frames_tokens || (reads_bloom & wk.frames_bloom))) {
    const u16* lists[IW_COUNT(contributors) + 5];
    u32 counts[IW_COUNT(lists)];
    u32 nl = 0;
    auto add = [&](const u16* ids, u32 n) {
      if (n) lists[nl] = ids, counts[nl++] = n;
    };
    add(set->var_reads, set->var_read_count);
    add(ua->var_reads, ua->var_read_count);
    add(lay.all->var_reads, lay.all->var_read_count);
    if (root) add(lay.body->var_reads, lay.body->var_read_count);
    for (u32 k = 0; k < ncontributors; k++)
      add(contributors[k]->contrib_var_reads, contributors[k]->contrib_var_read_count);
    add(inline_reads.data, inline_reads.len);
    key.reads = read_values(wk, lists, counts, nl);
  }
  // Values in vw / vh: known from the declarations (also inside calc() / min() / clamp()), or found
  // while computing (var() values), below.
  auto key_viewport = [&] {
    key.vw = wk.doc->viewport.x;
    key.vh = wk.doc->viewport.y;
    key.flags |= 64;
  };
  const Attr* hidden = find_attr(el, "hidden");
  bool hidden_attr = hidden && hidden->value != "until-found";
  bool dark_class = set->dark;
  // The element's own direction feeds its scope (and :dir() / rtl: on it): part of the key. So does
  // the palette row its token defaults come from (bits 16-31): the dark row in a dark context, where
  // lookup_var reaches the dark defaults, else the light one.
  key.flags = (root ? 1u : 0) | (m.subject_dark ? 2u : 0) | (dark_class ? 4u : 0) | (hidden_attr ? 8u : 0) |
              (dir_code ? (dir_code == detail::DirAutoNeutral ? 128u : 0) | (m.subject_rtl ? 32u : 16u) : 0) |
              ((u32)g_palette[m.subject_dark ? 1 : 0] << 16);
  if (layer_deps & DepViewportUnits) key_viewport();
  // `inherit` on a property that does not inherit reads the parent's style.
  bool parent_style = layer_deps & DepParentStyle;
  key.parent_style = parent_style ? pstyle : nullptr;
  if (parent_style) m.flags |= StyleFlagDepParentStyle;

  auto* numeric = el->cold ? el->cold->numeric : nullptr;
  if (numeric && numeric->values.empty()) numeric = nullptr;
  if (g_cache_bypass || numeric || (key.parent_style && obj_of(key.parent_style)->local)) cacheable = false;
  CacheVal* hit = cacheable ? cache().find(key) : nullptr;
  if (hit && hit->marker) {
    hit->used = g_epoch;
    key_viewport();
    hit = cache().find(key);
  }
  CacheVal val;
  if (hit) {
    hit->used = g_epoch;
    val = *hit;
  } else {
    wk.st.computed++;
    IW_ZONE("style compute");
    // Matched rules in cascade order.
    const Rule** list = arena_array<const Rule*>(scratch(), set->rule_count + ncontrib + 1);
    u32 n = 0;
    for (u32 i = 0; i < set->rule_count; i++)
      if (i < 128 && (key.own[i >> 6] >> (i & 63) & 1)) list[n++] = &set->rules[i];
    for (u32 i = 0; i < ncontrib; i++) {
      // Insert keeping (important, specificity, stylesheet order); own rules are sorted already.
      u32 at = n;
      while (at > 0 && rule_before(contrib[i], list[at - 1])) at--;
      memmove(list + at + 1, list + at, (n - at) * sizeof(const Rule*));
      list[at] = contrib[i];
      n++;
    }
    Winners* w = arena_new<Winners>(scratch(), m.subject_rtl);
    auto apply_set = [&](const ClassSet* cs, u32 bit0, u32 limit, bool important) {
      for (u32 i = 0; i < cs->rule_count && i < limit; i++)
        if ((key.layers >> (bit0 + i) & 1) && cs->rules[i].important == important && cs->rules[i].pseudo == Pseudo::None)
          w->apply_rule(cs->rules[i]);
    };
    apply_set(ua, 0, 32, false);
    apply_set(lay.all, 32, 16, false);
    if (root) apply_set(lay.body, 48, 16, false);
    for (u32 mask = key.typeset; mask; mask &= mask - 1) w->apply_rule(typeset[ctz64(mask)]);
    bool any_pseudo = false;
    for (u32 i = 0; i < n; i++) {
      if (list[i]->pseudo != Pseudo::None) {
        any_pseudo = true;
        continue;
      }
      w->apply_rule(*list[i]);
    }
    if (root) apply_set(lay.body, 48, 16, true);
    apply_set(lay.all, 32, 16, true);
    apply_set(ua, 0, 32, true);
    ComputeIn in;
    in.tag = el->tag;
    in.root = root;
    in.parent = pscope;
    in.parent_style = pstyle;
    in.viewport = wk.doc->viewport;
    in.dark = m.subject_dark;
    in.dark_class = dark_class;
    in.hidden_attr = hidden_attr;
    in.dir = dir_code;
    in.rtl = m.subject_rtl;
    in.attrs = el->attrs();
    in.numeric = numeric;
    in.frames = wk.frames->data;
    in.nframes = wk.frames->len;
    ComputeOut* co = arena_new<ComputeOut>(scratch());
    g_viewport_used = false;
    compute(in, *w, co);
    val.style = numeric ? numeric_style(el, *numeric, co->style) : style_intern(co->style);
    val.scope = scope_intern(co->scope);
    val.container = co->container;
    val.pseudo = any_pseudo || val.style->layout.list_item ? compute_pseudo(val.style, val.scope, list, n, in) : nullptr;
    val.viewport = g_viewport_used;
    val.marker = false;
    val.used = g_epoch;
    if (cacheable) {
      if (val.viewport && !(key.flags & 64)) {
        // Viewport-dependent through var(): this key leads to keys with the viewport.
        CacheVal marker{};
        marker.marker = true;
        cache_put(key, marker);
        key_viewport();
      }
      cache_put(key, val);
    }
  }
  if (val.viewport || (key.flags & 64)) m.flags |= StyleFlagDepViewport;
  return {val, m.flags, m.self_state, m.has_known, m.has_bits, reads_bloom};
}

constexpr u32 kMemoMatchDeps = DepSelfState | DepDark | DepDir;
// Theme and batch sharing can also use inputs fixed within the walk's one environment.
constexpr u32 kSharedMatchDeps = kMemoMatchDeps | DepViewport | DepMedia | DepViewportUnits | DepParentStyle;

MatchedStyle match_theme_style(Walk& wk, Element* el, const ClassSet* set, const StyleScope* pscope,
                               const Style* pstyle, u32 index, u32 count) {
  Layers& lay = layers();
  u32 deps = set->deps | lay.for_tag(el->tag)->deps | lay.all->deps;
  if ((deps & ~kSharedMatchDeps) || el->attrs().len)
    return match_style(wk, el, set, pscope, pstyle, index, count);
  for (u32 i = 0; i < wk.theme_count; i++) {
    const ThemeMatch& t = wk.themes[i];
    if (t.set == set && t.parent == pscope && t.parent_style == pstyle && t.tag == el->tag && t.state == el->state)
      return t.result;
  }
  MatchedStyle result = match_style(wk, el, set, pscope, pstyle, index, count);
  wk.themes[wk.theme_next] = {set, pscope, pstyle, el->tag, el->state, result};
  wk.theme_count = min<u32>(wk.theme_count + 1, IW_COUNT(wk.themes));
  wk.theme_next = (wk.theme_next + 1) % IW_COUNT(wk.themes);
  return result;
}

// Two recent inputs per hot element. Collisions evict, never match. A bounded side table
// keeps cold elements (including the first resolution of a large list) out of the memo.
struct ResolveMemo {
  const Element* owner;
  struct Entry {
    const ClassSet* set;
    const StyleScope* parent;
    Tag tag;
    u32 state;
    u32 self_state;
    CacheVal val;
  } recent[2];
  u32 next, epoch;
};
ResolveMemo g_resolve_memos[128]{};
u32 g_memo_epoch = 1;

// Rare (root changes only): kept out of line so walk()'s hot loop keeps its registers.
IW_NOINLINE void global_style_walk(Walk& wk) {
  if (wk.memo == Walk::Memo::Global) return;
  wk.memo = Walk::Memo::Global;
  if (++g_memo_epoch == 0) {
    memset(g_resolve_memos, 0, sizeof g_resolve_memos);
    g_memo_epoch = 1;
  }
}

ResolveMemo& memo_for(const Element* el) {
  return g_resolve_memos[hash_u64((uintptr_t)el) % IW_COUNT(g_resolve_memos)];
}

// The caller (resolve_element) has checked the environment (no frames, contributed rules or
// cache bypass), the element's attributes and the class set's nonlocal dependencies.
MatchedStyle match_local_style(Walk& wk, Element* el, const ClassSet* set, const StyleScope* pscope,
                               const Style* pstyle, u32 index, u32 count) {
#ifdef IW_TEST_STYLE_MEMO_ENTRY
  IW_TEST_STYLE_MEMO_ENTRY();
#endif
  Layers& lay = layers();
  const ClassSet* ua = lay.for_tag(el->tag);
  ResolveMemo* memo = nullptr;
  // Unlike theme sharing, these entries survive the walk: the environment must be
  // independent of frames, contributed rules, viewport/media and non-inherited parent properties.
  if (el->style && el->parent && set->rule_count <= 128 &&
      !((ua->deps | lay.all->deps) & ~kMemoMatchDeps)) {
    memo = &memo_for(el);
#ifdef IW_TEST_STYLE_MEMO_PROBE
    IW_TEST_STYLE_MEMO_PROBE();
#endif
    if (memo->epoch == g_memo_epoch && memo->owner == el) {
      for (const auto& e : memo->recent) {
        if (e.set != set || e.parent != pscope || e.tag != el->tag || e.state != el->state) continue;
        return {e.val, 0, e.self_state, 0, 0, set->var_bloom | ua->var_bloom | lay.all->var_bloom};
      }
    }
  }
  MatchedStyle m = match_style(wk, el, set, pscope, pstyle, index, count);
  // var() can introduce a viewport dependency only discovered during computation.
  if (memo && !m.flags) {
    if (memo->epoch != g_memo_epoch || memo->owner != el) {
      *memo = {};
      memo->epoch = g_memo_epoch;
      memo->owner = el;
    }
    memo->recent[memo->next] = {set, pscope, el->tag, el->state, m.self_state, m.val};
    memo->next ^= 1;
  }
  return m;
}

bool resolve_element(Walk& wk, Element* el, const StyleScope* pscope, const Style* pstyle, u32 index, u32 count) {
  const ClassSet* set = classes_of(el, wk.doc);
  // Global walks never probe or populate the per-element table, even inside a
  // subtree that cannot share theme matches. Its next local restyle admits it again.
  // Elements that neither the memo nor batch sharing admit (attributes, nonlocal
  // dependencies, a nonempty environment, live numeric values) match directly, without the memo's prologue.
  bool numeric = el->cold && el->cold->numeric && !el->cold->numeric->values.empty();
  bool share = wk.share_theme && !numeric, memo = false;
  if (!wk.share_theme && !numeric && wk.memo == Walk::Memo::Local && !(set->deps & ~kSharedMatchDeps) &&
      !el->attrs().len && !wk.frames->len && !wk.contrib_owners->len && !g_cache_bypass) {
    // A run of full matches suggests a batch. Until then only persistent memo inputs can hit.
    if (wk.st.resolved >= 4) share = true;
    else memo = !(set->deps & ~kMemoMatchDeps);
  }
  MatchedStyle m = share ? match_theme_style(wk, el, set, pscope, pstyle, index, count)
                  : memo ? match_local_style(wk, el, set, pscope, pstyle, index, count)
                         : match_style(wk, el, set, pscope, pstyle, index, count);
  const CacheVal& val = m.val;
  StyleTrack& tr = el->style_track;

  // The element's references (the old objects stay valid until the next sweep: the walk compares them).
  // While an animation runs on the element, el->style is its animated style and the computed one
  // is el->computed_style (ui/anim.h): the cascade replaces the computed one.
  const Style*& computed = el->computed_style_ref();
  const Style* old = computed;
  const PseudoStyles* old_pseudo = el->pseudo();
  if (computed != val.style) retain(val.style), release(computed), computed = val.style;
  if (el->style_scope != val.scope) retain(val.scope), release(el->style_scope), el->style_scope = val.scope;
  if (el->pseudo() != val.pseudo) {
    retain(val.pseudo), release(el->pseudo()), el->set_pseudo(val.pseudo);
    // A marker box follows its item's ::marker style (layout keeps the rest of it).
    if (ListMarker* mk = el->list_marker()) mk->box.style = val.pseudo ? val.pseudo->marker : nullptr;
  }
  tr.deps = m.self_state;
  tr.has_known = m.has_known;
  tr.has_bits = m.has_bits;
  // Bits other elements set (watches, summaries) survive; the transient DescendantsChanged clears.
  u32 keep = tr.flags & (StyleFlagWatchedByDesc | StyleFlagWatchedBySib | StyleFlagWatchedByAnc | StyleFlagSubtreeAncDeps |
                         StyleFlagSubtreeMedia | StyleFlagChildPosition | StyleFlagPositionWatched |
                         StyleFlagChildParentStyle | kStyleFlagDirAuto | StyleFlagContainerRenamed);
  tr.flags = keep | m.flags | (val.container ? StyleFlagContainer : 0) | (set->contrib_count ? StyleFlagContributes : 0);
  tr.state = el->state;
  tr.attrs = attrs_hash(el);
  if (index != kUnknownIndex) tr.pos = min<u32>(index, 0xFFFF) | (min<u32>(count - 1 - index, 0xFFFF) << 16);
  else if (m.flags & StyleFlagDepPosition) tr.pos = sibling_pos(el);
  tr.vars = m.reads_bloom;
  // ::before / ::after changes need paint (and layout) too, even when the element's style stays.
  bool pseudo_changed = !same_pseudo(old_pseudo, val.pseudo);
  if (old == val.style && !pseudo_changed) return false;
  wk.st.changed++;
  bool layout = old != val.style && layout_inputs_changed(old, val.style);
  if (!layout && old && el->anonymous_grid) {
    const auto &a = old->text, &b = val.style->text;
    layout = a.border_collapse != b.border_collapse || a.border_spacing_x != b.border_spacing_x ||
             a.border_spacing_y != b.border_spacing_y;
  }
  if (!layout && old && old->border_style != val.style->border_style && detail::in_collapsed_grid(el, *val.style))
    layout = true;
  if (pseudo_changed) layout |= pseudo_layout_changed(old_pseudo, val.pseudo);
  if (layout) wk.st.layout_changed++;
  if (layout || pseudo_changed || hit_inputs_changed(old, val.style)) {  // old != val.style here
    wk.st.hit_changed++;
    // What placement_changed reads is in the layout or hit inputs: a color change skips it.
    if (old != val.style && placement_changed(old, val.style)) wk.st.place_changed++;
  }
  // own_ink reads the layout box, text metrics and alignment, visibility, shadows and
  // outline extent, but not foreground/background colors. An existing dirty ink mark survives.
  const Style* s = val.style;
  bool same_ink = old && !layout && !pseudo_changed && old->visibility == s->visibility &&
                  old->clip_all == s->clip_all && old->shadows == s->shadows &&
                  old->outline_style == s->outline_style && old->outline_width == s->outline_width &&
                  old->outline_offset == s->outline_offset && old->text.align == s->text.align;
  mark_dirty(el, (u16)((layout ? DirtyLayout : 0) | DirtyPaint | (same_ink ? detail::kSamePaintInk : detail::kPaintInk)));
  if (old != val.style && wk.opt->changed) wk.opt->changed(el, old);
  return true;
}

constexpr u32 kMediaDeps = StyleFlagDepViewport | StyleFlagDepMedia | StyleFlagDepContainer;

struct PathEntry {
  Element* el;
  bool resolved;   // resolved in this pass (its has-* rules saw the current descendants)
  bool rechecked;  // the dependents of its subtree were rechecked in this pass
};

// The custom properties whose values differ between two lists (sorted by id): theme tokens set
// *tokens, the others go into the returned bloom filter (var_bloom_bit).
u64 vars_diff(const ScopeVar* a, u32 na, const ScopeVar* b, u32 nb, bool* tokens) {
  u64 bloom = 0;
  auto changed = [&](u16 id) {
    if (var_token(id) >= 0) *tokens = true;
    else bloom |= var_bloom_bit(id);
  };
  u32 i = 0, j = 0;
  while (i < na || j < nb) {
    if (j == nb || (i < na && a[i].id < b[j].id)) {
      changed(a[i++].id);
    } else if (i == na || b[j].id < a[i].id) {
      changed(b[j++].id);
    } else {
      if (a[i].value.ptr != b[j].value.ptr) changed(a[i].id);
      i++, j++;
    }
  }
  return bloom;
}

// Does a value read a changed custom property, directly or through the defaults of what it reads?
bool text_reads_changed(const VarText* t, u64 bloom, bool tokens) {
  u16 work[64];
  u32 n = 0;
  for (u32 k = 0; k < t->nrefs; k++) {
    if (n == IW_COUNT(work)) return true;
    work[n++] = t->refs()[k];
  }
  for (u32 i = 0; i < n; i++) {
    u16 id = work[i];
    if (var_token(id) >= 0 ? tokens : (bloom & var_bloom_bit(id)) != 0) return true;
    Str defaults[2];
    u32 nd = var_default_texts(id, defaults);
    for (u32 d = 0; d < nd; d++) {
      u16 refs[64];
      u32 nr;
      css_text_var_refs(defaults[d], refs, &nr, IW_COUNT(refs));
      for (u32 r = 0; r < nr; r++) {
        bool known = false;
        for (u32 x = 0; x < n; x++) known |= work[x] == refs[r];
        if (known) continue;
        if (n == IW_COUNT(work)) return true;
        work[n++] = refs[r];
      }
    }
  }
  return false;
}

// The custom properties set in frames whose values read changed ones change too where they are
// used (values resolve there): adds them, to a fixed point.
u64 extend_changed(const Frame* frames, u32 nframes, u64 bloom, bool* tokens) {
  for (;;) {
    u64 b0 = bloom;
    bool t0 = *tokens;
    for (u32 f = 0; f < nframes; f++)
      for (u32 i = 0; i < frames[f].count; i++) {
        const ScopeVar& v = frames[f].vars[i];
        if (!text_reads_changed(text_of(v.value), bloom, *tokens)) continue;
        if (var_token(v.id) >= 0) *tokens = true;
        else bloom |= var_bloom_bit(v.id);
      }
    if (bloom == b0 && *tokens == t0) return bloom;
  }
}

// An element nested deeper than kMaxElementDepth: display: none instead of its own style, without
// resolving it or its subtree (which keeps what it had: nothing walks below a display: none
// element). Moving it up resolves it as new.
void cut_element(Element* el, const StyleScope* pscope) {
  static const Style* cut = nullptr;
  if (!cut) {
    Style s = {};
    s.layout.display = Display::None;
    cut = intern_style(s);
    log_info("ui: elements nested deeper than %u levels are not rendered", kMaxElementDepth);
  }
  bool changed = el->style != cut;
  if (changed) retain(cut), release(el->style), el->style = cut;
  if (el->style_scope != pscope) retain(pscope), release(el->style_scope), el->style_scope = pscope;
  if (el->pseudo()) release(el->pseudo()), el->set_pseudo(nullptr);
  if (ListMarker* mk = el->list_marker()) mk->box.style = nullptr;
  if (el->style_track.flags & StyleFlagContainer) detail::layout_query_role_changed(el, false);
  el->style_track = {};  // depends on nothing: no recheck visits it
  el->dirty &= (u16)~(DirtyStyle | DirtyStyleBelow | DirtySnapTransitions);
  if (changed) mark_dirty(el, DirtyLayout | DirtyPaint);
}

// Walks el and the parts of its subtree that need resolution. Returns the bits of el's change that
// following siblings test (peer-*), so the caller re-resolves them. vars_changed: custom properties
// set above whose values changed (var_bloom_bit), for the elements reading them.
u32 walk(Walk& wk, Array<PathEntry>& path, Element* el, const StyleScope* pscope, const Style* pstyle, u32 index,
         u32 count, u32 recheck, bool sibling_changed, bool inherited_changed, bool parent_style_changed,
         u64 vars_changed) {
  wk.st.visited++;
  if (path.len > kMaxElementDepth) {  // path: its ancestors
    cut_element(el, pscope);
    return 0;
  }
  StyleTrack& tr = el->style_track;
  u32 pos = index == kUnknownIndex ? tr.pos : min<u32>(index, 0xFFFF) | (min<u32>(count - 1 - index, 0xFFFF) << 16);
  bool own_change = !el->style || (el->dirty & DirtyStyle);
  bool pos_changed = tr.pos != pos;
  bool need = own_change || inherited_changed || (recheck & RecheckAll) ||
              ((recheck & RecheckAncDeps) && (tr.flags & StyleFlagDepAncestors)) ||
              ((recheck & RecheckViewport) && (tr.flags & StyleFlagDepViewport)) ||
              ((recheck & RecheckMedia) && (tr.flags & StyleFlagDepMedia)) ||
              ((recheck & RecheckContainer) && (tr.flags & StyleFlagDepContainer)) ||
              (sibling_changed && (tr.flags & StyleFlagDepSiblings)) ||
              (pos_changed && (tr.flags & (StyleFlagDepPosition | StyleFlagPositionWatched))) ||
              ((recheck & RecheckChildList) && (tr.flags & (StyleFlagDepPosition | StyleFlagDepSiblings))) ||
              (parent_style_changed && (tr.flags & StyleFlagDepParentStyle)) || (vars_changed & tr.vars) != 0;
  // Rules testing ancestors (group-*, in-*, contributed rules) may test any ancestor: a recheck
  // covers the whole subtree, pruned by the StyleFlagSubtreeAncDeps summaries.
  u32 child_recheck = recheck & (RecheckAll | RecheckAncDeps | RecheckViewport | RecheckMedia | RecheckContainer);
  if (tr.flags & StyleFlagQueryWidthChanged) {
    tr.flags &= ~StyleFlagQueryWidthChanged;
    child_recheck |= RecheckContainer;
  }
  u64 child_vars = vars_changed;
  bool scope_changed = false, style_changed = false, root_theme_changed = false;
  u32 sibling_bits = 0;
  if (need) {
    const StyleScope* old_scope = el->style_scope;
    const Style* old_style = computed_style(el);
    const ClassSet* old_set = el->class_set;
    u32 old_state = tr.state, old_attrs = tr.attrs;
    bool fresh = !el->style;
    bool descendants_changed = tr.flags & StyleFlagDescendantsChanged;
    bool was_container = tr.flags & StyleFlagContainer;
    resolve_element(wk, el, pscope, pstyle, index, count);
    bool container = tr.flags & StyleFlagContainer;
    if (was_container != container) {
      detail::layout_query_role_changed(el, container);
      child_recheck |= RecheckContainer;
    }
    if (tr.flags & StyleFlagContainerRenamed) {
      tr.flags &= ~StyleFlagContainerRenamed;
      child_recheck |= RecheckContainer;
    }
    const StyleScope* sc = el->style_scope;
    style_changed = computed_style(el) != old_style;
    if (sc != old_scope) {
      if (old_scope && sc->rtl != old_scope->rtl &&
          (el->style->layout.display == Display::Table || el->style->layout.display == Display::InlineTable ||
           el->anonymous_grid))
        mark_dirty(el, DirtyLayout);
      if (old_scope && sc->dark != old_scope->dark && el->text_runs())
        mark_dirty(el, DirtyPaint | detail::kSamePaintInk);
      // What the children inherit, then the custom properties el sets (both can change at once).
      if (!old_scope || sc->base != old_scope->base) scope_changed = true;
      // The .dark values of the tokens start elsewhere.
      if (old_scope && sc->dark_class != old_scope->dark_class) {
        child_recheck |= RecheckAll;
        root_theme_changed = !el->parent && !g_cache_bypass;
      }
      if (old_scope && sc->vars != old_scope->vars) {
        // The descendants reading them re-resolve, and those reading variables (set by el or its
        // ancestors) whose values read them.
        bool tokens = false;
        u64 bloom = vars_diff(old_scope->vars, old_scope->var_count, sc->vars, sc->var_count, &tokens);
        bloom = extend_changed(wk.frames->data, wk.frames->len, bloom, &tokens);
        if (tokens) child_recheck |= RecheckAll;  // theme tokens: nearly every element reads them
        child_vars |= bloom;
      }
      if (!el->parent && el->first && (scope_changed || (child_recheck & RecheckAll)))
        global_style_walk(wk);
    }
    // New palette rows change the token defaults of every element, as a root `dark` change does:
    // the children share matches the same way.
    if (!el->parent && wk.palette_changed && !g_cache_bypass) root_theme_changed = true;
    // What changed on el that other elements' rules test (StyleTrack::watch / watch_anc).
    u32 changed = 0;
    bool structural = false;  // children inserted, removed or moved
    // The child list matters to children testing their position or siblings, to group-has-*
    // dependents of el, and to :has() on ancestors. Hashing it costs a pass over the children, so
    // it is skipped otherwise (and the stale signature forgotten: the next comparison reports a
    // change).
    bool want_kids = (tr.flags & (StyleFlagChildPosition | StyleFlagDepDescendants)) ||
                     (tr.watch & (kWatchDescendants | kWatchDescBySib)) || wk.has_depth > 0;
    if (fresh) {
      // A new element, or one moved to another parent (the tree module resets its style): its
      // existing descendants have new ancestors.
      changed = ~0u;
      structural = true;
      tr.kids = want_kids ? child_signature(el) : 0;
      child_recheck |= RecheckAll;
    } else {
      if (own_change) {
        changed |= ((el->state ^ old_state) & kWatchStates) | (tr.attrs != old_attrs ? kWatchAttrs : 0) |
                   (el->class_set != old_set ? kWatchClasses : 0);
        u32 kids = want_kids ? child_signature(el) : 0;
        if (!want_kids) {
          tr.kids = 0;
        } else if (kids != tr.kids) {
          tr.kids = kids;
          structural = true;
          changed |= kWatchDescendants | kWatchDescBySib;
          child_recheck |= RecheckChildList;  // the children's positions and previous siblings
        }
      }
      if (descendants_changed) changed |= kWatchDescendants | kWatchDescBySib;
      if (pos_changed) changed |= kWatchPosition;
    }
    if ((changed & tr.watch) && (tr.flags & StyleFlagWatchedByDesc)) child_recheck |= RecheckAncDeps;
    if (tr.flags & StyleFlagWatchedBySib) sibling_bits = changed & tr.watch;
    // A new class string can add or drop the rules contributed to the subtree. (State and
    // attribute conditions of contributed rules are watched like group-* conditions.)
    if (own_change && old_set != el->class_set && ((old_set && old_set->contrib_count) || el->class_set->contrib_count)) {
      child_recheck |= RecheckAll;
      if (!el->parent && el->first) global_style_walk(wk);
    }
    // has-* on ancestors: when the child list changed, or what an ancestor's :has() tested on el
    // changed (StyleTrack::watch_anc), they re-resolve, unless this pass resolved them already (then
    // they saw the change). They come earlier in the walk: another pass. The same for ancestors
    // whose descendants other elements test (group-has-*), unless their dependents were rechecked
    // in this pass; their own resolution then rechecks those dependents.
    if (structural || (changed & tr.watch_anc))
      for (u32 k = path.len; k-- > 0;) {
        PathEntry& a = path[k];
        StyleTrack& at = a.el->style_track;
        bool own_has = !a.resolved && (at.flags & StyleFlagDepDescendants);
        // (Siblings depending on it are not in its subtree: always another pass for them.)
        bool relative_has = (!a.rechecked && (at.watch & kWatchDescendants)) || (at.watch & kWatchDescBySib);
        if (relative_has) at.flags |= StyleFlagDescendantsChanged;
        if (own_has) at.flags |= StyleFlagHasStale;
        if (own_has || relative_has) {
          mark_dirty(a.el, DirtyStyle);
          wk.again = true;
        }
      }
  }
  const StyleScope* sc = el->style_scope;
  // Variables el sets whose values read changed ones change for its subtree too.
  if (child_vars) {
    if (sc->var_count) {
      Frame own = frame_of(sc);
      bool tokens = false;
      child_vars = extend_changed(&own, 1, child_vars, &tokens);
      if (tokens) child_recheck |= RecheckAll;
    }
    if (!el->first) tr.vars_below = 0;  // the last child may have been removed
    else if (!el->parent) {
      if (child_recheck & RecheckAll) global_style_walk(wk);
      // The summary may be stale. Bypass local probes during the search, but don't
      // invalidate other documents until the walk confirms a reader.
      else if ((child_vars & tr.vars_below) && wk.memo == Walk::Memo::Local) wk.memo = Walk::Memo::Batch;
    }
  }
  bool descend = el->first && (scope_changed || (child_recheck & (RecheckAll | RecheckChildList)) ||
                               (el->dirty & DirtyStyleBelow) || (style_changed && (tr.flags & StyleFlagChildParentStyle)) ||
                               (child_vars & tr.vars_below) != 0);
  if (child_recheck & (RecheckViewport | RecheckMedia | RecheckContainer)) descend |= el->first && (tr.flags & StyleFlagSubtreeMedia);
  if (child_recheck & RecheckAncDeps) descend |= el->first && (tr.flags & StyleFlagSubtreeAncDeps);
  el->dirty &= (u16) ~(DirtyStyle | DirtyStyleBelow | DirtySnapTransitions);
  if (!descend) return sibling_bits;
  bool pushed = el->class_set && el->class_set->contrib_count;
  if (pushed) wk.contrib_owners->push(el);
  // el's custom properties (and the class `dark`) are the nearest frame of its descendants.
  bool framed = sc->var_count || sc->dark_class;
  bool saved_theme = wk.share_theme;
  wk.share_theme = !pushed && (root_theme_changed || (saved_theme && !framed));
  if (root_theme_changed) wk.theme_count = wk.theme_next = 0;
  u64 saved_bloom = wk.frames_bloom;
  bool saved_tokens = wk.frames_tokens;
  if (framed) {
    Frame f = frame_of(sc);
    wk.frames->push(f);
    wk.frames_bloom |= f.bloom;
    wk.frames_tokens |= f.tokens;
  }
  path.push({el, need, (child_recheck & (RecheckAll | RecheckAncDeps)) != 0});
  bool has_scope = (tr.flags & StyleFlagDepDescendants) || (tr.watch & (kWatchDescendants | kWatchDescBySib));
  if (has_scope) wk.has_depth++;
  u32 n = el->child_count, i = 0;
  bool sib = false;
  u32 summary = 0;
  u64 vars_summary = 0;
  // Visit every child only when they all may need it; otherwise the dirty ones and those whose
  // flags match the recheck (the summaries of skipped children stay valid).
  bool all = scope_changed || (child_recheck & RecheckAll);
  u32 visit_flags =
      (child_recheck & RecheckAncDeps ? StyleFlagDepAncestors | StyleFlagSubtreeAncDeps : 0) |
      (child_recheck & (RecheckViewport | RecheckMedia | RecheckContainer) ? kMediaDeps | StyleFlagSubtreeMedia : 0) |
      (child_recheck & RecheckChildList ? StyleFlagDepPosition | StyleFlagDepSiblings | StyleFlagPositionWatched : 0) |
      (style_changed ? StyleFlagDepParentStyle : 0);
  auto visit = [&](Element* c, u32 index, bool sibling_changed) {
    u32 bits = walk(wk, path, c, sc, computed_style(el), index, n, child_recheck, sibling_changed, scope_changed,
                    style_changed, child_vars);
    const StyleTrack& ct = c->style_track;
    u32 cf = ct.flags;
    if (cf & (StyleFlagDepAncestors | StyleFlagSubtreeAncDeps)) summary |= StyleFlagSubtreeAncDeps;
    if (cf & (kMediaDeps | StyleFlagSubtreeMedia)) summary |= StyleFlagSubtreeMedia;
    if (cf & (StyleFlagDepPosition | StyleFlagDepSiblings | StyleFlagPositionWatched)) summary |= StyleFlagChildPosition;
    if (cf & StyleFlagDepParentStyle) summary |= StyleFlagChildParentStyle;
    vars_summary |= ct.vars | ct.vars_below;
    return bits;
  };
  if (all || visit_flags || child_vars) {
    for (Element* c = el->first; c; c = c->next, i++) {
      const StyleTrack& ct = c->style_track;
      if (!all && !(c->dirty & (DirtyStyle | DirtyStyleBelow)) && !(ct.flags & visit_flags) &&
          !(sib && (ct.flags & StyleFlagDepSiblings)) && !((ct.vars | ct.vars_below) & child_vars) && c->style)
        continue;
      if (visit(c, i, sib)) sib = true;
    }
  } else {
    // Only the dirty children (Element::dirty_first). No child was inserted or removed (that takes
    // the loop above when positions matter), so children testing their position keep the one of
    // their last resolution and the others are not counted. A change peers test (peer-*) visits the
    // siblings after it that use peers.
    auto index_of = [](const Element* c) {
      u32 p = c->style_track.pos & 0xFFFF;
      return c->style && (c->style_track.flags & StyleFlagDepPosition) && p != 0xFFFF ? p : kUnknownIndex;
    };
    each_dirty_child(el, DirtyStyle | DirtyStyleBelow, [&](Element* c) {
      if (!visit(c, index_of(c), false)) return;
      for (Element* s = c->next; s; s = s->next)
        if ((s->style_track.flags & StyleFlagDepSiblings) || (s->dirty & (DirtyStyle | DirtyStyleBelow)) || !s->style)
          visit(s, index_of(s), true);
    });
  }
  path.pop();
  wk.share_theme = saved_theme;
  if (framed) {
    wk.frames->pop();
    wk.frames_bloom = saved_bloom;
    wk.frames_tokens = saved_tokens;
  }
  if (pushed) wk.contrib_owners->pop();
  if (has_scope) wk.has_depth--;
  constexpr u32 kSummaries = StyleFlagSubtreeAncDeps | StyleFlagSubtreeMedia | StyleFlagChildPosition | StyleFlagChildParentStyle;
  // A partial visit can only add flags. For changed variables it visited every child
  // whose summary intersected the mask, so replace those bits with the live reads.
  tr.flags = (all ? tr.flags & ~kSummaries : tr.flags) | summary;
  tr.vars_below = (all ? 0 : tr.vars_below & ~child_vars) | vars_summary;
  if ((child_vars & vars_summary) && !el->parent) global_style_walk(wk);
  return sibling_bits;
}

// ---------------------------------------------------------------------------------------------
// Sweeps

usize g_budget = 0;  // style_set_memory_budget: 0 = the default policy
constexpr usize kSweepFirst = (usize)4 << 20;   // default: held before the first sweep
constexpr usize kSweepMinDead = 256 << 10;      // default: garbage worth a sweep at least
constexpr usize kSweepCap = (usize)32 << 20;    // default: garbage at most
usize g_threshold = kSweepFirst;
usize g_swept_bytes = 0;  // held after the last sweep
u32 g_sweeps = 0;

// Rebuilds a table a sweep emptied, giving its memory back.
template<typename K, typename V> void shrink(HashMap<K, V>& m) {
  if (m.cap <= 64 || m.len * 8 >= m.cap) return;
  HashMap<K, V> smaller;
  smaller.reserve(m.len * 2);
  m.each([&](const K& k, V& v) { smaller.set(k, v); });
  m = move(smaller);
}

usize held_bytes() {
  usize b = sizeof(g_resolve_memos) + g_quarantine_bytes + g_quarantine.cap * sizeof(Obj*);
  for (const ObjTable& t : g_objs) b += t.bytes + (usize)t.map.cap * (sizeof(u32) + sizeof(u64) + sizeof(Obj*));
  b += (usize)cache().cap * (sizeof(u32) + sizeof(CacheKey) + sizeof(CacheVal));
  return b + classes_stats().bytes;
}

// Frees an object nothing references, releasing what it holds. Styles and pseudo-element styles
// keep their memory until the next sweep (other modules compare their addresses).
void free_object(Obj* o) {
  obj_unlink(o);
  void* p = o + 1;
  switch ((ObjKind)o->kind) {
    case KindPseudo:
      release(((PseudoStyles*)p)->before);
      release(((PseudoStyles*)p)->after);
      release(((PseudoStyles*)p)->marker);
      break;
    case KindScope: {
      StyleScope* s = (StyleScope*)p;
      if (s->base != s) release(s->base);
      vars_release(s->vars);
      break;
    }
    case KindVars: {
      VarList* l = (VarList*)p;
      for (u32 i = 0; i < l->count; i++) release(text_of(l->items()[i].value));
      break;
    }
    case KindRules: {
      RuleList* l = (RuleList*)p;
      for (u32 i = 0; i < l->count; i++) classes_release(l->sets()[i]);
      break;
    }
    case KindStyle: release_style_parts(*(Style*)p); break;
    case KindGradient: release(((Gradient*)p)->above); break;
    case KindText: classes_memory_free(&((VarText*)p)->memory); break;
    default: break;
  }
  if (o->kind == KindStyle || o->kind == KindPseudo) {
    g_quarantine.push(o);
    g_quarantine_bytes += o->bytes;
  } else {
    heap_free(o);
  }
}

void free_unreferenced(u8 kind) {
  ArenaScope scope(scratch());
  ObjTable& t = g_objs[kind];
  // Scopes with custom properties go first: they hold their base scope.
  for (u32 pass = 0; pass < (kind == KindScope ? 2u : 1u); pass++) {
    Obj** dead = arena_array<Obj*>(scratch(), t.count + 1);
    u32 n = 0;
    t.map.each([&](const u64&, Obj*& head) {
      for (Obj* o = head; o; o = o->next) {
        if (o->refs || o->pinned) continue;
        if (kind == KindScope && pass == 0 && ((const StyleScope*)(o + 1))->base == (const StyleScope*)(o + 1)) continue;
        dead[n++] = o;
      }
    });
    for (u32 i = 0; i < n; i++) free_object(dead[i]);
  }
  shrink(t.map);
}

void sweep() {
  // Memo pointers borrow the intern tables' lifetime, not the elements' references.
  memset(g_resolve_memos, 0, sizeof g_resolve_memos);
  g_sweeps++;
  // The memory of the styles the previous sweep dropped, and the list's own after a burst: a theme
  // preview walk drops thousands of styles at once.
  for (Obj* o : g_quarantine) heap_free(o);
  if (g_quarantine.len) g_generation++;
  if (g_quarantine.cap > 64) g_quarantine.release();
  else g_quarantine.clear();
  g_quarantine_bytes = 0;
  // Cache entries not used since the previous sweep.
  {
    ArenaScope scope(scratch());
    HashMap<CacheKey, CacheVal>& c = cache();
    CacheKey* dead = arena_array<CacheKey>(scratch(), c.len + 1);
    u32 n = 0;
    c.each([&](const CacheKey& k, CacheVal& v) {
      if (v.used != g_epoch) dead[n++] = k;
    });
    for (u32 i = 0; i < n; i++) {
      cache_refs(dead[i], *c.find(dead[i]), false);
      c.remove(dead[i]);
    }
    shrink(c);
  }
  // Then what nothing references, holders before what they hold.
  const u8 order[] = {KindPseudo, KindScope, KindVars, KindRules, KindStyle, KindShadow, KindScrollbar, KindGradient, KindObjectPosition, KindText};
  for (u8 k : order) free_unreferenced(k);
  classes_sweep();
  g_epoch++;
  // What survived is in use (or was used since the previous sweep). The default policy waits until
  // half as much again is held (at least 256 KB, at most 32 MB more), so garbage stays a fraction
  // of what is in use and sweeps cost O(1) per byte interned. A budget waits for a quarter of the
  // budget more when what is in use comes near it, so it does not sweep every frame.
  usize live = held_bytes();
  g_swept_bytes = live;
  if (g_budget) g_threshold = max(g_budget, live + g_budget / 4);
  else g_threshold = live + clamp(live / 2, kSweepMinDead, kSweepCap);
}

// Elements with dir="auto" keep their text's direction (detail::dir_auto) in StyleTrack::flags.
// Before a walk this follows the style-marked paths only (layout marks stay on display: none
// subtrees) and, for each such element with a style mark below it (a Text element's new text while
// Document::style_dir_auto, attributes, classes, state or children), finds the direction again and
// restyles the element when it differs.
// Returns whether el or a descendant changed. Runs only once a document has such an element.
bool dir_auto_prepass(Element* el, u32 depth) {
  bool changed = el->dirty & DirtyStyle;
#ifdef IW_TEST_DIR_AUTO_VISIT
  IW_TEST_DIR_AUTO_VISIT();
#endif
  if (depth < kMaxElementDepth)
    for (Element* c = el->dirty_first; c; c = c->dirty_next)
      if (c->dirty & (DirtyStyle | DirtyStyleBelow)) changed |= dir_auto_prepass(c, depth + 1);
  u32& flags = el->style_track.flags;
  if (changed && (flags & kStyleFlagDirAuto)) {
    u32 bits = (u32)detail::dir_auto_scan(el) << kStyleFlagDirAutoShift;
    if ((flags & kStyleFlagDirAuto) != bits) {
      flags = (flags & ~kStyleFlagDirAuto) | bits;
      mark_dirty(el, DirtyStyle);
    }
  }
  return changed;
}

}  // namespace cascade_impl

void resolve_styles(Document* doc, const ResolveOptions& options, ResolveStats* stats) {
  IW_ZONE("style");
  using namespace cascade_impl;
  if (!doc->root) return;
  // The walk's stacks live across calls: no allocation per resolution once warm.
  static Array<Element*> contrib_owners;
  static Array<PathEntry> path;
  static Array<Frame> frames;
  contrib_owners.clear();
  path.clear();
  frames.clear();
  Walk wk;
  wk.doc = doc;
  wk.opt = &options;
  wk.contrib_owners = &contrib_owners;
  wk.frames = &frames;
  u32 recheck = 0;
  if (doc->style_viewport.x != doc->viewport.x || doc->style_viewport.y != doc->viewport.y) recheck |= RecheckViewport;
  u32 media = (options.media.reduced_motion ? 1u : 0) | (options.media.coarse_pointer ? 2u : 0) | 0x100u;
  if (doc->style_media != media) recheck |= RecheckMedia;
  if (options.recheck_containers) recheck |= RecheckContainer;
  doc->style_viewport = doc->viewport;
  doc->style_media = media;
  // The token defaults come from the document's palette rows: new rows restyle every element.
  g_palette[0] = doc->palette[0];
  g_palette[1] = doc->palette[1];
  if (doc->palette[0] != doc->style_palette[0] || doc->palette[1] != doc->style_palette[1]) {
    if (theme_palette(doc->palette[0]).len == 0 || theme_palette(doc->palette[1]).len == 0)
      IW_PANIC("resolve_styles: Document::palette {%u, %u} names a row the palette table lacks; set the rows "
               "with Theme::set_row, for example rt.theme.set_row(*theme_find(\"blue\"))",
               doc->palette[0], doc->palette[1]);
    doc->style_palette[0] = doc->palette[0];
    doc->style_palette[1] = doc->palette[1];
    if (doc->root->style) {
      recheck |= RecheckAll;
      wk.palette_changed = true;
    }
  }
  Element* root = doc->root;
  if (doc->style_dir_auto && root->style) dir_auto_prepass(root, 0);
  constexpr u16 subtree = DirtyStyle | DirtyStyleBelow;
  bool root_batch = root->style && (root->dirty & subtree) == subtree && !g_cache_bypass;
  // A new document has no local results yet; don't evict another document's warm entries.
  if (!root->style) wk.memo = Walk::Memo::Global;
  else if (recheck) global_style_walk(wk);
  // Root and descendant dirtiness may mean only two elements. Bypass probes
  // for this walk without evicting warm entries, unless global inputs change.
  else if (root_batch) wk.memo = Walk::Memo::Batch;
  for (u32 pass = 0; pass < 4; pass++) {
    if (!recheck && !(root->dirty & (DirtyStyle | DirtyStyleBelow)) && root->style) break;
    wk.again = false;
    wk.share_theme = root_batch;
    wk.theme_count = wk.theme_next = 0;
    wk.st.passes++;
    walk(wk, path, root, root_scope(), nullptr, 0, 1, recheck, false, false, false, 0);
    recheck = 0;
    wk.palette_changed = false;
    if (!wk.again) break;
  }
  if (stats) *stats = wk.st;
  if (held_bytes() > g_threshold) sweep();
}

void style_release(Element* el) {
  using namespace cascade_impl;
  // An animated style (el->computed_style() set) belongs to the animation module, which releases the
  // element first (anim_release): only the computed style is the cascade's.
  release(computed_style(el));
  if (auto* data = el->cold ? el->cold->numeric : nullptr) {
    for (const Style*& slot : data->styles) {
      if (!slot) continue;
      IW_ASSERT(obj_of(slot)->refs == 0);
      release_style_parts(*slot);
      // Other modules compare computed style addresses until the next sweep.
      g_quarantine.push(obj_of(slot));
      g_quarantine_bytes += obj_of(slot)->bytes;
      data->snapshot_bytes -= obj_of(slot)->bytes;
      slot = nullptr;
    }
  }
  release(el->style_scope);
  release(el->pseudo());
  if (el->class_set) classes_release(el->class_set);
  el->style = nullptr;
  el->set_computed_style(nullptr);
  el->style_scope = nullptr;
  el->set_pseudo(nullptr);
  if (ListMarker* mk = el->list_marker()) mk->box.style = nullptr;
  el->class_set = nullptr;
}

void style_set_memory_budget(usize bytes) {
  cascade_impl::g_budget = bytes;
  cascade_impl::g_threshold = bytes ? bytes : cascade_impl::kSweepFirst;
}

void style_sweep() { cascade_impl::sweep(); }

u32 style_generation() { return cascade_impl::g_generation; }

void style_cache_bypass(bool on) { cascade_impl::g_cache_bypass = on; }

StyleMemoryStats style_memory_stats() {
  using namespace cascade_impl;
  StyleMemoryStats s;
  s.styles = g_objs[KindStyle].count;
  s.scopes = g_objs[KindScope].count;
  s.shadow_lists = g_objs[KindShadow].count;
  s.var_lists = g_objs[KindVars].count;
  s.var_texts = g_objs[KindText].count;
  s.pseudo = g_objs[KindPseudo].count;
  s.rule_lists = g_objs[KindRules].count;
  s.cache_entries = cache().len;
  ClassStats cs = classes_stats();
  s.class_sets = cs.strings;
  s.class_bytes = cs.bytes;
  s.quarantined = g_quarantine.len;
  s.sweeps = g_sweeps;
  s.bytes = held_bytes();
  s.swept_bytes = g_swept_bytes;
  s.sweep_at = g_threshold;
  const ObjTable& st = g_objs[KindStyle];
  s.style_bytes = st.bytes + (usize)st.map.cap * (sizeof(u32) + sizeof(u64) + sizeof(Obj*));
  return s;
}

}  // namespace iw::ui
