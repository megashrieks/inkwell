#pragma once
// The computed style of an element as a table (the inspector's panel, the class editor's
// result): what the cascade resolved, in CSS terms.
#include "common.h"

namespace playground {

constexpr const char* kDisplayNames[] = {"block", "flex", "grid", "inline", "inline-block", "inline-flex", "inline-grid", "contents", "none"};
constexpr const char* kPositionNames[] = {"static", "relative", "absolute", "fixed", "sticky"};
constexpr const char* kFlexDirectionNames[] = {"row", "row-reverse", "column", "column-reverse"};
constexpr const char* kFlexWrapNames[] = {"nowrap", "wrap", "wrap-reverse"};
constexpr const char* kCssAlignNames[] = {"auto",    "normal",   "start",  "end",           "flex-start",   "flex-end",    "center",
                                       "baseline", "last baseline", "stretch", "space-between", "space-around", "space-evenly"};
constexpr const char* kOverflowNames[] = {"visible", "hidden", "clip", "scroll", "auto"};
constexpr const char* kFontFamilyNames[] = {"sans", "serif", "mono"};
constexpr const char* kTextAlignNames[] = {"start", "left", "center", "right", "justify", "end"};
constexpr const char* kWhiteSpaceNames[] = {"normal", "nowrap", "pre", "pre-wrap", "pre-line", "break-spaces"};
constexpr const char* kCursorNames[] = {"auto",      "default",    "pointer",    "text",       "move",      "not-allowed", "wait",
                                        "progress",  "help",       "crosshair",  "grab",       "grabbing",  "col-resize",  "row-resize",
                                        "ew-resize", "ns-resize",  "nwse-resize", "nesw-resize", "e-resize", "w-resize",    "n-resize",
                                        "s-resize",  "zoom-in",    "zoom-out",   "none"};
constexpr const char* kAnimationNames[] = {"none",  "spin",           "ping",         "pulse",           "bounce",         "enter",
                                           "exit",  "accordion-down", "accordion-up", "collapsible-down", "collapsible-up", "caret-blink"};
static_assert(IW_COUNT(kDisplayNames) == (u32)Display::None + 1 && IW_COUNT(kCssAlignNames) == (u32)Align::SpaceEvenly + 1);
static_assert(IW_COUNT(kCursorNames) == (u32)CursorKind::None + 1 && IW_COUNT(kAnimationNames) == (u32)AnimationName::CaretBlink + 1);

// "16px", "50%", "calc(50% + 4px)", "auto", "min-content"...
inline Str length_text(Length l) {
  switch (l.kind) {
    case LenKind::Auto: return "auto";
    case LenKind::MinContent: return "min-content";
    case LenKind::MaxContent: return "max-content";
    case LenKind::FitContent: return "fit-content";
    case LenKind::None: return "none";
    case LenKind::Fixed: break;
  }
  if (l.pct == 0) return fmt("%gpx", (f64)l.px);
  if (l.px == 0) return fmt("%g%%", (f64)l.pct);
  return fmt("calc(%g%% + %gpx)", (f64)l.pct, (f64)l.px);
}

// "#rrggbb", or "#rrggbbaa" when not opaque.
inline Str color_text(Color c) {
  if (c.a == 255) return fmt("#%02x%02x%02x", c.r, c.g, c.b);
  return fmt("#%02x%02x%02x%02x", c.r, c.g, c.b, c.a);
}

// Four values (top right bottom left), shortened like CSS when they repeat.
inline Str sides_text(f32 t, f32 r, f32 b, f32 l) {
  if (t == r && r == b && b == l) return fmt("%g", (f64)t);
  if (t == b && r == l) return fmt("%g %g", (f64)t, (f64)r);
  return fmt("%g %g %g %g", (f64)t, (f64)r, (f64)b, (f64)l);
}

constexpr Str kStyleRow = "grid grid-cols-[7.5rem_minmax(0,1fr)] items-baseline gap-2 py-0.5";
constexpr Str kStyleKey = "truncate font-mono text-[11px] text-muted-foreground";
constexpr Str kStyleValue = "min-w-0 font-mono text-[11px] break-all text-foreground";
constexpr Str kSwatch = "inline-block size-3 shrink-0 translate-y-0.5 rounded-sm border bg-(--swatch)";

inline Node* style_row(Str key, Str value) {
  return div(kStyleRow, txt(kStyleKey, key), txt(kStyleValue, value));
}
inline Node* color_row(Str key, Color c) {
  Str text = color_text(c);
  return div(kStyleRow, txt(kStyleKey, key),
                div("flex min-w-0 items-baseline gap-1.5", el(Tag::Span, kSwatch)->var("--swatch", text),
                       txt(kStyleValue, text)));
}
inline Node* style_heading(Str title) {
  return txt("pt-2 pb-1 text-[11px] font-semibold tracking-wide text-muted-foreground uppercase", title);
}

// The state bits as pseudo-classes (":hover :focus-visible").
inline Str state_text(u32 s) {
  static constexpr const char* kNames[] = {":hover",    ":active",   ":focus",      ":focus-visible", ":focus-within",
                                           ":disabled", ":checked",  ":indeterminate", ":read-only",  ":required",
                                           ":placeholder-shown", ":open", ":invalid"};
  char buf[256];
  TextBuf out(buf, sizeof buf);
  for (u32 i = 0; i < IW_COUNT(kNames); i++)
    if (s & (1u << i)) {
      if (out.len) out.put(' ');
      out.put(cstr(kNames[i]));
    }
  return out.len ? str(out.str()) : Str("none");
}

// The table of el's computed style (null or not styled yet: a placeholder).
inline Node* style_table(const Element* el, const Document* doc) {
  if (!el || !el->style) return txt("text-xs text-muted-foreground", "Not styled yet.");
  const Style& s = *el->style;
  const LayoutStyle& l = s.layout;
  const TextStyle& t = s.text;
  ElementBox eb = element_box(el, doc);
  bool flex = l.display == Display::Flex || l.display == Display::InlineFlex;
  bool grid = l.display == Display::Grid || l.display == Display::InlineGrid;
  Node* layout = fragment(
      style_heading("Layout"), style_row("display", cstr(kDisplayNames[(u32)l.display])),
      style_row("position", cstr(kPositionNames[(u32)l.position])),
      style_row("box", fmt("%g x %g at %g, %g", (f64)eb.border.w(), (f64)eb.border.h(), (f64)eb.border.x0, (f64)eb.border.y0)),
      style_row("width", length_text(l.width)), style_row("height", length_text(l.height)),
      l.min_width.kind != LenKind::Auto || l.min_height.kind != LenKind::Auto
          ? style_row("min", fmt("%.*s / %.*s", (int)length_text(l.min_width).len(), length_text(l.min_width).ptr,
                                        (int)length_text(l.min_height).len(), length_text(l.min_height).ptr))
          : nullptr,
      l.max_width.kind != LenKind::None || l.max_height.kind != LenKind::None
          ? style_row("max", fmt("%.*s / %.*s", (int)length_text(l.max_width).len(), length_text(l.max_width).ptr,
                                        (int)length_text(l.max_height).len(), length_text(l.max_height).ptr))
          : nullptr,
      style_row("margin",
                fmt("%.*s %.*s %.*s %.*s", (int)length_text(l.margin[0]).len(), length_text(l.margin[0]).ptr,
                       (int)length_text(l.margin[1]).len(), length_text(l.margin[1]).ptr, (int)length_text(l.margin[2]).len(),
                       length_text(l.margin[2]).ptr, (int)length_text(l.margin[3]).len(), length_text(l.margin[3]).ptr)),
      style_row("padding",
                fmt("%.*s %.*s %.*s %.*s", (int)length_text(l.padding[0]).len(), length_text(l.padding[0]).ptr,
                       (int)length_text(l.padding[1]).len(), length_text(l.padding[1]).ptr,
                       (int)length_text(l.padding[2]).len(), length_text(l.padding[2]).ptr,
                       (int)length_text(l.padding[3]).len(), length_text(l.padding[3]).ptr)),
      style_row("border", sides_text(l.border[0], l.border[1], l.border[2], l.border[3])),
      flex ? style_row("flex", fmt("%s %s", kFlexDirectionNames[(u32)l.flex_direction], kFlexWrapNames[(u32)l.flex_wrap]))
           : nullptr,
      flex || grid ? style_row("justify / align", fmt("%s / %s", kCssAlignNames[(u32)l.justify_content], kCssAlignNames[(u32)l.align_items]))
                   : nullptr,
      flex || grid ? style_row("gap", fmt("%.*s %.*s", (int)length_text(l.gap_row).len(), length_text(l.gap_row).ptr,
                                                 (int)length_text(l.gap_column).len(), length_text(l.gap_column).ptr))
                   : nullptr,
      grid ? style_row("tracks", fmt("%u columns, %u rows", l.grid_template_columns ? l.grid_template_columns->count : 0u,
                                            l.grid_template_rows ? l.grid_template_rows->count : 0u))
           : nullptr,
      l.flex_grow != 0 || l.flex_shrink != 1 || l.flex_basis.kind != LenKind::Auto
          ? style_row("flex item", fmt("grow %g shrink %g basis %.*s", (f64)l.flex_grow, (f64)l.flex_shrink,
                                              (int)length_text(l.flex_basis).len(), length_text(l.flex_basis).ptr))
          : nullptr,
      style_row("overflow", fmt("%s %s", kOverflowNames[(u32)l.overflow_x], kOverflowNames[(u32)l.overflow_y])),
      s.z_auto ? nullptr : style_row("z-index", fmt("%d", s.z_index)));
  Node* paint = fragment(
      style_heading("Paint"), color_row("background", s.background), color_row("color", t.color),
      l.border[0] + l.border[1] + l.border[2] + l.border[3] > 0 ? color_row("border color", s.border_color[0]) : nullptr,
      style_row("radius", sides_text(s.radius[0], s.radius[1], s.radius[2], s.radius[3])),
      s.shadows && s.shadows->count
          ? style_row("shadows", fmt("%u layers, first %g %g %g %g%s", s.shadows->count, (f64)s.shadows->layers[0].x,
                                            (f64)s.shadows->layers[0].y, (f64)s.shadows->layers[0].blur,
                                            (f64)s.shadows->layers[0].spread, s.shadows->layers[0].inset ? " inset" : ""))
          : nullptr,
      s.opacity != 1 ? style_row("opacity", fmt("%g", (f64)s.opacity)) : nullptr,
      s.has_transform ? style_row("transform", fmt("translate %.*s %.*s rotate %gdeg scale %g %g",
                                                          (int)length_text(s.transform.translate_x).len(),
                                                          length_text(s.transform.translate_x).ptr,
                                                          (int)length_text(s.transform.translate_y).len(),
                                                          length_text(s.transform.translate_y).ptr, (f64)s.transform.rotate,
                                                          (f64)s.transform.scale_x, (f64)s.transform.scale_y))
                      : nullptr,
      s.outline_style != LineStyle::None ? style_row("outline", fmt("%g offset %g", (f64)s.outline_width, (f64)s.outline_offset))
                                         : nullptr,
      s.blur > 0 ? style_row("blur", fmt("%gpx", (f64)s.blur)) : nullptr,
      s.transition_props ? style_row("transition", fmt("%s %gms delay %gms",
                                                              s.transition_props == TransitionAll ? "all" : "some properties",
                                                              (f64)s.transition_ms, (f64)s.transition_delay_ms))
                         : nullptr,
      s.animation.name != AnimationName::None
          ? style_row("animation", fmt("%s %gms x%u", kAnimationNames[(u32)s.animation.name], (f64)s.animation.duration_ms,
                                              s.animation.iterations))
          : nullptr,
      style_row("cursor", cstr(kCursorNames[(u32)s.cursor])),
      s.pointer_events == PointerEvents::None ? style_row("pointer-events", "none") : nullptr,
      s.visibility != Visibility::Visible ? style_row("visibility", "hidden") : nullptr);
  Node* text = fragment(
      style_heading("Text"),
      style_row("font", fmt("%s %u %gpx / %gpx%s", kFontFamilyNames[(u32)t.family], t.weight, (f64)t.size,
                                   (f64)t.line_height, t.italic ? " italic" : "")),
      t.letter_spacing != 0 ? style_row("letter-spacing", fmt("%gpx", (f64)t.letter_spacing)) : nullptr,
      style_row("align", cstr(kTextAlignNames[(u32)t.align])),
      style_row("white-space", cstr(kWhiteSpaceNames[(u32)t.white_space])),
      s.text_overflow == TextOverflow::Ellipsis ? style_row("text-overflow", "ellipsis") : nullptr,
      s.line_clamp ? style_row("line-clamp", fmt("%u", s.line_clamp)) : nullptr);
  return div("flex flex-col", layout, paint, text, style_heading("State"), style_row("pseudo-classes", state_text(el->state)));
}

}  // namespace playground
