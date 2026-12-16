// Animations: transitions, keyframe animations and presence (ui/anim.h).
#include "ui/anim.h"
#include "ui/scroll_motion_internal.h"
#include "ui/layout.h"
#include "ui/motion_presets.h"
#include "ui/paint.h"

namespace iw::ui {

namespace anim_detail {

constexpr f64 kNsPerMs = 1e6;
constexpr i64 kMaxAnimNs = (i64)1 << 62;  // ~146 years, exact in f64
constexpr f64 kMaxAnimNsF = (f64)kMaxAnimNs;

f64 finite_ms(f64 ms) { return isfinite(ms) ? ms : 0.0; }
f64 finite_nonneg_ms(f64 ms) { return isfinite(ms) && ms > 0.0 ? ms : 0.0; }

i64 ms_to_ns_clamped(f64 ms, bool round_up = false) {
  if (!isfinite(ms)) return 0;
  f64 ns = ms * kNsPerMs;
  if (round_up) ns = ceil(ns);
  if (!(ns < kMaxAnimNsF)) return kMaxAnimNs;
  if (!(ns > -kMaxAnimNsF)) return -kMaxAnimNs;
  return (i64)ns;
}

u64 add_ns_clamped(u64 base, i64 delta) {
  if (delta >= 0) {
    u64 d = (u64)delta;
    u64 cap = base <= (u64)INT64_MAX ? (u64)INT64_MAX : UINT64_MAX;
    return d >= cap - base ? cap : base + d;
  }
  u64 mag = (u64)(-(delta + 1)) + 1;
  return base > mag ? base - mag : 0;
}

// ---------------------------------------------------------------------------------------------
// Easing: cubic-bezier(x1, y1, x2, y2), as polynomial coefficients (WebKit's UnitBezier).

struct Bezier {
  f32 ax = 0, bx = 0, cx = 1, ay = 0, by = 0, cy = 1;
  bool linear = true;
};

constexpr Bezier bezier_of(Easing e) {
  Bezier b;
  b.linear = e.x1 == e.y1 && e.x2 == e.y2;
  if (b.linear) return b;
  b.cx = 3 * e.x1;
  b.bx = 3 * (e.x2 - e.x1) - b.cx;
  b.ax = 1 - b.cx - b.bx;
  b.cy = 3 * e.y1;
  b.by = 3 * (e.y2 - e.y1) - b.cy;
  b.ay = 1 - b.cy - b.by;
  return b;
}

// The eased progress at x (clamped to [0, 1]): x(t) = x solved by Newton's method (bisection when
// it stalls), then y(t). Curves that overshoot leave [0, 1].
f32 ease(const Bezier& b, f32 x) {
  if (!(x > 0)) return 0;
  if (x >= 1) return 1;
  if (b.linear) return x;
  auto sx = [&](f32 t) { return ((b.ax * t + b.bx) * t + b.cx) * t; };
  auto sy = [&](f32 t) { return ((b.ay * t + b.by) * t + b.cy) * t; };
  f32 t = x;
  for (u32 i = 0; i < 8; i++) {
    f32 d = sx(t) - x;
    if (fabsf(d) < 1e-6f) return sy(t);
    f32 slope = (3 * b.ax * t + 2 * b.bx) * t + b.cx;
    if (fabsf(slope) < 1e-6f) break;
    t -= d / slope;
  }
  f32 lo = 0, hi = 1;
  t = x;
  for (u32 i = 0; i < 40; i++) {
    f32 v = sx(t);
    if (fabsf(v - x) < 1e-6f) break;
    if (v < x) lo = t;
    else hi = t;
    t = (lo + hi) * 0.5f;
  }
  return sy(t);
}

IW_INLINE f32 mixf(f32 a, f32 b, f32 t) { return a + (b - a) * t; }

// ---------------------------------------------------------------------------------------------
// Colors: Oklab with premultiplied alpha, CSS Color 4's interpolation space for the oklch colors of
// the compiler's palette and the component's theme.

struct AnimLab {
  f32 l, a, b, alpha;  // premultiplied by alpha
};

struct AnimColorTables {
  f32 linear[256];  // sRGB channel to linear light
  u8 srgb[4097];    // linear light in 4096 steps to an sRGB channel
  AnimColorTables() {
    for (u32 i = 0; i < 256; i++) {
      f32 c = (f32)i / 255;
      linear[i] = c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
    }
    for (u32 i = 0; i <= 4096; i++) {
      f32 v = (f32)i / 4096;
      f32 c = v <= 0.0031308f ? 12.92f * v : 1.055f * powf(v, 1 / 2.4f) - 0.055f;
      srgb[i] = (u8)(clamp(c, 0.0f, 1.0f) * 255 + 0.5f);
    }
  }
};

const AnimColorTables& color_tables() {
  static const AnimColorTables t;
  return t;
}

AnimLab to_lab(Color c) {
  if (c.a == 0) return {0, 0, 0, 0};
  const AnimColorTables& t = color_tables();
  f32 r = t.linear[c.r], g = t.linear[c.g], b = t.linear[c.b];
  f32 l = cbrtf(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
  f32 m = cbrtf(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
  f32 s = cbrtf(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
  f32 alpha = (f32)c.a / 255;
  return {(0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s) * alpha,
          (1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s) * alpha,
          (0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s) * alpha, alpha};
}

Color from_lab(AnimLab p) {
  if (!(p.alpha > 0.5f / 255)) return {};
  const AnimColorTables& t = color_tables();
  f32 k = 1 / p.alpha;
  f32 L = p.l * k, A = p.a * k, B = p.b * k;
  f32 l = L + 0.3963377774f * A + 0.2158037573f * B;
  f32 m = L - 0.1055613458f * A - 0.0638541728f * B;
  f32 s = L - 0.0894841775f * A - 1.2914855480f * B;
  l = l * l * l, m = m * m * m, s = s * s * s;
  f32 rgb[3] = {4.0767416621f * l - 3.3077115913f * m + 0.2309699292f * s,
                -1.2684380046f * l + 2.6097574011f * m - 0.3413193965f * s,
                -0.0041960863f * l - 0.7034186147f * m + 1.7076147010f * s};
  u8 c[3];
  for (u32 i = 0; i < 3; i++) c[i] = t.srgb[(u32)(clamp(rgb[i], 0.0f, 1.0f) * 4096 + 0.5f)];
  return {c[0], c[1], c[2], (u8)(clamp(p.alpha, 0.0f, 1.0f) * 255 + 0.5f)};
}

IW_INLINE AnimLab mix_lab(AnimLab a, AnimLab b, f32 t) {
  return {mixf(a.l, b.l, t), mixf(a.a, b.a, t), mixf(a.b, b.b, t), mixf(a.alpha, b.alpha, t)};
}

// ---------------------------------------------------------------------------------------------
// Channels: the animatable values of a Style, in groups that transition together.

enum AnimChannel : u8 {
  ChColor, ChFill, ChStroke, ChDecoration,  // inherited colors: children follow their transitions
  ChBackground, ChBorder, ChOutline,
  ChOpacity, ChShadow, ChTransform, ChFilter, ChRadius,
  ChWidth, ChHeight, ChPadding, ChMargin, ChInset,  // layout: the element is laid out every frame
  ChBgPosition, ChCount,
};
constexpr u32 kChannelProps[ChCount] = {
    TransitionColor,      TransitionFillStroke, TransitionFillStroke, TransitionDecorationColor, TransitionBackground,
    TransitionBorderColor, TransitionOutlineColor, TransitionOpacity,  TransitionShadow,          TransitionTransform,
    TransitionFilter,     TransitionRadius,     TransitionWidth,      TransitionHeight,          TransitionPadding,
    TransitionMargin,     TransitionInset, TransitionBackgroundPosition,
};
constexpr u32 ch_bit(u32 c) { return 1u << c; }
constexpr u32 kColorChannels = ch_bit(ChColor) | ch_bit(ChFill) | ch_bit(ChStroke) | ch_bit(ChDecoration) |
                               ch_bit(ChBackground) | ch_bit(ChBorder) | ch_bit(ChOutline);
constexpr u32 kInheritedColors = ch_bit(ChColor) | ch_bit(ChFill) | ch_bit(ChStroke) | ch_bit(ChDecoration);
constexpr u32 kLayoutChannels = ch_bit(ChWidth) | ch_bit(ChHeight) | ch_bit(ChPadding) | ch_bit(ChMargin) | ch_bit(ChInset);
// Channels that move what hit testing finds without a layout (AnimStats::moved).
constexpr u32 kHitChannels = ch_bit(ChTransform) | ch_bit(ChRadius);
constexpr u32 kFloatChannels = ch_bit(ChOpacity) | ch_bit(ChFilter) | ch_bit(ChRadius);
constexpr u32 kBgPosition = ch_bit(ChBgPosition);
static_assert(ChCount < 31);

IW_INLINE u32 color_count(u32 c) { return c == ChBorder ? 4 : 1; }

Color* channel_colors(Style& s, u32 c) {
  switch (c) {
    case ChColor: return &s.text.color;
    case ChFill: return &s.text.fill;
    case ChStroke: return &s.text.stroke;
    case ChDecoration: return &s.text.decoration_color;
    case ChBackground: return &s.background;
    case ChBorder: return s.border_color;
    default: return &s.outline_color;
  }
}
IW_INLINE const Color* channel_colors(const Style& s, u32 c) { return channel_colors(const_cast<Style&>(s), c); }

u32 channel_lengths(Style& s, u32 c, Length** out) {
  LayoutStyle& l = s.layout;
  Length* sides = c == ChPadding ? l.padding : c == ChMargin ? l.margin : l.inset;
  switch (c) {
    case ChWidth: out[0] = &l.width, out[1] = &l.min_width, out[2] = &l.max_width; return 3;
    case ChHeight: out[0] = &l.height, out[1] = &l.min_height, out[2] = &l.max_height; return 3;
    default:
      for (u32 i = 0; i < 4; i++) out[i] = &sides[i];
      return 4;
  }
}

u32 channel_floats(Style& s, u32 c, f32** out) {
  switch (c) {
    case ChOpacity: out[0] = &s.opacity; return 1;
    case ChFilter: out[0] = &s.blur, out[1] = &s.backdrop_blur; return 2;
    default:
      for (u32 i = 0; i < 4; i++) out[i] = &s.radius[i];
      return 4;
  }
}

IW_INLINE bool same_transform(const Transform& a, const Transform& b) {
  return a.translate_x == b.translate_x && a.translate_y == b.translate_y && a.scale_x == b.scale_x &&
         a.scale_y == b.scale_y && a.rotate == b.rotate && a.skew_x == b.skew_x && a.skew_y == b.skew_y;
}
IW_INLINE bool same_shadow(const Shadow& a, const Shadow& b) {
  return a.x == b.x && a.y == b.y && a.blur == b.blur && a.spread == b.spread && a.color == b.color && a.inset == b.inset &&
         a.source == b.source;
}
bool same_shadows(const Shadow* a, u32 na, const ShadowList* b) {
  u32 nb = b ? b->count : 0;
  if (na != nb) return false;
  for (u32 i = 0; i < na; i++)
    if (!same_shadow(a[i], b->layers[i])) return false;
  return true;
}
IW_INLINE bool same_lists(const ShadowList* a, const ShadowList* b) {
  return a == b || same_shadows(a ? a->layers : nullptr, a ? a->count : 0, b);
}

// The channel's values are equal in two styles.
bool channel_equal(const Style& a, const Style& b, u32 c) {
  if (ch_bit(c) & kColorChannels) {
    const Color *x = channel_colors(a, c), *y = channel_colors(b, c);
    for (u32 i = 0; i < color_count(c); i++)
      if (x[i] != y[i]) return false;
    return true;
  }
  if (c == ChShadow) return same_lists(a.shadows, b.shadows);
  if (c == ChBgPosition) {
    return a.bg_position == b.bg_position || (a.bg_x() == b.bg_x() && a.bg_y() == b.bg_y());
  }
  if (c == ChTransform) return same_transform(a.transform, b.transform);
  if (ch_bit(c) & kLayoutChannels) {
    Length *x[4], *y[4];
    u32 n = channel_lengths(const_cast<Style&>(a), c, x);
    channel_lengths(const_cast<Style&>(b), c, y);
    for (u32 i = 0; i < n; i++)
      if (*x[i] != *y[i]) return false;
    return true;
  }
  f32 *x[4], *y[4];
  u32 n = channel_floats(const_cast<Style&>(a), c, x);
  channel_floats(const_cast<Style&>(b), c, y);
  for (u32 i = 0; i < n; i++)
    if (*x[i] != *y[i]) return false;
  return true;
}

// A channel's values in the form they interpolate in. Zero-initialize before reading (bytes
// compare: equal values read from equal styles are equal bytes).
struct AnimTf {
  f32 tx, txp, ty, typ, sx, sy, rot, skx, sky;
};
union AnimValue {
  AnimLab lab[4];  // colors
  f32 f[4];        // opacity, blurs, radii
  struct {
    f32 px[4], pct[4];
    u8 kind[4];  // LenKind
  } len;         // sizes: width or height (value, min, max), or the four sides
  AnimTf tf;     // transform (translate, scale, rotate, skew; the origin is not animated)
};

void read_value(const Style& s, u32 c, AnimValue* v) {
  *v = AnimValue{};
  if (c == ChBgPosition) {
    Length x = s.bg_x(), y = s.bg_y();
    v->f[0] = x.px, v->f[1] = x.pct;
    v->f[2] = y.px, v->f[3] = y.pct;
    return;
  }
  if (ch_bit(c) & kColorChannels) {
    const Color* cs = channel_colors(s, c);
    for (u32 i = 0; i < color_count(c); i++) v->lab[i] = to_lab(cs[i]);
  } else if (c == ChTransform) {
    const Transform& t = s.transform;
    v->tf = {t.translate_x.px, t.translate_x.pct, t.translate_y.px, t.translate_y.pct, t.scale_x, t.scale_y,
             t.rotate, t.skew_x, t.skew_y};
  } else if (ch_bit(c) & kLayoutChannels) {
    Length* l[4];
    u32 n = channel_lengths(const_cast<Style&>(s), c, l);
    for (u32 i = 0; i < n; i++) v->len.px[i] = l[i]->px, v->len.pct[i] = l[i]->pct, v->len.kind[i] = (u8)l[i]->kind;
  } else if (ch_bit(c) & kFloatChannels) {
    f32* f[4];
    u32 n = channel_floats(const_cast<Style&>(s), c, f);
    for (u32 i = 0; i < n; i++) v->f[i] = *f[i];
  }
}

IW_INLINE bool same_value(const AnimValue& a, const AnimValue& b) { return memcmp(&a, &b, sizeof a) == 0; }

void mix_value(u32 c, const AnimValue& a, const AnimValue& b, f32 t, AnimValue* out) {
  if (ch_bit(c) & kColorChannels) {
    for (u32 i = 0; i < color_count(c); i++) out->lab[i] = mix_lab(a.lab[i], b.lab[i], t);
  } else if (c == ChTransform) {
    const f32* x = &a.tf.tx;
    const f32* y = &b.tf.tx;
    f32* o = &out->tf.tx;
    for (u32 i = 0; i < sizeof(AnimTf) / sizeof(f32); i++) o[i] = mixf(x[i], y[i], t);
  } else if (ch_bit(c) & kLayoutChannels) {
    for (u32 i = 0; i < 4; i++) {
      bool fixed = a.len.kind[i] == (u8)LenKind::Fixed && b.len.kind[i] == (u8)LenKind::Fixed;
      // auto and lengths do not interpolate: the new value applies at once.
      out->len.px[i] = fixed ? mixf(a.len.px[i], b.len.px[i], t) : b.len.px[i];
      out->len.pct[i] = fixed ? mixf(a.len.pct[i], b.len.pct[i], t) : b.len.pct[i];
      out->len.kind[i] = b.len.kind[i];
    }
  } else {
    for (u32 i = 0; i < 4; i++) out->f[i] = mixf(a.f[i], b.f[i], t);
  }
}

// Whether a change from a to b interpolates at all (sizes need lengths on both sides somewhere).
bool interpolable(u32 c, const AnimValue& a, const AnimValue& b) {
  if (!(ch_bit(c) & kLayoutChannels)) return true;
  for (u32 i = 0; i < 4; i++)
    if (a.len.kind[i] == (u8)LenKind::Fixed && b.len.kind[i] == (u8)LenKind::Fixed &&
        (a.len.px[i] != b.len.px[i] || a.len.pct[i] != b.len.pct[i]))
      return true;
  return false;
}

template<typename T> IW_INLINE bool assign(T& field, T v) {
  if (field == v) return false;
  field = v;
  return true;
}

// Writes animated values into an animated style (exact: the colors of the ends of a transition,
// null in between). Returns whether anything changed. An animated opacity makes the element a
// stacking context, and an animated transform keeps has_transform, for the whole animation.
bool write_value(Style& s, u32 c, const AnimValue& v, const Color* exact) {
  bool changed = false;
  if (ch_bit(c) & kColorChannels) {
    Color* cs = channel_colors(s, c);
    for (u32 i = 0; i < color_count(c); i++) changed |= assign(cs[i], exact ? exact[i] : from_lab(v.lab[i]));
  } else if (c == ChTransform) {
    Transform& t = s.transform;
    changed |= assign(t.translate_x, Length{v.tf.tx, v.tf.txp, LenKind::Fixed});
    changed |= assign(t.translate_y, Length{v.tf.ty, v.tf.typ, LenKind::Fixed});
    changed |= assign(t.scale_x, v.tf.sx);
    changed |= assign(t.scale_y, v.tf.sy);
    changed |= assign(t.rotate, v.tf.rot);
    changed |= assign(t.skew_x, v.tf.skx);
    changed |= assign(t.skew_y, v.tf.sky);
    changed |= assign(s.has_transform, true);
  } else if (ch_bit(c) & kLayoutChannels) {
    Length* l[4];
    u32 n = channel_lengths(s, c, l);
    for (u32 i = 0; i < n; i++) changed |= assign(*l[i], Length{v.len.px[i], v.len.pct[i], (LenKind)v.len.kind[i]});
  } else {
    f32* f[4];
    u32 n = channel_floats(s, c, f);
    for (u32 i = 0; i < n; i++) changed |= assign(*f[i], c == ChOpacity ? clamp(v.f[i], 0.0f, 1.0f) : max(v.f[i], 0.0f));
    if (c == ChOpacity) changed |= assign(s.isolate, true);
  }
  return changed;
}

// Puts the computed values of a channel back into an animated style.
bool restore_channel(Style& s, const Style& base, u32 c) {
  if (c == ChBgPosition) return assign(s.bg_position, base.bg_position);
  bool changed = false;
  if (ch_bit(c) & kColorChannels) {
    Color* d = channel_colors(s, c);
    const Color* b = channel_colors(base, c);
    for (u32 i = 0; i < color_count(c); i++) changed |= assign(d[i], b[i]);
  } else if (c == ChShadow) {
    changed = !same_lists(s.shadows, base.shadows);
    s.shadows = base.shadows;
  } else if (c == ChTransform) {
    changed = !same_transform(s.transform, base.transform) || s.has_transform != base.has_transform;
    s.transform = base.transform;
    s.has_transform = base.has_transform;
  } else if (ch_bit(c) & kLayoutChannels) {
    Length *d[4], *b[4];
    u32 n = channel_lengths(s, c, d);
    channel_lengths(const_cast<Style&>(base), c, b);
    for (u32 i = 0; i < n; i++) changed |= assign(*d[i], *b[i]);
  } else {
    f32 *d[4], *b[4];
    u32 n = channel_floats(s, c, d);
    channel_floats(const_cast<Style&>(base), c, b);
    for (u32 i = 0; i < n; i++) changed |= assign(*d[i], *b[i]);
    if (c == ChOpacity) changed |= assign(s.isolate, base.isolate);
  }
  return changed;
}

// ---------------------------------------------------------------------------------------------
// Shadows: interpolated layer by layer like browsers, across the whole shadow list.

struct AnimShadow {
  f32 x, y, blur, spread;
  AnimLab color;
  bool inset;
};

// the compiler's box-shadow as browsers see it: inset-shadow, inset-ring, ring-offset, ring, shadow,
// each unset one a transparent `0 0 #0000` placeholder (the cascade leaves those out).
void browser_shadows(const ShadowList* l, Array<AnimShadow>* out) {
  static constexpr u8 kOrder[] = {ShadowFromInsetShadow, ShadowFromInsetRing, ShadowFromRingOffset, ShadowFromRing,
                                  ShadowFromShadow};
  out->clear();
  for (u8 source : kOrder) {
    bool any = false;
    for (u32 i = 0; l && i < l->count; i++) {
      const Shadow& s = l->layers[i];
      if (s.source != source) continue;
      out->push({s.x, s.y, s.blur, s.spread, to_lab(s.color), s.inset});
      any = true;
    }
    if (!any) out->push(AnimShadow{});
  }
}

// CSS's pairing: the shorter list gets transparent zero layers at the end, inset like the longer
// list's; an inset layer against an outer one makes the whole list change at once (false).
bool pair_shadows(Array<AnimShadow>& a, Array<AnimShadow>& b) {
  while (a.len < b.len) {
    AnimShadow p{};
    p.inset = b[a.len].inset;
    a.push(p);
  }
  while (b.len < a.len) {
    AnimShadow p{};
    p.inset = a[b.len].inset;
    b.push(p);
  }
  for (u32 i = 0; i < a.len; i++)
    if (a[i].inset != b[i].inset) return false;
  return true;
}

IW_INLINE AnimShadow mix_shadow(const AnimShadow& a, const AnimShadow& b, f32 t) {
  return {mixf(a.x, b.x, t), mixf(a.y, b.y, t), max(0.0f, mixf(a.blur, b.blur, t)), mixf(a.spread, b.spread, t),
          mix_lab(a.color, b.color, t), a.inset};
}

// ---------------------------------------------------------------------------------------------
// Keyframes: what an animation sets at a point of its iteration.

struct AnimKeyframes {
  Animation a;           // the parameters (the computed style's)
  u64 start = 0;         // time_ns it started: its delay counts from here
  bool on = false;       // started, not cancelled (finished ones may still fill)
  bool ended = false;    // its active interval ended (reported)
  bool instant = false;  // a finite animation at its end at once (reduced motion)
};

enum class KfPhase : u8 { Before, Active, After };

// Where keyframes hold their value: stretches [from, to] of an iteration (keyframe offsets) over
// which nothing changes. caret-blink holds 0 from 20% to 50% and 1 from 70% to its end; ping holds
// its last quarter (scale 2, transparent).
struct KfHold {
  f64 from, to;
};

constexpr f64 kEnterTravelEnd = 0.8;
constexpr f64 kExitFadeStart = 0.25;

// For each shipped curve solve y(t) = eased_offset, then use x(t) as the iteration offset.
// Both hold boundaries are constants; no curve inversion runs during an animation.
template<Easing e> consteval f64 preset_time_at(f64 eased_offset) {
  static_assert(0 <= e.y1 && e.y1 <= e.y2 && e.y2 <= 1 && 0 <= e.x1 && e.x1 <= 1 && 0 <= e.x2 && e.x2 <= 1,
                "hold scheduling requires a monotone preset curve");
  auto axis = [](f64 t, f64 a, f64 b) { return 3 * (1 - t) * (1 - t) * t * a + 3 * (1 - t) * t * t * b + t * t * t; };
  f64 lo = 0, hi = 1;
  for (u32 i = 0; i < 53; ++i) {
    f64 mid = (lo + hi) * 0.5;
    if (axis(mid, e.y1, e.y2) < eased_offset) lo = mid;
    else hi = mid;
  }
  return axis((lo + hi) * 0.5, e.x1, e.x2);
}

constexpr bool same_easing(Easing a, Easing b) {
  return a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
}

u32 kf_holds(const Animation& a, f32 base_opacity, u32 written, const KfHold** out) {
  static constexpr KfHold kCaretBlink[] = {{0.2f, 0.5f}, {0.7f, 1.0f}};
  static constexpr KfHold kPing[] = {{0.75f, 1.0f}};
  static constexpr KfHold kStill[] = {{0, 1}}, kTravelDone[] = {{kEnterTravelEnd, 1}}, kFadeHeld[] = {{0, kExitFadeStart}};
  static constexpr KfHold kEnterDone[] = {{preset_time_at<kEnterCurve>(kEnterTravelEnd), 1}};
  static constexpr KfHold kExitHeld[] = {{0, preset_time_at<kExitCurve>(kExitFadeStart)}};
  switch (a.name) {
    case AnimationName::Enter:
    case AnimationName::Exit: {
      const bool transform = !(written & ch_bit(ChTransform));
      if (transform && (a.scale != 1 || a.rotate != 0)) return 0;
      const bool travel = transform && (a.translate_x.px || a.translate_x.pct || a.translate_y.px || a.translate_y.pct);
      const bool fade = !(written & ch_bit(ChOpacity)) && a.opacity != base_opacity;
      if (!travel && !fade) { *out = kStill; return 1; }
      const bool enter = a.name == AnimationName::Enter;
      if (enter ? fade : travel) return 0;
      if (a.easing.x1 == a.easing.y1 && a.easing.x2 == a.easing.y2) *out = enter ? kTravelDone : kFadeHeld;
      else if (same_easing(a.easing, enter ? kEnterCurve : kExitCurve)) *out = enter ? kEnterDone : kExitHeld;
      else return 0;  // An arbitrary curve may cross the threshold more than once.
      return 1;
    }
    case AnimationName::CaretBlink: *out = kCaretBlink; return IW_COUNT(kCaretBlink);
    case AnimationName::Ping: *out = kPing; return IW_COUNT(kPing);
    default: return 0;
  }
}

// Where the animation is at `now`: the phase and the progress through the current iteration after
// its direction (p), and the next time its value can change: now while it moves, the end of its
// delay or of the stretch it holds a value over otherwise, 0 once it is over.
KfPhase kf_phase(const AnimKeyframes& k, u64 now, f32 base_opacity, u32 written, f32* p, u64* next) {
  const Animation& a = k.a;
  f64 dur = finite_nonneg_ms(a.duration_ms);
  f64 delay = finite_ms(a.delay_ms);
  u32 count = a.iterations;  // 0: infinite
  f64 t = (f64)(i64)(now - k.start) / kNsPerMs - delay;
  bool reverse_start = a.direction == AnimationDirection::Reverse || a.direction == AnimationDirection::AlternateReverse;
  // A zero duration has an empty active interval, even when infinite.
  bool empty = dur <= 0;
  f64 total = empty ? 0 : count ? count * dur : 1e300;
  if (k.instant && count) t = total;
  if (t < 0) {
    *p = reverse_start ? 1.0f : 0.0f;
    *next = add_ns_clamped(k.start, ms_to_ns_clamped(delay));
    return KfPhase::Before;
  }
  if (t >= total) {
    // The end of the last iteration, in its direction.
    u32 last = count ? count - 1 : 0;
    bool backwards = a.direction == AnimationDirection::Reverse ||
                     (a.direction == AnimationDirection::Alternate && last % 2 == 1) ||
                     (a.direction == AnimationDirection::AlternateReverse && last % 2 == 0);
    *p = backwards ? 0.0f : 1.0f;
    *next = 0;
    return KfPhase::After;
  }
  f64 iteration = floor(t / dur);
  f32 local = (f32)((t - iteration * dur) / dur);
  bool odd = fmod(iteration, 2.0) >= 1;
  bool backwards = a.direction == AnimationDirection::Reverse ||
                   (a.direction == AnimationDirection::Alternate && odd) ||
                   (a.direction == AnimationDirection::AlternateReverse && !odd);
  *p = backwards ? 1 - local : local;
  *next = now;
  const KfHold* holds;
  for (u32 i = 0, n = kf_holds(a, base_opacity, written, &holds); i < n; i++) {
    const KfHold& h = holds[i];
    if (h.from == 0 && h.to == 1) {
      *next = count ? add_ns_clamped(k.start, ms_to_ns_clamped(delay + total, true)) : 0;
      break;
    }
    if (backwards ? !(*p > h.from && *p <= h.to) : !(*p >= h.from && *p < h.to)) continue;
    // The stretch ends where progress reaches its other end, in the direction the iteration plays.
    f64 end = backwards ? 1.0 - h.from : h.to;
    *next = add_ns_clamped(k.start, ms_to_ns_clamped(delay + (iteration + end) * dur, true));
    break;
  }
  return KfPhase::Active;
}

// What an animation's keyframes set at progress p: an opacity, a transform appended to the
// element's own (translate(tx, ty) scale(s) rotate(r): the keyframes' `transform` property), a
// height.
struct KfOut {
  bool opacity = false, transform = false, height = false, bg_position = false;
  f32 o = 1;
  Length bg_x = len_pct(0);  // background-position x (y stays)
  Length tx = len_px(0), ty = len_px(0);
  f32 s = 1, r = 0;
  f32 h = 0;
};

IW_INLINE Length mix_len(Length a, Length b, f32 t) { return {mixf(a.px, b.px, t), mixf(a.pct, b.pct, t), LenKind::Fixed}; }

void kf_values(const AnimKeyframes& k, f32 p, f32 base_opacity, f32 content_h, KfOut* out) {
  const Animation& a = k.a;
  Bezier eb = bezier_of(a.easing);
  // An eased segment of the iteration between keyframes at p0 and p1.
  auto seg = [&](f32 p0, f32 p1) { return ease(eb, (p - p0) / (p1 - p0)); };
  switch (a.name) {
    case AnimationName::Spin:  // to { transform: rotate(360deg) }
      out->transform = true;
      out->r = 360 * ease(eb, p);
      break;
    case AnimationName::Ping: {  // 75%, 100% { transform: scale(2); opacity: 0 }
      f32 q = p < 0.75f ? seg(0, 0.75f) : 1;
      out->transform = out->opacity = true;
      out->s = 1 + q;
      out->o = base_opacity * (1 - q);
      break;
    }
    case AnimationName::Pulse:  // 50% { opacity: .5 }
      out->opacity = true;
      out->o = p < 0.5f ? mixf(base_opacity, 0.5f, seg(0, 0.5f)) : mixf(0.5f, base_opacity, seg(0.5f, 1));
      break;
    case AnimationName::Bounce: {
      // 0%, 100% { translateY(-25%), cubic-bezier(0.8, 0, 1, 1) } 50% { none, cubic-bezier(0, 0, 0.2, 1) }
      static constexpr Bezier kDown = bezier_of({0.8f, 0, 1, 1}), kUp = bezier_of({0, 0, 0.2f, 1});
      out->transform = true;
      out->ty = len_pct(p < 0.5f ? -25 * (1 - ease(kDown, p / 0.5f)) : -25 * ease(kUp, (p - 0.5f) / 0.5f));
      break;
    }
    case AnimationName::Enter:
    case AnimationName::Exit: {
      const bool arriving = a.name == AnimationName::Enter;
      const f32 clock = ease(eb, p);
      // Share one eased clock: settle arrival travel by four fifths of the reveal;
      // on departure keep the text at its resting opacity for the first quarter.
      const f32 pose = arriving ? 1 - clock : clock;
      const f32 travel = arriving ? max(0.0f, 1 - (f32)(1 / kEnterTravelEnd) * clock) : clock;
      const f32 fade = arriving ? pose : (clock - (f32)kExitFadeStart) * (f32)(1 / (1 - kExitFadeStart));
      out->opacity = true;
      out->o = mixf(base_opacity, a.opacity, clamp(fade, 0.0f, 1.0f));
      out->transform = true;
      out->tx = mix_len(len_px(0), a.translate_x, travel);
      out->ty = mix_len(len_px(0), a.translate_y, travel);
      out->s = mixf(1, a.scale, pose);
      out->r = a.rotate * pose;
      break;
    }
    case AnimationName::AccordionDown:
    case AnimationName::CollapsibleDown:
    case AnimationName::AccordionUp:
    case AnimationName::CollapsibleUp: {
      const bool opening = a.name == AnimationName::AccordionDown || a.name == AnimationName::CollapsibleDown;
      const f32 extent = clamp(ease(eb, p), 0.0f, 1.0f);
      out->height = true;
      out->h = content_h * (opening ? extent : 1 - extent);
      break;
    }
    case AnimationName::CaretBlink:  // 0%, 70%, 100% { opacity: 1 } 20%, 50% { opacity: 0 }
      out->opacity = true;
      out->o = p < 0.2f ? 1 - seg(0, 0.2f) : p < 0.5f ? 0 : p < 0.7f ? seg(0.5f, 0.7f) : 1;
      break;
    case AnimationName::Shimmer:  // from { background-position: 100% } to { background-position: 0% }
      out->bg_position = true;
      out->bg_x = len_pct(100 * (1 - ease(eb, p)));
      break;
    default:
      break;
  }
}

IW_INLINE bool kf_height(AnimationName n) {
  return n == AnimationName::AccordionDown || n == AnimationName::AccordionUp || n == AnimationName::CollapsibleDown ||
         n == AnimationName::CollapsibleUp;
}

// The element's transform with a keyframe transform appended (CSS Transforms 2: translate, rotate,
// scale, then the transform property, which the keyframes replace: the element's skews go). w, h:
// its border box, for percentages that a rotation moves to the other axis.
Transform compose_transform(const Transform& b, const KfOut& k, f32 w, f32 h) {
  constexpr f32 kRad = 3.14159265f / 180.0f;
  Transform t = b;
  t.skew_x = t.skew_y = 0;
  if (b.scale_x == b.scale_y) {
    // T(b) R(br) S(bs) T(k) S(ks) R(kr) = T(b + R(br) bs k) R(br + kr) S(bs ks): uniform scales commute with rotations.
    f32 bs = b.scale_x;
    if (b.rotate == 0) {
      t.translate_x = {b.translate_x.px + k.tx.px * bs, b.translate_x.pct + k.tx.pct * bs, LenKind::Fixed};
      t.translate_y = {b.translate_y.px + k.ty.px * bs, b.translate_y.pct + k.ty.pct * bs, LenKind::Fixed};
    } else {
      f32 x = resolve(k.tx, w) * bs, y = resolve(k.ty, h) * bs;
      f32 cs = cosf(b.rotate * kRad), sn = sinf(b.rotate * kRad);
      t.translate_x = {b.translate_x.px + cs * x - sn * y, b.translate_x.pct, LenKind::Fixed};
      t.translate_y = {b.translate_y.px + sn * x + cs * y, b.translate_y.pct, LenKind::Fixed};
    }
    t.rotate = b.rotate + k.r;
    t.scale_x = t.scale_y = bs * k.s;
    return t;
  }
  // A non-uniform scale under a keyframe rotation: compose the matrices, then take them apart into
  // a rotation, a scale and an x skew (QR), which the paint transform composes back.
  f32 cb = cosf(b.rotate * kRad), sb = sinf(b.rotate * kRad), ck = cosf(k.r * kRad), sk = sinf(k.r * kRad);
  // M = R(br) S(bsx ks, bsy ks) R(kr), column-major (a, b; c, d).
  f32 sx = b.scale_x * k.s, sy = b.scale_y * k.s;
  f32 m0 = sx * ck, m1 = sy * sk, m2 = -sx * sk, m3 = sy * ck;  // S R
  f32 a = cb * m0 - sb * m1, bb = sb * m0 + cb * m1, c = cb * m2 - sb * m3, d = sb * m2 + cb * m3;
  f32 x = resolve(k.tx, w), y = resolve(k.ty, h);
  f32 px = b.scale_x * x, py = b.scale_y * y;
  t.translate_x = {b.translate_x.px + cb * px - sb * py, b.translate_x.pct, LenKind::Fixed};
  t.translate_y = {b.translate_y.px + sb * px + cb * py, b.translate_y.pct, LenKind::Fixed};
  f32 r = atan2f(bb, a);
  f32 u11 = sqrtf(a * a + bb * bb);
  f32 cr = cosf(r), sr = sinf(r);
  f32 u12 = cr * c + sr * d, u22 = -sr * c + cr * d;
  t.rotate = r / kRad;
  t.scale_x = u11;
  t.scale_y = u22;
  t.skew_x = u11 != 0 ? atanf(u12 / u11) / kRad : 0;
  return t;
}

// ---------------------------------------------------------------------------------------------
// Transitions and the animated element record

struct AnimTransition {
  u64 start = 0, end = 0;   // interpolation from start (after the delay) to end, time_ns
  u64 changed_at = 0;       // the style change that started it (followers copy fresh ones)
  u64 rev_hash = 0;         // hash of the reversing-adjusted start value (value_hash)
  Easing easing;            // transition-timing-function (bezier_of() where it is used)
  f32 rev_factor = 1;       // CSS's reversing shortening factor
  u8 channel = 0;
  bool follower = false;    // copies an inherited or currentColor transition (parent's or own color)
  u16 unused = 0;           // (no padding anywhere: transitions compare as bytes, same_body())
  AnimValue from, to;
  // Colors: the exact values at both ends (the computed colors), and the computed value before the
  // change (followers match the change they copy).
  Color from_c[4], to_c[4], old_c[4];
};
static_assert(sizeof(AnimTransition) == 4 * sizeof(u64) + sizeof(Easing) + sizeof(f32) + 4 + 2 * sizeof(AnimValue) +
                                            12 * sizeof(Color),
              "AnimTransition has no padding");

IW_INLINE u64 value_hash(const AnimValue& v) { return hash_bytes(&v, sizeof v); }

// The lists of a shadow transition (one per body at most): paired browser lists, the computed list
// it goes to and the reversing-adjusted start (exact layers, for comparisons), and the list the
// animated style shows. Allocated with the first shadow transition of a body, kept while the body
// is pooled.
struct ShadowAnim {
  Array<AnimShadow> from, to;
  Array<Shadow> to_raw, rev_raw, out;
  ShadowList list;
};

struct ElementAnim;
struct RecordBlock;

// An animated style and what writes it: the transitions and the keyframe animation. Element::style
// of its elements points at the style, so it comes first (body_of() turns that pointer back into
// the body). Elements whose bodies would be identical (the same computed style, transitions and
// keyframes: the lines of a card following its color change, rows of a list changing together)
// share one (try_share()); an element whose animations change gets a body of its own first
// (own_body()). The style copy is most of a body (688 of its 848 bytes); transitions live in a
// separate array, 232 bytes each.
struct AnimBody {
  Style style;
  AnimState* st = nullptr;
  ElementAnim* owner = nullptr;  // its record while it was never shared (else AnimState::sharers has them)
  AnimBody* next_free = nullptr;
  const Style* base = nullptr;   // the computed style it animates: its elements' computed_style
  u32 refs = 0;                  // records using it
  u32 written = 0;   // channels whose values the animated style holds (ch_bit), else the computed ones
  u32 changed = 0;   // channels its last update changed (the elements sharing it mark themselves)
  u32 updated = 0;   // the AnimState::stamp of that update
  u32 counted = 0;   // anim_stats() counted it (AnimState::stats_mark)
  u64 next = 0;      // when a value changes next (0: never)
  u64 end = 0;       // when something ends next: a transition, a finite animation (0: never)
  u64 key = 0;       // its content hash while AnimState::listed has it (0: not listed)
  Array<AnimTransition> transitions;
  AnimKeyframes kf;
  ShadowAnim* sh = nullptr;
  ObjectPosition position;  // storage for the displayed position even when no image is painted
};
static_assert(__is_standard_layout(AnimBody), "body_of() casts Element::style back to its body");
static_assert(__builtin_offsetof(AnimBody, style) == 0, "the animated style comes first");

// An element with an animated style: its body's.
struct ElementAnim {
  AnimBody* body = nullptr;
  Element* el = nullptr;
  ElementAnim* next_free = nullptr;  // in its block's free list
  RecordBlock* block = nullptr;
  u32 slot = 0;            // index in AnimState::active
  bool offscreen = false;  // only infinite keyframes run, not visible: left alone (update())
  bool listener = false;   // an anim_on_idle listener waits for it (AnimState::listeners)
  u64 fresh = 0;           // time of the style change that last started transitions here
  u64 born = 0;            // Document::frame it was installed in (it has no paint data before that paint)
};

IW_INLINE AnimBody* body_of(const Element* el) {
  return el->computed_style() ? (AnimBody*)const_cast<Style*>(el->style) : nullptr;
}

// Records come in blocks: a burst of a thousand animated elements allocates 16 blocks, not a
// thousand records. A block whose records are all free goes back to the heap unless it is the only
// one with free records (the next hover takes a record from it).
constexpr u32 kRecordBlock = 64;
struct RecordBlock {
  RecordBlock *prev = nullptr, *next = nullptr;  // in AnimState::open_blocks while it has free records
  ElementAnim* free = nullptr;
  u32 used = 0;
  ElementAnim recs[kRecordBlock];
};

// An anim_on_idle listener, registered or queued.
struct IdleCall {
  Element* el;
  Fn<void()> fn;
};

}  // namespace anim_detail

struct AnimState {
  struct PartTransition {
    Element* el;
    u32 axis;
    V2 from, to;
    u64 start;
    f64 duration;
  };
  Array<PartTransition> parts;
  Array<anim_detail::ElementAnim*> active;           // records with an animated style installed
  anim_detail::RecordBlock* open_blocks = nullptr;   // blocks with free records
  anim_detail::AnimBody* free_bodies = nullptr;      // pooled bodies (their arrays keep their capacity)
  u32 blocks = 0, bodies = 0;                        // allocated
  u32 pooled_bodies = 0;                             // in the free list
  u64 pooled_bytes = 0;                              // the pooled bodies' array storage
  // Records whose body is or was shared (AnimBody::owner is null), and the bodies elements can
  // share, by content hash (try_share()).
  HashMap<const Element*, anim_detail::ElementAnim*> sharers;
  HashMap<u64, anim_detail::AnimBody*> listed;
  u32 stamp = 1;                             // counts ticks: a body shared by many updates once per tick
  u32 stats_mark = 0;                        // anim_stats() counts each body once
  u64 now = 0;                               // the time of the frame (anim_tick)
  u64 frame = 0;                             // Document::frame at the tick
  V2 viewport;                               // the document's, at the tick (offscreen checks)
  bool instant = false;                      // reduced motion: transitions and finite animations end at once
  u64 snap_frame = 0;                        // anim_skip_transitions: style changes up to this frame snap
  AnimStats stats;                           // started, ended, written, relaid this frame
  // anim_on_idle listeners waiting for their element (ElementAnim::listener), and the calls queued
  // for the next tick (their element's finite animations ended). Few: presence roots exiting.
  Array<anim_detail::IdleCall> listeners, idle;
  // Elements displayed again in this frame's style resolution: their descendants have nothing to
  // transition from either.
  HashMap<Element*, u8> shown;
  // Work lists of begin_shadows (a few layers: no allocation once warm).
  Array<anim_detail::AnimShadow> work_from, work_to;
  Array<Shadow> work_rev;
  u32 delivering = 0;  // anim_tick is running idle callbacks
  bool destroyed = false;  // anim_shutdown was called while delivering
};

namespace anim_detail {

ElementAnim* record_of(const Element* el) {
  AnimBody* b = body_of(el);
  if (!b) return nullptr;
  if (b->owner) return b->owner;
  ElementAnim* const* r = b->st->sharers.find(el);
  return r ? *r : nullptr;
}

// ---- Records and bodies

// Heap storage of a body besides the body itself.
u64 array_bytes(const AnimBody* b) {
  u64 n = (u64)b->transitions.cap * sizeof(AnimTransition);
  if (const ShadowAnim* s = b->sh)
    n += sizeof(ShadowAnim) + (u64)(s->from.cap + s->to.cap) * sizeof(AnimShadow) +
         (u64)(s->to_raw.cap + s->rev_raw.cap + s->out.cap) * sizeof(Shadow);
  return n;
}

// Bodies pooled for reuse (a hover starts a transition without a heap allocation, the lines of a
// hovered card share a body and need records only); beyond them they go back to the heap, so a
// burst (a list of followers) keeps little. Records: RecordBlock.
constexpr u32 kBodyKeep = 16;

void link_block(AnimState& st, RecordBlock* k) {
  k->prev = nullptr;
  k->next = st.open_blocks;
  if (k->next) k->next->prev = k;
  st.open_blocks = k;
}

void unlink_block(AnimState& st, RecordBlock* k) {
  if (k->prev) k->prev->next = k->next;
  else st.open_blocks = k->next;
  if (k->next) k->next->prev = k->prev;
  k->prev = k->next = nullptr;
}

ElementAnim* new_record(AnimState& st) {
  RecordBlock* k = st.open_blocks;
  if (!k) {
    k = heap_new<RecordBlock>();
    st.blocks++;
    for (u32 i = kRecordBlock; i--;) {
      k->recs[i].next_free = k->free;
      k->free = &k->recs[i];
    }
    link_block(st, k);
  }
  ElementAnim* r = k->free;
  k->free = r->next_free;
  if (++k->used == kRecordBlock) unlink_block(st, k);
  *r = ElementAnim{};
  r->block = k;
  return r;
}

void free_record(AnimState& st, ElementAnim* r) {
  RecordBlock* k = r->block;
  r->next_free = k->free;
  k->free = r;
  if (k->used-- == kRecordBlock) link_block(st, k);
  if (!k->used && (k->prev || k->next)) {  // not the only open block
    unlink_block(st, k);
    heap_delete(k);
    st.blocks--;
  }
}

AnimBody* new_body(AnimState& st) {
  AnimBody* b = st.free_bodies;
  if (b) {
    st.free_bodies = b->next_free;
    st.pooled_bodies--;
    st.pooled_bytes -= array_bytes(b);
  } else {
    b = heap_new<AnimBody>();
    st.bodies++;
  }
  b->st = &st;
  b->owner = nullptr;
  b->next_free = nullptr;
  b->base = nullptr;
  b->refs = 1;
  b->written = b->changed = b->updated = b->counted = 0;
  b->next = b->end = b->key = 0;
  b->transitions.clear();
  b->kf = AnimKeyframes{};
  return b;
}

void delete_body(AnimState& st, AnimBody* b) {
  if (b->sh) heap_delete(b->sh);
  heap_delete(b);
  st.bodies--;
}

// The body leaves the list of shareable ones (its content changes, or it goes).
void unlist(AnimState& st, AnimBody* b) {
  if (!b->key) return;
  AnimBody** l = st.listed.find(b->key);
  if (l && *l == b) st.listed.remove(b->key);
  b->key = 0;
}

// One record less uses the body: the last one pools or frees it.
void drop_body(AnimState& st, AnimBody* b) {
  if (--b->refs) return;
  unlist(st, b);
  b->transitions.clear();
  if (st.pooled_bodies >= kBodyKeep) {
    delete_body(st, b);
    return;
  }
  b->next_free = st.free_bodies;
  st.free_bodies = b;
  st.pooled_bodies++;
  st.pooled_bytes += array_bytes(b);
}

AnimTransition* find_transition(AnimBody* b, u32 c) {
  if (!b) return nullptr;
  for (AnimTransition& t : b->transitions)
    if (t.channel == c) return &t;
  return nullptr;
}
IW_INLINE AnimTransition* find_transition(ElementAnim* r, u32 c) { return find_transition(r ? r->body : nullptr, c); }

// Nothing the body animates reads its element (the element's box), so elements with identical
// bodies show identical values. Shadow transitions are not shared either (their lists are the
// body's).
bool shareable(const AnimBody* b) {
  for (const AnimTransition& t : b->transitions)
    if (t.channel == ChShadow) return false;
  const AnimKeyframes& k = b->kf;
  if (!k.on) return true;
  if (kf_height(k.a.name)) return false;  // the content's height
  const Transform& t = b->base->transform;
  return t.rotate == 0 && t.scale_x == t.scale_y;  // (else compose_transform reads the box)
}

bool same_keyframes(const AnimKeyframes& x, const AnimKeyframes& y) {
  const Animation &a = x.a, &b = y.a;
  return x.on == y.on && x.ended == y.ended && x.instant == y.instant && x.start == y.start && a.name == b.name &&
         a.fill == b.fill && a.iterations == b.iterations && a.duration_ms == b.duration_ms && a.delay_ms == b.delay_ms &&
         a.easing.x1 == b.easing.x1 && a.easing.y1 == b.easing.y1 && a.easing.x2 == b.easing.x2 &&
         a.easing.y2 == b.easing.y2 && a.opacity == b.opacity && a.scale == b.scale && a.rotate == b.rotate &&
         a.translate_x == b.translate_x && a.translate_y == b.translate_y && a.direction == b.direction;
}

// Compare the displayed position by value: an animated one points into its own body.
bool same_style(const AnimBody& a, const AnimBody& b) {
  constexpr usize g = __builtin_offsetof(Style, bg_position), rest = g + sizeof(Style::bg_position);
  const u8 *x = (const u8*)&a.style, *y = (const u8*)&b.style;
  if (memcmp(x, y, g) || memcmp(x + rest, y + rest, sizeof(Style) - rest)) return false;
  return channel_equal(a.style, b.style, ChBgPosition);
}

// Bodies with the same content show the same values from now on.
bool same_body(const AnimBody& a, const AnimBody& b) {
  u32 n = a.transitions.len;
  return a.base == b.base && a.written == b.written && a.next == b.next && n == b.transitions.len &&
         (!n || !memcmp(a.transitions.data, b.transitions.data, (usize)n * sizeof(AnimTransition))) &&
         same_keyframes(a.kf, b.kf) && same_style(a, b);
}

u64 body_hash(const AnimBody& b) {
  u64 h = hash_combine(hash_of(b.base), b.written);
  if (u32 n = b.transitions.len) h = hash_combine(h, hash_bytes(b.transitions.data, (usize)n * sizeof(AnimTransition)));
  if (b.kf.on) h = hash_combine(hash_combine(h, b.kf.start), (u64)b.kf.a.name);
  return h ? h : 1;
}

// r's body becomes its alone, as r's animations are about to change: a shared body is copied for
// it; its own body leaves the list of shareable ones.
AnimBody* own_body(AnimState& st, ElementAnim* r) {
  AnimBody* b = r->body;
  if (b->refs == 1) {
    unlist(st, b);
    return b;
  }
  AnimBody* c = new_body(st);
  memcpy((void*)&c->style, (const void*)&b->style, sizeof(Style));
  c->base = b->base;
  c->written = b->written;
  c->next = b->next;
  c->end = b->end;
  c->transitions.reserve(b->transitions.len);
  c->transitions.append(b->transitions.data, b->transitions.len);
  c->kf = b->kf;  // (shared bodies run no shadow transition)
  if (c->style.bg_position == &b->position) {
    c->position = b->position;
    c->style.bg_position = &c->position;
  }
  c->owner = r;
  b->refs--;
  st.sharers.remove(r->el);
  r->body = c;
  Element* el = r->el;
  el->style = &c->style;
  layout_style_updated(el);
  paint_style_updated(el);
  return c;
}

// The element's record, with a body of its own (own_body()); a new one's body starts as a copy of
// the element's style.
ElementAnim* install(AnimState& st, Element* el) {
  if (ElementAnim* r = record_of(el)) {
    own_body(st, r);
    return r;
  }
  ElementAnim* r = new_record(st);
  AnimBody* b = new_body(st);
  const Style* base = el->style;
  memcpy((void*)&b->style, (const void*)base, sizeof(Style));
  b->base = base;
  b->owner = r;
  r->body = b;
  r->el = el;
  r->born = st.frame;
  el->set_computed_style(base);  // the cascade's reference moves along
  el->style = &b->style;
  r->slot = st.active.len;
  st.active.push(r);
  // Layout and paint may know this address from an earlier body: what they derived goes.
  layout_style_updated(el);
  paint_style_updated(el);
  return r;
}

// A map that grew in a burst gives its storage back once most of it is empty.
template<typename K, typename V> void shrink_map(HashMap<K, V>& m) {
  if (m.cap <= 64 || m.len * 8 > m.cap) return;
  HashMap<K, V> small;
  if (m.len) {
    small.reserve(m.len);
    m.each([&](const K& k, V& v) { small.set(k, v); });
  }
  m = move(small);
}

// After r's animations changed: a body identical to a listed one gives way to it (r's element
// shares that body), else it is listed for the elements that change next.
void try_share(AnimState& st, ElementAnim* r) {
  AnimBody* b = r->body;
  if (b->refs != 1 || b->key || !shareable(b)) return;
  u64 key = body_hash(*b);
  bool added = false;
  AnimBody*& listed = st.listed.get_or_add(key, &added);
  if (added) {
    listed = b;
    b->key = key;
    return;
  }
  AnimBody* o = listed;
  if (!same_body(*o, *b)) return;  // (a hash collision: b stays unlisted)
  if (ElementAnim* first = o->owner) {
    st.sharers.set(first->el, first);
    o->owner = nullptr;
  }
  o->refs++;
  st.sharers.set(r->el, r);
  r->body = o;
  Element* el = r->el;
  el->style = &o->style;
  layout_style_updated(el);
  paint_style_updated(el);
  drop_body(st, b);
}

// Queued listeners of el are dropped (anim_on_idle replaced or removed them, el is destroyed).
void cancel_queued(AnimState& st, const Element* el) {
  for (IdleCall& c : st.idle)
    if (c.el == el) c.fn = nullptr;
}

// The registered listener of r's element leaves the registry: queued for the next tick (notify),
// or dropped.
void take_listener(AnimState& st, ElementAnim* r, bool notify) {
  if (!r->listener) return;
  r->listener = false;
  for (u32 i = 0; i < st.listeners.len; i++) {
    if (st.listeners[i].el != r->el) continue;
    if (notify) st.idle.push(st.listeners[i]);
    st.listeners.remove(i);
    return;
  }
}

// Puts the computed style back, lets the body go and pools or frees the record. notify: queue its
// anim_on_idle listener for the next tick and repaint the element; false: the element goes (its
// listener is dropped, nothing repaints).
void uninstall(AnimState& st, ElementAnim* r, bool notify) {
  Element* el = r->el;
  AnimBody* b = r->body;
  el->style = el->computed_style();
  el->set_computed_style(nullptr);
  if (notify && b->written)
    mark_dirty(el, (u16)(DirtyPaint | (b->written & (kLayoutChannels | ch_bit(ChShadow)) ? detail::kPaintInk : detail::kSamePaintInk) |
                         (b->written & kLayoutChannels ? DirtyLayout : 0) |
                         (b->written & ch_bit(ChTransform) ? detail::kPaintGeometry : 0)));
  if (b->written & kHitChannels) st.stats.moved++;
  paint_style_updated(el);
  ElementAnim* last = st.active.last();
  st.active[r->slot] = last;
  last->slot = r->slot;
  st.active.pop();
  take_listener(st, r, notify);
  if (!b->owner) st.sharers.remove(el);
  free_record(st, r);
  drop_body(st, b);
}

// A new transition slot in r's own body. Most elements animate one or two channels: the list
// starts with one (Array's growth would start at eight).
AnimTransition* add_transition(ElementAnim* r) {
  Array<AnimTransition>& a = r->body->transitions;
  if (a.len == a.cap) a.set_capacity(a.cap ? a.cap * 2 : 1);
  return &a.push(AnimTransition{});
}

void remove_transition(AnimState& st, ElementAnim* r, AnimTransition* t) {
  r->body->transitions.remove((u32)(t - r->body->transitions.data));
  st.stats.ended++;
}

// Finite things are still running: what presence waits for.
bool running(const AnimBody* b) {
  if (b->transitions.len) return true;
  const AnimKeyframes& k = b->kf;
  return k.on && !k.ended && k.a.iterations != 0;
}

// ---- Transitions

// The eased progress of a transition at now (0 during its delay).
f32 progress(const AnimTransition& t, u64 now) {
  if (now <= t.start) return 0;
  if (now >= t.end) return 1;
  return ease(bezier_of(t.easing), (f32)((f64)(now - t.start) / (f64)(t.end - t.start)));
}

void value_at(const AnimTransition& t, u64 now, AnimValue* out) {
  f32 e = progress(t, now);
  if (e == 0) *out = t.from;
  else if (e == 1 && now >= t.end) *out = t.to;
  else mix_value(t.channel, t.from, t.to, e, out);
}

// The shadow list of the body's shadow transition at progress e (browser form, unfiltered).
void shadows_at(const AnimBody* b, f32 e, Array<AnimShadow>* out) {
  out->clear();
  const ShadowAnim& s = *b->sh;
  for (u32 i = 0; i < s.from.len; i++) out->push(mix_shadow(s.from[i], s.to[i], e));
}

// Writes the body's shadow transition at progress e into its animated style.
bool write_shadows(AnimBody* b, f32 e) {
  ShadowAnim& sh = *b->sh;
  Array<Shadow>& out = sh.out;
  u32 old_n = out.len;
  bool changed = false;
  u32 n = 0;
  for (u32 i = 0; i < sh.from.len; i++) {
    AnimShadow v = mix_shadow(sh.from[i], sh.to[i], e);
    Color c = from_lab(v.color);
    if (c.a == 0) continue;  // transparent layers paint nothing
    Shadow s;
    s.x = v.x, s.y = v.y, s.blur = v.blur, s.spread = v.spread, s.color = c, s.inset = v.inset;
    if (n < old_n) {
      changed |= !same_shadow(out[n], s);
      out[n] = s;
    } else {
      out.push(s);
      changed = true;
    }
    n++;
  }
  if (n != old_n) changed = true;
  out.len = n;
  sh.list.layers = out.data;
  sh.list.count = (u16)n;
  const ShadowList* list = n ? &sh.list : nullptr;
  if (b->style.shadows != list) {
    b->style.shadows = list;
    changed = true;
  }
  return changed;
}

void copy_raw(const ShadowList* l, Array<Shadow>* out) {
  out->clear();
  if (l) out->append(l->layers, l->count);
}

// The current (displayed) value of a channel: the animated style's when it holds one, else the
// computed style's.
void displayed_value(const ElementAnim* r, const Style& computed, u32 c, AnimValue* v) {
  if (r && (r->body->written & ch_bit(c))) read_value(r->body->style, c, v);
  else read_value(computed, c, v);
}

// Starts or replaces a transition on channel c from `from` (displayed, its colors from_c) to the
// computed value of nw, CSS reversing included (prev: the transition it replaces).
void begin(AnimState& st, Element* el, u32 c, const AnimValue& from, const Color* from_c, const Style& old,
           const Style& nw, const AnimTransition* prev, f32 prev_e) {
  AnimValue to;
  read_value(nw, c, &to);
  f32 factor = 1;
  u64 rev = value_hash(from);
  if (prev && prev->rev_hash == value_hash(to)) {
    // Back to where the running transition came from: CSS shortens the reversal by how far it got.
    factor = clamp(fabsf(prev_e * prev->rev_factor + 1 - prev->rev_factor), 0.0f, 1.0f);
    rev = value_hash(prev->to);
  }
  f64 delay = finite_ms(nw.transition_delay_ms), dur = finite_nonneg_ms(nw.transition_ms) * factor;
  if (delay < 0) delay *= factor;
  ElementAnim* r = install(st, el);
  AnimTransition* t = find_transition(r, c);
  if (!t) t = add_transition(r);
  t->channel = (u8)c;
  t->follower = false;
  t->changed_at = st.now;
  t->easing = nw.transition_easing;
  t->rev_factor = factor;
  t->start = add_ns_clamped(st.now, ms_to_ns_clamped(delay));
  t->end = add_ns_clamped(st.now, ms_to_ns_clamped(delay + dur));
  if (t->end < t->start) t->end = t->start;
  t->from = from;
  t->to = to;
  t->rev_hash = rev;
  if (ch_bit(c) & kColorChannels) {
    const Color *n = channel_colors(nw, c), *o = channel_colors(old, c);
    for (u32 i = 0; i < color_count(c); i++) t->from_c[i] = from_c[i], t->to_c[i] = n[i], t->old_c[i] = o[i];
  }
  r->fresh = st.now;
  st.stats.started++;
}

// Starts or replaces the shadow transition. False when the lists do not interpolate.
bool begin_shadows(AnimState& st, Element* el, ElementAnim* r, const Style& old, const Style& nw, AnimTransition* prev) {
  Array<AnimShadow>& from = st.work_from;
  Array<AnimShadow>& to = st.work_to;
  Array<Shadow>& rev = st.work_rev;
  f32 prev_e = 0;
  if (prev) {
    prev_e = progress(*prev, st.now);
    shadows_at(r->body, prev_e, &from);
  } else {
    browser_shadows(old.shadows, &from);
  }
  browser_shadows(nw.shadows, &to);
  if (!pair_shadows(from, to)) return false;
  f32 factor = 1;
  bool reversing = prev && same_shadows(r->body->sh->rev_raw.data, r->body->sh->rev_raw.len, nw.shadows);
  if (reversing) factor = clamp(fabsf(prev_e * prev->rev_factor + 1 - prev->rev_factor), 0.0f, 1.0f);
  // The reversing-adjusted start: the old computed list, the running transition's target when
  // reversing, else what shows now.
  rev.clear();
  if (reversing) rev.append(r->body->sh->to_raw.data, r->body->sh->to_raw.len);
  else if (prev) rev.append(r->body->sh->out.data, r->body->sh->out.len);
  else copy_raw(old.shadows, &rev);
  r = install(st, el);
  AnimBody* b = r->body;
  if (!b->sh) b->sh = heap_new<ShadowAnim>();
  ShadowAnim& sh = *b->sh;
  AnimTransition* t = find_transition(r, ChShadow);
  if (!t) t = add_transition(r);
  f64 delay = finite_ms(nw.transition_delay_ms), dur = finite_nonneg_ms(nw.transition_ms) * factor;
  if (delay < 0) delay *= factor;
  t->channel = ChShadow;
  t->follower = false;
  t->changed_at = st.now;
  t->easing = nw.transition_easing;
  t->rev_factor = factor;
  t->start = add_ns_clamped(st.now, ms_to_ns_clamped(delay));
  t->end = add_ns_clamped(st.now, ms_to_ns_clamped(delay + dur));
  if (t->end < t->start) t->end = t->start;
  sh.from.clear();
  sh.from.append(from.data, from.len);
  sh.to.clear();
  sh.to.append(to.data, to.len);
  copy_raw(nw.shadows, &sh.to_raw);
  sh.rev_raw.clear();
  sh.rev_raw.append(rev.data, rev.len);
  r->fresh = st.now;
  st.stats.started++;
  return true;
}

// The value an element shows now is the new computed one: CSS cancels instead of transitioning.
bool shows(u32 c, const AnimValue& cur, const Style& nw) {
  if (ch_bit(c) & kColorChannels) {
    const Color* n = channel_colors(nw, c);
    for (u32 i = 0; i < color_count(c); i++)
      if (from_lab(cur.lab[i]) != n[i]) return false;
    return true;
  }
  AnimValue v;
  read_value(nw, c, &v);
  return same_value(cur, v);
}

// A color channel of el changed like a transition of its parent's or of its own color: it follows
// that transition (CSS computes inherited and currentColor values from the animated color). A
// changed element (old: its previous style) follows the transitions its parent or own color started
// in the same change; an element without a previous style (created, or displayed again: old null)
// takes the value its parent's running transition shows now, and follows it to its end.
bool follow(AnimState& st, Element* el, u32 c, const Style* old, const Style& nw) {
  ElementAnim* own = record_of(el);
  ElementAnim* parent = el->parent ? record_of(el->parent) : nullptr;
  const AnimTransition* sources[3] = {};
  if (c != ChColor) sources[0] = find_transition(own, ChColor);  // currentColor
  if (kInheritedColors & ch_bit(c)) sources[1] = find_transition(parent, c);  // inherited
  if (c != ChColor) sources[2] = find_transition(parent, ChColor);  // inherited currentColor
  const Color *ov = old ? channel_colors(*old, c) : nullptr, *nv = channel_colors(nw, c);
  u32 n = color_count(c);
  for (const AnimTransition* s : sources) {
    if (!s || s->channel == ChShadow || (old && s->changed_at != st.now)) continue;
    // The components that took the source's change (new elements: those at its target).
    u32 took = 0;
    for (u32 i = 0; i < n; i++) {
      if (old ? ov[i] == nv[i] : nv[i] != s->to_c[0]) continue;
      if (old && !(ov[i] == s->old_c[0] && nv[i] == s->to_c[0])) {
        took = 0;
        break;
      }
      took |= 1u << i;
    }
    if (!took) continue;
    AnimTransition f = *s;
    f.channel = (u8)c;
    f.follower = true;
    f.rev_hash = 0;  // (followers follow again rather than reverse on their own)
    for (u32 i = 0; i < n; i++) {
      if (!(took & (1u << i))) {
        f.from.lab[i] = f.to.lab[i] = to_lab(nv[i]);
        f.from_c[i] = f.to_c[i] = nv[i];
      } else {
        f.from.lab[i] = s->from.lab[0], f.to.lab[i] = s->to.lab[0];
        f.from_c[i] = s->from_c[0], f.to_c[i] = s->to_c[0];
      }
      f.old_c[i] = old ? ov[i] : s->old_c[0];
    }
    ElementAnim* r = install(st, el);
    *add_transition(r) = f;
    r->fresh = st.now;
    st.stats.started++;
    return true;
  }
  return false;
}

// ---- Keyframe animations

void start_keyframes(AnimState& st, Element* el, const Style& s) {
  AnimKeyframes& k = install(st, el)->body->kf;
  k = AnimKeyframes{};
  k.a = s.animation;
  k.start = st.now;
  k.on = true;
  k.instant = st.instant && s.animation.iterations != 0;
  st.stats.started++;
}

// (r's own body: the caller made it so.)
void stop_keyframes(AnimState& st, ElementAnim* r) {
  if (!r || !r->body->kf.on) return;
  r->body->kf.on = false;
  if (!r->body->kf.ended) st.stats.ended++;
}

// ---- One element's values at now

// Whether the element showed on screen in the last paint: its painted area meets the viewport. An
// element without paint data was skipped by that paint (it is inside a display: none or sr-only
// subtree) unless `unpainted` says that paint is still to come (its record was made in this frame,
// before the frame's paint). Inside a subtree paint left out of date off screen (paint_stale), its
// painted area is an old one: off screen until a paint walks it.
IW_INLINE bool on_screen(const Element* el, V2 viewport, bool unpainted) {
  if (!el->paint_cache) return unpainted;
  if (viewport.x <= 0 || viewport.y <= 0) return true;
  return overlaps(el->painted, Rect{0, 0, viewport.x, viewport.y}) && !paint_stale(el);
}

// Only infinite keyframes run on the body: nothing ends, so nothing waits for it.
IW_INLINE bool infinite_only(const AnimBody* b) {
  return !b->transitions.len && b->kf.on && b->kf.a.iterations == 0;
}

// Whether what runs on r can show: its element is on screen (on_screen()), not visibility hidden,
// and neither an ancestor nor the element itself is fully transparent (the element's own opacity
// counts unless its body animates it: a fade in from 0 shows). An ancestor that animates its
// opacity counts with the value of its last update. A walk up the ancestors, only for elements on
// screen: a few loads per level, per animated element.
IW_INLINE bool shows_element(const Element* el, V2 viewport, bool unpainted, bool animates_opacity) {
  if (!on_screen(el, viewport, unpainted)) return false;
  const Style* s = el->style;
  if (s->visibility != Visibility::Visible) return false;
  if (s->opacity <= 0 && !animates_opacity) return false;
  for (const Element* p = el->parent; p; p = p->parent)
    if (p->style && p->style->opacity <= 0) return false;
  return true;
}

IW_INLINE bool shows(const ElementAnim* r, V2 viewport, bool unpainted) {
  return shows_element(r->el, viewport, unpainted, r->body->written & ch_bit(ChOpacity));
}

// Writes the values of everything running on the body at now into its animated style and puts the
// computed values back where nothing runs anymore; what changed goes to AnimBody::changed (its
// elements mark themselves), when a value changes next to AnimBody::next. el: an element of the
// body (shared bodies read nothing of it: shareable()).
void update_body(AnimState& st, AnimBody* b, Element* el, u64 now) {
  IW_ASSERT(b->base == el->computed_style());
  const Style& base = *b->base;
  Style& s = b->style;
  u32 written = 0, changed = 0;
  u64 next = 0, end = 0;
  auto wake = [&](u64 t) {
    if (!next || t < next) next = t;
  };
  auto ends = [&](u64 t) {
    if (!end || t < end) end = t;
  };
  auto move_background = [&](Length x, Length y) {
    if (s.bg_x() != x || s.bg_y() != y) {
      b->position = {x, y};
      s.bg_position = &b->position;
      changed |= kBgPosition;
    }
  };
  for (u32 i = 0; i < b->transitions.len;) {
    AnimTransition& t = b->transitions[i];
    if (now >= t.end) {  // done: the computed value shows again (restored below)
      b->transitions.remove(i);
      unlist(st, b);  // (its content changed)
      st.stats.ended++;
      continue;
    }
    u32 c = t.channel;
    bool waiting = now < t.start;
    wake(waiting ? t.start : now);
    ends(t.end);
    if (c == ChShadow) {
      if (write_shadows(b, waiting ? 0 : progress(t, now))) changed |= ch_bit(c);
    } else {
      AnimValue v;
      value_at(t, now, &v);
      if (c == ChBgPosition)
        move_background({v.f[0], v.f[1], LenKind::Fixed}, {v.f[2], v.f[3], LenKind::Fixed});
      else if (write_value(s, c, v, waiting ? t.from_c : nullptr)) changed |= ch_bit(c);
    }
    written |= ch_bit(c);
    i++;
  }
  AnimKeyframes& k = b->kf;
  if (k.on) {
    f32 p;
    u64 kf_next;
    KfPhase phase = kf_phase(k, now, base.opacity, written, &p, &kf_next);
    const Animation& a = k.a;
    bool fill_back = a.fill == AnimationFill::Backwards || a.fill == AnimationFill::Both;
    bool fill_fwd = a.fill == AnimationFill::Forwards || a.fill == AnimationFill::Both;
    bool applies = phase == KfPhase::Active || (phase == KfPhase::Before && fill_back) || (phase == KfPhase::After && fill_fwd);
    if (phase == KfPhase::After && !k.ended) {
      k.ended = true;
      unlist(st, b);
      st.stats.ended++;
    }
    if (phase == KfPhase::After && !fill_fwd) k.on = false;
    if (kf_next) wake(kf_next);
    if (phase != KfPhase::After && a.iterations) {
      f64 dur = finite_nonneg_ms(a.duration_ms);
      f64 delay = finite_ms(a.delay_ms);
      ends(k.instant ? now : add_ns_clamped(k.start, ms_to_ns_clamped(delay + a.iterations * dur, true)));
    }
    if (applies) {
      KfOut o;
      kf_values(k, p, base.opacity, kf_height(a.name) ? anim_content_height(el) : 0, &o);
      if (o.opacity && !(written & ch_bit(ChOpacity))) {
        AnimValue v{};
        v.f[0] = o.o;
        if (write_value(s, ChOpacity, v, nullptr)) changed |= ch_bit(ChOpacity);
        written |= ch_bit(ChOpacity);
      }
      if (o.transform && !(written & ch_bit(ChTransform))) {
        Transform t = compose_transform(base.transform, o, el->rect.w(), el->rect.h());
        AnimValue v{};
        v.tf = {t.translate_x.px, t.translate_x.pct, t.translate_y.px, t.translate_y.pct, t.scale_x, t.scale_y,
                t.rotate, t.skew_x, t.skew_y};
        if (write_value(s, ChTransform, v, nullptr)) changed |= ch_bit(ChTransform);
        written |= ch_bit(ChTransform);
      }
      if (o.height && !(written & ch_bit(ChHeight))) {
        // Only the height animates (min-height and max-height keep the computed values).
        bool ch = assign(s.layout.height, len_px(max(o.h, 0.0f)));
        ch |= assign(s.layout.min_height, base.layout.min_height);
        ch |= assign(s.layout.max_height, base.layout.max_height);
        if (ch) changed |= ch_bit(ChHeight);
        written |= ch_bit(ChHeight);
      }
      if (o.bg_position && base.gradient && !(written & kBgPosition)) {
        move_background(o.bg_x, base.bg_y());
        written |= kBgPosition;
      }
    }
  }
  for (u32 c = 0; c < ChCount; c++)
    if ((b->written & ~written & ch_bit(c)) && restore_channel(s, base, c)) changed |= ch_bit(c);
  b->written = written;
  b->next = next;
  b->end = end;
  b->changed = changed;
  b->updated = st.stamp;
}

// The values of r's body at now (updated once per tick for all of its elements), r's element
// marked dirty where they changed, ends reported. Returns false when nothing runs or fills
// anymore (the record can go). An infinite animation of an element off screen (scrolled away,
// clipped out, never painted) is left as it is: no values, no dirty bits, no frames, until a paint
// shows the element again (its time keeps running).
bool update(AnimState& st, ElementAnim* r, u64 now) {
  AnimBody* b = r->body;
  Element* el = r->el;
  r->offscreen = infinite_only(b) && !shows(r, st.viewport, r->born == st.frame);
  if (r->offscreen) {
    take_listener(st, r, true);  // its transitions just ended
    return true;
  }
  if (b->updated != st.stamp) update_body(st, b, el, now);
  if (u32 changed = b->changed) {
    st.stats.written++;
    u16 dirt = (u16)(DirtyPaint | (changed & (kLayoutChannels | ch_bit(ChShadow)) ? detail::kPaintInk : detail::kSamePaintInk));
    if (changed & ch_bit(ChTransform)) dirt |= detail::kPaintGeometry;
    if (changed & kHitChannels) st.stats.moved++;
    if (changed & kLayoutChannels) {
      st.stats.relaid++;
      layout_style_updated(el);
      dirt |= DirtyLayout;
    }
    mark_dirty(el, dirt);
  }
  if (r->listener && !running(b)) take_listener(st, r, true);
  return b->transitions.len || b->kf.on;
}

// Values at now after r's body changed outside the tick: the record goes when nothing runs
// anymore.
void refresh(AnimState& st, ElementAnim* r) {
  r->body->updated = 0;  // (its content changed: the values of this tick are stale)
  if (!update(st, r, st.now)) uninstall(st, r, true);
}

// The animated style starts again from the element's computed style (the values at now follow:
// refresh()). r's own body.
void rebase(ElementAnim* r) {
  AnimBody* b = r->body;
  Element* el = r->el;
  memcpy((void*)&b->style, (const void*)el->computed_style(), sizeof(Style));
  b->base = el->computed_style();
  b->written = 0;  // (everything equals the new computed style now)
  layout_style_updated(el);
  paint_style_updated(el);
}

// ---- Subtrees shown and hidden

// display: none cancels everything running in the subtree.
void cancel_subtree(AnimState& st, Element* el) {
  for (u32 i = 0; i < st.active.len;) {
    ElementAnim* r = st.active[i];
    bool inside = false;
    for (const Element* e = r->el; e && !inside; e = e->parent) inside = e == el;
    if (!inside) {
      i++;
      continue;
    }
    // (Counted, not stopped: the body may go on for elements outside the subtree.)
    const AnimBody* b = r->body;
    st.stats.ended += b->transitions.len + (b->kf.on && !b->kf.ended ? 1 : 0);
    uninstall(st, r, true);
  }
}

// Shown again: the animations of the subtree start over (CSS restarts them with the boxes). Its
// elements whose styles change in the same resolution are reported after this and start over
// from their new styles (shown_now()).
void restart_subtree(AnimState& st, Element* el) {
  st.shown.get_or_add(el);
  for (Element* e = el; e;) {
    const Style* s = computed_style(e);
    bool shown = s && s->layout.display != Display::None;
    if (shown && s->animation.name != AnimationName::None) {
      ElementAnim* r = record_of(e);
      if (!r || !r->body->kf.on) {
        start_keyframes(st, e, *s);
        refresh(st, record_of(e));
        if ((r = record_of(e)) != nullptr) try_share(st, r);  // (a list's spinners shown together)
      }
    }
    if (shown && e->first) {
      e = e->first;
      continue;
    }
    while (e && e != el && !e->next) e = e->parent;
    if (!e || e == el) break;
    e = e->next;
  }
}

bool hidden_above(const Element* el) {
  for (const Element* p = el->parent; p; p = p->parent) {
    const Style* s = computed_style(p);
    if (s && s->layout.display == Display::None) return true;
  }
  return false;
}

// The element or an ancestor was displayed again in this frame's style resolution: O(depth).
bool shown_now(const AnimState& st, Element* el) {
#ifdef IW_TEST_SHOWN_MAP
  IW_TEST_SHOWN_MAP(&st.shown);
#endif
  for (Element* e = el; e; e = e->parent) {
    if (st.shown.contains(e)) return true;
  }
  return false;
}

// Children's boxes below the content top: the largest bottom edge (contents elements pass their
// children through; their rects sit at the parent's origin).
void content_extent(const Element* el, f32 dy, bool margins, f32 basis, f32* end) {
  for (const Element* c = el->first; c; c = c->next) {
    const Style* cs = c->style;
    if (!cs) continue;
    const LayoutStyle& l = cs->layout;
    if (l.display == Display::None || l.position == Position::Absolute || l.position == Position::Fixed) continue;
    if (l.display == Display::Contents) {
      content_extent(c, dy + c->rect.y0, margins, basis, end);
      continue;
    }
    f32 mb = margins && l.margin[SideBottom].kind == LenKind::Fixed ? max(0.0f, resolve(l.margin[SideBottom], basis)) : 0;
    *end = max(*end, dy + c->rect.y1 + mb);
  }
}

}  // namespace anim_detail

// ---------------------------------------------------------------------------------------------
// Public API

void anim_scrollbar_target(Document* doc, Element* el, u32 axis, u8 target, f32 duration_ms, bool same_endpoint) {
  auto& pc = *static_cast<ScrollbarPainted*>(el->paint_cache->scrolled);
  pc.part_target[axis] = target;
  AnimState* st = doc->anim_state;
  V2 to = {(f32)(target == ScrollbarHovered), (f32)(target == ScrollbarActive)};
  if (st) {
    doc->anim_deadline_valid = false;
    bool running = false;
    for (u32 i = 0; i < st->parts.len; ++i) {
      if (st->parts[i].el != el || st->parts[i].axis != axis) continue;
      running = true;
      st->parts.remove_swap(i);
      break;
    }
    if ((!same_endpoint || running) && isfinite(duration_ms) && duration_ms > 0 && !st->instant &&
        !(pc.part_weights[axis] == to)) {
      f64 dur_ns = (f64)anim_detail::ms_to_ns_clamped(duration_ms);
      if (dur_ns > 0) {
        st->parts.push({el, axis, pc.part_weights[axis], to, st->now, dur_ns});
        return;
      }
    }
  }
  pc.part_weights[axis] = to;
}

void anim_scrollbar_prune(Document* doc) {
  AnimState* st = doc->anim_state;
  if (!st) return;
  for (u32 i = st->parts.len; i-- > 0;) {
    const auto& t = st->parts[i];
    auto* scroll = t.el->paint_cache ? t.el->paint_cache->scrolled : nullptr;
    if (scroll && scroll->has_parts) {
      if (t.el->style && (scrollbar_axes(t.el) & (1u << t.axis))) continue;
      static_cast<ScrollbarPainted*>(scroll)->part_weights[t.axis] = t.to;
    }
    st->parts.remove_swap(i);
    doc->anim_deadline_valid = false;
  }
}

void anim_tick(Document* doc, u64 now, bool reduced_motion) {
  using namespace anim_detail;
  AnimState* st = doc->anim_state;
  if (!st) st = doc->anim_state = heap_new<AnimState>();
  st->now = now;
  doc->anim_deadline_valid = false;
  st->frame = doc->frame;
  st->viewport = doc->viewport;
  st->instant = reduced_motion;
  st->stats = AnimStats{};
  for (u32 i = 0; i < st->parts.len;) {
    const auto& t = st->parts[i];
    if (!t.el->paint_cache || !t.el->paint_cache->scrolled || !t.el->paint_cache->scrolled->has_parts) {
      st->parts.remove_swap(i);
      continue;
    }
    bool visible = on_screen(t.el, st->viewport, false) && t.el->style && t.el->style->scrollbar &&
                   t.el->style->visibility == Visibility::Visible && (scrollbar_axes(t.el) & (1u << t.axis));
    for (Element* p = t.el; visible && p; p = p->parent)
      visible = p->style && p->style->layout.display != Display::None && p->style->opacity > 0;
    f32 x = visible && !reduced_motion ? (f32)((now - min(now, t.start)) / t.duration) : 1;
    f32 w = ease(bezier_of(Easing{}), x);
    static_cast<ScrollbarPainted*>(t.el->paint_cache->scrolled)->part_weights[t.axis] =
        x >= 1 ? t.to : lerp(t.from, t.to, w);
    mark_dirty(t.el, DirtyPaint);
    if (x >= 1) st->parts.remove_swap(i);
    else ++i;
  }
  if (++st->stamp == 0) st->stamp = 1;  // (0: a body never updated)
  if (st->shown.len) st->shown.clear();
  for (u32 i = 0; i < st->active.len;) {
    ElementAnim* r = st->active[i];
    if (update(*st, r, now)) {
      i++;
      continue;
    }
    uninstall(*st, r, true);  // the last record moved to i
  }
  // After a burst the maps of shared bodies give their storage back.
  shrink_map(st->sharers);
  shrink_map(st->listed);
  // Listeners may set state, start animations, register or cancel listeners (anim_on_idle nulls a
  // queued call), or destroy the runtime (anim_shutdown defers freeing st until delivery exits).
  if (st->idle.len) {
    st->delivering++;
    for (u32 i = 0; !st->destroyed && i < st->idle.len; i++) {
      Fn<void()> fn = st->idle[i].fn;
      st->idle[i].fn = nullptr;
      if (fn) fn();
    }
    bool outer = --st->delivering == 0;
    if (st->destroyed) {
      if (outer) heap_delete(st);
      return;
    }
    if (outer) st->idle.clear();
  }
}

void anim_style_changed(Document* doc, Element* el, const Style* old) {
  using namespace anim_detail;
  AnimState* stp = doc->anim_state;
  if (!stp) return;  // no anim_tick: nothing animates (styles resolved outside the runtime)
  doc->anim_deadline_valid = false;
  AnimState& st = *stp;
  const Style& nw = *computed_style(el);
  ElementAnim* r = record_of(el);
  // A new element has nothing to transition from, nor has one whose subtree was displayed again in
  // this resolution: its animation (re)starts, and the colors it inherits from a parent whose color
  // transitions follow that transition from where it is (CSS inherits the animated values).
  if (!old || (st.shown.len && shown_now(st, el))) {
    if (r) {  // restart_subtree started it from its previous style
      AnimBody* b = own_body(st, r);
      st.stats.ended += b->transitions.len;
      b->transitions.clear();
      stop_keyframes(st, r);
    }
    ElementAnim* pr = el->parent ? record_of(el->parent) : nullptr;
    bool keyframes = nw.animation.name != AnimationName::None, follows = pr && pr->body->transitions.len;
    // Whether it shows walks the ancestors (O(depth)): only when something would start (every
    // element of a new tree comes through here).
    bool displayed = (keyframes || follows) && nw.layout.display != Display::None && !hidden_above(el);
    if (displayed && keyframes) start_keyframes(st, el, nw);
    if (displayed && follows)
      for (u32 c = 0; c < ChCount; c++)
        if (ch_bit(c) & kColorChannels) follow(st, el, c, nullptr, nw);
    if ((r = record_of(el)) != nullptr) {
      rebase(r);
      refresh(st, r);
      if ((r = record_of(el)) != nullptr) try_share(st, r);  // (the new lines of a hovered card)
    }
    return;
  }
  bool shown = nw.layout.display != Display::None, was_shown = old->layout.display != Display::None;
  if (!shown) {
    if (was_shown) cancel_subtree(st, el);
    return;
  }
  if (!was_shown) {
    // Inside a display: none subtree nothing starts: showing that subtree restarts this one too.
    if (!hidden_above(el)) restart_subtree(st, el);
    return;
  }
  bool kf_old = old->animation.name != AnimationName::None, kf_new = nw.animation.name != AnimationName::None;
  bool kf_starts = kf_new && (!kf_old || old->animation.name != nw.animation.name);
  u32 listed = nw.transition_props;
  ElementAnim* pr = el->parent ? record_of(el->parent) : nullptr;
  bool parent_fresh = pr && pr->fresh == st.now;
  if (!r && !listed && !kf_old && !kf_new && !parent_fresh) return;
  // Transitions (CSS Transitions 1, "Starting of transitions"). anim_skip_transitions: the
  // frame's changes snap, and what runs on a changed value stops.
  bool timed = !st.instant && !(el->dirty & DirtySnapTransitions) && doc->frame > st.snap_frame &&
               finite_nonneg_ms(nw.transition_ms) + finite_ms(nw.transition_delay_ms) > 0;
  // Nothing runs on el and nothing starts: a theme switch (snapped) costs the elements that list
  // transitions no walk over the channels.
  if (!r && !timed && !parent_fresh && !kf_starts) return;
  if (!r && hidden_above(el)) return;  // in a display: none subtree nothing runs
  if (r) own_body(st, r);  // what follows changes it

  for (u32 c = 0; c < ChCount; c++) {
    if (!r) r = record_of(el);  // (begin() and follow() install it)
    AnimTransition* t = find_transition(r, c);
    bool same = channel_equal(*old, nw, c);
    if (same && !t) continue;
    if (t && t->follower) {
      if (same) continue;  // still following
      remove_transition(st, r, t);
      t = nullptr;
    }
    bool on = timed && (listed & kChannelProps[c]);
    if (t) {
      if (!on) {  // not listed anymore: cancelled, the new value shows
        remove_transition(st, r, t);
        continue;
      }
      if (c == ChShadow) {
        const ShadowAnim& sh = *r->body->sh;
        if (same_shadows(sh.to_raw.data, sh.to_raw.len, nw.shadows)) continue;  // the same target
        if (same_shadows(sh.out.data, sh.out.len, nw.shadows) || !begin_shadows(st, el, r, *old, nw, t))
          remove_transition(st, r, t);
        continue;
      }
      AnimValue target;
      read_value(nw, c, &target);
      if (same_value(t->to, target)) continue;  // the same target: it keeps running
      AnimValue cur{};
      value_at(*t, st.now, &cur);
      if (shows(c, cur, nw)) {
        remove_transition(st, r, t);
        continue;
      }
      Color cur_c[4] = {};
      if (ch_bit(c) & kColorChannels)
        for (u32 i = 0; i < color_count(c); i++) cur_c[i] = from_lab(cur.lab[i]);
      AnimTransition prev = *t;
      begin(st, el, c, cur, cur_c, *old, nw, &prev, progress(prev, st.now));
      continue;
    }
    // Nothing runs on the channel, and its value changed.
    if (on) {
      if (c == ChShadow) {
        if (begin_shadows(st, el, r, *old, nw, nullptr)) continue;
      } else {
        AnimValue from, to;
        displayed_value(r, *old, c, &from);
        read_value(nw, c, &to);
        if (interpolable(c, from, to)) {
          Color from_c[4] = {};
          if (ch_bit(c) & kColorChannels) {
            const Color* src = r && (r->body->written & ch_bit(c)) ? channel_colors(r->body->style, c) : channel_colors(*old, c);
            for (u32 i = 0; i < color_count(c); i++) from_c[i] = src[i];
          }
          begin(st, el, c, from, from_c, *old, nw, nullptr, 0);
          continue;
        }
      }
    }
    if (ch_bit(c) & kColorChannels) follow(st, el, c, old, nw);
  }

  // The keyframe animation: a new name starts it, none cancels it, the same name keeps it running
  // with the new parameters.
  r = record_of(el);
  if (kf_starts) {
    stop_keyframes(st, r);
    start_keyframes(st, el, nw);
  } else if (!kf_new) {
    stop_keyframes(st, r);
  } else if (r && r->body->kf.on) {
    r->body->kf.a = nw.animation;
  }

  // The animated style starts again from the new computed style, with the values at now; a body
  // that ends up like another's is shared (the rows of a list changing together).
  r = record_of(el);
  if (!r) return;
  rebase(r);
  refresh(st, r);
  if ((r = record_of(el)) != nullptr) try_share(st, r);
}

bool scroll_detail::motion_shows(const Document* doc, const Element* el) {
#ifdef IW_TEST_MOTION_VISIBILITY
  IW_TEST_MOTION_VISIBILITY();
#endif
  return el->style && anim_detail::shows_element(el, doc->viewport, false, false);
}

u64 anim_next_change(const Document* doc) {
  using namespace anim_detail;
  u64 next = 0;
  if (const Element* el = scroll_detail::motion_target(doc, &next); el && (next == 1 || scroll_detail::motion_shows(doc, el)))
    return 1;  // visible: pace at display cadence; otherwise keep only its settlement deadline
  const AnimState* st = doc->anim_state;
  if (!st) return next;
#ifdef IW_TEST_ANIM_DEADLINE_WALK
  IW_TEST_ANIM_DEADLINE_WALK();
#endif
  if (st->parts.len) return max(st->now, (u64)1);
  for (const IdleCall& c : st->idle)
    if (c.fn) return st->now;  // listeners queued outside a tick hear in the next one
  for (const ElementAnim* r : st->active) {
    u64 t = r->body->next;
    if (!shows(r, doc->viewport, false)) {
      // Elements that do not show (the last paint put them off screen or never painted them, or
      // they are invisible or fully transparent) ask for no frames in between: infinite
      // animations none at all, the others one when something ends (presence and anim_on_idle
      // hear in time). One shown again moves on from where its time is in the next frame.
      if (infinite_only(r->body)) continue;
      t = r->body->end;
    } else if (r->offscreen) {
      t = st->now;
    }
    if (t && (!next || t < next)) next = t;
  }
  return next;
}

void anim_finish(Document* doc, Element* el) {
  using namespace anim_detail;
  AnimState* st = doc->anim_state;
  ElementAnim* r = record_of(el);
  if (!st || !r) return;
  doc->anim_deadline_valid = false;
  AnimBody* b = own_body(*st, r);
  st->stats.ended += b->transitions.len;
  b->transitions.clear();  // update() puts the computed values back
  if (b->kf.on && b->kf.a.iterations != 0) b->kf.instant = true;  // kf_phase(): at its end
  refresh(*st, r);
}

void anim_skip_transitions(Document* doc) {
  AnimState* st = doc->anim_state;
  if (!st) st = doc->anim_state = heap_new<AnimState>();
  st->snap_frame = doc->frame + 1;
  doc->anim_deadline_valid = false;
}

void anim_release(Document* doc, Element* el) {
  using namespace anim_detail;
  AnimState* st = doc->anim_state;
  if (!st) return;
  cancel_queued(*st, el);  // the element goes: its listener is never called
  for (u32 i = st->parts.len; i-- > 0;)
    if (st->parts[i].el == el) st->parts.remove_swap(i);
  doc->anim_deadline_valid = false;
  if (ElementAnim* r = record_of(el)) uninstall(*st, r, false);  // (no repaint: the element goes)
}

void anim_shutdown(Document* doc) {
  using namespace anim_detail;
  AnimState* st = doc->anim_state;
  if (!st) return;
  doc->anim_state = nullptr;
  doc->anim_deadline_valid = false;
  while (st->active.len) uninstall(*st, st->active.last(), false);
  while (RecordBlock* k = st->open_blocks) {  // (all of them: their records are free)
    unlink_block(*st, k);
    heap_delete(k);
  }
  while (AnimBody* b = st->free_bodies) {
    st->free_bodies = b->next_free;
    delete_body(*st, b);
  }
  st->parts.clear();
  st->listeners.clear();
  st->idle.clear();
  if (st->delivering) st->destroyed = true;
  else heap_delete(st);
}

u32 anim_moved(const Document* doc) { return doc->anim_state ? doc->anim_state->stats.moved : 0; }

AnimStats anim_stats(const Document* doc) {
  using namespace anim_detail;
  AnimState* st = doc->anim_state;
  AnimStats s;
  if (!st) return s;
  s = st->stats;
  s.elements = st->active.len;
  s.transitions = s.animations = s.offscreen = 0;
  s.bytes = sizeof(AnimState) + (u64)st->parts.cap * sizeof(AnimState::PartTransition) + (u64)st->active.cap * sizeof(ElementAnim*) +
            (u64)(st->idle.cap + st->listeners.cap) * sizeof(IdleCall) +
            (u64)st->shown.cap * (sizeof(u32) + sizeof(Element*) + sizeof(u8)) +
            (u64)(st->work_from.cap + st->work_to.cap) * sizeof(AnimShadow) + (u64)st->work_rev.cap * sizeof(Shadow) +
            (u64)st->sharers.cap * (sizeof(u32) + sizeof(Element*) + sizeof(ElementAnim*)) +
            (u64)st->listed.cap * (sizeof(u32) + sizeof(u64) + sizeof(AnimBody*)) + (u64)st->blocks * sizeof(RecordBlock) +
            (u64)st->bodies * sizeof(AnimBody) + st->pooled_bytes;
  // Each element's transitions and animation count, each body's storage once.
  u32 mark = ++st->stats_mark;
  for (const ElementAnim* r : st->active) {
    AnimBody* b = r->body;
    s.transitions += b->transitions.len;
    s.animations += b->kf.on;
    s.offscreen += infinite_only(b) && !shows(r, doc->viewport, false);
    if (b->counted == mark) continue;
    b->counted = mark;
    s.bodies++;
    s.bytes += array_bytes(b);
  }
  return s;
}

bool anim_running(const Element* el) {
  const anim_detail::AnimBody* b = anim_detail::body_of(el);
  return b && anim_detail::running(b);
}

bool anim_on_idle(Document* doc, Element* el, Fn<void()> fn) {
  using namespace anim_detail;
  AnimState* st = doc->anim_state;
  if (!st) return false;
  // The previous listener goes, registered or queued.
  doc->anim_deadline_valid = false;
  cancel_queued(*st, el);
  ElementAnim* r = record_of(el);
  if (r) take_listener(*st, r, false);
  if (!r || !fn || !running(r->body)) return false;
  st->listeners.push({el, fn});
  r->listener = true;
  return true;
}

f32 anim_content_height(const Element* el) {
  const Style* s = computed_style(el);
  if (!s) return 0;
  const LayoutStyle& l = s->layout;
  f32 basis = el->parent ? el->parent->rect.w() : el->rect.w();
  f32 pt = max(0.0f, resolve(l.padding[SideTop], basis)), pb = max(0.0f, resolve(l.padding[SideBottom], basis));
  // The last child's bottom margin stays inside when the element is a formatting context or has a
  // bottom edge of its own; otherwise it collapses through.
  bool contained = l.overflow_y != Overflow::Visible || l.display == Display::Flex || l.display == Display::Grid ||
                   l.display == Display::InlineFlex || l.display == Display::InlineGrid ||
                   l.display == Display::InlineBlock || pb > 0 || l.border[SideBottom] > 0;
  f32 end = l.border[SideTop] + pt;
  anim_detail::content_extent(el, 0, contained, el->rect.w(), &end);
  return end + pb + l.border[SideBottom];
}

// ---------------------------------------------------------------------------------------------
// Presence

namespace anim_detail {

enum : u8 { PresenceMounted, PresenceGone };

// What a presence keeps besides its phase and ref.
struct PresenceData {
  Fn<void()> done;       // on_exit_complete of the latest render
  bool initial = false;  // mounted open; cleared once that commit is laid out
  u32 change = 0;        // counts the changes of `present`: an exit acts only for the close it came from
  Document* doc = nullptr;
};

// Ends an exit: the content unmounts in the next render, then the owner hears of it. An exit whose
// close was undone (reopened) does nothing, however late it is called.
struct PresenceExit {
  StateHandle<u8> phase;
  Ref<PresenceData> data;
  u32 change = 0;
  void operator()() const {
    PresenceData* d = data.ptr();
    if (!d || d->change != change) return;
    phase.set(PresenceGone);
    if (d->done) d->done();
  }
};

}  // namespace anim_detail

PresenceState use_presence(bool present, Fn<void()> on_exit_complete, Site site) {
  using namespace anim_detail;
  HookScope scope(site);
  StateHandle<u8> phase = use_state<u8>(present ? PresenceMounted : PresenceGone);
  Ref<Element*> ref = use_ref<Element*>(nullptr);
  Ref<PresenceData> data = use_ref<PresenceData>(PresenceData{nullptr, present, 0, nullptr});
  data.get().done = on_exit_complete;  // the latest callback: what the exit calls
  data.get().doc = document();
  // After the layout of the frame `present` changed in (its style pass started the exit's
  // animations): an exit that animates keeps the content until it ends, one that does not
  // unmounts it now (another render in the same frame, before paint).
  use_layout_effect(
      [phase, ref, data, present] {
        PresenceData& d = data.get();
        Document* doc = d.doc;
        d.initial = false;
        u32 change = ++d.change;
        Element* el = ref.get();
        if (present) {
          if (el) anim_on_idle(doc, el, nullptr);  // reopened during its exit: it stays
          if (phase.get() != PresenceMounted) phase.set(PresenceMounted);
          return;
        }
        if (phase.get() == PresenceGone) return;
        PresenceExit exit{phase, data, change};
        if (el && anim_on_idle(doc, el, exit)) return;
        exit();
      },
      present);
  PresenceState s;
  s.mounted = present || phase.get() == PresenceMounted;
  s.open = present;
  s.initial = data.get().initial;
  s.ref = ref;
  return s;
}

Node* detail::Presence(const PresenceProps& p) {
  PresenceState s = use_presence(p.present, p.on_exit_complete);
  Slice<const Node* const> kids = children();
  const Node* child = kids.len ? kids[0] : nullptr;
  if (!s.mounted || !child) return nullptr;
  IW_ASSERT(child->kind == NodeKind::Element);
  return clone(child)->data("state", s.open ? Str("open") : Str("closed"))->ref(s.ref);
}

}  // namespace iw::ui
