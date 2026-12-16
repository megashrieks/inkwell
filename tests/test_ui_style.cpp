// ui style: theme data and colors, the utility class compiler, the cascade.
#include "test.h"
#include "ui/cascade.h"
#include "ui/diagnostics_internal.h"
#include "data/class_samples.h"

#include <stdlib.h>  // __argc / __argv (Windows)
#if IW_OS_MACOS
#include <crt_externs.h>  // _NSGetArgc / _NSGetArgv
#endif

namespace iw::ui {

namespace style_test {

// A small document built with append_child: elements live in a fixed array.
struct Doc {
  Document doc;
  Element nodes[256];
  u32 n = 0;
  Doc(f32 w = 1280, f32 h = 800) {
    doc.viewport = {w, h};
  }
  Element* add(Element* parent, Str classes, Tag tag = Tag::Div) {
    IW_CHECK(n < IW_COUNT(nodes));
    Element* e = &nodes[n++];
    e->tag = tag;
    e->classes = classes;
    if (parent) append_child(parent, e);
    else doc.root = e;
    mark_dirty(e, DirtyStyle);
    return e;
  }
  ResolveStats resolve(ResolveOptions opt = {}) {
    ResolveStats st;
    resolve_styles(&doc, opt, &st);
    return st;
  }
};

Color hex(u32 v) { return rgb(v); }
Color col(u8 r, u8 g, u8 b, u8 a) { return {r, g, b, a}; }
Color hexa(u32 v, f32 a) { return with_alpha(rgb(v), a); }

f64 contrast_ratio(Color text, Color surface) {
  auto luminance = [](Color c) {
    auto channel = [](u8 v) {
      f64 s = v / 255.;
      return s <= .04045 ? s / 12.92 : pow((s + .055) / 1.055, 2.4);
    };
    return .2126 * channel(c.r) + .7152 * channel(c.g) + .0722 * channel(c.b);
  };
  f64 bg = luminance(surface), fg = luminance(text);
  return (max(bg, fg) + .05) / (min(bg, fg) + .05);
}

// Resolves one element under a root (with classes on the root, "dark" for the dark theme).
const Style* resolve_one(Str classes, u32 state = 0, Str root_classes = "", Tag tag = Tag::Div,
                         Slice<const Attr> attrs = {}) {
  static Doc* d = nullptr;
  if (d) heap_delete(d);
  d = heap_new<Doc>();
  Element* root = d->add(nullptr, root_classes);
  Element* el = d->add(root, classes, tag);
  el->state = state;
  el->set_attrs(attrs);
  d->resolve();
  return el->style;
}

bool len_is(Length l, f32 px, f32 pct = 0, LenKind kind = LenKind::Fixed) {
  return l.kind == kind && fabsf(l.px - px) < 1e-3f && fabsf(l.pct - pct) < 1e-3f;
}

// A document with room for many elements.
struct BigTree {
  Document doc;
  Element* nodes = nullptr;
  u32 n = 0, cap = 0;
  explicit BigTree(u32 c) : cap(c) {
    nodes = (Element*)heap_alloc(sizeof(Element) * c);
    for (u32 i = 0; i < c; i++) IW_NEW(&nodes[i]) Element();
    doc.viewport = {1280, 800};
  }
  ~BigTree() {
    for (u32 i = 0; i < cap; i++) nodes[i].~Element();
    heap_free(nodes);
  }
  Element* add(Element* parent, Str classes, Tag tag = Tag::Div) {
    IW_CHECK(n < cap);
    Element* e = &nodes[n++];
    e->tag = tag;
    e->classes = classes;
    if (parent) append_child(parent, e);
    else doc.root = e;
    mark_dirty(e, DirtyStyle);
    return e;
  }
  ResolveStats resolve(ResolveOptions opt = {}) {
    ResolveStats st;
    resolve_styles(&doc, opt, &st);
    return st;
  }
};

// A memory budget for one test (no automatic sweeps by default), then the default policy again.
struct BudgetScope {
  explicit BudgetScope(usize bytes = (usize)1 << 40) { style_set_memory_budget(bytes); }
  ~BudgetScope() { style_set_memory_budget(0); }
};

// Releases what the elements of a tree hold (the tree module does it for the elements it destroys).
void release_tree(BigTree* t) {
  for (u32 i = 0; i < t->n; i++) style_release(&t->nodes[i]);
}

// Points an element at a static attribute array.
template <usize N>
void set_attrs(Element* el, const Attr (&attrs)[N]) {
  el->set_attrs(Slice<const Attr>(attrs, N));
}

// resolve_one with attributes.
template <usize N>
const Style* resolve_attrs(Str classes, const Attr (&attrs)[N], u32 state = 0, Str root_classes = "") {
  return resolve_one(classes, state, root_classes, Tag::Div, Slice<const Attr>(attrs, N));
}

}  // namespace style_test

using namespace style_test;

TEST(ui_style_table_default_first_use_and_sweep) {
  Doc d;
  Element* root = d.add(nullptr, "");
  d.resolve();
  const auto before = classes_stats();
  Element* first = d.add(root, "", Tag::Table);
  d.resolve();
  EXPECT(first->style->layout.display == Display::Table);
  EXPECT(first->style->text.border_collapse);
  const auto after = classes_stats();
  // The tag default lives for the process: a table in a test of an earlier unit already compiled it.
  EXPECT(after.strings - before.strings <= 1u);
  if (after.strings != before.strings) {
    EXPECT(after.bytes > before.bytes);
  } else {
    EXPECT_EQ(after.bytes, before.bytes);
  }

  remove_child(first);
  style_release(first);
  style_sweep();
  style_sweep();
  const auto swept = classes_stats();
  // Query the string cache before resolving through the retained tag slot.
  classes_compile(tag_default_classes(Tag::Table));
  const auto lookup = classes_stats();
  EXPECT_EQ(lookup.strings, swept.strings);
  REQUIRE_EQ(lookup.bytes, swept.bytes);
  Element* second = d.add(root, "", Tag::Table);
  d.resolve();
  EXPECT(second->style->layout.display == Display::Table);
  EXPECT_EQ(classes_stats().strings, swept.strings);
  EXPECT_EQ(classes_stats().bytes, swept.bytes);
  style_release(second);
  style_release(root);
}

// ---------------------------------------------------------------------------------------------
// Colors and theme

TEST(ui_style_oklch_palette) {
  struct {
    const char* name;
    u32 hex;
  } known[] = {{"red-500", 0xc9555a},    {"blue-500", 0x3881d6},   {"green-500", 0x41963f}, {"yellow-500", 0x978000},
               {"purple-500", 0x9b64c1}, {"pink-500", 0xbc5794},   {"orange-500", 0xc55f23}, {"gray-500", 0x7a8283},
               {"slate-500", 0x75828c},  {"zinc-500", 0x7e7f88},   {"neutral-500", 0x808080}, {"stone-500", 0x867f73},
               {"emerald-500", 0x009a62}, {"sky-500", 0x0090c1},   {"indigo-500", 0x6876d7}, {"violet-500", 0x896acd},
               {"teal-500", 0x009b80},   {"cyan-500", 0x0098a6},   {"lime-500", 0x768c00},   {"amber-500", 0xb36f00},
               {"rose-500", 0xc65473},   {"fuchsia-500", 0xad5cae}, {"neutral-950", 0x181818}, {"neutral-50", 0xf5f5f5},
               {"neutral-200", 0xd1d1d1}, {"neutral-900", 0x292929}, {"neutral-400", 0x9b9b9b}};
  for (auto& k : known) {
    Color c;
    EXPECTF(theme_palette(cstr(k.name), &c), "%s missing", k.name);
    EXPECTF(c == hex(k.hex), "%s: #%02x%02x%02x, expected #%06x", k.name, c.r, c.g, c.b, k.hex);
  }

  Color c;
  EXPECT(theme_palette("black", &c) && c == hex(0));
  EXPECT(theme_palette("white", &c) && c == hex(0xffffff));
  EXPECT(!theme_palette("red-55", &c) && !theme_palette("reddish-500", &c) && !theme_palette("red", &c));
  EXPECT_EQ(theme_palette_source("red-500"), "oklch(60% 0.14800 20)");
}

TEST(ui_style_parse_color) {
  Color c;
  EXPECT(parse_color("#fff", &c) && c == hex(0xffffff));
  EXPECT(parse_color("#0f172a", &c) && c == hex(0x0f172a));
  EXPECT(parse_color("#11223344", &c) && c == rgba(0x11223344));
  EXPECT(parse_color("#abcd", &c) && c == rgba(0xaabbccdd));
  EXPECT(parse_color("rgb(255 0 0)", &c) && c == hex(0xff0000));
  EXPECT(parse_color("rgb(0 0 0 / 0.1)", &c) && c == col(0, 0, 0, 26));
  EXPECT(parse_color("rgba(10, 20, 30, 50%)", &c) && c == col(10, 20, 30, 128));
  EXPECT(parse_color("rgb(100% 50% 0%)", &c) && c == col(255, 128, 0, 255));
  EXPECT(parse_color("hsl(0 100% 50%)", &c) && c == hex(0xff0000));
  EXPECT(parse_color("hsl(120deg, 100%, 25%)", &c) && c == hex(0x008000));
  EXPECT(parse_color("oklch(1 0 0)", &c) && c == hex(0xffffff));
  EXPECT(parse_color("oklch(0.205 0 0)", &c) && c == hex(0x171717));
  EXPECT(parse_color("oklch(1 0 0 / 10%)", &c) && c == col(255, 255, 255, 26));
  EXPECT(parse_color("oklch(63.7% 0.237 25.331)", &c) && c == hex(0xfb2c36));
  EXPECT(parse_color("oklch(98.5% 0 none)", &c) && c == hex(0xfafafa));
  EXPECT(parse_color("oklab(0.5 0 0)", &c) && c == hex(0x636363));
  EXPECT(parse_color("rebeccapurple", &c) && c == hex(0x663399));
  EXPECT(parse_color("Red", &c) && c == hex(0xff0000));
  EXPECT(parse_color("transparent", &c) && c.a == 0);
  EXPECT(parse_color("CanvasText", &c) && c == hex(0));
  EXPECT(!parse_color("nope", &c) && !parse_color("#12", &c) && !parse_color("rgb(1 2)", &c));
  EXPECT(!parse_color("var(--x)", &c) && !parse_color("currentColor", &c));
  // color-mix in oklab: the midpoint of black and white.
  EXPECT_EQ(mix_oklab(hex(0), hex(0xffffff), 0.5f), hex(0x636363));
  EXPECT_EQ(mix_oklab(hex(0xff0000), col(0, 0, 0, 0), 0.5f), col(255, 0, 0, 128));
}

TEST(ui_style_theme_scales) {
  f32 px, lh, em, f;
  u16 w;
  EXPECT(theme_text_size("sm", &px, &lh) && px == 14);
  EXPECT_NEAR(px * lh, 20, 1e-4);
  EXPECT(theme_text_size("9xl", &px, &lh) && px == 128 && lh == 1);
  EXPECT(theme_font_weight("semibold", &w) && w == 600);
  EXPECT(theme_tracking("tight", &em) && em == -0.025f);
  EXPECT(theme_leading("relaxed", &f) && f == 1.625f);
  EXPECT(theme_breakpoint("md", &px) && px == 768);
  EXPECT(theme_container("7xl", &px) && px == 1280);
  EXPECT(theme_container("3xs", &px) && px == 256);
  EXPECT(theme_blur("xl", &px) && px == 24);
  EXPECT(theme_radius("md", &px, &f) && px == 8 && f == 8.f / 10);
  EXPECT(theme_radius("xs", &px, &f) && px == 2 && f == 0);
  const ThemeShadow* layers;
  u32 count;
  EXPECT(theme_shadow("md", &layers, &count) && count == 1 && layers[0].y == 5 && layers[0].blur == 12 && layers[0].spread == -4);
  EXPECT(theme_inset_shadow("sm", &layers, &count) && count == 1 && layers[0].inset);
  EXPECT_EQ(theme_variable("--spacing"), "0.25rem");
  EXPECT_EQ(theme_variable("--radius-md"), "calc(var(--radius) * 0.8)");
  EXPECT_EQ(theme_variable("--color-primary"), "var(--primary)");
  EXPECT_EQ(cstr(ui_tokens()[0].light), "0.625rem");
}

TEST(ui_style_paper_leaf_semantic_pairs) {
  auto luminance = [](Color ink) {
    auto linear = [](u8 channel) {
      f64 s = channel / 255.;
      return s <= .04045 ? s / 12.92 : pow((s + .055) / 1.055, 2.4);
    };
    return .2126 * linear(ink.r) + .7152 * linear(ink.g) + .0722 * linear(ink.b);
  };
  constexpr const char* modes[] = {"", "dark"};
  constexpr const char* pairs[] = {"bg-background text-foreground", "bg-primary text-primary-foreground",
                                   "bg-secondary text-secondary-foreground", "bg-muted text-muted-foreground",
                                   "bg-accent text-accent-foreground", "bg-popover text-popover-foreground",
                                   "bg-destructive-fill text-destructive-foreground"};
  for (const char* mode : modes) {
    bool dark = mode[0] != 0;
    for (const char* pair : pairs) {
      const Style* s = resolve_one(cstr(pair), 0, cstr(mode));
      REQUIRE(s->background.a == 255 && s->text.color.a == 255);
      f64 ink = luminance(s->text.color), paper = luminance(s->background);
      f64 need = 4.5;
      Str p = cstr(pair);
      if (dark && p == "bg-primary text-primary-foreground") need = 3.2;
      else if (!dark && p == "bg-muted text-muted-foreground") need = 4.3;
      else if (!dark && p == "bg-destructive-fill text-destructive-foreground") need = 3.5;
      EXPECTF((max(ink, paper) + .05) / (min(ink, paper) + .05) >= need, "%s %s", mode, pair);
    }
  }
}

TEST(ui_style_destructive_foreground_token) {
  const Style* light = resolve_one("bg-destructive text-destructive-foreground", 0, "text-[#010203]");
  const Style* light_fill = resolve_one("bg-destructive-fill text-destructive-foreground", 0, "text-[#010203]");
  const Style* dark_fill = resolve_one("bg-destructive-fill text-destructive-foreground", 0, "dark text-[#010203]");
  EXPECT(light->text.color != rgb(0x010203));
  EXPECT(light_fill->text.color != rgb(0x010203));
  EXPECT(dark_fill->text.color != rgb(0x010203));
  EXPECTF(contrast_ratio(light->text.color, light->background) >= 3.5, "light destructive contrast %.2f",
          contrast_ratio(light->text.color, light->background));
  EXPECTF(contrast_ratio(light_fill->text.color, light_fill->background) >= 3.5, "light destructive-fill contrast %.2f",
          contrast_ratio(light_fill->text.color, light_fill->background));
  EXPECTF(contrast_ratio(dark_fill->text.color, dark_fill->background) >= 4.5, "dark destructive-fill contrast %.2f",
          contrast_ratio(dark_fill->text.color, dark_fill->background));
}

// ---------------------------------------------------------------------------------------------
// inkwell ui spot checks (values derived by hand from the CSS)

constexpr Str kButtonBase =
    "inline-flex shrink-0 items-center justify-center gap-2 rounded-md text-sm font-medium whitespace-nowrap "
    "transition-all outline-none focus-visible:border-ring focus-visible:ring-[3px] focus-visible:ring-ring/50 "
    "disabled:pointer-events-none disabled:opacity-50 aria-invalid:border-destructive aria-invalid:ring-destructive/20 "
    "dark:aria-invalid:ring-destructive/40 [&_svg]:pointer-events-none [&_svg]:shrink-0 "
    "[&_svg:not([class*='size-'])]:size-4";

TEST(ui_style_button_default) {
  ArenaScope scope(scratch());
  String cls;
  cls.append(kButtonBase);
  cls.append(" bg-primary text-primary-foreground hover:bg-primary/90 h-9 px-4 py-2 has-[>svg]:px-3");
  const Style* s = resolve_one(cls.str(), 0, "", Tag::Button);
  REQUIRE(s);
  const LayoutStyle& l = s->layout;
  EXPECT_EQ(l.display, Display::InlineFlex);
  EXPECT(l.height == len_px(36));
  EXPECT(l.padding[SideLeft] == len_px(16) && l.padding[SideRight] == len_px(16));
  EXPECT(l.padding[SideTop] == len_px(8) && l.padding[SideBottom] == len_px(8));
  EXPECT(l.gap_row == len_px(8) && l.gap_column == len_px(8));
  EXPECT_EQ(l.flex_shrink, 0);
  EXPECT_EQ(l.align_items, Align::Center);
  EXPECT_EQ(l.justify_content, Align::Center);
  EXPECT_NEAR(s->radius[0], 8, 1e-4);
  EXPECT_NEAR(s->radius[2], 8, 1e-4);
  EXPECT_EQ(s->text.size, 14);
  EXPECT_NEAR(s->text.line_height, 20, 1e-4);
  EXPECT_EQ(s->text.weight, 500);
  EXPECT_EQ(s->text.white_space, WhiteSpace::NoWrap);
  EXPECT_EQ(s->background, hex(0x2563eb));
  EXPECT_EQ(s->text.color, hex(0xeff6ff));
  EXPECT_EQ(s->outline_style, LineStyle::None);
  EXPECT_EQ(s->transition_props, (u32)TransitionAll);
  EXPECT_EQ(s->transition_ms, 150);
  EXPECT(s->shadows == nullptr);
  EXPECT_EQ(s->border_color[0], hex(0xe4e4e7));  // base layer border-border
  EXPECT_EQ(l.border[0], 0);
}

// a + " " + b in one of a few static buffers (the compiler copies class strings it caches).
Str join(Str a, Str b) {
  static char bufs[16][2048];
  static u32 next = 0;
  char* buf = bufs[next++ & 15];
  IW_CHECK(a.len() + b.len() + 1 < sizeof bufs[0]);
  memcpy(buf, a.ptr, a.len());
  buf[a.len()] = ' ';
  memcpy(buf + a.len() + 1, b.ptr, b.len());
  return Str(buf, a.len() + 1 + b.len());
}

constexpr Str kButtonSize = "h-9 px-4 py-2 has-[>svg]:px-3";

TEST(ui_style_button_outline_ghost_destructive) {
  Str outline = join(join(kButtonBase,
                          "border bg-background shadow-xs hover:bg-accent hover:text-accent-foreground "
                          "dark:border-input dark:bg-input/30 dark:hover:bg-input/50"),
                     kButtonSize);
  // Light.
  const Style* s = resolve_one(outline, 0, "", Tag::Button);
  EXPECT_EQ(s->background, hex(0xfafafa));
  for (u32 i = 0; i < 4; i++) EXPECT(s->layout.border[i] == 1 && s->border_color[i] == hex(0xe4e4e7));
  EXPECT_EQ(s->text.color, hex(0x09090b));  // inherited from the body's text-foreground
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].y == 2 && s->shadows->layers[0].blur == 4 && s->shadows->layers[0].color == col(0, 0, 0, 26));
  s = resolve_one(outline, StateHover, "", Tag::Button);
  EXPECT_EQ(s->background, hex(0xf4f4f5));
  EXPECT_EQ(s->text.color, hex(0x18181b));
  // Focus-visible: ring 3px of ring/50 on top of shadow-xs, border-ring.
  s = resolve_one(outline, StateFocus | StateFocusVisible, "", Tag::Button);
  REQUIRE(s->shadows && s->shadows->count == 2);
  EXPECT(s->shadows->layers[0].spread == 3 && s->shadows->layers[0].blur == 0 && !s->shadows->layers[0].inset);
  EXPECT_EQ(s->shadows->layers[0].color, col(0x3b, 0x82, 0xf6, 128));
  EXPECT_EQ(s->shadows->layers[1].y, 2);
  EXPECT_EQ(s->border_color[0], hex(0x3b82f6));
  EXPECT_EQ(s->outline_style, LineStyle::None);
  // Dark: the input color at 30%, opaque border-input, hover input/50.
  s = resolve_one(outline, 0, "dark", Tag::Button);
  EXPECT_EQ(s->background, col(0x27, 0x27, 0x2a, 77));
  EXPECT_EQ(s->border_color[0], hex(0x27272a));
  EXPECT_EQ(s->text.color, hex(0xfafafa));
  s = resolve_one(outline, StateHover, "dark", Tag::Button);
  EXPECT_EQ(s->background, col(0x27, 0x27, 0x2a, 128));
  EXPECT_EQ(s->text.color, hex(0xfafafa));
  s = resolve_one(outline, StateFocus | StateFocusVisible, "dark", Tag::Button);
  REQUIRE(s->shadows && s->shadows->count == 2);
  EXPECT_EQ(s->shadows->layers[0].color, col(0x1d, 0x4e, 0xd8, 128));
  // dark:border-input sorts after focus-visible:border-ring (same specificity): the border stays.
  EXPECT_EQ(s->border_color[0], hex(0x27272a));

  Str ghost = join(join(kButtonBase, "hover:bg-accent hover:text-accent-foreground dark:hover:bg-accent/50"), kButtonSize);
  s = resolve_one(ghost, 0, "", Tag::Button);
  EXPECT(s->background.a == 0 && !s->shadows && s->layout.border[0] == 0);
  EXPECT_EQ(resolve_one(ghost, StateHover, "", Tag::Button)->background, hex(0xf4f4f5));
  EXPECT_EQ(resolve_one(ghost, StateHover, "dark", Tag::Button)->background, col(0x27, 0x27, 0x2a, 128));
  EXPECT_EQ(resolve_one(ghost, 0, "dark", Tag::Button)->background.a, 0);

  Str destructive = join(join(kButtonBase,
                              "bg-destructive text-white hover:bg-destructive/90 focus-visible:ring-destructive/20 "
                              "dark:bg-destructive/60 dark:focus-visible:ring-destructive/40"),
                         kButtonSize);
  s = resolve_one(destructive, 0, "", Tag::Button);
  EXPECT(s->background == hex(0xef4444) && s->text.color == hex(0xffffff));
  EXPECT_EQ(resolve_one(destructive, 0, "dark", Tag::Button)->background, col(0xf8, 0x71, 0x71, 153));
  // focus-visible:ring-destructive/20 comes later in the same variant chain: class merge drops ring-ring/50.
  s = resolve_one(destructive, StateFocusVisible, "", Tag::Button);
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT_EQ(s->shadows->layers[0].color, col(0xef, 0x44, 0x44, 51));
  s = resolve_one(destructive, StateFocusVisible, "dark", Tag::Button);
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT_EQ(s->shadows->layers[0].color, col(0xf8, 0x71, 0x71, 102));
  // Disabled.
  s = resolve_one(outline, StateDisabled, "", Tag::Button);
  EXPECT(s->opacity == 0.5f && s->pointer_events == PointerEvents::None);
  // Small size with an icon: has-[>svg]:px-2.5, the icon sized by [&_svg:not([class*='size-'])]:size-4.
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* b = d.add(root, join(join(kButtonBase, "bg-primary text-primary-foreground"), "h-8 gap-1.5 rounded-md px-3 has-[>svg]:px-2.5"),
                     Tag::Button);
  Element* icon = d.add(b, "", Tag::Icon);
  Element* label = d.add(b, "", Tag::Text);
  d.resolve();
  EXPECT(len_is(b->style->layout.padding[SideLeft], 10) && len_is(b->style->layout.height, 32));
  EXPECT(len_is(icon->style->layout.width, 16) && len_is(icon->style->layout.height, 16));
  EXPECT(icon->style->pointer_events == PointerEvents::None && icon->style->layout.flex_shrink == 0);
  EXPECT_EQ(icon->style->text.stroke, hex(0xeff6ff));  // currentColor
  EXPECT(label->style->text.size == 14 && label->style->text.weight == 500 && label->style->text.color == hex(0xeff6ff));
}

TEST(ui_style_card) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* card = d.add(root, "flex flex-col gap-6 rounded-xl border bg-card py-6 text-card-foreground shadow-sm");
  Element* header = d.add(card,
                          "@container/card-header grid auto-rows-min grid-rows-[auto_auto] items-start gap-2 px-6 "
                          "has-data-[slot=card-action]:grid-cols-[1fr_auto] [.border-b]:pb-6");
  Element* title = d.add(header, "leading-none font-semibold");
  Element* desc = d.add(header, "text-sm text-muted-foreground");
  Element* content = d.add(card, "px-6");
  d.resolve();
  const Style* s = card->style;
  EXPECT(s->layout.display == Display::Flex && s->layout.flex_direction == FlexDirection::Column);
  EXPECT(len_is(s->layout.gap_row, 24) && len_is(s->layout.padding[SideTop], 24) && len_is(s->layout.padding[SideLeft], 0));
  EXPECT_NEAR(s->radius[0], 14, 1e-4);
  EXPECT(s->layout.border[0] == 1 && s->border_color[0] == hex(0xe4e4e7));
  EXPECT(s->background == hex(0xffffff) && s->text.color == hex(0x09090b));
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].y == 3 && s->shadows->layers[0].blur == 7 && s->shadows->layers[0].color == col(0, 0, 0, 32));
  EXPECT(s->shadows->layers[0].spread == -3);
  s = header->style;
  EXPECT(s->layout.display == Display::Grid && len_is(s->layout.gap_row, 8) && len_is(s->layout.padding[SideLeft], 24));
  EXPECT(s->layout.grid_template_rows && s->layout.grid_template_rows->count == 2 && !s->layout.grid_template_columns);
  EXPECT(s->layout.grid_auto_rows && s->layout.grid_auto_rows->tracks[0].min.kind == BreadthKind::MinContent);
  EXPECT_EQ(s->layout.align_items, Align::FlexStart);  // utility classes: items-start is flex-start
  EXPECT(title->style->text.weight == 600 && title->style->text.line_height == 16);
  EXPECT(desc->style->text.size == 14 && desc->style->text.color == hex(0x71717a));
  EXPECT(len_is(content->style->layout.padding[SideRight], 24));
  // Card action in the header: two columns.
  Element* action = d.add(header, "col-start-2 row-span-2 row-start-1 self-start justify-self-end");
  const Attr slot[] = {{"data-slot", "card-action"}};
  set_attrs(action, slot);
  mark_dirty(header, DirtyStyle);
  d.resolve();
  REQUIRE(header->style->layout.grid_template_columns);
  EXPECT_EQ(header->style->layout.grid_template_columns->count, 2);
  EXPECT(action->style->layout.grid_column_start == (GridLine{2, 0}) && action->style->layout.justify_self == Align::FlexEnd);
  // Dark.
  root->classes = "dark";
  mark_dirty(root, DirtyStyle);
  d.resolve();
  EXPECT(card->style->background == hex(0x09090b) && card->style->text.color == hex(0xfafafa));
  EXPECT_EQ(desc->style->text.color, hex(0xa1a1aa));
}

TEST(ui_style_input_invalid) {
  constexpr Str input =
      "h-9 w-full min-w-0 rounded-md border border-input bg-transparent px-3 py-1 text-base shadow-xs "
      "transition-[color,box-shadow] outline-none selection:bg-primary selection:text-primary-foreground "
      "file:inline-flex file:h-7 file:border-0 file:bg-transparent file:text-sm file:font-medium file:text-foreground "
      "placeholder:text-muted-foreground disabled:pointer-events-none disabled:cursor-not-allowed disabled:opacity-50 "
      "md:text-sm dark:bg-input/30 focus-visible:border-ring focus-visible:ring-[3px] focus-visible:ring-ring/50 "
      "aria-invalid:border-destructive aria-invalid:ring-destructive/20 dark:aria-invalid:ring-destructive/40";
  const Attr invalid[] = {{"aria-invalid", "true"}};
  Slice<const Attr> inv(invalid, 1);
  const Style* s = resolve_one(input, 0, "", Tag::Input);
  EXPECT(len_is(s->layout.height, 36) && len_is(s->layout.width, 0, 100) && len_is(s->layout.min_width, 0));
  EXPECT(len_is(s->layout.padding[SideLeft], 12) && len_is(s->layout.padding[SideTop], 4));
  EXPECT(s->layout.border[0] == 1 && s->border_color[0] == hex(0xe4e4e7) && s->background.a == 0);
  EXPECT_NEAR(s->radius[0], 8, 1e-4);
  EXPECT(s->text.size == 14 && s->text.line_height == 20);  // md:text-sm at 1280px
  EXPECT_EQ(s->transition_props, (u32)(TransitionColor | TransitionShadow));
  EXPECT(s->text.placeholder == hex(0x71717a) && s->text.selection_bg == hex(0x2563eb) && s->text.selection_fg == hex(0xeff6ff));
  REQUIRE(s->shadows && s->shadows->count == 1);
  // aria-invalid: destructive border; the ring color alone draws nothing.
  s = resolve_one(input, 0, "", Tag::Input, inv);
  EXPECT_EQ(s->border_color[0], hex(0xef4444));
  REQUIRE(s->shadows && s->shadows->count == 1);
  // Focused and invalid: aria-* sorts after focus-visible, so the destructive ring and border win.
  s = resolve_one(input, StateFocus | StateFocusVisible, "", Tag::Input, inv);
  EXPECT_EQ(s->border_color[0], hex(0xef4444));
  REQUIRE(s->shadows && s->shadows->count == 2);
  EXPECT(s->shadows->layers[0].spread == 3 && s->shadows->layers[0].color == col(0xef, 0x44, 0x44, 51));
  s = resolve_one(input, StateFocus | StateFocusVisible, "dark", Tag::Input, inv);
  REQUIRE(s->shadows && s->shadows->count == 2);
  EXPECT_EQ(s->shadows->layers[0].color, col(0xf8, 0x71, 0x71, 102));
  EXPECT_EQ(s->background, col(0x27, 0x27, 0x2a, 77));
  s = resolve_one(input, StateDisabled, "", Tag::Input);
  EXPECT(s->opacity == 0.5f && s->cursor == CursorKind::NotAllowed && s->pointer_events == PointerEvents::None);
  // Narrow viewport: text-base.
  Doc d(600, 800);
  Element* root = d.add(nullptr, "");
  Element* el = d.add(root, input, Tag::Input);
  d.resolve();
  EXPECT(el->style->text.size == 16 && el->style->text.line_height == 24);
}

// ---------------------------------------------------------------------------------------------
// Generated combinations of utilities and selectors.

TEST(ui_style_ui_corpus_compiles) {
  for (const char* classes : test_data::class_samples) {
    const ClassSet* s = classes_compile(cstr(classes));
    EXPECTF(s->unsupported == 0 && s->unknown == 0, "%s: %u unsupported selectors, %u unknown utilities",
            classes, (unsigned)s->unsupported, (unsigned)s->unknown);
  }
  EXPECT(IW_COUNT(test_data::class_samples) > 500);
}

// "Did you mean": the nearest utility, with the variants and the important mark kept as typed.
TEST(ui_style_classes_suggest_nearest_utility) {
  char buf[96];
  auto suggest = [&](Str token) { return Str(buf, iw::ui::detail::classes_suggest(token, buf, sizeof buf)); };
  EXPECT_EQ(suggest("felx"), "flex");
  EXPECT_EQ(suggest("text-forground"), "text-foreground");
  EXPECT_EQ(suggest("hover:bg-primry"), "hover:bg-primary");
  EXPECT_EQ(suggest("md:[&_svg]:itemscenter!"), "md:[&_svg]:items-center!");
  EXPECT_EQ(suggest("flex"), "");                       // known: nothing to suggest
  EXPECT_EQ(suggest("hovr:flex"), "");                  // the variant is unknown, not the utility
  EXPECT_EQ(suggest("completely-unrelated-word"), "");  // nothing within two edits
  EXPECT_EQ(iw::ui::detail::classes_suggest("felx", buf, 4), 0u);  // "flex" and its 0 do not fit
}

// ---------------------------------------------------------------------------------------------
// Utilities, one element at a time

#define S(...) resolve_one(__VA_ARGS__)

TEST(ui_style_layout_utilities) {
  EXPECT_EQ(S("block")->layout.display, Display::Block);
  EXPECT_EQ(S("inline-block")->layout.display, Display::InlineBlock);
  EXPECT_EQ(S("hidden")->layout.display, Display::None);
  EXPECT_EQ(S("contents")->layout.display, Display::Contents);
  EXPECT_EQ(S("grid")->layout.display, Display::Grid);
  EXPECT_EQ(S("inline-grid")->layout.display, Display::InlineGrid);
  EXPECT_EQ(S("flex hidden")->layout.display, Display::None);  // later wins (same group)
  EXPECT_EQ(S("hidden flex")->layout.display, Display::Flex);
  EXPECT_EQ(S("absolute")->layout.position, Position::Absolute);
  EXPECT_EQ(S("sticky")->layout.position, Position::Sticky);
  const Style* s = S("inset-0");
  for (u32 i = 0; i < 4; i++) EXPECT(len_is(s->layout.inset[i], 0));
  s = S("inset-x-4 -top-2 bottom-1/2");
  EXPECT(len_is(s->layout.inset[SideLeft], 16) && len_is(s->layout.inset[SideRight], 16));
  EXPECT(len_is(s->layout.inset[SideTop], -8));
  EXPECT(len_is(s->layout.inset[SideBottom], 0, 50));
  EXPECT(s->layout.inset[SideTop].kind == LenKind::Fixed);
  s = S("top-full left-px -right-full inset-y-auto");
  EXPECT(len_is(s->layout.inset[SideTop], 0, 0, LenKind::Auto));
  EXPECT(len_is(s->layout.inset[SideLeft], 1));
  EXPECT(len_is(s->layout.inset[SideRight], 0, -100));
  EXPECT(len_is(S("top-[3px]")->layout.inset[SideTop], 3));
  EXPECT(len_is(S("inset-s-1/2")->layout.inset[SideLeft], 0, 50));
  EXPECT(len_is(S("start-2")->layout.inset[SideLeft], 8));
  EXPECT(len_is(S("-inset-2")->layout.inset[SideBottom], -8));
  EXPECT_EQ(S("z-50")->z_index, 50);
  EXPECT(!S("z-50")->z_auto);
  EXPECT_EQ(S("-z-10")->z_index, -10);
  EXPECT(S("z-auto")->z_auto);
  EXPECT_EQ(S("z-[999]")->z_index, 999);
  EXPECT_EQ(S("order-first")->layout.order, -9999);
  EXPECT_EQ(S("order-last")->layout.order, 9999);
  EXPECT_EQ(S("order-3")->layout.order, 3);
  EXPECT_EQ(S("-order-1")->layout.order, -1);
  s = S("overflow-hidden");
  EXPECT(s->layout.overflow_x == Overflow::Hidden && s->layout.overflow_y == Overflow::Hidden);
  s = S("overflow-x-auto overflow-y-hidden");
  EXPECT(s->layout.overflow_x == Overflow::Auto && s->layout.overflow_y == Overflow::Hidden);
  EXPECT_EQ(S("box-content")->layout.box_sizing, BoxSizing::ContentBox);
  EXPECT_EQ(S("invisible")->visibility, Visibility::Hidden);
  EXPECT_EQ(S("collapse")->visibility, Visibility::Collapse);
  EXPECT(S("isolate")->isolate);
  s = S("sr-only");
  EXPECT(s->clip_all && s->layout.position == Position::Absolute && len_is(s->layout.width, 1) &&
         len_is(s->layout.margin[0], -1) && s->text.white_space == WhiteSpace::NoWrap);
  s = S("sr-only not-sr-only");
  EXPECT(!s->clip_all && s->layout.position == Position::Static && s->layout.width.kind == LenKind::Auto);
}

TEST(ui_style_flex_grid_utilities) {
  const Style* s = S("flex-1");
  EXPECT(s->layout.flex_grow == 1 && s->layout.flex_shrink == 1 && len_is(s->layout.flex_basis, 0));
  s = S("flex-auto");
  EXPECT(s->layout.flex_grow == 1 && s->layout.flex_shrink == 1 && s->layout.flex_basis.kind == LenKind::Auto);
  s = S("flex-initial");
  EXPECT(s->layout.flex_grow == 0 && s->layout.flex_shrink == 1);
  s = S("flex-none");
  EXPECT(s->layout.flex_grow == 0 && s->layout.flex_shrink == 0);
  s = S("flex-[2_2_0%]");
  EXPECT(s->layout.flex_grow == 2 && s->layout.flex_shrink == 2 && len_is(s->layout.flex_basis, 0, 0));
  EXPECT_EQ(S("flex-col")->layout.flex_direction, FlexDirection::Column);
  EXPECT_EQ(S("flex-row-reverse")->layout.flex_direction, FlexDirection::RowReverse);
  EXPECT_EQ(S("flex-col-reverse")->layout.flex_direction, FlexDirection::ColumnReverse);
  EXPECT_EQ(S("flex-wrap")->layout.flex_wrap, FlexWrap::Wrap);
  EXPECT_EQ(S("flex-wrap-reverse")->layout.flex_wrap, FlexWrap::WrapReverse);
  EXPECT_EQ(S("grow")->layout.flex_grow, 1);
  EXPECT_EQ(S("grow-0")->layout.flex_grow, 0);
  EXPECT_EQ(S("grow-[3]")->layout.flex_grow, 3);
  EXPECT_EQ(S("shrink-0")->layout.flex_shrink, 0);
  EXPECT_EQ(S("flex-shrink-0")->layout.flex_shrink, 0);
  EXPECT(len_is(S("basis-1/3")->layout.flex_basis, 0, 100.f / 3));
  EXPECT(len_is(S("basis-full")->layout.flex_basis, 0, 100));
  EXPECT(len_is(S("basis-8")->layout.flex_basis, 32));
  EXPECT(len_is(S("basis-sm")->layout.flex_basis, 384));
  // Grid templates.
  s = S("grid-cols-3");
  REQUIRE(s->layout.grid_template_columns);
  EXPECT_EQ(s->layout.grid_template_columns->count, 3);
  EXPECT(s->layout.grid_template_columns->tracks[0].max.kind == BreadthKind::Fr);
  EXPECT(s->layout.grid_template_columns == S("grid-cols-3 gap-2")->layout.grid_template_columns);  // interned
  EXPECT(!S("grid-cols-none")->layout.grid_template_columns);
  s = S("grid-cols-[0_1fr]");
  REQUIRE(s->layout.grid_template_columns);
  EXPECT_EQ(s->layout.grid_template_columns->count, 2);
  EXPECT(s->layout.grid_template_columns->tracks[0].min.kind == BreadthKind::Length);
  EXPECT(s->layout.grid_template_columns->tracks[1].max.kind == BreadthKind::Fr);
  s = S("grid-cols-[calc(var(--spacing)*4)_1fr]");
  REQUIRE(s->layout.grid_template_columns);
  EXPECT(len_is(s->layout.grid_template_columns->tracks[0].min.len, 16));
  s = S("grid-rows-[auto_auto_1fr]");
  REQUIRE(s->layout.grid_template_rows);
  EXPECT_EQ(s->layout.grid_template_rows->count, 3);
  s = S("grid-cols-[repeat(auto-fill,minmax(8rem,1fr))]");
  REQUIRE(s->layout.grid_template_columns);
  EXPECT(s->layout.grid_template_columns->repeat_at == 0 && s->layout.grid_template_columns->repeat_count == 1);
  s = S("auto-rows-min");
  REQUIRE(s->layout.grid_auto_rows);
  EXPECT(s->layout.grid_auto_rows->tracks[0].min.kind == BreadthKind::MinContent);
  EXPECT(S("auto-cols-fr")->layout.grid_auto_columns->tracks[0].max.kind == BreadthKind::Fr);
  EXPECT_EQ(S("grid-flow-col")->layout.grid_auto_flow, GridFlow::Column);
  EXPECT_EQ(S("grid-flow-row-dense")->layout.grid_auto_flow, GridFlow::RowDense);
  // Lines.
  s = S("col-span-2 row-start-1 row-span-2 col-start-2");
  EXPECT(s->layout.grid_column_start == (GridLine{2, 0}));
  EXPECT(s->layout.grid_column_end == (GridLine{0, 2}));
  EXPECT(s->layout.grid_row_start == (GridLine{1, 0}));
  EXPECT(s->layout.grid_row_end == (GridLine{0, 2}));
  s = S("col-span-full");
  EXPECT(s->layout.grid_column_start == (GridLine{1, 0}) && s->layout.grid_column_end == (GridLine{-1, 0}));
  s = S("col-[2/4]");
  EXPECT(s->layout.grid_column_start == (GridLine{2, 0}) && s->layout.grid_column_end == (GridLine{4, 0}));
  EXPECT(S("-col-start-1")->layout.grid_column_start == (GridLine{-1, 0}));
  EXPECT(S("col-auto")->layout.grid_column_start == (GridLine{0, 0}));
  // Alignment.
  EXPECT_EQ(S("justify-between")->layout.justify_content, Align::SpaceBetween);
  EXPECT_EQ(S("justify-start")->layout.justify_content, Align::FlexStart);
  EXPECT_EQ(S("items-end")->layout.align_items, Align::FlexEnd);
  EXPECT_EQ(S("items-baseline")->layout.align_items, Align::Baseline);
  EXPECT_EQ(S("self-stretch")->layout.align_self, Align::Stretch);
  EXPECT_EQ(S("content-center")->layout.align_content, Align::Center);
  EXPECT_EQ(S("justify-items-start")->layout.justify_items, Align::Start);
  EXPECT_EQ(S("justify-self-end")->layout.justify_self, Align::FlexEnd);
  s = S("place-items-center");
  EXPECT(s->layout.align_items == Align::Center && s->layout.justify_items == Align::Center);
  s = S("place-content-center");
  EXPECT(s->layout.align_content == Align::Center && s->layout.justify_content == Align::Center);
  s = S("place-self-end");
  EXPECT(s->layout.align_self == Align::End && s->layout.justify_self == Align::End);
  // Gaps.
  s = S("gap-4");
  EXPECT(len_is(s->layout.gap_row, 16) && len_is(s->layout.gap_column, 16));
  s = S("gap-x-2 gap-y-0.5");
  EXPECT(len_is(s->layout.gap_column, 8) && len_is(s->layout.gap_row, 2));
  EXPECT(len_is(S("gap-[3px]")->layout.gap_row, 3));
  EXPECT(len_is(S("gap-px")->layout.gap_row, 1));
}

TEST(ui_style_spacing_and_sizing) {
  const Style* s = S("p-4");
  for (u32 i = 0; i < 4; i++) EXPECT(len_is(s->layout.padding[i], 16));
  s = S("px-2.5 py-0.5 pt-1");
  EXPECT(len_is(s->layout.padding[SideLeft], 10) && len_is(s->layout.padding[SideRight], 10));
  EXPECT(len_is(s->layout.padding[SideTop], 4) && len_is(s->layout.padding[SideBottom], 2));
  EXPECT(len_is(S("ps-3")->layout.padding[SideLeft], 12));
  EXPECT(len_is(S("pe-3")->layout.padding[SideRight], 12));
  EXPECT(len_is(S("p-px")->layout.padding[SideTop], 1));
  EXPECT(len_is(S("p-[5px]")->layout.padding[SideTop], 5));
  EXPECT(len_is(S("pl-(--x)")->layout.padding[SideLeft], 0));  // undefined variable: initial
  s = S("mx-auto -mt-2 mb-[10%]");
  EXPECT(s->layout.margin[SideLeft].kind == LenKind::Auto && s->layout.margin[SideRight].kind == LenKind::Auto);
  EXPECT(len_is(s->layout.margin[SideTop], -8));
  EXPECT(len_is(s->layout.margin[SideBottom], 0, 10));
  EXPECT(len_is(S("-mx-1")->layout.margin[SideLeft], -4));
  EXPECT(len_is(S("m-0.5")->layout.margin[SideTop], 2));
  // Invalid spacing values are unknown.
  EXPECT(classes_compile("p-0.3")->unknown == 1 && classes_compile("p-01")->unknown == 1 && classes_compile("-p-1")->unknown == 1);
  s = S("w-64 h-full");
  EXPECT(len_is(s->layout.width, 256) && len_is(s->layout.height, 0, 100));
  s = S("size-9");
  EXPECT(len_is(s->layout.width, 36) && len_is(s->layout.height, 36));
  s = S("size-full");
  EXPECT(len_is(s->layout.width, 0, 100) && len_is(s->layout.height, 0, 100));
  EXPECT(len_is(S("w-1/2")->layout.width, 0, 50));
  EXPECT(len_is(S("w-3/4")->layout.width, 0, 75));
  EXPECT(len_is(S("w-px")->layout.width, 1));
  EXPECT(len_is(S("w-screen")->layout.width, 1280));
  EXPECT(len_is(S("h-screen")->layout.height, 800));
  EXPECT(len_is(S("h-svh")->layout.height, 800));
  EXPECT(len_is(S("min-h-dvh")->layout.min_height, 800));
  EXPECT(len_is(S("w-dvw")->layout.width, 1280));
  EXPECT_EQ(S("w-fit")->layout.width.kind, LenKind::FitContent);
  EXPECT_EQ(S("w-min")->layout.width.kind, LenKind::MinContent);
  EXPECT_EQ(S("max-w-max")->layout.max_width.kind, LenKind::MaxContent);
  EXPECT_EQ(S("w-auto")->layout.width.kind, LenKind::Auto);
  EXPECT_EQ(S("max-w-none")->layout.max_width.kind, LenKind::None);
  EXPECT(len_is(S("max-w-sm")->layout.max_width, 384));
  EXPECT(len_is(S("max-w-lg")->layout.max_width, 512));
  EXPECT(len_is(S("max-w-xs")->layout.max_width, 320));
  EXPECT(len_is(S("w-md")->layout.width, 448));
  EXPECT(len_is(S("max-w-screen-md")->layout.max_width, 768));
  EXPECT(len_is(S("max-w-prose")->layout.max_width, 520));  // 65ch, ch ~ 0.5em at 16px
  EXPECT(len_is(S("min-w-0")->layout.min_width, 0));
  EXPECT(len_is(S("min-w-[8rem]")->layout.min_width, 128));
  EXPECT(len_is(S("max-h-96")->layout.max_height, 384));
  EXPECT(len_is(S("w-[calc(100%-2rem)]")->layout.width, -32, 100));
  EXPECT(len_is(S("max-w-[calc(100%-2rem)]")->layout.max_width, -32, 100));
  EXPECT(len_is(S("w-[50%]")->layout.width, 0, 50));
  EXPECT(len_is(S("h-[calc(100%-1px)]")->layout.height, -1, 100));
  EXPECT(len_is(S("w-[calc(var(--spacing)*12)]")->layout.width, 48));
  EXPECT(len_is(S("w-[--spacing(3)]")->layout.width, 12));
  EXPECT(len_is(S("w-[min(100px,50px)]")->layout.width, 50));
  EXPECT(len_is(S("w-[2em] text-[20px]")->layout.width, 40));  // em against the own font size
  EXPECT(len_is(S("w-[10vw]")->layout.width, 128));
  EXPECT_NEAR(S("aspect-square")->layout.aspect_ratio, 1, 0);
  EXPECT_NEAR(S("aspect-video")->layout.aspect_ratio, 16.f / 9, 1e-6);
  EXPECT_NEAR(S("aspect-4/3")->layout.aspect_ratio, 4.f / 3, 1e-6);
  EXPECT_NEAR(S("aspect-[3/2]")->layout.aspect_ratio, 1.5f, 1e-6);
  EXPECT_EQ(S("aspect-auto")->layout.aspect_ratio, 0);
}

TEST(ui_style_typography_utilities) {
  const Style* s = S("text-sm");
  EXPECT(s->text.size == 14 && fabsf(s->text.line_height - 20) < 1e-3f);
  s = S("text-xs");
  EXPECT(s->text.size == 12 && fabsf(s->text.line_height - 16) < 1e-3f);
  s = S("text-base");
  EXPECT(s->text.size == 16 && fabsf(s->text.line_height - 24) < 1e-3f);
  s = S("text-2xl");
  EXPECT(s->text.size == 24 && fabsf(s->text.line_height - 32) < 1e-3f);
  const Str modes[] = {"", "dark"};
  for (Str mode : modes) {
    s = S("text-lg h-[calc(var(--text-lg)*var(--text-lg--line-height))]", 0, mode);
    EXPECT_NEAR(s->text.line_height, 26, 1e-3f);
    EXPECT(len_is(s->layout.height, s->text.line_height));
    s = S("text-3xl h-[calc(var(--text-3xl)*var(--text-3xl--line-height))]", 0, mode);
    EXPECT_NEAR(s->text.line_height, 38, 1e-3f);
    EXPECT(len_is(s->layout.height, s->text.line_height));
  }
  s = S("text-6xl");
  EXPECT(s->text.size == 60 && s->text.line_height == 60);
  s = S("text-sm/6");
  EXPECT(s->text.size == 14 && s->text.line_height == 24 && s->text.line_height_ratio == 0);
  s = S("text-sm/relaxed");
  EXPECT(s->text.size == 14 && fabsf(s->text.line_height - 14 * 1.625f) < 1e-3f);
  s = S("text-lg/[1.2]");
  EXPECT(fabsf(s->text.line_height - 18 * 1.2f) < 1e-3f);
  s = S("text-[0.8rem]");
  EXPECT(fabsf(s->text.size - 12.8f) < 1e-4f && fabsf(s->text.line_height - 12.8f * 1.5f) < 1e-3f);  // line-height untouched
  EXPECT_EQ(S("text-[13px]")->text.size, 13);
  EXPECT_NEAR(S("text-[80%]")->text.size, 12.8f, 1e-4);
  // leading-* sets --iw-leading, which text-* reads whatever the order.
  EXPECT_EQ(S("text-sm leading-none")->text.line_height, 14);
  EXPECT_EQ(S("leading-none md:text-sm")->text.line_height, 14);
  EXPECT_EQ(S("leading-6")->text.line_height, 24);
  EXPECT_NEAR(S("leading-tight")->text.line_height, 20, 1e-4);
  EXPECT_NEAR(S("leading-[1.1]")->text.line_height, 17.6f, 1e-4);
  EXPECT_EQ(S("leading-[30px]")->text.line_height, 30);
  // class merge: a later text-* size removes an earlier leading-* in the same chain.
  EXPECT_NEAR(S("leading-none text-sm")->text.line_height, 20, 1e-3);
  EXPECT_EQ(S("font-medium")->text.weight, 500);
  EXPECT_EQ(S("font-semibold")->text.weight, 600);
  EXPECT_EQ(S("font-black")->text.weight, 900);
  EXPECT_EQ(S("font-[450]")->text.weight, 450);
  EXPECT_EQ(S("font-mono")->text.family, FontFamily::Mono);
  EXPECT_EQ(S("font-serif")->text.family, FontFamily::Serif);
  EXPECT(S("italic")->text.italic);
  EXPECT(!S("italic not-italic")->text.italic);
  EXPECT_NEAR(S("tracking-tight text-sm")->text.letter_spacing, -0.35f, 1e-5);
  EXPECT_NEAR(S("tracking-widest")->text.letter_spacing, 1.6f, 1e-5);
  EXPECT_NEAR(S("-tracking-[0.5px]")->text.letter_spacing, -0.5f, 1e-5);
  EXPECT_EQ(S("text-center")->text.align, TextAlign::Center);
  EXPECT_EQ(S("text-end")->text.align, TextAlign::End);
  EXPECT_EQ(S("uppercase")->text.transform, TextTransform::Uppercase);
  EXPECT_EQ(S("capitalize")->text.transform, TextTransform::Capitalize);
  EXPECT_EQ(S("underline")->text.decoration_lines, DecorationUnderline);
  EXPECT_EQ(S("line-through")->text.decoration_lines, DecorationLineThrough);
  s = S("underline decoration-red-500 decoration-dashed decoration-2 underline-offset-4");
  EXPECT(s->text.decoration_color == hex(0xc9555a) && s->text.decoration_style == LineStyle::Dashed);
  EXPECT(s->text.decoration_thickness == 2 && s->text.underline_offset == 4);
  EXPECT_EQ(S("underline-offset-[3px]")->text.underline_offset, 3);
  s = S("truncate");
  EXPECT(s->layout.overflow_x == Overflow::Hidden && s->text_overflow == TextOverflow::Ellipsis &&
         s->text.white_space == WhiteSpace::NoWrap);
  s = S("line-clamp-2");
  EXPECT(s->line_clamp == 2 && s->layout.overflow_y == Overflow::Hidden && s->layout.display == Display::Block);
  EXPECT_EQ(S("line-clamp-2 line-clamp-none")->line_clamp, 0);
  EXPECT_EQ(S("whitespace-pre-wrap")->text.white_space, WhiteSpace::PreWrap);
  EXPECT_EQ(S("whitespace-pre")->text.white_space, WhiteSpace::Pre);
  EXPECT_EQ(S("whitespace-pre-line")->text.white_space, WhiteSpace::PreLine);
  EXPECT_EQ(S("text-nowrap")->text.white_space, WhiteSpace::NoWrap);
  // The stylesheet orders text-wrap before white-space, so whitespace-pre wins in either class order.
  EXPECT_EQ(S("whitespace-pre text-wrap")->text.white_space, WhiteSpace::Pre);
  EXPECT_EQ(S("text-wrap whitespace-pre")->text.white_space, WhiteSpace::Pre);
  EXPECT_EQ(S("text-balance")->text.white_space, WhiteSpace::Normal);
  EXPECT_EQ(S("break-all")->text.word_break, WordBreak::BreakAll);
  EXPECT_EQ(S("break-keep")->text.word_break, WordBreak::KeepAll);
  EXPECT_EQ(S("wrap-break-word")->text.overflow_wrap, OverflowWrap::BreakWord);
  EXPECT_EQ(S("break-words")->text.overflow_wrap, OverflowWrap::BreakWord);
  EXPECT_EQ(S("wrap-anywhere")->text.overflow_wrap, OverflowWrap::Anywhere);
  EXPECT(S("tabular-nums")->text.tabular_nums);
  EXPECT(!S("tabular-nums normal-nums")->text.tabular_nums);
  EXPECT_EQ(S("text-ellipsis")->text_overflow, TextOverflow::Ellipsis);
  EXPECT_EQ(S("text-box-trim-start")->text_box_trim, TextBoxTrim::Start);
  EXPECT_EQ(S("text-box-trim-end")->text_box_trim, TextBoxTrim::End);
  EXPECT_EQ(S("text-box-trim-both")->text_box_trim, TextBoxTrim::Both);
  // The last class of a group wins, even where CSS order (by name) would pick the other.
  EXPECT_EQ(S("text-box-trim-both text-box-trim-none")->text_box_trim, TextBoxTrim::None);
  EXPECT_EQ(S("text-box-trim-none text-box-trim-both")->text_box_trim, TextBoxTrim::Both);
  EXPECT_EQ(S("text-box-edge-cap")->text.text_box_edge, TextBoxEdge::Cap);
  EXPECT_EQ(S("text-box-edge-text text-box-edge-cap")->text.text_box_edge, TextBoxEdge::Cap);
  EXPECT_EQ(S("text-box-edge-cap text-box-edge-text")->text.text_box_edge, TextBoxEdge::Text);
}

TEST(ui_style_selection_theme_tokens) {
  for (int dark = 0; dark <= 1; ++dark) {
    Doc d;
    Element* root = d.add(nullptr, dark ? Str("dark") : Str());
    Element* region = d.add(root, "selection:bg-selection selection:text-selection-foreground");
    Element* plain = d.add(region, "bg-white");
    Element* custom = d.add(region, "bg-white selection:bg-primary/30");
    Element* outside = d.add(root, "bg-white");
    d.resolve();
    EXPECT_EQ(plain->style->text.selection_bg, hex(dark ? 0x11224a : 0xbed0f6));
    EXPECT_EQ(plain->style->text.selection_fg, hex(dark ? 0xfafafa : 0x09090b));
    EXPECT_EQ(custom->style->text.selection_bg, hexa(dark ? 0x3b82f6 : 0x2563eb, 0.3f));
    EXPECT_EQ(custom->style->text.selection_fg, plain->style->text.selection_fg);
    EXPECT_EQ(plain->style->background, hex(0xffffff));
    EXPECT_EQ(custom->style->background, plain->style->background);
    EXPECT_EQ(outside->style->text.selection_bg.a, 0);
    EXPECT_EQ(outside->style->text.selection_fg.a, 0);
  }
}

TEST(ui_style_color_utilities) {
  const Style* s = S("bg-primary text-primary-foreground");
  EXPECT_EQ(s->background, hex(0x2563eb));
  EXPECT_EQ(s->text.color, hex(0xeff6ff));
  EXPECT_EQ(S("bg-primary/90")->background, col(0x25, 0x63, 0xeb, 230));
  EXPECT_EQ(S("bg-black/50")->background, col(0, 0, 0, 128));
  EXPECT_EQ(S("bg-red-500/[0.15]")->background, col(0xc9, 0x55, 0x5a, 38));
  EXPECT_EQ(S("bg-red-500/[15%]")->background, col(0xc9, 0x55, 0x5a, 38));
  EXPECT_EQ(S("bg-white/12.5")->background, col(255, 255, 255, 32));
  EXPECT_EQ(S("bg-white/13")->background, col(255, 255, 255, 33));
  EXPECT_EQ(classes_compile("bg-red-500/13.3")->unknown, 1);  // bare opacity modifiers are multiples of 0.25
  EXPECT_EQ(S("bg-[#0f172a]")->background, hex(0x0f172a));
  EXPECT_EQ(S("bg-[oklch(0.205_0_0)]")->background, hex(0x171717));
  EXPECT_EQ(S("bg-[rgb(255,0,0)]")->background, hex(0xff0000));
  EXPECT_EQ(S("bg-[hsl(0_100%_50%)]/50")->background, col(255, 0, 0, 128));
  EXPECT_EQ(S("[--my-bg:#123456] bg-(--my-bg)")->background, hex(0x123456));
  EXPECT_EQ(S("[--my-bg:#123456] bg-[var(--my-bg)]")->background, hex(0x123456));
  EXPECT_EQ(S("bg-[var(--missing,#abcdef)]")->background, hex(0xabcdef));
  EXPECT_EQ(S("bg-[color:var(--missing,#abcdef)]")->background, hex(0xabcdef));
  EXPECT_EQ(S("bg-(--missing)")->background.a, 0);  // invalid at computed value time: transparent
  EXPECT_EQ(S("bg-transparent")->background.a, 0);
  EXPECT_EQ(S("text-red-500 bg-current")->background, hex(0xc9555a));
  EXPECT_EQ(S("text-blue-500 border-current border")->border_color[0], hex(0x3881d6));
  EXPECT_EQ(S("bg-destructive")->background, hex(0xef4444));
  EXPECT_EQ(S("text-muted-foreground")->text.color, hex(0x71717a));
  EXPECT_EQ(S("bg-sidebar-accent")->background, hex(0xf4f4f5));
  EXPECT_EQ(S("bg-chart-1")->background, hex(0xe76e50));
  EXPECT_EQ(S("text-white")->text.color, hex(0xffffff));
  EXPECT_EQ(S("text-black/40")->text.color, col(0, 0, 0, 102));
  EXPECT_EQ(S("bg-[CanvasText]")->background, hex(0));
  // Borders by side.
  s = S("border border-red-500 border-t-blue-500 border-x-transparent");
  EXPECT(s->border_color[SideTop] == hex(0x3881d6) && s->border_color[SideBottom] == hex(0xc9555a));
  EXPECT(s->border_color[SideLeft].a == 0 && s->border_color[SideRight].a == 0);
  EXPECT_EQ(S("border-l-red-500")->border_color[SideLeft], hex(0xc9555a));
  EXPECT_EQ(S("border-input")->border_color[0], hex(0xe4e4e7));
  // SVG paint, caret, accent, placeholder, selection.
  EXPECT_EQ(S("text-red-500 fill-current")->text.fill, hex(0xc9555a));
  EXPECT_EQ(S("fill-primary")->text.fill, hex(0x2563eb));
  EXPECT_EQ(S("stroke-border")->text.stroke, hex(0xe4e4e7));
  EXPECT_EQ(S("stroke-2")->text.stroke_width, 2);
  EXPECT_EQ(S("stroke-[1.5]")->text.stroke_width, 1.5f);
  EXPECT_EQ(S("fill-none")->text.fill.a, 0);
  EXPECT_EQ(S("text-green-500", 0, "", Tag::Icon)->text.stroke, hex(0x41963f));  // inkwell icons: stroke="currentColor"
  EXPECT_EQ(S("caret-red-500")->text.caret, hex(0xc9555a));
  EXPECT_EQ(S("accent-blue-500")->text.accent, hex(0x3881d6));
  EXPECT_EQ(S("placeholder:text-muted-foreground")->text.placeholder, hex(0x71717a));
  EXPECT_EQ(S("placeholder-red-500")->text.placeholder, hex(0xc9555a));
  EXPECT_EQ(S("text-black")->text.placeholder, col(0, 0, 0, 128));  // preflight: currentcolor at 50%
  s = S("selection:bg-primary selection:text-primary-foreground");
  EXPECT(s->text.selection_bg == hex(0x2563eb) && s->text.selection_fg == hex(0xeff6ff));
  EXPECT_EQ(s->background.a, 0);
  // Decoration color with opacity.
  EXPECT_EQ(S("underline decoration-red-500/50")->text.decoration_color, col(0xc9, 0x55, 0x5a, 128));
  // color-mix() of two colors.
  EXPECT_EQ(S("bg-[color-mix(in_oklab,black,white)]")->background, hex(0x636363));
  // Opacity modifiers from variables: color-mix() percentages.
  EXPECT_EQ(S("[--a:50%] bg-black/(--a)")->background, col(0, 0, 0, 128));
  EXPECT_EQ(S("[--a:25%] bg-primary/(--a)")->background, col(0x25, 0x63, 0xeb, 64));
  EXPECT_EQ(S("[--a:0.25] bg-primary/(--a)")->background.a, 0);  // a number: invalid
  EXPECT_EQ(S("bg-black/[var(--missing,40%)]")->background, col(0, 0, 0, 102));
  EXPECT_EQ(S("[--a:20%] border border-red-500/(--a)")->border_color[0], col(0xc9, 0x55, 0x5a, 51));
  EXPECT_EQ(S("bg-black/(--missing)")->background.a, 0);
}

TEST(ui_style_border_radius_utilities) {
  const Style* s = S("border");
  for (u32 i = 0; i < 4; i++) EXPECT_EQ(s->layout.border[i], 1);
  EXPECT_EQ(s->border_style, LineStyle::Solid);
  EXPECT_EQ(S("border-2")->layout.border[0], 2);
  EXPECT_EQ(S("border-[3px]")->layout.border[2], 3);
  EXPECT_EQ(S("border border-0")->layout.border[1], 0);
  s = S("border-t border-b-2");
  EXPECT(s->layout.border[SideTop] == 1 && s->layout.border[SideBottom] == 2 && s->layout.border[SideLeft] == 0);
  s = S("border-x");
  EXPECT(s->layout.border[SideLeft] == 1 && s->layout.border[SideRight] == 1 && s->layout.border[SideTop] == 0);
  s = S("border-y-4");
  EXPECT(s->layout.border[SideTop] == 4 && s->layout.border[SideBottom] == 4 && s->layout.border[SideLeft] == 0);
  EXPECT_EQ(S("border-s-2")->layout.border[SideLeft], 2);
  EXPECT_EQ(S("border-e")->layout.border[SideRight], 1);
  EXPECT_EQ(S("border-dashed border")->border_style, LineStyle::Dashed);
  EXPECT_EQ(S("border border-dotted")->border_style, LineStyle::Dotted);
  EXPECT_EQ(S("border-double")->border_style, LineStyle::Double);
  s = S("border border-none");
  EXPECT(s->border_style == LineStyle::None && s->layout.border[0] == 0);
  EXPECT_EQ(S("border-hidden border-2")->layout.border[0], 0);
  // Radii: inkwell ui maps sm..4xl to multiples of --radius (0.625rem = 10px).
  EXPECT_NEAR(S("rounded-md")->radius[0], 8, 1e-4);
  EXPECT_NEAR(S("rounded-lg")->radius[1], 10, 1e-4);
  EXPECT_NEAR(S("rounded-xl")->radius[2], 14, 1e-4);
  EXPECT_NEAR(S("rounded-sm")->radius[3], 6, 1e-4);
  EXPECT_NEAR(S("rounded-2xl")->radius[0], 16, 1e-4);
  EXPECT_EQ(S("rounded-xs")->radius[0], 2);
  EXPECT_EQ(S("rounded")->radius[0], 4);
  EXPECT_EQ(S("rounded-none")->radius[0], 0);
  EXPECT(S("rounded-full")->radius[0] > 1e6f);
  EXPECT_EQ(S("rounded-[2px]")->radius[3], 2);
  EXPECT(S("rounded-[50%]")->radius[0] > 1e6f);
  EXPECT_NEAR(S("[--radius:1rem] rounded-lg")->radius[0], 16, 1e-4);
  s = S("rounded-t-lg");
  EXPECT(s->radius[CornerTopLeft] == 10 && s->radius[CornerTopRight] == 10 && s->radius[CornerBottomLeft] == 0);
  s = S("rounded-md rounded-l-none");
  EXPECT(s->radius[CornerTopLeft] == 0 && s->radius[CornerBottomLeft] == 0 && s->radius[CornerTopRight] == 8);
  s = S("rounded-l-none rounded-md");  // class merge: the later rounded removes rounded-l
  EXPECT(s->radius[CornerTopLeft] == 8 && s->radius[CornerBottomLeft] == 8);
  s = S("rounded-r-md");
  EXPECT(s->radius[CornerTopRight] == 8 && s->radius[CornerBottomRight] == 8 && s->radius[CornerTopLeft] == 0);
  s = S("rounded-b-xl");
  EXPECT(s->radius[CornerBottomLeft] == 14 && s->radius[CornerBottomRight] == 14 && s->radius[CornerTopLeft] == 0);
  EXPECT_EQ(S("rounded-tl-sm")->radius[CornerTopLeft], 6);
  EXPECT_EQ(S("rounded-br-[3px]")->radius[CornerBottomRight], 3);
  s = S("rounded-s-lg");
  EXPECT(s->radius[CornerTopLeft] == 10 && s->radius[CornerBottomLeft] == 10 && s->radius[CornerTopRight] == 0);
}

TEST(ui_scrollbar_fix_width_and_unresolved_color) {
  EXPECT_EQ(S("scrollbar-thin no-scrollbar")->scrollbar->hidden, 3);
  EXPECT_EQ(S("no-scrollbar scrollbar-thin")->scrollbar->hidden, 0);
  const ScrollbarStyle* sb = S("scrollbar-thumb-red-500 scrollbar-hover:scrollbar-thumb-[var(--missing)]")->scrollbar;
  REQUIRE(sb);
  EXPECT_EQ(sb->thumb_set, 7);
  EXPECT_EQ(sb->thumb[2], sb->thumb[0]);
}

TEST(ui_scrollbar_fix_contributed_inherit) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Str classes = "scrollbar-thumb-red-500 hover:scrollbar-thumb-blue-500 *:scrollbar-thumb-inherit";
  Element* a = d.add(root, classes);
  Element* b = d.add(root, classes);
  Element* ac = d.add(a, ""), *bc = d.add(b, "");
  for (u32 i = 0; i < 2; ++i) {
    a->state = i ? StateHover : 0;
    b->state = i ? 0 : StateHover;
    mark_dirty(a, DirtyStyle);
    mark_dirty(b, DirtyStyle);
    d.resolve();
    REQUIRE(ac->style->scrollbar && bc->style->scrollbar);
    EXPECT_EQ(ac->style->scrollbar->thumb[0], a->style->scrollbar->thumb[0]);
    EXPECT_EQ(bc->style->scrollbar->thumb[0], b->style->scrollbar->thumb[0]);
  }
}

TEST(ui_scrollbar_fix_query_width) {
  Doc d;
  Element* c = d.add(nullptr, "@container overflow-auto scrollbar-gutter-stable");
  Element* child = d.add(c, "@[95px]:p-4");
  d.resolve();
  c->rect = {0, 0, 100, 100};
  c->gutters = GutterRight;
  d.resolve({.recheck_containers = true});
  EXPECT(len_is(child->style->layout.padding[0], 0));
}

TEST(ui_style_scrollbar_declarations) {
  EXPECT(!S("overflow-auto p-2")->scrollbar);
  const ScrollbarStyle* bars = S("overflow-auto scrollbar-thin scrollbar-hover:scrollbar-w-3 scrollbar-gutter-stable")->scrollbar;
  REQUIRE(bars);
  EXPECT_EQ(bars->gutter, ScrollbarGutter::Stable);
  EXPECT_EQ(bars->gutter_size(1), 6.f);
  EXPECT_EQ(bars->size[ScrollbarHovered][1], 12.f);
  EXPECT(bars == S("p-2 overflow-auto scrollbar-thin scrollbar-hover:scrollbar-w-3 scrollbar-gutter-stable")->scrollbar);
}

TEST(ui_style_shadow_ring_outline) {
  EXPECT(!S("ring-ring/50")->shadows);  // a ring color alone draws nothing
  const Style* s = S("shadow-xs");
  REQUIRE(s->shadows && s->shadows->count == 1);
  const Shadow& l = s->shadows->layers[0];
  EXPECT(l.x == 0 && l.y == 2 && l.blur == 4 && l.spread == -2 && l.color == col(0, 0, 0, 26) && !l.inset);
  s = S("shadow-md");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].y == 5 && s->shadows->layers[0].spread == -4);
  EXPECT(S("shadow-md") == S("shadow-md"));  // interned
  EXPECT(S("shadow-md")->shadows == S("shadow-md p-2")->shadows);
  s = S("shadow-md shadow-red-500/20");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT_EQ(s->shadows->layers[0].color, col(0xc9, 0x55, 0x5a, 51));
  s = S("shadow-lg/20");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT_EQ(s->shadows->layers[0].color.a, 51);
  EXPECT(!S("shadow-sm shadow-none")->shadows);
  s = S("shadow-[0_0_0_1px_red]");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].spread == 1 && s->shadows->layers[0].color == hex(0xff0000));
  s = S("shadow-[0_2px_4px_var(--missing,#ff0000)]");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].y == 2 && s->shadows->layers[0].color == hex(0xff0000));
  s = S("inset-shadow-sm");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].inset && s->shadows->layers[0].y == 3);
  // Rings: spread = width + offset, color ring or currentColor.
  s = S("ring-2 text-red-500");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].spread == 2 && s->shadows->layers[0].color == hex(0xc9555a));
  s = S("ring ring-blue-500");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].spread == 1 && s->shadows->layers[0].color == hex(0x3881d6));
  s = S("ring-[3px] ring-ring/50");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].spread == 3 && s->shadows->layers[0].color == col(0x3b, 0x82, 0xf6, 128));
  s = S("ring-2 ring-offset-2 ring-blue-500 ring-offset-background");
  REQUIRE(s->shadows && s->shadows->count == 2);
  EXPECT(s->shadows->layers[0].spread == 2 && s->shadows->layers[0].color == hex(0xfafafa));  // offset first
  EXPECT(s->shadows->layers[1].spread == 4 && s->shadows->layers[1].color == hex(0x3881d6));
  s = S("ring-inset ring-2 ring-black");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].inset);
  s = S("inset-ring-2 inset-ring-red-500");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT(s->shadows->layers[0].inset && s->shadows->layers[0].color == hex(0xc9555a));
  // Composition order: inset shadow, inset ring, ring offset, ring, shadow (first paints on top).
  s = S("shadow-xs ring-1 ring-black inset-shadow-2xs");
  REQUIRE(s->shadows && s->shadows->count == 3);
  EXPECT(s->shadows->layers[0].inset && s->shadows->layers[1].spread == 1 && s->shadows->layers[2].y == 2 &&
         s->shadows->layers[2].blur == 4);
  EXPECT(!S("ring-0")->shadows);
  // Outline (the component's base layer sets outline-ring/50 everywhere).
  s = S("outline-2");
  EXPECT(s->outline_style == LineStyle::Solid && s->outline_width == 2 && s->outline_color == col(0x3b, 0x82, 0xf6, 128));
  s = S("outline");
  EXPECT(s->outline_style == LineStyle::Solid && s->outline_width == 1);
  s = S("outline-none");
  EXPECT(s->outline_style == LineStyle::None && s->outline_width == 0);
  EXPECT_EQ(S("outline-hidden")->outline_style, LineStyle::None);
  s = S("outline-dashed outline-2 outline-offset-2 outline-red-500");
  EXPECT(s->outline_style == LineStyle::Dashed && s->outline_width == 2 && s->outline_offset == 2 &&
         s->outline_color == hex(0xc9555a));
  // outline-none sets --iw-outline-style, which a later outline width reads: still none.
  EXPECT_EQ(S("outline-none focus-visible:outline-2", StateFocusVisible)->outline_style, LineStyle::None);
  EXPECT_EQ(S("outline-none focus-visible:outline-solid focus-visible:outline-2", StateFocusVisible)->outline_style, LineStyle::Solid);
  EXPECT_EQ(S("-outline-offset-1")->outline_offset, -1);
  EXPECT_EQ(S("outline-[3px]")->outline_width, 3);
}

TEST(ui_style_transform_utilities) {
  const Style* s = S("translate-x-1/2 -translate-y-1/2");
  EXPECT(len_is(s->transform.translate_x, 0, 50) && len_is(s->transform.translate_y, 0, -50) && s->has_transform);
  EXPECT(len_is(S("translate-y-0.5")->transform.translate_y, 2));
  EXPECT(len_is(S("translate-x-[-50%]")->transform.translate_x, 0, -50));
  EXPECT(len_is(S("-translate-x-px")->transform.translate_x, -1));
  EXPECT(len_is(S("translate-x-full")->transform.translate_x, 0, 100));
  s = S("translate-3");
  EXPECT(len_is(s->transform.translate_x, 12) && len_is(s->transform.translate_y, 12));
  EXPECT(!S("translate-x-4 translate-none")->has_transform);
  s = S("scale-95");
  EXPECT(s->transform.scale_x == 0.95f && s->transform.scale_y == 0.95f);
  s = S("scale-x-50");
  EXPECT(s->transform.scale_x == 0.5f && s->transform.scale_y == 1);
  EXPECT_EQ(S("scale-[1.02]")->transform.scale_x, 1.02f);
  EXPECT_EQ(S("-scale-100")->transform.scale_y, -1);
  EXPECT_EQ(S("rotate-45")->transform.rotate, 45);
  EXPECT_EQ(S("-rotate-90")->transform.rotate, -90);
  EXPECT_EQ(S("rotate-[30deg]")->transform.rotate, 30);
  EXPECT_NEAR(S("rotate-[0.5turn]")->transform.rotate, 180, 1e-4);
  EXPECT_EQ(S("skew-x-12")->transform.skew_x, 12);
  EXPECT_EQ(S("-skew-y-3")->transform.skew_y, -3);
  s = S("origin-top-left");
  EXPECT(len_is(s->transform.origin_x, 0, 0) && len_is(s->transform.origin_y, 0, 0));
  s = S("origin-bottom");
  EXPECT(len_is(s->transform.origin_x, 0, 50) && len_is(s->transform.origin_y, 0, 100));
  s = S("origin-[20%_30px]");
  EXPECT(len_is(s->transform.origin_x, 0, 20) && len_is(s->transform.origin_y, 30));
  s = S("[--o:top_right] origin-(--o)");
  EXPECT(len_is(s->transform.origin_x, 0, 100) && len_is(s->transform.origin_y, 0, 0));
  EXPECT(!S("p-4")->has_transform);
  // Variables in numeric utilities.
  EXPECT_EQ(S("[--r:45deg] rotate-(--r)")->transform.rotate, 45);
  EXPECT_NEAR(S("[--r:0.25turn] rotate-(--r)")->transform.rotate, 90, 1e-4);
  EXPECT_EQ(S("[--s:150%] scale-(--s)")->transform.scale_x, 1.5f);
  EXPECT_EQ(S("[--s:2] scale-x-(--s)")->transform.scale_x, 2);
  EXPECT_EQ(S("[--k:12deg] skew-x-(--k)")->transform.skew_x, 12);
  EXPECT_EQ(S("[--z:5] z-(--z)")->z_index, 5);
  EXPECT_EQ(S("[--o:-1] order-(--o)")->layout.order, -1);
  EXPECT_EQ(S("[--g:2] grow-(--g)")->layout.flex_grow, 2);
  EXPECT_NEAR(S("[--a:16/9] aspect-(--a)")->layout.aspect_ratio, 16.f / 9, 1e-5);
  EXPECT_EQ(S("[--b:4px] blur-(--b)")->blur, 4);
  EXPECT_EQ(S("[--n:3] line-clamp-(--n)")->line_clamp, 3);
  EXPECT_EQ(S("[--w:3px] border-(length:--w)")->layout.border[0], 3);
  EXPECT_EQ(S("[--w:2px] outline-(length:--w)")->outline_width, 2);
  EXPECT_EQ(S("[--w:5px] outline-offset-(--w)")->outline_offset, 5);
  const Style* ring = S("[--w:2px] ring-(length:--w) ring-black");
  REQUIRE(ring->shadows && ring->shadows->count == 1);
  EXPECT_EQ(ring->shadows->layers[0].spread, 2);
  EXPECT_EQ(S("[--u:0.25rem] underline-offset-(--u)")->text.underline_offset, 4);
}

TEST(ui_style_transition_animation_utilities) {
  const Style* s = S("transition");
  EXPECT(s->transition_props & TransitionBackground && s->transition_props & TransitionOpacity &&
         s->transition_props & TransitionTransform && !(s->transition_props & TransitionWidth));
  EXPECT(s->transition_ms == 150 && s->transition_easing.x1 == 0.4f && s->transition_easing.x2 == 0.2f);
  s = S("transition-colors duration-200 ease-linear");
  EXPECT(s->transition_props & TransitionColor && !(s->transition_props & TransitionOpacity));
  EXPECT(s->transition_ms == 200 && s->transition_easing.x1 == 0 && s->transition_easing.y2 == 1);
  EXPECT_EQ(S("duration-200 transition")->transition_ms, 200);  // transition reads --iw-duration
  EXPECT_EQ(S("transition-all duration-1000")->transition_props, (u32)TransitionAll);
  s = S("transition-[color,box-shadow]");
  EXPECT_EQ(s->transition_props, (u32)(TransitionColor | TransitionShadow));
  EXPECT_EQ(S("transition-[width,height,padding]")->transition_props, (u32)(TransitionWidth | TransitionHeight | TransitionPadding));
  EXPECT_EQ(S("transition-[left,right,width]")->transition_props, (u32)(TransitionInset | TransitionWidth));
  EXPECT_EQ(S("transition-[translate,scale,opacity]")->transition_props, (u32)(TransitionTransform | TransitionOpacity));
  EXPECT_EQ(S("transition-opacity")->transition_props, (u32)TransitionOpacity);
  EXPECT_EQ(S("transition-transform")->transition_props, (u32)TransitionTransform);
  EXPECT_EQ(S("transition-shadow")->transition_props, (u32)TransitionShadow);
  EXPECT_EQ(S("transition transition-none")->transition_props, 0);
  EXPECT_EQ(S("delay-150")->transition_delay_ms, 150);
  EXPECT_EQ(S("duration-[2s]")->transition_ms, 2000);
  s = S("transition ease-[cubic-bezier(0.95,0.05,0.795,0.035)]");
  EXPECT(s->transition_easing.x1 == 0.95f && s->transition_easing.y2 == 0.035f);
  EXPECT_EQ(S("transition ease-in-out")->transition_easing.x1, 0.4f);
  // Animations.
  s = S("animate-spin");
  EXPECT(s->animation.name == AnimationName::Spin && s->animation.duration_ms == 1000 && s->animation.iterations == 0 &&
         s->animation.easing.x1 == 0 && s->animation.easing.y1 == 0);
  s = S("animate-pulse");
  EXPECT(s->animation.name == AnimationName::Pulse && s->animation.duration_ms == 2000 && s->animation.easing.x2 == 0.6f);
  s = S("animate-in fade-in-0 zoom-in-95 duration-200");
  EXPECT(s->animation.name == AnimationName::Enter && s->animation.opacity == 0 && s->animation.scale == 0.95f &&
         s->animation.duration_ms == 200 && s->animation.iterations == 1);
  EXPECT_EQ(S("animate-in")->animation.duration_ms, 180);
  s = S("animate-out fade-out-0 zoom-out-95 slide-out-to-top-2");
  EXPECT(s->animation.name == AnimationName::Exit && s->animation.opacity == 0 && len_is(s->animation.translate_y, -8));
  EXPECT_EQ(s->animation.duration_ms, 120);
  EXPECT(len_is(S("animate-in slide-in-from-left-52")->animation.translate_x, -208));
  EXPECT(len_is(S("animate-in slide-in-from-right-2")->animation.translate_x, 8));
  EXPECT(len_is(S("animate-in slide-in-from-top")->animation.translate_y, 0, -100));
  EXPECT(len_is(S("animate-in slide-in-from-bottom-[48%]")->animation.translate_y, 0, 48));
  EXPECT_EQ(S("animate-in fade-in")->animation.opacity, 0);
  EXPECT_EQ(S("animate-in fade-in-50")->animation.opacity, 0.5f);
  EXPECT_EQ(S("animate-in spin-in-12")->animation.rotate, 12);
  EXPECT_EQ(S("animate-in delay-150")->animation.delay_ms, 150);
  EXPECT_EQ(S("animate-in ease-out")->animation.easing.x1, 0);
  s = S("animate-accordion-down");
  EXPECT(s->animation.name == AnimationName::AccordionDown && s->animation.duration_ms == 200);
  EXPECT_EQ(S("animate-collapsible-up")->animation.name, AnimationName::CollapsibleUp);
  EXPECT_EQ(S("animate-collapsible-up")->animation.duration_ms, 150);
  s = S("animate-accordion-up ease-linear duration-300");
  EXPECT_EQ(s->animation.duration_ms, 300);
  EXPECT(s->animation.easing.x1 == s->animation.easing.y1 && s->animation.easing.x2 == s->animation.easing.y2);
  s = S("animate-caret-blink");
  EXPECT(s->animation.name == AnimationName::CaretBlink && s->animation.duration_ms == 1250 && s->animation.iterations == 0);
  EXPECT_EQ(S("animate-spin animate-none")->animation.name, AnimationName::None);
  EXPECT_EQ(S("animate-in animation-duration-300")->animation.duration_ms, 300);
  // Arbitrary animations over the built-in keyframes.
  s = S("animate-[spin_2s_linear_infinite]");
  EXPECT(s->animation.name == AnimationName::Spin && s->animation.duration_ms == 2000 && s->animation.iterations == 0 &&
         s->animation.easing.x1 == 0 && s->animation.easing.y2 == 1);
  s = S("animate-[bounce_1s_ease-in-out_250ms_3]");
  EXPECT(s->animation.name == AnimationName::Bounce && s->animation.delay_ms == 250 && s->animation.iterations == 3);
  EXPECT_EQ(classes_compile("animate-[wiggle_1s]")->unknown, 1);  // no such keyframes
  // Times, easings and opacities from variables.
  EXPECT_EQ(S("[--d:300ms] transition duration-(--d)")->transition_ms, 300);
  EXPECT_EQ(S("transition duration-[var(--missing,0.5s)]")->transition_ms, 500);
  EXPECT_EQ(S("[--dl:1s] delay-(--dl)")->transition_delay_ms, 1000);
  EXPECT_EQ(S("[--e:linear] transition ease-(--e)")->transition_easing.x1, 0);
  EXPECT_EQ(S("[--d:2s] animate-in duration-(--d)")->animation.duration_ms, 2000);
  EXPECT_NEAR(S("[--o:40%] opacity-(--o)")->opacity, 0.4f, 1e-6);
  EXPECT_EQ(S("[--o:0.25] opacity-(--o)")->opacity, 0.25f);
  EXPECT_EQ(S("opacity-(--missing)")->opacity, 1);
}

TEST(ui_style_interactivity_and_ignored) {
  EXPECT_EQ(S("cursor-pointer")->cursor, CursorKind::Pointer);
  EXPECT_EQ(S("cursor-not-allowed")->cursor, CursorKind::NotAllowed);
  EXPECT_EQ(S("cursor-e-resize")->cursor, CursorKind::EResize);
  EXPECT_EQ(S("pointer-events-none")->pointer_events, PointerEvents::None);
  EXPECT_EQ(S("select-none")->user_select, UserSelect::None);
  EXPECT_EQ(S("select-all")->user_select, UserSelect::All);
  EXPECT_EQ(S("touch-none")->touch_action, TouchAction::None);
  EXPECT_EQ(S("touch-pan-x")->touch_action, TouchAction::PanX);
  EXPECT_EQ(S("touch-pan-down")->touch_action, TouchAction::PanY);
  EXPECT_EQ(S("p-1")->touch_action, TouchAction::Auto);
  EXPECT(S("field-sizing-content")->field_sizing_content);
  EXPECT_EQ(S("blur-sm")->blur, 8);
  EXPECT_EQ(S("blur-[2px]")->blur, 2);
  EXPECT_EQ(S("blur-sm blur-none")->blur, 0);
  EXPECT_EQ(S("backdrop-blur-sm")->backdrop_blur, 8);
  EXPECT_EQ(S("backdrop-blur")->backdrop_blur, 8);
  EXPECT_EQ(S("opacity-50")->opacity, 0.5f);
  EXPECT_EQ(S("opacity-[0.15]")->opacity, 0.15f);
  EXPECT_EQ(S("opacity-[15%]")->opacity, 0.15f);
  EXPECT_EQ(S("opacity-0")->opacity, 0);
  // object-fit and object-position (Img elements).
  EXPECT_EQ(S("object-cover")->object_fit, ObjectFit::Cover);
  EXPECT_EQ(S("object-scale-down")->object_fit, ObjectFit::ScaleDown);
  EXPECT_EQ(S("p-1")->object_fit, ObjectFit::Fill);
  EXPECT(S("p-1")->object_x() == len_pct(50) && S("p-1")->object_y() == len_pct(50));
  EXPECT(S("object-left-top")->object_x() == len_pct(0) && S("object-left-top")->object_y() == len_pct(0));
  EXPECT(S("object-bottom-right")->object_x() == len_pct(100) && S("object-bottom-right")->object_y() == len_pct(100));
  EXPECT(S("object-top")->object_x() == len_pct(50) && S("object-top")->object_y() == len_pct(0));
  EXPECT(S("object-[25%_75%]")->object_x() == len_pct(25) && S("object-[25%_75%]")->object_y() == len_pct(75));
  EXPECT(S("object-[right_10px]")->object_x() == len_pct(100) && S("object-[right_10px]")->object_y() == len_px(10));
  EXPECT(S("object-contain object-center")->object_fit == ObjectFit::Contain);
  const Gradient* no_repeat = S("bg-no-repeat bg-[linear-gradient(red,blue)]")->gradient;
  REQUIRE(no_repeat);
  EXPECT(no_repeat->repeat == BgRepeat::None);
  // Accepted and ignored: counted, no effect, never "unknown".
  const char* ignored[] = {"resize-none", "scroll-my-1", "scroll-px-1", "scroll-smooth", "touch-pinch-zoom",
                           "will-change-transform", "snap-x", "snap-mandatory", "overscroll-contain", "list-image-none",
                           "appearance-none", "bg-origin-padding", "mix-blend-multiply",
                           "contain-content", "columns-2", "bg-[url(/a.png)]", "drop-shadow-md"};
  for (const char* c : ignored) {
    const ClassSet* one = classes_compile(cstr(c));
    EXPECTF(one->unknown == 0 && one->ignored == 1 && one->rule_count == 0, "%s: unknown %d ignored %d rules %d", c,
            one->unknown, one->ignored, one->rule_count);
  }
  // Pseudo-elements we do not style are ignored too.
  EXPECT_EQ(classes_compile("file:border-0 file:bg-transparent")->ignored, 2);
  // Unknown classes are counted.
  const ClassSet* set = classes_compile(Str("bg-nope-500 text-[nope] fooo p-4"));
  EXPECT_EQ(set->unknown, 3);
  EXPECT_EQ(set->utilities, 1);
}

TEST(ui_style_lists) {
  EXPECT_EQ(S("list-disc")->text.list_type, ListStyleType::Disc);
  EXPECT_EQ(S("list-decimal")->text.list_type, ListStyleType::Decimal);
  EXPECT_EQ(S("list-disc list-none")->text.list_type, ListStyleType::None);
  EXPECT_EQ(S("list-[upper-roman]")->text.list_type, ListStyleType::UpperRoman);
  EXPECT_EQ(S("[list-style-type:lower-alpha]")->text.list_type, ListStyleType::LowerAlpha);
  EXPECT(S("list-inside")->text.list_inside);
  EXPECT(!S("list-inside list-outside")->text.list_inside);
  EXPECT(S("[list-style:inside_square]")->text.list_inside);
  EXPECT_EQ(S("[list-style:inside_square]")->text.list_type, ListStyleType::Square);
  EXPECT(S("list-item")->layout.list_item);
  EXPECT_EQ(S("list-item")->layout.display, Display::Block);
  EXPECT(!S("list-item flex")->layout.list_item);
  EXPECT(!S("p-1")->layout.list_item);
  const char* compiled[] = {"list-disc", "list-none", "list-inside", "list-item"};
  for (const char* c : compiled) {
    const ClassSet* one = classes_compile(cstr(c));
    EXPECTF(one->unknown == 0 && one->ignored == 0 && one->rule_count == 1, "%s", c);
  }
  // A list item always gets a ::marker style: the item's text with tabular numbers, restyled by
  // marker: (on the item or an ancestor). Example: <ul class="marker:text-red-500">
  // gives its items red bullets and keeps their text color.
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* ul = d.add(root, "list-disc marker:text-red-500");
  Element* li = d.add(ul, "list-item text-blue-500");
  Element* own = d.add(root, "list-item marker:text-green-500");
  Element* plain = d.add(root, "p-2 text-blue-500");
  d.resolve();
  REQUIRE(li->pseudo() && li->pseudo()->marker);
  EXPECT_EQ(li->pseudo()->marker->text.color, S("text-red-500")->text.color);
  EXPECT_EQ(li->style->text.color, S("text-blue-500")->text.color);
  EXPECT(li->pseudo()->marker->text.tabular_nums);
  EXPECT_EQ(li->pseudo()->marker->layout.display, Display::Inline);
  EXPECT_EQ(li->style->text.list_type, ListStyleType::Disc);  // inherited from the ul
  REQUIRE(own->pseudo() && own->pseudo()->marker);
  EXPECT_EQ(own->pseudo()->marker->text.color, S("text-green-500")->text.color);
  EXPECT(!plain->pseudo());
  EXPECT_EQ(classes_compile("marker:text-red-500")->unknown, 0);
}

TEST(ui_style_scroll_fade_scope) {
  EXPECT_EQ(classes_compile(Str("scroll-fade-typo"))->unknown, 1);
  Doc d;
  Element* root = d.add(nullptr, "");
  const Attr dir[] = {{"dir", "rtl"}};
  root->set_attrs({dir, 1});
  Element* plain = d.add(root, "overflow-visible");
  Element* inert = d.add(root, "overflow-visible scroll-fade");
  Element* y = d.add(root, "overflow-y-auto scroll-fade");
  Element* axis = d.add(root, "overflow-y-auto scroll-fade-y");
  Element* none = d.add(root, "overflow-y-auto scroll-fade-none");
  Element* cross = d.add(root, "overflow-y-auto scroll-fade-x");
  Element* logical = d.add(root, "overflow-x-auto scroll-fade-s");
  Element* physical = d.add(root, "overflow-x-auto scroll-fade-r");
  d.resolve();
  EXPECT_EQ(inert->style, plain->style);
  EXPECT_EQ(axis->style, y->style);
  EXPECT(axis->style != none->style);
  EXPECT_EQ(cross->style, none->style);
  EXPECT_EQ(logical->style, physical->style);
}

// the class compiler gradients: bg-linear-*, bg-radial and bg-conic compose --iw-gradient-position with the
// from-*, via-* and to-* stops into background-image; arbitrary gradients parse as CSS.
TEST(ui_style_gradients) {
  Color red = S("bg-red-500")->background, green = S("bg-green-500")->background, blue = S("bg-blue-500")->background;
  const Gradient* g = S("bg-linear-to-r from-red-500 to-blue-500")->gradient;
  REQUIRE(g);
  EXPECT(g->kind == GradientKind::Linear && g->angle == 90 && g->corner == 0 && g->space == ColorSpace::Oklab);
  REQUIRE_EQ(g->count, 2);
  EXPECT(g->stops[0].color == red && len_is(g->stops[0].pos, 0, 0) && g->stops[1].color == blue &&
         len_is(g->stops[1].pos, 0, 100));
  // Positions, a via stop, angles, opacity modifiers.
  g = S("bg-linear-45 from-red-500 from-10% via-green-500/50 via-[30%] to-blue-500 to-90%")->gradient;
  REQUIRE(g);
  REQUIRE_EQ(g->count, 3);
  EXPECT(g->angle == 45 && len_is(g->stops[0].pos, 0, 10) && len_is(g->stops[1].pos, 0, 30) && len_is(g->stops[2].pos, 0, 90));
  EXPECT(g->stops[1].color == with_alpha(green, 0.5f));
  EXPECT_EQ(S("-bg-linear-45 from-red-500")->gradient->angle, -45);
  // Unset stops are transparent; to a corner; interpolation modifiers.
  g = S("bg-linear-to-tr/srgb from-red-500")->gradient;
  REQUIRE(g);
  EXPECT(g->corner == 3 && g->space == ColorSpace::Srgb && g->count == 2 && g->stops[1].color == Color{});
  g = S("bg-gradient-to-b/longer from-red-500 to-blue-500")->gradient;  // v3's name
  EXPECT(!g);  // bg-gradient-to-* takes no modifier
  g = S("bg-linear-to-b/longer from-red-500 to-blue-500")->gradient;
  REQUIRE(g);
  EXPECT(g->angle == 180 && g->space == ColorSpace::Oklch && g->hue == HueMethod::Longer);
  EXPECT(S("bg-gradient-to-b from-red-500")->gradient->space == ColorSpace::Oklab);
  // No stops, or stops without an image: no gradient; bg-none; via-none drops the via stop.
  EXPECT(!S("bg-linear-to-r")->gradient);
  EXPECT(!S("from-red-500 to-blue-500")->gradient);
  EXPECT(!S("bg-linear-to-r from-red-500 bg-none")->gradient);
  EXPECT_EQ(S("bg-linear-to-r from-red-500 via-green-500 via-none to-blue-500")->gradient->count, 2);
  // Radial and conic.
  g = S("bg-radial from-white to-black")->gradient;
  REQUIRE(g);
  EXPECT(g->kind == GradientKind::Radial && !g->circle && g->extent == RadialExtent::FarthestCorner &&
         len_is(g->center_x, 0, 50) && len_is(g->center_y, 0, 50) && g->space == ColorSpace::Oklab);
  g = S("bg-radial-[circle_at_25%_75%] from-white to-black")->gradient;
  REQUIRE(g);
  EXPECT(g->circle && len_is(g->center_x, 0, 25) && len_is(g->center_y, 0, 75));
  g = S("bg-conic-180 from-red-500 to-blue-500")->gradient;
  REQUIRE(g);
  EXPECT(g->kind == GradientKind::Conic && g->angle == 180 && g->count == 2);
  EXPECT_EQ(S("bg-conic from-red-500")->gradient->angle, 0);
  // Colors outside sRGB keep their exact Oklab (emerald-500 is oklch(60% 0.148 161)), whatever
  // the path: palette, variable, arbitrary value; sRGB colors (red-500 too) have none.
  const char* exact_cases[] = {"bg-linear-to-r from-emerald-500",
                               "[--c:oklch(60%_0.148_161)] bg-linear-to-r from-(--c)",
                               "bg-[linear-gradient(oklch(60%_0.148_161),blue)]"};
  for (const char* cls : exact_cases) {
    g = S(cstr(cls))->gradient;
    REQUIRE(g);
    const ColorStop& st = g->stops[0];
    EXPECTF(st.exact && fabsf(st.oklab[0] - 0.6f) < 1e-6f &&
                fabsf(st.oklab[1] - 0.148f * cosf(161.f * 3.14159265f / 180)) < 1e-5f,
            "%s", cls);
    EXPECT(!g->stops[1].exact);
  }
  EXPECT(!S("bg-linear-to-r from-red-500")->gradient->stops[0].exact);
  // Arbitrary gradients: legacy colors interpolate in sRGB, others (and the class compiler's) in Oklab.
  g = S("bg-[linear-gradient(to_right,#ff0000,#0000ff_80%)]")->gradient;
  REQUIRE(g);
  EXPECT(g->angle == 90 && g->space == ColorSpace::Srgb && g->count == 2 && g->stops[0].color == hex(0xff0000) &&
         g->stops[0].pos.kind == LenKind::Auto && len_is(g->stops[1].pos, 0, 80));
  g = S("bg-[radial-gradient(circle_closest-side_at_top_left,oklch(70%_0.2_30),blue_40px)]")->gradient;
  REQUIRE(g);
  EXPECT(g->circle && g->extent == RadialExtent::ClosestSide && len_is(g->center_x, 0, 0) && len_is(g->center_y, 0, 0) &&
         g->space == ColorSpace::Oklab && len_is(g->stops[1].pos, 40));
  g = S("bg-[conic-gradient(from_90deg_in_hsl_longer_hue,red,blue_50%,red)]")->gradient;
  REQUIRE(g);
  EXPECT(g->kind == GradientKind::Conic && g->angle == 90 && g->space == ColorSpace::Hsl && g->hue == HueMethod::Longer &&
         g->count == 3);
  g = S("bg-linear-[25deg,red_5%,yellow_60%,lime_90%,teal]")->gradient;  // a whole gradient as the value
  REQUIRE(g);
  EXPECT(g->angle == 25 && g->count == 4 && len_is(g->stops[2].pos, 0, 90));
  // Variables: in the position, in the stops.
  g = S("[--a:30deg] [--c:#00ff00] bg-linear-(--a) from-(--c) to-blue-500")->gradient;
  REQUIRE(g);
  EXPECT(g->angle == 30 && g->stops[0].color == hex(0x00ff00));
  // Equal gradients are interned once.
  EXPECT(S("bg-linear-to-r from-red-500 to-blue-500")->gradient == S("to-blue-500 bg-linear-to-r from-red-500")->gradient);
  // background-clip, background-size (on the gradient) and background-position.
  EXPECT(S("bg-clip-text")->bg_clip_text && !S("bg-clip-text bg-clip-border")->bg_clip_text);
  g = S("bg-linear-to-r from-red-500 bg-[length:250%_100%]")->gradient;
  REQUIRE(g);
  EXPECT(len_is(g->size_x, 0, 250) && len_is(g->size_y, 0, 100));
  g = S("bg-linear-to-r from-red-500 bg-size-[40px]")->gradient;
  REQUIRE(g);
  EXPECT(len_is(g->size_x, 40) && g->size_y.kind == LenKind::Auto);
  EXPECT(S("bg-linear-to-r from-red-500 bg-[length:250%_100%] bg-cover")->gradient->size_x.kind == LenKind::Auto);
  auto pos = [&](const char* cls, f32 xpx, f32 xpct, f32 ypx, f32 ypct) {
    String c;
    c.append("bg-linear-to-r from-red-500 ");
    c.append(cstr(cls));
    const Style* st = S(c.str());
    return len_is(st->bg_x(), xpx, xpct) && len_is(st->bg_y(), ypx, ypct);
  };
  EXPECT(pos("bg-bottom-right", 0, 100, 0, 100));
  EXPECT(pos("bg-[position:right_8px_top]", 0, 0, 0, 0));  // three values: unsupported, the initial 0% 0%
  EXPECT(pos("bg-position-[top_right]", 0, 100, 0, 0));
  EXPECT(pos("bg-position-[right_25%]", 0, 100, 0, 25));
  EXPECT(pos("bg-[position:12px_75%]", 12, 0, 0, 75));
  const Style* empty = S("bg-none bg-position-[12px_75%]");
  EXPECT(!empty->gradient && len_is(empty->bg_x(), 12) && len_is(empty->bg_y(), 0, 75));
}

TEST(ui_style_table_properties) {
  EXPECT_EQ(S("table")->layout.display, Display::Table);
  EXPECT_EQ(S("inline-table")->layout.display, Display::InlineTable);
  EXPECT_EQ(S("table-cell")->layout.display, Display::TableCell);
  EXPECT_EQ(S("[display:table-row]")->layout.display, Display::TableRow);
  EXPECT_EQ(S("align-top")->layout.vertical_align, VerticalAlign::Top);
  EXPECT_EQ(S("[vertical-align:middle]")->layout.vertical_align, VerticalAlign::Middle);
  EXPECT(S("table-fixed")->layout.table_fixed);
  EXPECT(!S("table-fixed table-auto")->layout.table_fixed);
  EXPECT(S("border-collapse")->text.border_collapse);
  EXPECT(!S("border-collapse border-separate")->text.border_collapse);
  EXPECT(S("caption-bottom")->text.caption_bottom);
  EXPECT_EQ(S("border-spacing-2")->text.border_spacing_x, 8);
  EXPECT_EQ(S("border-spacing-2")->text.border_spacing_y, 8);
  EXPECT_EQ(S("border-spacing-x-1")->text.border_spacing_x, 4);
  EXPECT_EQ(S("border-spacing-x-1")->text.border_spacing_y, 0);
  EXPECT_EQ(S("[border-spacing:3px_5px]")->text.border_spacing_y, 5);
  const char* compiled[] = {"align-middle", "table-fixed", "caption-top", "border-separate", "border-spacing-px"};
  for (const char* c : compiled) {
    const ClassSet* one = classes_compile(cstr(c));
    EXPECTF(one->unknown == 0 && one->ignored == 0 && one->rule_count == 1, "%s", c);
  }
}

TEST(ui_style_utility_names) {
  // Utility names across every family compile (each alone, so a failure names it).
  const char* names[] = {
      // Layout.
      "not-sr-only", "box-border", "visible", "isolation-auto", "z-0", "order-none", "overflow-clip",
      "overflow-x-scroll", "overflow-y-visible", "inset-px", "-inset-x-px", "start-1/2", "end-0", "inset-y-1/3",
      "top-[calc(50%-1px)]", "left-(--x)", "static", "fixed", "relative", "flow-root", "table", "table-row",
      "list-item", "inline", "inline-flex",
      // Flex and grid.
      "flex-row", "flex-nowrap", "basis-auto", "basis-[30%]", "shrink", "grow-0", "grid-cols-none", "grid-cols-subgrid",
      "grid-cols-[repeat(2,minmax(0,1fr))]", "grid-rows-3", "grid-rows-none", "row-span-full", "row-end-3",
      "col-end-auto", "col-auto", "col-span-3", "row-auto", "auto-cols-auto", "auto-rows-fr", "auto-cols-[minmax(0,2fr)]",
      "grid-flow-dense", "grid-flow-col-dense",
      // Alignment.
      "justify-between", "justify-around", "justify-evenly", "justify-stretch", "justify-normal", "justify-start",
      "justify-end", "justify-center", "items-baseline", "items-stretch", "items-end", "self-auto", "self-stretch",
      "self-baseline", "self-center", "content-between", "content-center", "content-start", "justify-items-center",
      "justify-self-auto", "justify-self-stretch", "place-content-center", "place-items-center", "place-self-end",
      // Spacing and sizing.
      "gap-x-4", "gap-y-0.5", "gap-[3px]", "ps-2", "pe-2", "ms-auto", "me-1", "-mx-1", "mt-auto", "my-[5px]",
      "space-y-reverse", "space-x-reverse", "-space-x-2", "w-screen", "h-screen", "w-svw", "w-lvw", "w-dvw", "h-svh",
      "h-dvh", "h-lvh", "min-h-svh", "w-min", "w-max", "w-fit", "w-auto", "w-px", "size-full", "size-auto", "min-w-0",
      "min-w-full", "min-h-0", "max-w-none", "max-w-prose", "max-w-7xl", "max-w-3xs", "max-w-full", "max-h-screen",
      "max-h-96", "h-full", "w-1/2", "w-11/12", "h-[calc(100svh-4rem)]", "aspect-square", "aspect-video",
      "aspect-[4/3]", "aspect-auto", "aspect-3/2",
      // Typography.
      "font-serif", "font-mono", "text-9xl", "text-sm/6", "text-base/loose", "font-thin", "font-black",
      "font-[450]", "not-italic", "tracking-tighter", "tracking-[0.2em]", "leading-none", "leading-[1.2]",
      "leading-6", "text-justify", "text-start", "text-end", "lowercase", "capitalize", "normal-case", "overline",
      "line-through", "no-underline", "decoration-2", "decoration-dashed", "decoration-wavy", "decoration-dotted",
      "decoration-double", "decoration-from-font", "decoration-auto", "underline-offset-4", "underline-offset-auto",
      "truncate", "text-clip", "line-clamp-2", "line-clamp-none", "whitespace-pre-line", "whitespace-break-spaces",
      "whitespace-normal", "break-normal", "break-words", "break-all", "break-keep", "wrap-break-word",
      "wrap-anywhere", "wrap-normal", "tabular-nums", "normal-nums", "text-balance", "text-pretty", "text-nowrap",
      "text-wrap", "text-[13px]", "text-(length:--x)", "text-box-trim-both", "text-box-trim-start",
      "text-box-trim-end", "text-box-trim-none", "text-box-edge-cap", "text-box-edge-text",
      // Colors.
      "bg-inherit", "text-current", "text-inherit", "border-t-red-500", "border-x-red-500", "border-s-red-500",
      "border-e-transparent", "outline-red-500/50", "ring-offset-red-500", "shadow-red-500/20",
      "inset-shadow-red-500", "fill-red-500", "stroke-red-500", "decoration-red-500", "caret-transparent",
      "accent-red-500", "inset-ring-red-500", "divide-border", "placeholder:text-red-500", "bg-red-500/(--x)",
      "text-[#123]", "bg-[rgb(1_2_3/50%)]", "border-[color:var(--x)]",
      // Borders, radius, shadows, rings, outline.
      "border-8", "border-x-2", "border-y-0", "border-t-4", "border-r", "border-b-[3px]", "border-solid",
      "divide-x", "divide-x-2", "divide-y-reverse", "divide-dashed", "rounded-3xl", "rounded-4xl", "rounded-ss-lg",
      "rounded-se-lg", "rounded-es-lg", "rounded-ee-lg", "rounded-tr-md", "rounded-bl-[4px]", "rounded-(--r)",
      "rounded-t-none", "shadow-2xs", "shadow-2xl", "shadow-none", "shadow-(--s)", "inset-shadow-2xs",
      "inset-shadow-none", "ring-0", "ring-1", "ring-4", "ring-8", "ring-inset", "ring-offset-0", "ring-offset-4",
      "inset-ring", "inset-ring-2", "outline-0", "outline-4", "outline-offset-0", "outline-offset-[3px]",
      "outline-double", "outline-dotted", "outline-solid", "opacity-[.67]", "opacity-(--o)",
      // Transforms.
      "translate-y-full", "-translate-y-px", "translate-x-[calc(-50%_-_2px)]", "translate-y-(--y)", "scale-y-75",
      "scale-125", "rotate-180", "skew-y-6", "origin-center", "origin-top-right", "transform-none",
      "translate-none", "scale-none", "rotate-none", "transform",
      // Transitions and animations.
      "transition-none", "transition-[margin,opacity]", "duration-75", "duration-1000", "duration-(--d)",
      "delay-75", "ease-in", "ease-out", "ease-[cubic-bezier(0.4,0,0.2,1)]", "animate-ping", "animate-bounce",
      "animate-none", "fade-out", "zoom-in", "zoom-out", "zoom-in-90", "slide-in-from-top-2", "slide-out-to-left",
      "spin-in", "spin-out-90", "animate-collapsible-down", "animate-accordion-up", "animate-[spin_2s_linear]",
      // Interactivity.
      "cursor-grab", "cursor-grabbing", "cursor-wait", "cursor-text", "cursor-move", "cursor-help",
      "cursor-col-resize", "cursor-row-resize", "cursor-ew-resize", "cursor-ns-resize", "cursor-nwse-resize",
      "cursor-nesw-resize", "cursor-crosshair", "cursor-zoom-in", "cursor-none", "cursor-default",
      "cursor-progress", "pointer-events-auto", "select-text", "select-auto", "touch-auto", "touch-pan-y", "touch-manipulation", "field-sizing-fixed", "blur-none",
      "blur-3xl", "backdrop-blur-none", "backdrop-blur-xl", "appearance-auto",
      // Accepted without effect.
      "resize", "resize-y", "scroll-mt-4", "scroll-auto", "will-change-auto",
      "snap-start", "snap-center", "overscroll-none", "list-inside", "list-decimal", "scrollbar-none",
      // Variables in numeric utilities.
      "z-(--z)", "order-(--o)", "grow-(--g)", "shrink-(--s)", "scale-(--s)", "rotate-(--r)", "line-clamp-(--n)",
      "leading-(--l)", "tracking-(--t)", "basis-(--b)", "aspect-(--a)", "blur-(--b)", "outline-offset-(--o)",
      "stroke-(length:--w)", "border-(length:--w)", "ring-(length:--w)", "gap-(--g)", "inset-(--i)", "size-(--s)",
      "skew-x-(--s)", "translate-x-(--t)", "font-(--f)", "text-(--c)", "underline-offset-(--u)",
      "decoration-(length:--t)", "outline-(length:--w)", "ring-offset-(length:--w)", "backdrop-blur-(--b)",
  };
  for (const char* name : names) {
    const ClassSet* s = classes_compile(cstr(name));
    EXPECTF(s->unknown == 0 && s->unsupported == 0, "%s: unknown", name);
  }
}

TEST(ui_style_arbitrary_values_and_important) {
  EXPECT(len_is(S("w-[calc(100%-2rem)]")->layout.width, -32, 100));
  EXPECT(len_is(S("w-[calc(100%_-_2rem)]")->layout.width, -32, 100));
  EXPECT(len_is(S("h-[calc(50%+4px)]")->layout.height, 4, 50));
  EXPECT(len_is(S("w-[calc(var(--spacing)*12)]")->layout.width, 48));
  EXPECT(len_is(S("w-[calc((100%-1rem)/2)]")->layout.width, -8, 50));
  EXPECT(len_is(S("w-[--spacing(8)]")->layout.width, 32));
  EXPECT(len_is(S("[--cell-size:--spacing(8)] size-(--cell-size)")->layout.width, 32));
  EXPECT(len_is(S("[--w:10rem] w-(--w)")->layout.width, 160));
  EXPECT(len_is(S("w-[var(--missing,3rem)]")->layout.width, 48));
  EXPECT(len_is(S("[--a:2rem] w-[calc(var(--a)*2)]")->layout.width, 64));
  EXPECT(len_is(S("[--a:var(--b)] [--b:5px] w-(--a)")->layout.width, 5));  // var() inside a custom property
  EXPECT(len_is(S("w-[50vw]")->layout.width, 640));
  EXPECT(len_is(S("h-[calc(100vh-2rem)]")->layout.height, 768));
  EXPECT(len_is(S("text-lg w-[2em]")->layout.width, 36));
  EXPECT(len_is(S("w-[2rem]")->layout.width, 32));
  EXPECT(len_is(S("max-h-(--ui-select-content-available-height)")->layout.max_height, 0, 0, LenKind::None));
  // Arbitrary properties.
  EXPECT(len_is(S("[width:12px]")->layout.width, 12));
  EXPECT_EQ(S("[color:red]")->text.color, hex(0xff0000));
  EXPECT_EQ(S("hover:[color:red]", StateHover)->text.color, hex(0xff0000));
  // Important: !p-0 and p-0! beat normal declarations regardless of order and variants.
  EXPECT(len_is(S("!p-0 p-4")->layout.padding[0], 0));
  EXPECT(len_is(S("p-0! p-4")->layout.padding[0], 0));
  EXPECT(len_is(S("hover:p-4 !p-1", StateHover)->layout.padding[0], 4));
  EXPECT(len_is(S("p-4 !p-1 hover:p-2", StateHover)->layout.padding[0], 4));
  EXPECT(len_is(S("hover:!p-2 !p-1", StateHover)->layout.padding[0], 8));
  EXPECT_EQ(S("!bg-red-500 bg-blue-500")->background, hex(0xc9555a));
  EXPECT_EQ(classes_compile("!p-0 p-4")->merged, 0);  // different modifiers: no class merge conflict
}

// ---------------------------------------------------------------------------------------------
// Conflicts: class merge within one variant chain, the compiler's CSS order across chains

TEST(ui_style_conflicts) {
  const Style* s = S("px-4 p-2");
  for (u32 i = 0; i < 4; i++) EXPECT(len_is(s->layout.padding[i], 8));
  s = S("p-2 px-4");
  EXPECT(len_is(s->layout.padding[SideLeft], 16) && len_is(s->layout.padding[SideRight], 16));
  EXPECT(len_is(s->layout.padding[SideTop], 8) && len_is(s->layout.padding[SideBottom], 8));
  s = S("pt-1 py-3 pb-2");
  EXPECT(len_is(s->layout.padding[SideTop], 12) && len_is(s->layout.padding[SideBottom], 8));
  EXPECT_EQ(classes_compile("px-4 p-2")->merged, 1);
  EXPECT_EQ(classes_compile("p-2 px-4")->merged, 0);
  // Same property, last class wins even where CSS order would pick the other.
  EXPECT_EQ(S("bg-blue-500 bg-red-500")->background, hex(0xc9555a));
  EXPECT_EQ(S("bg-red-500 bg-blue-500")->background, hex(0x3881d6));
  EXPECT(len_is(S("w-full w-4")->layout.width, 16));
  EXPECT(len_is(S("size-4 w-8")->layout.width, 32));
  EXPECT(len_is(S("w-8 size-4")->layout.width, 16));
  // Different groups that share a property: text-* color vs size.
  s = S("text-sm text-red-500");
  EXPECT(s->text.size == 14 && s->text.color == hex(0xc9555a));
  // text-lg after leading-* removes it (class merge: font size conflicts with line height).
  EXPECT_NEAR(S("leading-10 text-lg")->text.line_height, 26, 1e-4);
  EXPECT_NEAR(S("text-lg leading-10")->text.line_height, 40, 1e-4);
  EXPECT_NEAR(S("text-lg/10")->text.line_height, 40, 1e-4);
  // Across variant chains: the compiler's variant order (focus after hover, dark late).
  EXPECT_EQ(S("focus:bg-blue-500 hover:bg-red-500", StateHover | StateFocus)->background, hex(0x3881d6));
  EXPECT_EQ(S("hover:bg-red-500 focus:bg-blue-500", StateHover | StateFocus)->background, hex(0x3881d6));
  EXPECT_EQ(S("dark:bg-blue-500 hover:bg-red-500", StateHover, "dark")->background, hex(0x3881d6));
  constexpr Str outline = "bg-background hover:bg-accent dark:bg-input/30 dark:hover:bg-input/50";
  EXPECT_EQ(S(outline, StateHover, "dark")->background, col(0x27, 0x27, 0x2a, 128));
  EXPECT_EQ(S(outline, 0, "dark")->background, col(0x27, 0x27, 0x2a, 77));
  EXPECT_EQ(S(outline, StateHover)->background, hex(0xf4f4f5));
  EXPECT_EQ(S("hover:dark:bg-blue-500 dark:bg-red-500", StateHover, "dark")->background, hex(0x3881d6));
  // Breakpoints after states; larger breakpoints later.
  EXPECT(len_is(S("md:p-4 p-2")->layout.padding[0], 16));
  EXPECT(len_is(S("lg:p-6 md:p-4")->layout.padding[0], 24));
  // Specificity before order, like browsers: hover:p-1 is (0,2,0), md:p-4 only (0,1,0).
  EXPECT(len_is(S("md:p-4 hover:p-1", StateHover)->layout.padding[0], 4));
  // Classes without a group (animation presets, inkwell ui custom) never conflict.
  EXPECT_EQ(classes_compile("fade-in-0 fade-in-50")->merged, 0);
}

// ---------------------------------------------------------------------------------------------
// Variants

constexpr u32 kRed = 0xc9555a, kBlue = 0x3881d6;

TEST(ui_style_state_variants) {
  struct {
    const char* variant;
    u32 state;
  } cases[] = {{"hover", StateHover},
               {"focus", StateFocus},
               {"focus-visible", StateFocusVisible},
               {"focus-within", StateFocusWithin},
               {"active", StateActive},
               {"disabled", StateDisabled},
               {"checked", StateChecked},
               {"indeterminate", StateIndeterminate},
               {"required", StateRequired},
               {"invalid", StateInvalid},
               {"user-invalid", StateInvalid},
               {"read-only", StateReadOnly},
               {"placeholder-shown", StatePlaceholderShown},
               {"open", StateOpen}};
  for (auto& c : cases) {
    char buf[64];
    snprintf(buf, sizeof buf, "%s:bg-red-500", c.variant);
    EXPECTF(S(cstr(buf))->background.a == 0, "%s matched without its state", c.variant);
    EXPECTF(S(cstr(buf), c.state)->background == hex(kRed), "%s did not match", c.variant);
  }
  EXPECT_EQ(S("enabled:bg-red-500")->background, hex(kRed));
  EXPECT_EQ(S("enabled:bg-red-500", StateDisabled)->background.a, 0);
  EXPECT_EQ(S("optional:bg-red-500", StateRequired)->background.a, 0);
  EXPECT_EQ(S("valid:bg-red-500")->background, hex(kRed));
  EXPECT_EQ(S("hover:focus:bg-red-500", StateHover)->background.a, 0);
  EXPECT_EQ(S("hover:focus:bg-red-500", StateHover | StateFocus)->background, hex(kRed));
  EXPECT_EQ(S("not-hover:bg-red-500")->background, hex(kRed));
  EXPECT_EQ(S("not-hover:bg-red-500", StateHover)->background.a, 0);
  EXPECT_EQ(S("not-disabled:hover:bg-red-500", StateHover)->background, hex(kRed));
  EXPECT_EQ(S("not-disabled:hover:bg-red-500", StateHover | StateDisabled)->background.a, 0);
  // Never: print, unsupported forced colors; always: starting is ignored.
  EXPECT_EQ(S("print:bg-red-500")->background.a, 0);
  EXPECT_EQ(S("forced-colors:bg-red-500")->background.a, 0);
  EXPECT_EQ(classes_compile("starting:opacity-0")->ignored, 1);
  EXPECT_EQ(S("starting:opacity-0")->opacity, 1);
  EXPECT_EQ(S("supports-[display:grid]:grid")->layout.display, Display::Grid);
  EXPECT_EQ(S("supports-backdrop-filter:bg-red-500")->background, hex(kRed));
  EXPECT_EQ(S("ltr:bg-red-500")->background, hex(kRed));
  EXPECT_EQ(S("rtl:bg-red-500")->background.a, 0);
}

TEST(ui_style_attribute_variants) {
  const Attr open[] = {{"data-state", "open"}};
  const Attr closed[] = {{"data-state", "closed"}};
  const Attr invalid[] = {{"aria-invalid", "true"}};
  const Attr not_invalid[] = {{"aria-invalid", "false"}};
  const Attr flags[] = {{"data-disabled", ""}, {"data-inset", ""}, {"aria-sort", "ascending"}, {"data-size", "sm"}};
  const Attr active_false[] = {{"data-active", "false"}};
  const Attr active[] = {{"data-active", ""}};
  const Attr horizontal[] = {{"data-orientation", "horizontal"}};
  const Attr slot[] = {{"data-slot", "card-action"}};
  EXPECT_EQ(resolve_attrs("data-[state=open]:bg-red-500", open)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-[state=open]:bg-red-500", closed)->background.a, 0);
  EXPECT_EQ(S("data-[state=open]:bg-red-500")->background.a, 0);
  EXPECT_EQ(resolve_attrs("data-[disabled]:bg-red-500", flags)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-disabled:bg-red-500", flags)->background, hex(kRed));  // inkwell ui custom variant
  EXPECT(len_is(resolve_attrs("data-inset:pl-8", flags)->layout.padding[SideLeft], 32));
  EXPECT(len_is(resolve_attrs("data-[size=sm]:h-8", flags)->layout.height, 32));
  EXPECT_EQ(resolve_attrs("data-[size=lg]:h-8", flags)->layout.height.kind, LenKind::Auto);
  EXPECT_EQ(resolve_attrs("data-open:bg-red-500", open)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-closed:bg-red-500", closed)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-active:bg-red-500", active)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-active:bg-red-500", active_false)->background.a, 0);
  EXPECT_EQ(resolve_attrs("data-horizontal:flex-col", horizontal)->layout.flex_direction, FlexDirection::Column);
  EXPECT_EQ(resolve_attrs("data-[slot=card-action]:bg-red-500", slot)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("aria-invalid:bg-red-500", invalid)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("aria-invalid:bg-red-500", not_invalid)->background.a, 0);
  EXPECT_EQ(resolve_attrs("aria-[sort=ascending]:bg-red-500", flags)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("not-data-[state=open]:bg-red-500", closed)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("not-data-[state=open]:bg-red-500", open)->background.a, 0);
  // The selector operators.
  const Attr motion[] = {{"data-motion", "to-start"}, {"data-tags", "a b"}};
  EXPECT_EQ(resolve_attrs("data-[motion^=to-]:bg-red-500", motion)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-[motion^=from-]:bg-red-500", motion)->background.a, 0);
  EXPECT_EQ(resolve_attrs("data-[motion$=start]:bg-red-500", motion)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-[motion*=o-s]:bg-red-500", motion)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-[motion|=to]:bg-red-500", motion)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-[tags~=b]:bg-red-500", motion)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-[tags~=c]:bg-red-500", motion)->background.a, 0);
  // Stacks.
  EXPECT_EQ(resolve_attrs("data-[state=open]:hover:bg-red-500", open, StateHover)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("data-[state=open]:hover:bg-red-500", open)->background.a, 0);
  const Style* s = resolve_attrs("aria-invalid:ring-destructive/20 dark:aria-invalid:ring-destructive/40 ring-2", invalid, 0, "dark");
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT_EQ(s->shadows->layers[0].color, col(0xf8, 0x71, 0x71, 102));
  s = resolve_attrs("aria-invalid:ring-destructive/20 dark:aria-invalid:ring-destructive/40 ring-2", invalid);
  REQUIRE(s->shadows && s->shadows->count == 1);
  EXPECT_EQ(s->shadows->layers[0].color, col(0xef, 0x44, 0x44, 51));
  // Arbitrary variants on the element itself.
  EXPECT_EQ(resolve_attrs("[&[data-state=open]]:bg-red-500", open)->background, hex(kRed));
  EXPECT_EQ(resolve_attrs("[&[data-state=open]]:bg-red-500", closed)->background.a, 0);
  EXPECT_EQ(resolve_attrs("[&:hover]:bg-red-500", closed, StateHover)->background, hex(kRed));
  EXPECT_EQ(S("[.custom]:bg-red-500 custom")->background, hex(kRed));
  EXPECT_EQ(S("[.custom]:bg-red-500")->background.a, 0);
}

TEST(ui_style_dark_and_media_variants) {
  EXPECT_EQ(S("dark:bg-red-500")->background.a, 0);
  EXPECT_EQ(S("dark:bg-red-500", 0, "dark")->background, hex(kRed));
  EXPECT_EQ(S("dark dark:bg-red-500")->background, hex(kRed));  // self has `dark` (inkwell ui: &:is(.dark *))
  // Theme tokens switch in the dark subtree.
  EXPECT_EQ(S("bg-background", 0, "dark")->background, hex(0x09090b));
  EXPECT_EQ(S("bg-primary text-primary-foreground", 0, "dark")->text.color, hex(0xeff6ff));
  EXPECT_EQ(S("border border-border", 0, "dark")->border_color[0], hex(0x27272a));
  // Breakpoints against the viewport (1280x800 here).
  EXPECT_EQ(S("hidden md:flex")->layout.display, Display::Flex);
  EXPECT_EQ(S("hidden 2xl:flex")->layout.display, Display::None);
  EXPECT_EQ(S("max-md:hidden")->layout.display, Display::Block);
  EXPECT_EQ(S("max-2xl:hidden")->layout.display, Display::None);
  EXPECT_EQ(S("min-[1000px]:hidden")->layout.display, Display::None);
  EXPECT_EQ(S("max-[1000px]:hidden")->layout.display, Display::Block);
  EXPECT_EQ(S("md:max-xl:hidden")->layout.display, Display::Block);
  EXPECT_EQ(S("landscape:hidden")->layout.display, Display::None);
  EXPECT_EQ(S("portrait:hidden")->layout.display, Display::Block);
  // Motion preference.
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* el = d.add(root, "motion-safe:animate-spin motion-reduce:opacity-50");
  d.resolve();
  EXPECT_EQ(el->style->animation.name, AnimationName::Spin);
  EXPECT_EQ(el->style->opacity, 1);
  ResolveOptions reduce;
  reduce.media.reduced_motion = true;
  ResolveStats st = d.resolve(reduce);
  EXPECT_EQ(el->style->animation.name, AnimationName::None);
  EXPECT_EQ(el->style->opacity, 0.5f);
  EXPECT_EQ(st.resolved, 1);  // only the media-dependent element
  // Viewport change: only the elements that depend on it re-resolve.
  Doc v(1280, 800);
  Element* vroot = v.add(nullptr, "");
  Element* resp = v.add(vroot, "p-2 md:p-4");
  Element* fixed = v.add(vroot, "p-2");
  Element* vw = v.add(vroot, "w-[50vw]");
  v.resolve();
  EXPECT(len_is(resp->style->layout.padding[0], 16));
  const Style* fixed_style = fixed->style;
  v.doc.viewport = {600, 800};
  st = v.resolve();
  EXPECT(len_is(resp->style->layout.padding[0], 8));
  EXPECT(len_is(vw->style->layout.width, 300));
  EXPECT(fixed->style == fixed_style);
  EXPECT_EQ(st.resolved, 2);
  EXPECT(resp->dirty & DirtyLayout);
}

TEST(ui_style_group_variants) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* g = d.add(root, "group/item p-1");
  Element* inner = d.add(g, "group");
  Element* a = d.add(inner, "group-hover:bg-red-500 group-hover/item:text-blue-500");
  Element* b = d.add(inner, "p-1");
  Element* c = d.add(g, "group-hover:bg-red-500");  // no unnamed group above c
  d.resolve();
  EXPECT_EQ(a->style->background.a, 0);
  inner->state |= StateHover;
  mark_dirty(inner, DirtyStyle);
  ResolveStats st = d.resolve();
  EXPECT_EQ(a->style->background, hex(kRed));
  EXPECT_EQ(a->style->text.color, hex(0x09090b));  // the named group is not hovered
  EXPECT_EQ(st.resolved, 2);  // inner and its dependent a, not b
  (void)b;
  g->state |= StateHover;
  mark_dirty(g, DirtyStyle);
  d.resolve();
  EXPECT_EQ(a->style->text.color, hex(kBlue));
  EXPECT_EQ(c->style->background.a, 0);
  // group-data-[...] and group-has-*.
  Doc e;
  Element* er = e.add(nullptr, "");
  Element* sidebar = e.add(er, "group");
  Element* label = e.add(sidebar, "group-data-[collapsible=icon]:hidden");
  Element* icon_owner = e.add(er, "group/field");
  Element* field_child = e.add(icon_owner, "group-has-[>svg]/field:text-red-500");
  e.resolve();
  EXPECT_EQ(label->style->layout.display, Display::Block);
  const Attr icon_attr[] = {{"data-collapsible", "icon"}};
  set_attrs(sidebar, icon_attr);
  mark_dirty(sidebar, DirtyStyle);
  e.resolve();
  EXPECT_EQ(label->style->layout.display, Display::None);
  EXPECT_EQ(field_child->style->text.color, hex(0x09090b));
  e.add(icon_owner, "", Tag::Icon);
  mark_dirty(icon_owner, DirtyStyle);
  e.resolve();
  EXPECT_EQ(field_child->style->text.color, hex(kRed));
}

TEST(ui_style_peer_and_in_variants) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* input = d.add(root, "peer", Tag::Input);
  Element* label = d.add(root, "peer-checked:text-red-500 peer-disabled:opacity-70", Tag::Label);
  d.resolve();
  EXPECT_EQ(label->style->opacity, 1);
  input->state |= StateDisabled | StateChecked;
  mark_dirty(input, DirtyStyle);
  d.resolve();
  EXPECT_EQ(label->style->opacity, 0.7f);
  EXPECT_EQ(label->style->text.color, hex(kRed));
  // A peer must precede: an element before the peer does not match.
  Doc p;
  Element* pr = p.add(nullptr, "");
  Element* early = p.add(pr, "peer-hover:bg-red-500");
  Element* peer = p.add(pr, "peer/menu");
  Element* late = p.add(pr, "peer-hover/menu:bg-red-500 peer-data-[size=sm]/menu:top-1");
  peer->state = StateHover;
  const Attr sm[] = {{"data-size", "sm"}};
  set_attrs(peer, sm);
  p.resolve();
  EXPECT_EQ(early->style->background.a, 0);
  EXPECT_EQ(late->style->background, hex(kRed));
  EXPECT(len_is(late->style->layout.inset[SideTop], 4));
  // in-*: any ancestor.
  Doc i;
  Element* ir = i.add(nullptr, "");
  Element* side = i.add(ir, "");
  Element* mid = i.add(side, "");
  Element* handle = i.add(mid, "in-data-[side=left]:cursor-w-resize");
  i.resolve();
  EXPECT_EQ(handle->style->cursor, CursorKind::Auto);
  const Attr left[] = {{"data-side", "left"}};
  set_attrs(side, left);
  mark_dirty(side, DirtyStyle);
  i.resolve();
  EXPECT_EQ(handle->style->cursor, CursorKind::WResize);
  // [[data-side=left][data-state=collapsed]_&]: an ancestor matching a compound selector.
  Doc k;
  Element* kr = k.add(nullptr, "");
  Element* rail = k.add(kr, "");
  Element* kh = k.add(rail, "[[data-side=left][data-state=collapsed]_&]:cursor-e-resize");
  const Attr collapsed[] = {{"data-side", "left"}, {"data-state", "collapsed"}};
  set_attrs(rail, collapsed);
  k.resolve();
  EXPECT_EQ(kh->style->cursor, CursorKind::EResize);
}

TEST(ui_style_structural_and_has_variants) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* list = d.add(root, "");
  constexpr Str item_classes =
      "first:mt-1 last:mb-1 odd:bg-red-500 even:bg-blue-500 only:p-1 not-first:border-t first-of-type:pl-2 "
      "last-of-type:pr-2 empty:opacity-50";
  Element* items[4];
  for (u32 i = 0; i < 4; i++) items[i] = d.add(list, item_classes, i == 1 ? Tag::Span : Tag::Div);
  d.add(items[3], "");
  d.resolve();
  EXPECT(len_is(items[0]->style->layout.margin[SideTop], 4) && len_is(items[1]->style->layout.margin[SideTop], 0));
  EXPECT(len_is(items[3]->style->layout.margin[SideBottom], 4) && len_is(items[2]->style->layout.margin[SideBottom], 0));
  EXPECT(items[0]->style->background == hex(kRed) && items[1]->style->background == hex(kBlue) &&
         items[2]->style->background == hex(kRed));
  EXPECT(len_is(items[0]->style->layout.padding[SideTop], 0));
  EXPECT(items[0]->style->layout.border[SideTop] == 0 && items[1]->style->layout.border[SideTop] == 1);
  EXPECT(len_is(items[0]->style->layout.padding[SideLeft], 8) && len_is(items[1]->style->layout.padding[SideLeft], 8) &&
         len_is(items[2]->style->layout.padding[SideLeft], 0));
  EXPECT(len_is(items[1]->style->layout.padding[SideRight], 8) && len_is(items[3]->style->layout.padding[SideRight], 8) &&
         len_is(items[2]->style->layout.padding[SideRight], 0));
  EXPECT(items[0]->style->opacity == 0.5f && items[3]->style->opacity == 1);
  // Removing the first item makes the second one first (the parent was marked dirty).
  remove_child(items[0]);
  mark_dirty(list, DirtyStyle);
  d.resolve();
  EXPECT(len_is(items[1]->style->layout.margin[SideTop], 4));
  EXPECT(items[1]->style->background == hex(kRed) && items[2]->style->background == hex(kBlue));
  // has-*.
  Doc h;
  Element* hr = h.add(nullptr, "");
  Element* button = h.add(hr, "px-4 has-[>svg]:px-3 has-[:disabled]:opacity-50", Tag::Button);
  h.add(button, "", Tag::Text);
  h.resolve();
  EXPECT(len_is(button->style->layout.padding[SideLeft], 16));
  Element* icon = h.add(button, "", Tag::Icon);
  mark_dirty(button, DirtyStyle);
  h.resolve();
  EXPECT(len_is(button->style->layout.padding[SideLeft], 12));
  EXPECT_EQ(button->style->opacity, 1);
  icon->state |= StateDisabled;
  mark_dirty(icon, DirtyStyle);  // the ancestor's has-[:disabled] re-resolves
  h.resolve();
  EXPECT_EQ(button->style->opacity, 0.5f);
  // has-data-[slot=...] looks at all descendants.
  Doc c;
  Element* cr = c.add(nullptr, "");
  Element* header = c.add(cr, "grid has-data-[slot=card-action]:grid-cols-[1fr_auto]");
  Element* wrapper = c.add(header, "");
  Element* action = c.add(wrapper, "");
  c.resolve();
  EXPECT(!header->style->layout.grid_template_columns);
  const Attr slot[] = {{"data-slot", "card-action"}};
  set_attrs(action, slot);
  mark_dirty(action, DirtyStyle);
  c.resolve();
  REQUIRE(header->style->layout.grid_template_columns);
  EXPECT_EQ(header->style->layout.grid_template_columns->count, 2);
  // [&:has(...)] and [.border-b]:.
  EXPECT(len_is(S("[&:has([data-state=checked])]:p-4")->layout.padding[0], 0));
  EXPECT(len_is(S("border-b [.border-b]:pb-6")->layout.padding[SideBottom], 24));
}

TEST(ui_style_descendant_rules) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* button = d.add(root, "[&_svg]:pointer-events-none [&_svg]:shrink-0 [&_svg:not([class*='size-'])]:size-4", Tag::Button);
  Element* span = d.add(button, "");
  Element* deep_icon = d.add(span, "", Tag::Icon);
  Element* sized_icon = d.add(button, "size-6", Tag::Icon);
  Element* text = d.add(button, "", Tag::Text);
  d.resolve();
  EXPECT(len_is(deep_icon->style->layout.width, 16) && deep_icon->style->pointer_events == PointerEvents::None);
  EXPECT_EQ(deep_icon->style->layout.flex_shrink, 0);
  EXPECT(len_is(sized_icon->style->layout.width, 24) && sized_icon->style->layout.flex_shrink == 0);
  EXPECT_EQ(text->style->layout.flex_shrink, 1);
  // Contributed rules beat the target's own classes by specificity: [&_svg]:size-4 (0,2,1) over size-3.
  Doc o;
  Element* orr = o.add(nullptr, "");
  Element* ob = o.add(orr, "[&_svg]:size-4");
  Element* oi = o.add(ob, "size-3", Tag::Icon);
  o.resolve();
  EXPECT(len_is(oi->style->layout.width, 16));
  // Children only: [&>svg]:, *:, and ** for all descendants.
  Doc c;
  Element* cr = c.add(nullptr, "");
  Element* box = c.add(cr, "[&>svg]:size-5 *:data-[slot=x]:p-2 **:data-[slot=y]:p-3 [&>*]:m-1");
  Element* direct = c.add(box, "", Tag::Icon);
  Element* wrap = c.add(box, "");
  Element* nested = c.add(wrap, "", Tag::Icon);
  const Attr x[] = {{"data-slot", "x"}};
  const Attr y[] = {{"data-slot", "y"}};
  set_attrs(wrap, x);
  Element* deep_y = c.add(wrap, "");
  set_attrs(deep_y, y);
  c.resolve();
  EXPECT(len_is(direct->style->layout.width, 20));
  EXPECT_EQ(nested->style->layout.width.kind, LenKind::Auto);
  EXPECT(len_is(wrap->style->layout.padding[0], 8) && len_is(wrap->style->layout.margin[0], 4));
  EXPECT(len_is(deep_y->style->layout.padding[0], 12) && len_is(deep_y->style->layout.margin[0], 0));
  // A state change on the contributor restyles its targets: [&[data-state=open]>svg]:rotate-180.
  Doc t;
  Element* tr = t.add(nullptr, "");
  Element* trigger = t.add(tr, "[&[data-state=open]>svg]:rotate-180");
  Element* chevron = t.add(trigger, "", Tag::Icon);
  t.resolve();
  EXPECT_EQ(chevron->style->transform.rotate, 0);
  const Attr open[] = {{"data-state", "open"}};
  set_attrs(trigger, open);
  mark_dirty(trigger, DirtyStyle);
  t.resolve();
  EXPECT_EQ(chevron->style->transform.rotate, 180);
}

TEST(ui_style_typeset_styles_semantic_content_with_local_overrides) {
  Doc d;
  Element* doc = d.add(nullptr, "text-[20px] typeset", Tag::Article);
  Element* heads[4];
  const Tag levels[] = {Tag::H1, Tag::H2, Tag::H3, Tag::H4};
  for (u32 i = 0; i < IW_COUNT(levels); i++) heads[i] = d.add(doc, "", levels[i]);
  Element* quote = d.add(doc, "", Tag::Blockquote);
  Element* list = d.add(quote, "", Tag::Ol);
  Element* item = d.add(list, "", Tag::Li);
  Element* link = d.add(item, "", Tag::A);
  const Attr href[] = {{"href", "#notes"}};
  set_attrs(link, href);
  Element* anchor = d.add(item, "", Tag::A);
  Element* code = d.add(item, "", Tag::Code);
  Element* pre = d.add(doc, "", Tag::Pre);
  Element* sample = d.add(pre, "", Tag::Code);
  Element* table = d.add(doc, "", Tag::Table);
  Element* row = d.add(table, "", Tag::Tr);
  Element* header = d.add(row, "", Tag::Th);
  Element* cell = d.add(row, "py-0", Tag::Td);
  d.resolve();
  for (u32 i = 1; i < IW_COUNT(heads); i++) EXPECT(heads[i - 1]->style->text.size > heads[i]->style->text.size);
  EXPECT(heads[3]->style->text.size > doc->style->text.size);
  EXPECT(quote->style->layout.border[SideLeft] > 0 && list->style->layout.padding[SideLeft].px > 0);
  EXPECT(link->style->text.decoration_lines & DecorationUnderline);
  EXPECT_EQ(anchor->style->text.decoration_lines, DecorationNone);
  EXPECT(code->style->background.a > 0 && sample->style->background.a == 0);
  EXPECT(header->style->text.weight > cell->style->text.weight);
  EXPECT(header->style->layout.padding[SideTop].px > 0 && len_is(cell->style->layout.padding[SideTop], 0));
  u64 before = heap_alloc_count();
  EXPECT_EQ(d.resolve().resolved, 0u);
  EXPECT_EQ(heap_alloc_count(), before);
}

TEST(ui_style_typeset_reports_the_misspelled_token_only) {
  Str bad[2];
  EXPECT_EQ(classes_unknown(classes_compile(Str("typeset typset")), bad, 2), 1u);
  EXPECT_EQ(bad[0], "typset");
}

TEST(ui_style_typeset_heading_respects_the_callers_line_height) {
  Doc d;
  Element* doc = d.add(nullptr, "typeset", Tag::Article);
  Element* bare = d.add(doc, "", Tag::H2);
  Element* small = d.add(doc, "text-sm", Tag::H2);
  d.resolve();
  EXPECT_NEAR(bare->style->text.line_height, bare->style->text.size * 1.25f, 0.001f);
  EXPECT_EQ(small->style->text.size, 14);
  EXPECT_NEAR(small->style->text.line_height, 20, 0.001f);
}

TEST(ui_style_typeset_article_only_viewport_resize) {
  auto resize = [](Str classes) {
    Doc d(400);
    Element* article = d.add(nullptr, classes, Tag::Article);
    for (u32 i = 0; i < 128; i++) d.add(article, "", Tag::H2);
    d.resolve();
    EXPECT(len_is(article->style->layout.width, 200));
    const Style* first_heading = article->first->style;

    d.doc.viewport.x = 600;
    ResolveStats resized = d.resolve();
    EXPECT(len_is(article->style->layout.width, 300));
    EXPECT_EQ(resized.changed, 1u);
    EXPECT(article->first->style == first_heading);
    u64 before = heap_alloc_count();
    EXPECT_EQ(d.resolve().resolved, 0u);
    EXPECT_EQ(heap_alloc_count(), before);
    return resized.resolved;
  };
  u32 plain = resize("w-[50vw]");
  u32 typeset = resize("typeset w-[50vw]");
  EXPECT_EQ(plain, 1u);
  EXPECT_EQ(typeset, plain);
}

TEST(ui_style_typeset_matched_heading_viewport_resize) {
  Doc d(400);
  Element* article = d.add(nullptr, "typeset w-[50vw] [&_h2]:w-[25vw]", Tag::Article);
  Element* heading = d.add(article, "", Tag::H2);
  d.add(article, "", Tag::H3);
  d.resolve();
  EXPECT(len_is(heading->style->layout.width, 100));
  d.doc.viewport.x = 600;
  ResolveStats resized = d.resolve();
  EXPECT(len_is(heading->style->layout.width, 150));
  EXPECT_EQ(resized.changed, 2u);
  EXPECT_EQ(resized.resolved, 2u);
}

TEST(ui_style_typeset_only_matched_headings_read_parent_style) {
  Doc d(400);
  Element* article = d.add(nullptr, "typeset bg-red-500 sm:bg-blue-500 [&_h2]:bg-inherit", Tag::Article);
  Element* heading = d.add(article, "", Tag::H2);
  d.add(article, "", Tag::H3);
  d.resolve();
  EXPECT_EQ(heading->style->background, hex(kRed));
  d.doc.viewport.x = 800;
  ResolveStats resized = d.resolve();
  EXPECT_EQ(heading->style->background, hex(kBlue));
  EXPECT_EQ(resized.resolved, 2u);
}

TEST(ui_style_typeset_spacing_yields_to_an_explicit_zero) {
  Doc d;
  Element* doc = d.add(nullptr, "typeset", Tag::Article);
  Element* section = d.add(doc, "space-y-0", Tag::Section);
  d.add(section, "", Tag::P);
  Element* middle = d.add(section, "", Tag::P);
  d.add(section, "", Tag::P);
  d.resolve();
  EXPECT(len_is(middle->style->layout.margin[SideTop], 0));
  section->classes = {};
  mark_dirty(section, DirtyStyle);
  d.resolve();
  EXPECT(len_is(middle->style->layout.margin[SideTop], 12.8f));
}

TEST(ui_style_typeset_indent_follows_each_targets_direction) {
  Doc d;
  Element* doc = d.add(nullptr, "typeset", Tag::Article);
  Element* quote = d.add(doc, "", Tag::Blockquote);
  Element* list = d.add(quote, "", Tag::Ul);
  Element* numbered = d.add(doc, "", Tag::Ol);
  const Attr rtl[] = {{"dir", "rtl"}};
  const Attr ltr[] = {{"dir", "ltr"}};
  set_attrs(numbered, ltr);
  const bool directions[] = {false, true, false};
  for (bool right : directions) {
    if (right) set_attrs(doc, rtl);
    else doc->set_attrs({});
    mark_dirty(doc, DirtyStyle);
    d.resolve();
    auto start = right ? SideRight : SideLeft, end = right ? SideLeft : SideRight;
    EXPECT_EQ(quote->style->layout.border[start], 2);
    EXPECT_EQ(quote->style->layout.border[end], 0);
    EXPECT(len_is(quote->style->layout.padding[start], 14) && len_is(quote->style->layout.padding[end], 0));
    EXPECT(len_is(list->style->layout.padding[start], 20) && len_is(list->style->layout.padding[end], 0));
    EXPECT(len_is(numbered->style->layout.padding[SideLeft], 20) && len_is(numbered->style->layout.padding[SideRight], 0));
  }
}

TEST(ui_style_typeset_quote_and_list_edge_overrides) {
  struct Edges { f32 left, right; };
  const struct {
    bool local_ltr;
    const char* quote_classes;
    const char* list_classes;
    Edges border, quote_padding, list_padding;
  } cases[] = {
      {false, "border-s-4 ps-2", "ps-2", {0, 4}, {0, 8}, {0, 8}},
      {false, "border-s-0 ps-0", "ps-0", {0, 0}, {0, 0}, {0, 0}},
      {false, "border-e-4 pe-2", "pe-2", {4, 2}, {8, 14}, {8, 20}},
      {false, "border-e-0 pe-0", "pe-0", {0, 2}, {0, 14}, {0, 20}},
      {false, "border-l-4 pl-2", "pl-2", {4, 2}, {8, 14}, {8, 20}},
      {false, "border-r-4 pr-2", "pr-2", {0, 4}, {0, 8}, {0, 8}},
      {false, "border-s-4 border-l-8 ps-2 pl-3", "ps-2 pl-3", {8, 4}, {12, 8}, {12, 8}},
      {true, "border-s-4 ps-2", "ps-2", {4, 0}, {8, 0}, {8, 0}},
      {true, "border-e-4 pe-2", "pe-2", {2, 4}, {14, 8}, {20, 8}},
  };
  const Attr rtl[] = {{"dir", "rtl"}}, ltr[] = {{"dir", "ltr"}};
  for (const auto& c : cases) {
    Doc d;
    Element* article = d.add(nullptr, "typeset text-[16px]", Tag::Article);
    set_attrs(article, rtl);
    Element* quote = d.add(article, cstr(c.quote_classes), Tag::Blockquote);
    if (c.local_ltr) set_attrs(quote, ltr);
    Element* list = d.add(quote, cstr(c.list_classes), Tag::Ol);
    d.resolve();

    const char* dir = c.local_ltr ? "ltr" : "rtl";
    const auto& border = quote->style->layout.border;
    EXPECTF(border[SideLeft] == c.border.left && border[SideRight] == c.border.right,
            "%s blockquote '%s' border L/R: %g/%g, expected %g/%g", dir, c.quote_classes,
            border[SideLeft], border[SideRight], c.border.left, c.border.right);
    auto check_padding = [&](Element* el, const char* tag, const char* classes, Edges expected) {
      const auto& p = el->style->layout.padding;
      EXPECTF(len_is(p[SideLeft], expected.left) && len_is(p[SideRight], expected.right),
              "%s %s '%s' padding L/R: %g/%g, expected %g/%g", dir, tag, classes,
              p[SideLeft].px, p[SideRight].px, expected.left, expected.right);
    };
    check_padding(quote, "blockquote", c.quote_classes, c.quote_padding);
    check_padding(list, "ol", c.list_classes, c.list_padding);
  }
}

TEST(ui_style_typeset_nested_containers_do_not_displace_an_author_rule) {
  Doc d;
  Element* owner = nullptr;
  for (u32 i = 0; i < 32; ++i) owner = d.add(owner, "typeset");
  Element* section = d.add(owner, "[&_h2]:text-[42px]", Tag::Section);
  Element* heading = d.add(section, "", Tag::H2);
  d.resolve();
  EXPECT_EQ(heading->style->text.size, 42);
  section->classes = {};
  mark_dirty(section, DirtyStyle);
  d.resolve();
  EXPECT_EQ(heading->style->text.size, 24);
  u64 before = heap_alloc_count();
  EXPECT_EQ(d.resolve().resolved, 0u);
  EXPECT_EQ(heap_alloc_count(), before);
}

TEST(ui_style_space_and_divide) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* row = d.add(root, "flex space-x-2");
  Element* kids[3];
  for (u32 i = 0; i < 3; i++) kids[i] = d.add(row, "");
  Element* col = d.add(root, "divide-y divide-red-500");
  Element* rows[2];
  for (u32 i = 0; i < 2; i++) rows[i] = d.add(col, "");
  Element* rev = d.add(root, "flex flex-row-reverse space-x-4 space-x-reverse");
  Element* rk[2];
  for (u32 i = 0; i < 2; i++) rk[i] = d.add(rev, "");
  d.resolve();
  EXPECT(len_is(kids[0]->style->layout.margin[SideRight], 8) && len_is(kids[0]->style->layout.margin[SideLeft], 0));
  EXPECT(len_is(kids[1]->style->layout.margin[SideRight], 8));
  EXPECT(len_is(kids[2]->style->layout.margin[SideRight], 0));
  EXPECT(len_is(row->style->layout.margin[SideRight], 0));
  EXPECT(rows[0]->style->layout.border[SideBottom] == 1 && rows[0]->style->layout.border[SideTop] == 0);
  EXPECT_EQ(rows[0]->style->border_color[SideBottom], hex(kRed));
  EXPECT(rows[1]->style->layout.border[SideBottom] == 0);
  EXPECT(len_is(rk[0]->style->layout.margin[SideLeft], 16) && len_is(rk[0]->style->layout.margin[SideRight], 0));
  // The child's own margin class beats space-x (the space rule has zero specificity).
  Doc o;
  Element* orr = o.add(nullptr, "");
  Element* orow = o.add(orr, "space-y-4");
  Element* first = o.add(orow, "mb-1");
  o.add(orow, "");
  o.resolve();
  EXPECT(len_is(first->style->layout.margin[SideBottom], 4));
  // Appending a child moves "last": the old last child gets the space.
  Element* added = d.add(row, "");
  mark_dirty(row, DirtyStyle);
  d.resolve();
  EXPECT(len_is(kids[2]->style->layout.margin[SideRight], 8));
  EXPECT(len_is(added->style->layout.margin[SideRight], 0));
}

TEST(ui_style_pseudo_elements) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* el = d.add(root, "relative before:absolute before:inset-0 before:bg-red-500 after:content-['x'] after:w-2 p-2");
  Element* plain = d.add(root, "p-2");
  d.resolve();
  REQUIRE(el->pseudo() && el->pseudo()->before && el->pseudo()->after);
  EXPECT_EQ(el->pseudo()->before->layout.position, Position::Absolute);
  EXPECT_EQ(el->pseudo()->before->background, hex(kRed));
  EXPECT_EQ(el->pseudo()->before_content, "");
  EXPECT_EQ(el->pseudo()->after_content, "x");
  EXPECT(len_is(el->pseudo()->after->layout.width, 8));
  EXPECT_EQ(el->style->background.a, 0);
  EXPECT(len_is(el->style->layout.padding[0], 8));
  EXPECT(!plain->pseudo());
  // Pseudo-elements inherit from their element.
  Doc t;
  Element* tr = t.add(nullptr, "");
  Element* te = t.add(tr, "text-red-500 after:content-['*'] hover:after:text-blue-500");
  t.resolve();
  REQUIRE(te->pseudo() && te->pseudo()->after);
  EXPECT_EQ(te->pseudo()->after->text.color, hex(kRed));
  te->state = StateHover;
  mark_dirty(te, DirtyStyle);
  t.resolve();
  EXPECT_EQ(te->pseudo()->after->text.color, hex(kBlue));
}

TEST(ui_style_container_queries) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* card = d.add(root, "@container/card");
  Element* body = d.add(card, "flex-col @md/card:flex-row @[300px]/card:p-4 @max-sm:hidden");
  Element* anon = d.add(root, "@container");
  Element* anon_child = d.add(anon, "@sm:p-2");
  d.resolve();  // no layout yet: containers are 0 wide
  EXPECT_EQ(body->style->layout.flex_direction, FlexDirection::Column);
  EXPECT_EQ(body->style->layout.display, Display::None);
  card->rect = {0, 0, 500, 100};
  anon->rect = {0, 0, 400, 100};
  ResolveOptions recheck;
  recheck.recheck_containers = true;
  ResolveStats st = d.resolve(recheck);
  EXPECT_EQ(body->style->layout.flex_direction, FlexDirection::Row);  // 500 >= 28rem (448)
  EXPECT(len_is(body->style->layout.padding[0], 16));
  EXPECT_EQ(body->style->layout.display, Display::Block);
  EXPECT(len_is(anon_child->style->layout.padding[0], 8));  // 400 >= 24rem (384)
  EXPECT_EQ(st.resolved, 2);
}

// ---------------------------------------------------------------------------------------------
// Cascade

TEST(ui_style_native_reset_strong_relative_weight) {
  Doc d;
  Element* parent = d.add(nullptr, "font-extrabold");
  Element* strong = d.add(parent, "", Tag::Strong);
  Element* overridden = d.add(parent, "font-normal", Tag::Strong);
  d.resolve();
  EXPECT_EQ(parent->style->text.weight, 800);
  EXPECT_EQ(strong->style->text.weight, 900);
  EXPECT_EQ(overridden->style->text.weight, 400);
}

TEST(ui_style_inheritance) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* parent = d.add(root,
                          "text-red-500 text-lg font-bold italic leading-8 tracking-wide cursor-pointer invisible "
                          "pointer-events-none uppercase underline decoration-blue-500 p-4 bg-red-500");
  Element* child = d.add(parent, "");
  Element* small = d.add(parent, "text-sm visible");
  Element* em = d.add(parent, "text-[1.5em] w-[2em]");
  Element* grandchild = d.add(child, "");
  Element* ratio = d.add(root, "text-2xl/[1.5]");
  Element* ratio_child = d.add(ratio, "text-sm");
  d.resolve();
  const Style* c = child->style;
  EXPECT(c->text.color == hex(kRed) && c->text.size == 18 && c->text.weight == 700 && c->text.italic);
  EXPECT_NEAR(c->text.line_height, 32, 1e-4);  // leading-8 is a length: it inherits as 32px
  EXPECT_NEAR(c->text.letter_spacing, 0.45f, 1e-4);  // 0.025em of 18px, inherited as a length
  EXPECT(c->cursor == CursorKind::Pointer && c->visibility == Visibility::Hidden && c->pointer_events == PointerEvents::None);
  EXPECT_EQ(c->text.transform, TextTransform::Uppercase);
  EXPECT(c->text.decoration_lines == DecorationUnderline && c->text.decoration_color == hex(kBlue));
  EXPECT(len_is(c->layout.padding[0], 0) && c->background.a == 0);  // not inherited
  EXPECT(small->style->text.size == 14 && small->style->text.line_height == 20 && small->style->visibility == Visibility::Visible);
  EXPECT_EQ(em->style->text.size, 27);  // font-size em: the parent's font size
  EXPECT(len_is(em->style->layout.width, 54));  // other em: the own font size
  EXPECT(grandchild->style == child->style);
  // A unitless line height inherits as the number: 1.5 of the child's 14px.
  EXPECT_NEAR(ratio->style->text.line_height, 36, 1e-4);
  EXPECT_NEAR(ratio_child->style->text.line_height, 20, 1e-4);  // text-sm sets its own
  Element* plain = d.add(ratio, "font-mono");
  mark_dirty(plain, DirtyStyle);
  d.resolve();
  EXPECT_NEAR(plain->style->text.line_height, 36, 1e-4);
  EXPECT_EQ(plain->style->text.family, FontFamily::Mono);
  // text-box-edge inherits; text-box-trim does not (a trimmed div's text children keep their line boxes).
  Element* trimmed = d.add(root, "text-box-trim-both text-box-edge-cap");
  Element* trimmed_child = d.add(trimmed, "");
  mark_dirty(trimmed, DirtyStyle);
  mark_dirty(trimmed_child, DirtyStyle);
  d.resolve();
  EXPECT_EQ(trimmed_child->style->text.text_box_edge, TextBoxEdge::Cap);
  EXPECT_EQ(trimmed_child->style->text_box_trim, TextBoxTrim::None);
}

TEST(ui_style_custom_properties) {
  Doc d;
  Element* root = d.add(nullptr, "[--gap:12px]");
  Element* mid = d.add(root, "");
  const Attr vars[] = {{"--sidebar-width", "16rem"}, {"--accent-x", "#ff0000"}};
  set_attrs(mid, vars);
  Element* leaf = d.add(mid, "w-(--sidebar-width) gap-(--gap) bg-(--accent-x) border border-(--accent-x)");
  Element* over = d.add(mid, "[--gap:4px] gap-(--gap)");
  Element* token = d.add(root, "[--primary:oklch(0.6_0.2_250)] bg-primary");
  Element* token_child = d.add(token, "text-primary");
  Element* other = d.add(root, "bg-primary");
  d.resolve();
  EXPECT(len_is(leaf->style->layout.width, 256));
  EXPECT(len_is(leaf->style->layout.gap_row, 12) && len_is(over->style->layout.gap_column, 4));
  EXPECT(leaf->style->background == hex(0xff0000) && leaf->style->border_color[0] == hex(0xff0000));
  Color c;
  EXPECT(parse_color("oklch(0.6 0.2 250)", &c));
  EXPECT(token->style->background == c && token_child->style->text.color == c);
  EXPECT_EQ(other->style->background, hex(0x2563eb));
  // A changed inline variable re-resolves the elements that read it: mid and leaf, not `over`
  // (it reads only --gap, unless the two names share a bit of the read filters).
  const Attr wider[] = {{"--sidebar-width", "20rem"}, {"--accent-x", "#ff0000"}};
  set_attrs(mid, wider);
  mark_dirty(mid, DirtyStyle);
  ResolveStats st = d.resolve();
  EXPECT(len_is(leaf->style->layout.width, 320));
  EXPECT(leaf->dirty & DirtyLayout);
  EXPECT_EQ(st.resolved, (var_bloom_bit(var_id("--sidebar-width")) & var_bloom_bit(var_id("--gap"))) ? 3u : 2u);
  // The theme on the root: --radius drives the radius scale everywhere below.
  Doc r;
  Element* rr = r.add(nullptr, "[--radius:0.5rem]");
  Element* box = r.add(rr, "rounded-lg");
  r.resolve();
  EXPECT_EQ(box->style->radius[0], 8);
}

TEST(ui_style_dark_subtree) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* light = d.add(root, "border bg-popover");
  Element* dark = d.add(root, "dark bg-background text-foreground");
  Element* inner = d.add(dark, "bg-card border dark:shadow-xs");
  Element* inherits = d.add(inner, "");
  d.resolve();
  EXPECT(root->style->background == hex(0xfafafa) && root->style->text.color == hex(0x09090b));  // body
  EXPECT(light->style->border_color[0] == hex(0xe4e4e7) && light->style->background == hex(0xffffff));
  EXPECT(dark->style->background == hex(0x09090b) && dark->style->text.color == hex(0xfafafa));
  EXPECT_EQ(inner->style->background, hex(0x09090b));
  EXPECT_EQ(inner->style->border_color[0], hex(0x27272a));
  EXPECT(inner->style->shadows != nullptr);
  EXPECT_EQ(inherits->style->text.color, hex(0xfafafa));
  // Toggling the theme restyles the subtree.
  dark->classes = "bg-background text-foreground";
  mark_dirty(dark, DirtyStyle);
  d.resolve();
  EXPECT(inner->style->background == hex(0xffffff) && !inner->style->shadows);
  EXPECT_EQ(inherits->style->text.color, hex(0x09090b));
}

TEST(ui_style_theme_reuses_matching_across_rows) {
  BigTree t(100);
  Element* root = t.add(nullptr, "");
  constexpr Str row = "bg-background hover:bg-red-500";
  for (u32 i = 0; i < 96; i++) t.add(root, row);
  root->last->state = StateHover;
  Element* scoped = t.add(root, "[--background:#123456]");
  Element* leaf = t.add(scoped, row);
  t.resolve();
  for (u32 toggle = 0; toggle < 2; toggle++) {
    bool dark = toggle == 0;
    root->classes = dark ? Str("dark") : Str("");
    mark_dirty(root, DirtyStyle);
    ResolveStats st = t.resolve();
    EXPECTF(st.resolved < 10, "%u rule matches for 96 repeated rows", st.resolved);
    EXPECT_EQ(t.nodes[95].style->background, dark ? hex(0x09090b) : hex(0xfafafa));
    EXPECT_EQ(t.nodes[96].style->background, hex(kRed));
    EXPECT_EQ(leaf->style->background, hex(0x123456));
  }
  release_tree(&t);
}

TEST(ui_style_memo_and_theme_share_keep_distinct_lifetimes) {
  BudgetScope budget;
  style_sweep();
  BigTree t(1007);
  Element* root = t.add(nullptr, "");
  constexpr Str local = "bg-background hover:bg-red-500";
  Element* row = t.add(root, local);
  for (u32 i = 1; i < 1000; i++) t.add(root, local);
  Element* hidden = t.add(root, local);
  static const Attr hidden_attr[] = {{"hidden", ""}};
  set_attrs(hidden, hidden_attr);
  for (u32 i = 0; i < 5; i++) t.add(root, "p-2 md:p-4");
  t.resolve();
  auto restyle_row = [&] {
    mark_dirty(row, DirtyStyle);
    return t.resolve().resolved;
  };
  EXPECT_EQ(restyle_row(), 1);
  EXPECT_EQ(restyle_row(), 0);
  for (u32 i = 0; i < 4; i++) {
    bool dark = !(i & 1);
    root->classes = dark ? Str("dark") : Str("");
    mark_dirty(root, DirtyStyle);
    u32 probes = iw_test_style_memo_probes;
    u64 allocs = heap_alloc_count();
    ResolveStats st = t.resolve();
    u64 extra_allocs = heap_alloc_count() - allocs;
    EXPECT_EQ(iw_test_style_memo_probes - probes, 0);
    if (i >= 2) EXPECT_EQ(extra_allocs, 0);
    EXPECT_EQ(row->style->background, dark ? hex(0x09090b) : hex(0xfafafa));
    EXPECT(hidden->style->layout.display == Display::None);
    EXPECT(st.resolved <= 4);  // both row classes share matches within the theme walk
  }
  EXPECT_EQ(restyle_row(), 1);  // same light inputs, but the old entry is stale
  EXPECT_EQ(restyle_row(), 0);
  EXPECT(row->style_track.deps & StateHover);
  row->state = StateHover;
  EXPECT_EQ(restyle_row(), 1);
  const u32 states[] = {0, StateHover, 0};
  for (u32 state : states) {
    row->state = state;
    EXPECT_EQ(restyle_row(), 0);
    EXPECT_EQ(row->style->background, state ? hex(kRed) : hex(0xfafafa));
  }
  EXPECT(root->last->style->layout.padding[SideLeft].px == 16);
  t.doc.viewport.x = 320;
  t.resolve();
  for (Element* e = hidden->next; e; e = e->next)
    EXPECT(e->style->layout.padding[SideLeft].px == 8);  // no viewport result leaked into the persistent memo
  EXPECT_EQ(restyle_row(), 1);  // viewport recheck also advanced the epoch
  EXPECT_EQ(restyle_row(), 0);
  release_tree(&t);
}

TEST(ui_style_interning_and_dirty_bits) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* a = d.add(root, "p-4 bg-red-500 hover:p-6");
  Element* b = d.add(root, "p-4 bg-red-500 hover:bg-blue-500");
  Element* c = d.add(root, "bg-red-500 p-4 hover:bg-blue-500");
  Element* t = d.add(root, "hover:text-blue-500 focus:text-lg");
  Element* l = d.add(root, "line-clamp-2 hover:line-clamp-1");
  d.resolve();
  EXPECT(b->style == c->style && a->style == b->style);
  EXPECT(b->dirty & DirtyLayout);  // first resolution
  Element* all[] = {a, b, c, t, l};
  for (Element* e : all) e->dirty = 0;
  root->dirty = 0;
  // Hover changing only a background: DirtyPaint.
  b->state = StateHover;
  mark_dirty(b, DirtyStyle);
  ResolveStats st = d.resolve();
  EXPECT(st.resolved == 1 && st.changed == 1 && st.layout_changed == 0);
  EXPECT((b->dirty & DirtyPaint) && !(b->dirty & DirtyLayout));
  EXPECT_EQ(b->style->background, hex(kBlue));
  // Hover changing padding: DirtyLayout.
  a->state = StateHover;
  mark_dirty(a, DirtyStyle);
  st = d.resolve();
  EXPECT(st.layout_changed == 1 && (a->dirty & DirtyLayout));
  // Text color is paint only, font size is layout.
  t->state = StateHover;
  mark_dirty(t, DirtyStyle);
  d.resolve();
  EXPECT((t->dirty & DirtyPaint) && !(t->dirty & DirtyLayout));
  t->state = StateHover | StateFocus;
  mark_dirty(t, DirtyStyle);
  d.resolve();
  EXPECT(t->dirty & DirtyLayout);
  // A line clamp changes a text's measured height (as an ellipsis does its lines): layout too.
  l->state = StateHover;
  mark_dirty(l, DirtyStyle);
  st = d.resolve();
  EXPECT(st.layout_changed == 1 && (l->dirty & DirtyLayout) && l->style->line_clamp == 1);
  // Back to a known combination: cached, no compute.
  b->state = 0;
  mark_dirty(b, DirtyStyle);
  st = d.resolve();
  EXPECT(b->style == c->style && st.computed == 0);
  // A state no rule tests: re-matched, unchanged, no dirty bits.
  c->dirty = 0;
  c->state = StateActive;
  mark_dirty(c, DirtyStyle);
  st = d.resolve();
  EXPECT(st.changed == 0 && !(c->dirty & (DirtyPaint | DirtyLayout)));
  // Nothing dirty: nothing visited.
  st = d.resolve();
  EXPECT_EQ(st.visited, 0);
  EXPECT_EQ(st.passes, 0);
  // Shadows and track lists are interned too.
  const Style* s1 = S("shadow-md grid grid-cols-[1fr_auto]");
  const Style* s2 = S("grid-cols-[1fr_auto] grid shadow-md p-1");
  EXPECT(s1->shadows == s2->shadows && s1->layout.grid_template_columns == s2->layout.grid_template_columns);
  EXPECT(intern_style(*s1) == s1);
  EXPECT(default_style() == intern_style(Style{}));
}

TEST(ui_style_table_common_inherited_inputs) {
  BigTree t(1003);
  Element* root = t.add(nullptr, "caption-top border-separate");
  for (u32 i = 0; i < 1000; i++) t.add(root, "");
  t.resolve();
  root->classes = "caption-bottom";
  mark_dirty(root, DirtyStyle);
  EXPECT_EQ(t.resolve().layout_changed, 0u);
  EXPECT(root->last->style->text.caption_bottom);

  Element* table = t.add(root, "table");
  Element* caption = t.add(table, "table-caption");
  t.resolve();
  root->classes = "caption-top";
  mark_dirty(root, DirtyStyle);
  EXPECT_EQ(t.resolve().layout_changed, 1u);
  EXPECT(!caption->style->text.caption_bottom);
  root->classes = "caption-top border-spacing-2";
  mark_dirty(root, DirtyStyle);
  EXPECT_EQ(t.resolve().layout_changed, 1u);
  root->classes = "caption-top border-spacing-2 border-collapse";
  mark_dirty(root, DirtyStyle);
  EXPECT_EQ(t.resolve().layout_changed, 1u);
  release_tree(&t);
}

TEST(ui_style_memo_alternating_classes) {
  BigTree t(2);
  Element* root = t.add(nullptr, "text-red-500");
  Element* row = t.add(root, "p-2 hover:p-3");
  auto toggle = [&](Str cls) {
    row->classes = cls;
    mark_dirty(row, DirtyStyle);
    return t.resolve();
  };
  t.resolve();
  const Style* a = row->style;
  toggle("p-4");
  const Style* b = row->style;
  toggle("p-2 hover:p-3");
  EXPECT(row->style == a && a != b);
  ResolveStats st = toggle("p-4");
  EXPECT(st.resolved == 0 && st.changed == 1 && row->style == b);
  st = toggle("p-2 hover:p-3");
  EXPECT(st.resolved == 0 && st.changed == 1 && row->style == a);
  row->state = StateHover;
  toggle(row->classes);
  EXPECT(row->style->layout.padding[SideLeft].px == 12);
  root->classes = "text-blue-500";
  mark_dirty(root, DirtyStyle);
  t.resolve();
  EXPECT(row->style->text.color == hex(kBlue));
  static const Attr hidden[] = {{"hidden", ""}};
  set_attrs(row, hidden);
  toggle(row->classes);
  EXPECT(row->style->layout.display == Display::None);
  row->set_attrs({});
  toggle(row->classes);
  EXPECT(row->style->layout.display != Display::None);
  style_sweep();
  style_sweep();
  st = toggle(row->classes);
  EXPECT(st.resolved == 1 && st.changed == 0);
  release_tree(&t);
}

TEST(ui_style_memo_bulk_restyles_share_row_matches) {
  BigTree t(25);
  Element* root = t.add(nullptr, "");
  for (u32 i = 1; i < t.cap; ++i) t.add(root, "p-2");
  t.resolve();
  for (u32 pass = 0; pass < 2; ++pass) {
    bool full = pass == 0;
    if (full) mark_dirty(root, DirtyStyle);
    for (Element* row = root->first; row; row = row->next) {
      if (!full) row->classes = "p-4";
      mark_dirty(row, DirtyStyle);
    }
    u32 before = iw_test_style_memo_probes;
    ResolveStats st = t.resolve();
    if (full) EXPECT_EQ(iw_test_style_memo_probes - before, 0);
    EXPECT(st.resolved < 8);
    for (Element* row = root->first; row; row = row->next)
      EXPECT_EQ(row->style->layout.padding[SideLeft].px, full ? 8 : 16);
  }
  release_tree(&t);
}

TEST(ui_style_memo_partial_root_restyle_preserves_other_document) {
  BudgetScope budget;
  style_sweep();
  BigTree a(2), b(1001);
  Element* row = a.add(a.add(nullptr, ""), "p-2");
  Element* root = b.add(nullptr, "");
  for (u32 i = 1; i < b.cap; ++i) b.add(root, "p-2");
  a.resolve();
  b.resolve();
  auto probe = [&] {
    mark_dirty(row, DirtyStyle);
    return a.resolve().resolved;
  };
  EXPECT_EQ(probe(), 1);
  EXPECT_EQ(probe(), 0);
  root->first->classes = "p-4";
  mark_dirty(root->first, DirtyStyle);
  mark_dirty(root, DirtyStyle);
  b.resolve();
  EXPECT_EQ(root->first->style->layout.padding[SideLeft].px, 16);
  EXPECT_EQ(probe(), 0);
  release_tree(&a);
  release_tree(&b);
}

namespace cascade_impl {
extern u32 g_memo_epoch;
}

TEST(ui_style_memo_unread_root_variable_preserves_other_document) {
  BudgetScope budget;
  style_sweep();
  BigTree a(2), b(2);
  Element* row = a.add(a.add(nullptr, ""), "p-2");
  Element* root = b.add(nullptr, "[--row-width:var(--ui-panel-available-width)]");
  Element* child = b.add(root, "p-2");
  const Attr narrow[] = {{"--ui-panel-available-width", "100px"}};
  const Attr wide[] = {{"--ui-panel-available-width", "101px"}};
  set_attrs(root, narrow);
  a.resolve();
  b.resolve();
  auto probe = [&] {
    mark_dirty(row, DirtyStyle);
    return a.resolve().resolved;
  };
  EXPECT_EQ(probe(), 1);
  EXPECT_EQ(probe(), 0);
  auto resize = [&](const Attr (&attrs)[1], u32 visits, u32 invalidations) {
    set_attrs(root, attrs);
    mark_dirty(root, DirtyStyle);
    u32 epoch = cascade_impl::g_memo_epoch;
    EXPECT_EQ(b.resolve().visited, visits);
    EXPECT_EQ(cascade_impl::g_memo_epoch - epoch, invalidations);
    EXPECT_EQ(probe(), invalidations);
  };
  resize(wide, 1, 0);

  // The same root change is global once a descendant reads it through the alias.
  child->classes = "w-(--row-width)";
  mark_dirty(child, DirtyStyle);
  b.resolve();
  EXPECT_EQ(child->style->layout.width.px, 101);
  resize(narrow, 2, 1);
  EXPECT_EQ(child->style->layout.width.px, 100);

  // Once the last reader drops the alias, neither of the next two resizes invalidates A.
  child->classes = "p-2";
  mark_dirty(child, DirtyStyle);
  b.resolve();
  EXPECT_EQ(child->style->layout.padding[SideLeft].px, 8);
  resize(wide, 1, 0);
  resize(narrow, 1, 0);

  child->classes = "w-(--row-width)";
  mark_dirty(child, DirtyStyle);
  b.resolve();
  resize(wide, 2, 1);
  EXPECT_EQ(child->style->layout.width.px, 101);
  release_tree(&a);
  release_tree(&b);
}

TEST(ui_style_variable_walk_preserves_skipped_readers) {
  BudgetScope budget;
  BigTree t(5);
  Element* root = t.add(nullptr, "");
  Element* branch = t.add(root, "");
  Element* width = t.add(branch, "w-(--ui-panel-available-width)");
  Element* height = t.add(t.add(root, ""), "h-(--ui-panel-available-height)");
  Attr attrs[] = {{"--ui-panel-available-width", ""}, {"--ui-panel-available-height", ""}};
  set_attrs(root, attrs);
  auto resize = [&](Str w, Str h) {
    attrs[0].value = w;
    attrs[1].value = h;
    mark_dirty(root, DirtyStyle);
    return t.resolve();
  };
  resize("100px", "80px");
  EXPECT_EQ(width->style->layout.width.px, 100);
  EXPECT_EQ(height->style->layout.height.px, 80);

  // The width subtree is now empty. Checking its stale bit must not discard the
  // height dependency of the other subtree, which the width change skips.
  remove_child(width);
  mark_dirty(branch, DirtyStyle);
  t.resolve();
  u32 epoch = cascade_impl::g_memo_epoch;
  EXPECT_EQ(resize("101px", "80px").resolved, 1);
  EXPECT_EQ(resize("102px", "80px").visited, 1);
  EXPECT_EQ(cascade_impl::g_memo_epoch, epoch);
  EXPECT_EQ(resize("102px", "81px").visited, 3);
  EXPECT_EQ(height->style->layout.height.px, 81);
  EXPECT_EQ(cascade_impl::g_memo_epoch - epoch, 1);
  release_tree(&t);
}

TEST(ui_style_memo_responsive_hover_waits_for_batch) {
  BigTree t(17);
  Element* root = t.add(nullptr, "");
  for (u32 i = 1; i < t.cap; ++i) t.add(root, "p-2 md:p-4 hover:bg-red-500");
  t.resolve();
  Element* row = root->first;
  const Style* plain = row->style;
  const Style* hovered = nullptr;
  const u32 states[] = {StateHover, 0};
  for (u32 state : states) {
    row->state = state;
    mark_dirty(row, DirtyStyle);
    u32 before = iw_test_style_memo_entries;
    EXPECT_EQ(t.resolve().resolved, 1);
    EXPECT_EQ(iw_test_style_memo_entries - before, 0);
    EXPECT_EQ(row->style->layout.padding[SideLeft].px, 16);
    if (state) {
      hovered = row->style;
      EXPECT_EQ(hovered->background, hex(kRed));
    } else EXPECT(row->style == plain);
  }

  for (Element* e = root->first; e; e = e->next) {
    e->state = StateHover;
    mark_dirty(e, DirtyStyle);
  }
  // Four direct matches, then one match shared by the remaining rows.
  EXPECT_EQ(t.resolve().resolved, 5);
  for (Element* e = root->first; e; e = e->next) EXPECT(e->style == hovered);
  release_tree(&t);
}

namespace cascade_impl {
struct ResolveMemo;
ResolveMemo& memo_for(const Element* el);
}

TEST(ui_style_memo_collision_preserves_traversal_and_styles) {
  BudgetScope budget;
  BigTree t(258);
  Element* root = t.add(nullptr, "");
  HashMap<const void*, Element*> owners;
  Element *a = nullptr, *collision = nullptr, *separate = nullptr;
  for (u32 i = 1; i < t.cap; i++) {
    Element* row = t.add(root, "text-red-500 hover:text-blue-500");
    Element*& first = owners.get_or_add(&cascade_impl::memo_for(row));
    if (!first) first = row;
    else if (!a) a = first, collision = row;
  }
  REQUIRE(a);
  for (u32 i = 1; i < t.n && !separate; i++)
    if (&cascade_impl::memo_for(&t.nodes[i]) != &cascade_impl::memo_for(a)) separate = &t.nodes[i];
  REQUIRE(separate);
  a->state = StateHover;
  style_cache_bypass(true);
  t.resolve();
  style_cache_bypass(false);
  const Style* hovered = a->style;
  const Style* plain = separate->style;
  EXPECT(hovered != plain);
  u32 visits = 0;
  Element* peers[] = {separate, collision};
  for (Element* other : peers) {
    for (u32 i = 0; i < 6; i++) {
      a->state = i % 2 ? StateHover : 0;
      other->state = i % 2 ? 0 : StateHover;
      mark_dirty(a, DirtyStyle);
      mark_dirty(other, DirtyStyle);
      ResolveStats st = t.resolve();
      EXPECT(a->style == (a->state ? hovered : plain));
      EXPECT(other->style == (other->state ? hovered : plain));
      if (i < 2) continue;
      if (!visits) visits = st.visited;
      EXPECT(st.visited == visits && st.changed == 2);
      EXPECT(other == separate ? st.resolved == 0 : st.resolved > 0);
    }
  }
  release_tree(&t);
}

TEST(ui_style_incremental_hover) {
  // Many buttons: hovering one resolves only it (and nothing else, its icon included).
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* row = d.add(root, "flex gap-2");
  Str cls = join(join(kButtonBase, "hover:bg-accent hover:text-accent-foreground"), kButtonSize);
  Element* buttons[20];
  Element* icons[20];
  for (u32 i = 0; i < 20; i++) {
    buttons[i] = d.add(row, cls, Tag::Button);
    icons[i] = d.add(buttons[i], "", Tag::Icon);
    d.add(buttons[i], "", Tag::Text);
  }
  ResolveStats st = d.resolve();
  EXPECT_EQ(st.resolved, 62);
  EXPECT(st.computed <= 6);  // every button shares one computation, its icon and text another each
  buttons[7]->state = StateHover;
  row->state = StateHover;
  root->state = StateHover;
  Element* chain[] = {buttons[7], row, root};
  for (Element* e : chain) mark_dirty(e, DirtyStyle);
  st = d.resolve();
  EXPECT_EQ(buttons[7]->style->background, hex(0xf4f4f5));
  EXPECT_EQ(icons[7]->style->text.stroke, hex(0x18181b));  // the color changed: inherited by the icon
  EXPECT_EQ(st.resolved, 5);  // root, row, the button, then its icon and text (inherited color)
  // A group: hovering the container restyles only the elements testing it.
  Doc g;
  Element* gr = g.add(nullptr, "");
  Element* item = g.add(gr, "group/menu-item relative");
  Element* action = g.add(item, "opacity-0 group-hover/menu-item:opacity-100");
  for (u32 i = 0; i < 10; i++) g.add(item, "p-1");
  Element* deep = g.add(g.add(item, ""), "group-hover/menu-item:text-red-500");
  g.resolve();
  item->state = StateHover;
  mark_dirty(item, DirtyStyle);
  st = g.resolve();
  EXPECT(action->style->opacity == 1 && deep->style->text.color == hex(kRed));
  EXPECT_EQ(st.resolved, 3);  // item, action, deep
}

u32 subtree_size(const Element* e) {
  u32 n = 1;
  for (const Element* c = e->first; c; c = c->next) n += subtree_size(c);
  return n;
}

// Copies the tree under src into m (preorder), recording the pairs.
void mirror_tree(BigTree& m, Element* parent, Element* src, Element** from, Element** to, u32* k) {
  Element* e = m.add(parent, src->classes, src->tag);
  e->set_attrs(src->attrs());
  e->state = src->state;
  from[*k] = src, to[*k] = e, (*k)++;
  for (Element* c = src->first; c; c = c->next) mirror_tree(m, e, c, from, to, k);
}

TEST(ui_style_incremental_matches_full) {
  // Random edits resolved incrementally must give the styles of a resolution from scratch.
  const Str classes[] = {
      "group p-2 hover:bg-accent",
      "group/item flex gap-2 data-[state=open]:bg-red-500",
      "group-hover:text-red-500 group-hover/item:underline",
      "peer size-4 checked:bg-primary",
      "peer-checked:text-blue-500 peer-disabled:opacity-50",
      "px-4 has-[>svg]:px-3 has-[:disabled]:opacity-50",
      "[&_svg]:size-4 [&>*]:m-1 hover:[&_svg]:text-red-500",
      "first:mt-1 last:mb-1 odd:bg-muted",
      "in-data-[side=left]:cursor-w-resize",
      "dark:bg-input/30 bg-background",
      "dark",
      "flex space-x-2",
      "divide-y divide-red-500",
      "*:data-[slot=x]:p-2 **:data-[state=open]:font-bold",
      "text-sm md:text-base",
      "aria-invalid:border-destructive border",
      "group-has-[[data-state=open]]/item:font-bold",
      "not-first:border-t",
      "[--w:3rem] w-(--w)",
      "w-(--w) h-[2em]",
      "focus-visible:ring-[3px] focus-visible:ring-ring/50",
      "text-red-500 before:content-['x'] hover:before:text-blue-500",
      "peer/menu",
      "peer-has-[[data-state=open]]/menu:italic",
      "first-of-type:pl-2 last-of-type:pr-2",
      "empty:hidden",
      "",
      "data-[state=open]:[&>svg]:rotate-180",
      "group-data-[state=open]:hidden",
      "[[data-state=open]_&]:opacity-50",
      "has-data-[slot=x]:grid",
      "text-lg/7 tracking-wide",
      "[&:first-child[data-state=open]_svg]:rotate-90 [&:nth-child(2)>*]:italic",
      "group group-empty:opacity-50",
      "group-empty:p-3",
      "rtl:rotate-180 ltr:p-1",
      "rounded-lg hover:rounded-none",
      "rounded-[inherit] border-[inherit]",
      "after:content-['x'] hover:after:bg-red-500 before:w-[50vw]",
      "max-w-[min(90vw,48rem)] text-[clamp(1rem,2.5vw,2rem)]",
      "[--a:var(--w)] w-(--a)",
      "h-(--a) bg-(--c)",
      "[--c:var(--d,red)] text-(--c)",
      "dark [--primary:var(--d,blue)] bg-primary",
      "text-(--d) border border-(--c) [&_svg]:size-(--a)",
      "[--w:var(--w2,1rem)] bg-sidebar",
      "has-[.group]:italic has-[>svg]:pl-1",
  };
  static const Attr open[] = {{"data-state", "open"}};
  static const Attr invalid[] = {{"aria-invalid", "true"}};
  static const Attr side[] = {{"data-side", "left"}};
  static const Attr slot[] = {{"data-slot", "x"}};
  static const Attr var[] = {{"--w", "5rem"}};
  static const Attr rtl[] = {{"dir", "rtl"}};
  static const Attr d[] = {{"--d", "#00ff00"}};
  static const Attr w2[] = {{"--w2", "3rem"}};
  static const Attr c[] = {{"--c", "var(--d)"}};
  static const Attr primary[] = {{"--primary", "#123456"}};
  static const Attr two[] = {{"--w", "2rem"}, {"--d", "blue"}};
  static const Attr sidebar[] = {{"--sidebar", "var(--d)"}, {"data-state", "open"}};
  const Slice<const Attr> attrs[] = {{},     {open, 1}, {invalid, 1}, {side, 1},    {slot, 1},   {var, 1},
                                     {rtl, 1}, {d, 1},  {w2, 1},      {c, 1}, {primary, 1}, {two, 2}, {sidebar, 2}};
  const Tag tags[] = {Tag::Div, Tag::Div, Tag::Span, Tag::Button, Tag::Icon, Tag::Input};
  const u32 states[] = {StateHover, StateFocusVisible, StateChecked, StateDisabled, StateOpen};
  constexpr u32 kNodes = 90, kCap = 160;
  constexpr u32 kRuns = 4, kIterations = 150;
  u32 mismatches = 0;
  for (u32 run = 0; run < kRuns && !mismatches; run++) {
    u32 seed = 0x2545F491u + run * 7919u;
    auto rnd = [&](u32 n) {
      seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
      return seed % n;
    };
    BigTree* t = heap_new<BigTree>(kCap);
    Element* root = t->add(nullptr, "");
    auto container = [&](Element* p) { return p->tag != Tag::Icon && p->tag != Tag::Input; };
    for (u32 i = 1; i < kNodes; i++) {
      Element* parent = &t->nodes[rnd(i)];
      if (!container(parent)) parent = root;
      Element* e = t->add(parent, classes[rnd(IW_COUNT(classes))], tags[rnd(IW_COUNT(tags))]);
      e->set_attrs(attrs[rnd(IW_COUNT(attrs))]);
    }
    t->resolve();
    u32 live = kNodes;  // elements in the tree
    auto attached = [&](Element* e) {
      while (e->parent) e = e->parent;
      return e == root;
    };
    // A random element in the tree, root excluded.
    auto pick = [&]() {
      for (;;) {
        Element* e = &t->nodes[1 + rnd(t->n - 1)];
        if (e->parent && attached(e)) return e;
      }
    };
    Element* from[kCap];
    Element* to[kCap];
    for (u32 iter = 0; iter < kIterations && !mismatches; iter++) {
      Element* e = pick();
      switch (rnd(10)) {
        case 0:
        case 1:
          e->state ^= states[rnd(IW_COUNT(states))];
          mark_dirty(e, DirtyStyle);
          break;
        case 2:
          e->set_attrs(attrs[rnd(IW_COUNT(attrs))]);
          mark_dirty(e, DirtyStyle);
          break;
        case 3:
          e->classes = classes[rnd(IW_COUNT(classes))];
          mark_dirty(e, DirtyStyle);
          break;
        case 4: {
          // Reorder among its siblings.
          Element* p = e->parent;
          remove_child(e);
          insert_child(p, e, rnd(2) ? p->first : nullptr);
          mark_dirty(p, DirtyStyle);
          break;
        }
        case 5: {
          // Move to another parent (not into its own subtree): the tree module resets its style.
          Element* p = rnd(4) ? pick() : root;
          bool inside = false;
          for (Element* a = p; a; a = a->parent) inside |= a == e;
          if (inside || !container(p)) break;
          mark_dirty(e->parent, DirtyStyle);
          remove_child(e);
          append_child(p, e);
          style_release(e);
          mark_dirty(p, DirtyStyle);
          mark_dirty(e, DirtyStyle);
          break;
        }
        case 6: t->doc.viewport = rnd(2) ? V2{1280, 800} : V2{600, 800}; break;
        case 7: {
          // Remove a subtree (keeping most of the tree).
          u32 size = subtree_size(e);
          if (live - size > kNodes / 2) {
            Element* p = e->parent;
            remove_child(e);
            mark_dirty(p, DirtyStyle);
            live -= size;
          }
          break;
        }
        case 8: {
          // Insert a new element at the front or the end.
          if (t->n < kCap && container(e)) {
            Element* x = t->add(e, classes[rnd(IW_COUNT(classes))], tags[rnd(IW_COUNT(tags))]);
            x->set_attrs(attrs[rnd(IW_COUNT(attrs))]);
            if (rnd(2)) {
              remove_child(x);
              insert_child(e, x, e->first);
            }
            mark_dirty(e, DirtyStyle);
            live++;
          }
          break;
        }
        case 9: {
          // Several edits in one frame.
          for (u32 k = 0; k < 3; k++) {
            Element* x = pick();
            x->state ^= states[rnd(IW_COUNT(states))];
            x->set_attrs(attrs[rnd(IW_COUNT(attrs))]);
            mark_dirty(x, DirtyStyle);
          }
          break;
        }
      }
      t->resolve();
      if (iter % 10 == 9) style_sweep();  // evicts what the last iterations used, frees what nothing uses
      BigTree* m = heap_new<BigTree>(kCap);
      m->doc.viewport = t->doc.viewport;
      u32 k = 0;
      mirror_tree(*m, nullptr, root, from, to, &k);
      style_cache_bypass(true);  // computed from scratch: a cache key missing an input shows up
      m->resolve();
      style_cache_bypass(false);
      for (u32 i = 0; i < k && !mismatches; i++) {
        bool same = from[i]->style == to[i]->style;
        const PseudoStyles *pa = from[i]->pseudo(), *pb = to[i]->pseudo();
        same &= !pa == !pb && (!pa || (pa->before == pb->before && pa->after == pb->after));
        if (!same) {
          mismatches++;
          EXPECTF(false, "run %u, iteration %u: element %u (\"%.*s\") differs from a full resolution", run, iter, i,
                  (int)from[i]->classes.len(), from[i]->classes.ptr);
        }
      }
      release_tree(m);
      heap_delete(m);
    }
    release_tree(t);
    heap_delete(t);
  }
  EXPECT_EQ(mismatches, 0);
}
// ---------------------------------------------------------------------------------------------
// Regressions

TEST(ui_style_var_color_rehash) {
  // Nested var() colors parse while the cache of parsed values grows and rehashes: the color being
  // evaluated must stay valid (ASan reports a dangling read otherwise).
  for (u32 i = 0; i < 256; i++) {
    char cls[160];
    snprintf(cls, sizeof cls, "[--a:color-mix(in_oklab,var(--b)_50%%,var(--c))] [--b:rgb(%u,0,0)] [--c:rgb(0,0,%u)]", i,
             255 - i);
    Doc d;
    Element* root = d.add(nullptr, cstr(cls));
    Element* el = d.add(root, "bg-(--a)");
    d.resolve();
    Color want = mix_oklab(col((u8)i, 0, 0, 255), col(0, 0, (u8)(255 - i), 255), 0.5f);
    EXPECTF(el->style->background == want, "iteration %u: #%02x%02x%02x%02x", i, el->style->background.r,
            el->style->background.g, el->style->background.b, el->style->background.a);
  }
}
TEST(ui_style_contributed_owner_position) {
  // inkwell ui Calendar: a selected week. Each day (td) rounds its button only when the day itself is the
  // first or last child: the owner's position, not the button's (index 0 of 1 in its td).
  constexpr Str day =
      "relative h-full w-full p-0 text-center select-none [&:first-child[data-selected=true]_button]:rounded-l-md "
      "[&:last-child[data-selected=true]_button]:rounded-r-md [&:nth-child(2)[data-selected=true]_button]:italic";
  const Attr selected[] = {{"data-selected", "true"}};
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* row = d.add(root, "flex w-full", Tag::Tr);
  Element* days[7];
  Element* buttons[7];
  for (u32 i = 0; i < 7; i++) {
    days[i] = d.add(row, day, Tag::Td);
    set_attrs(days[i], selected);
    buttons[i] = d.add(days[i], "rounded-none", Tag::Button);
  }
  d.resolve();
  EXPECT(buttons[0]->style->radius[CornerTopLeft] == 8 && buttons[0]->style->radius[CornerTopRight] == 0);
  EXPECT(buttons[6]->style->radius[CornerTopRight] == 8 && buttons[6]->style->radius[CornerTopLeft] == 0);
  for (u32 i = 1; i < 6; i++)
    EXPECTF(buttons[i]->style->radius[CornerTopLeft] == 0 && buttons[i]->style->radius[CornerTopRight] == 0,
            "day %u is rounded", i);
  EXPECT(buttons[1]->style->text.italic && !buttons[2]->style->text.italic);
  // Removing the first day makes the second one first: the change of the row's child list
  // re-resolves the days' buttons that depend on their day's position.
  remove_child(days[0]);
  mark_dirty(row, DirtyStyle);
  d.resolve();
  EXPECT_EQ(buttons[1]->style->radius[CornerTopLeft], 8);
  EXPECT(!buttons[1]->style->text.italic && buttons[2]->style->text.italic);
}

TEST(ui_style_dir_attribute) {
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* child = d.add(root, "rtl:rotate-180 ltr:scale-50");
  d.resolve();
  EXPECT(child->style->transform.rotate == 0 && child->style->transform.scale_x == 0.5f);
  const Attr rtl[] = {{"dir", "rtl"}};
  set_attrs(root, rtl);
  mark_dirty(root, DirtyStyle);
  d.resolve();
  EXPECT(child->style->transform.rotate == 180 && child->style->transform.scale_x == 1);
  EXPECT(child->style->text.direction == text::Direction::Rtl);
  const Attr automatic[] = {{"dir", "auto"}};
  set_attrs(root, automatic);
  mark_dirty(root, DirtyStyle);
  d.resolve();
  // No text: the parent's direction (left to right at the root).
  EXPECT(child->style->text.direction == text::Direction::Ltr);
  root->set_attrs({});
  mark_dirty(root, DirtyStyle);
  d.resolve();
  EXPECT_EQ(child->style->transform.rotate, 0);
  EXPECT(child->style->text.direction == text::Direction::Ltr);
  // The element's own dir.
  Element* own = d.add(root, "rtl:rotate-90");
  set_attrs(own, rtl);
  d.resolve();
  EXPECT_EQ(own->style->transform.rotate, 90);
}

TEST(ui_style_has_scope_hover_stays_local) {
  // the component's SidebarProvider wrapper tests its whole subtree with has-data-[variant=inset]: hovering
  // between two items must not rescan it (only what an ancestor's :has() tests triggers that).
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* wrapper = d.add(root, "group/sidebar-wrapper flex min-h-svh w-full has-data-[variant=inset]:bg-sidebar");
  Element* items[20];
  Element* icons[20];
  for (u32 i = 0; i < 20; i++) {
    items[i] = d.add(wrapper, "group/menu-item relative hover:bg-accent");
    icons[i] = d.add(items[i], "group-hover/menu-item:text-red-500", Tag::Icon);
  }
  d.resolve();
  EXPECT_EQ(wrapper->style->background.a, 0);
  auto hover = [&](u32 i, bool on) {
    items[i]->state = on ? StateHover : 0;
    mark_dirty(items[i], DirtyStyle);
  };
  hover(3, true);
  d.resolve();
  hover(3, false);
  hover(4, true);
  ResolveStats st = d.resolve();
  EXPECT(items[4]->style->background == hex(0xf4f4f5) && icons[4]->style->text.color == hex(kRed));
  EXPECT(items[3]->style->background.a == 0 && icons[3]->style->text.color != hex(kRed));
  EXPECT_EQ(st.passes, 1);
  EXPECT_EQ(st.resolved, 4);  // the two items and their icons: not the wrapper, not the other items
  // What the :has() tests does change: the wrapper re-resolves.
  const Attr inset[] = {{"data-variant", "inset"}};
  set_attrs(icons[7], inset);
  mark_dirty(icons[7], DirtyStyle);
  st = d.resolve();
  EXPECT_EQ(wrapper->style->background, hex(0xfafafa));
}

TEST(ui_style_viewport_units_in_expressions) {
  Doc d(800, 800);
  Element* root = d.add(nullptr, "[--header-height:64px]");
  Element* dialog = d.add(root, "max-w-[min(90vw,48rem)]");
  Element* title = d.add(root, "text-[clamp(1rem,2.5vw,2rem)]");
  Element* body = d.add(root, "h-[calc(100dvh-var(--header-height))]");
  Element* half = d.add(root, "[--w:50vw] w-(--w)");
  d.resolve();
  EXPECT(len_is(dialog->style->layout.max_width, 720));
  EXPECT_EQ(title->style->text.size, 20);
  EXPECT(len_is(body->style->layout.height, 736));
  EXPECT(len_is(half->style->layout.width, 400));
  d.doc.viewport = {1280, 600};
  d.resolve();
  EXPECT(len_is(dialog->style->layout.max_width, 768));
  EXPECT_EQ(title->style->text.size, 32);
  EXPECT(len_is(body->style->layout.height, 536));
  EXPECT(len_is(half->style->layout.width, 640));
  // New elements at this size get its values, not cached ones of the first size.
  Element* half2 = d.add(root, "[--w:50vw] w-(--w)");
  Element* dialog2 = d.add(root, "max-w-[min(90vw,48rem)]");
  d.resolve();
  EXPECT(len_is(half2->style->layout.width, 640) && len_is(dialog2->style->layout.max_width, 768));
}
TEST(ui_style_inherit_follows_parent_style) {
  // inkwell ui ScrollArea: the viewport's rounded-[inherit] follows the root's radius when it changes.
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* area = d.add(root, "relative rounded-lg hover:rounded-none");
  Element* viewport = d.add(area, "size-full rounded-[inherit]");
  d.resolve();
  EXPECT_EQ(viewport->style->radius[0], 10);
  area->state = StateHover;
  mark_dirty(area, DirtyStyle);
  d.resolve();
  EXPECT_EQ(viewport->style->radius[0], 0);
}

TEST(ui_style_pseudo_changes_dirty) {
  // inkwell ui SidebarRail: hover:after:bg-sidebar-border changes only the ::after style.
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* rail = d.add(root, "absolute inset-y-0 w-4 after:absolute after:inset-y-0 after:w-[2px] hover:after:bg-sidebar-border");
  d.resolve();
  REQUIRE(rail->pseudo() && rail->pseudo()->after);
  const Style* before = rail->style;
  rail->dirty = 0;
  root->dirty = 0;
  rail->state = StateHover;
  mark_dirty(rail, DirtyStyle);
  ResolveStats st = d.resolve();
  EXPECT(rail->style == before);
  EXPECT_EQ(rail->pseudo()->after->background, hex(0xe4e4e7));
  EXPECT((rail->dirty & DirtyPaint) && !(rail->dirty & DirtyLayout));
  EXPECT_EQ(st.changed, 1);
}

TEST(ui_style_variables_restyle_their_readers) {
  // A new value of a variable (a sidebar width being dragged) restyles the elements reading it,
  // directly or through other variables, not every element below the one setting it.
  BudgetScope budget;
  BigTree* t = heap_new<BigTree>(400);
  Element* root = t->add(nullptr, "[--outer:calc(var(--sidebar-width)_+_1rem)]");
  Element* wrapper = t->add(root, "flex");
  static const Attr w16[] = {{"--sidebar-width", "16rem"}};
  static const Attr w20[] = {{"--sidebar-width", "20rem"}};
  set_attrs(wrapper, w16);
  Element* content = t->add(wrapper, "flex flex-col gap-2 p-4");
  for (u32 i = 0; i < 300; i++)
    t->add(content, i % 2 ? Str("rounded-md border bg-card p-2") : Str("text-sm text-muted-foreground"));
  Element* sidebar = t->add(wrapper, "relative");
  Element* gap = t->add(sidebar, "w-(--sidebar-width) bg-transparent");
  Element* inner = t->add(sidebar, "[--inner:var(--sidebar-width)] flex");
  Element* through_inner = t->add(inner, "w-(--inner)");
  Element* through_outer = t->add(inner, "h-(--outer)");
  Element* plain = t->add(inner, "p-1");
  t->resolve();
  EXPECT(len_is(gap->style->layout.width, 256) && len_is(through_inner->style->layout.width, 256));
  EXPECT(len_is(through_outer->style->layout.height, 272));
  StyleMemoryStats before = style_memory_stats();
  const Style* plain_style = plain->style;
  set_attrs(wrapper, w20);
  mark_dirty(wrapper, DirtyStyle);
  ResolveStats st = t->resolve();
  EXPECT(len_is(gap->style->layout.width, 320) && len_is(through_inner->style->layout.width, 320));
  EXPECT(len_is(through_outer->style->layout.height, 336));
  EXPECT(plain->style == plain_style);
  // The wrapper, gap, inner (it sets a variable reading the changed one) and the two elements
  // reading variables that read it; not the 300 others.
  EXPECT_EQ(st.resolved, 5);
  StyleMemoryStats after = style_memory_stats();
  EXPECT(after.cache_entries - before.cache_entries <= 5);
  EXPECT(after.scopes - before.scopes <= 2);
  // Back to the first value: all cached.
  set_attrs(wrapper, w16);
  mark_dirty(wrapper, DirtyStyle);
  st = t->resolve();
  EXPECT(st.computed == 0 && len_is(gap->style->layout.width, 256));
  release_tree(t);
  heap_delete(t);
}

TEST(ui_style_has_results_cached_until_subtree_changes) {
  // The SidebarProvider wrapper (has-data-[variant=inset]) re-resolving for its own --sidebar-width
  // must not rescan its subtree; changes below it must.
  Doc d;
  Element* root = d.add(nullptr, "");
  Element* wrapper = d.add(root, "flex has-data-[variant=inset]:bg-sidebar");
  Element* button = d.add(wrapper, "px-4 has-[>svg]:px-3", Tag::Button);
  Element* icon = d.add(button, "", Tag::Icon);
  Element* panel = d.add(wrapper, "");
  for (u32 i = 0; i < 20; i++) d.add(panel, "p-1");
  static const Attr w1[] = {{"--sidebar-width", "16rem"}};
  static const Attr w2[] = {{"--sidebar-width", "18rem"}};
  static const Attr inset[] = {{"data-variant", "inset"}};
  set_attrs(wrapper, w1);
  d.resolve();
  EXPECT(button->style->layout.padding[SideLeft].px == 12 && wrapper->style->background.a == 0);
  // Only its own custom property: answered from the cache.
  set_attrs(wrapper, w2);
  mark_dirty(wrapper, DirtyStyle);
  ResolveStats st = d.resolve();
  EXPECT_EQ(st.has_scans, 0);
  // A descendant gains what it tests (found below it in the walk, after it resolved): rescanned.
  set_attrs(panel->first, inset);
  mark_dirty(panel->first, DirtyStyle);
  st = d.resolve();
  EXPECT(st.has_scans > 0 && wrapper->style->background == hex(0xfafafa));
  // Its own child removed and an attribute changed in the same frame (no DirtyStyleBelow): the
  // child list differs, rescanned.
  remove_child(icon);
  static const Attr data[] = {{"data-x", "1"}};
  set_attrs(button, data);
  mark_dirty(button, DirtyStyle);
  d.resolve();
  EXPECT_EQ(button->style->layout.padding[SideLeft].px, 16);
  append_child(button, icon);
  mark_dirty(button, DirtyStyle);
  d.resolve();
  EXPECT_EQ(button->style->layout.padding[SideLeft].px, 12);
}

TEST(ui_style_sweeps_free_unused_data) {
  // Values dragged through class strings and variables leave class sets, styles, scopes and cache
  // entries behind; sweeps free them once nothing uses them.
  BudgetScope budget;
  style_sweep();
  style_sweep();
  StyleMemoryStats base = style_memory_stats();
  u32 generation = style_generation();
  BigTree* t = heap_new<BigTree>(8);
  Element* root = t->add(nullptr, "");
  Element* box = t->add(root, "");
  Element* reader = t->add(box, "w-(--x) before:content-['a'] before:w-(--x)");
  static char classes[64][48];
  static char values[64][16];
  static Attr attrs[64];
  for (u32 i = 0; i < 64; i++) {
    snprintf(classes[i], sizeof classes[i], "translate-x-[%upx] p-1 shadow-[0_0_%upx_red]", i, i);
    snprintf(values[i], sizeof values[i], "%upx", 100 + i);
    attrs[i] = {"--x", cstr(values[i])};
  }
  for (u32 i = 0; i < 64; i++) {
    box->classes = cstr(classes[i]);
    box->set_attrs(Slice<const Attr>(&attrs[i], 1));
    mark_dirty(box, DirtyStyle);
    t->resolve();
    EXPECT(len_is(reader->style->layout.width, 100 + (f32)i));
    EXPECT(len_is(reader->pseudo()->before->layout.width, 100 + (f32)i));
  }
  StyleMemoryStats grown = style_memory_stats();
  EXPECT(grown.class_sets >= base.class_sets + 64 && grown.styles >= base.styles + 128);
  // The first sweep keeps what was used since the previous one; the second evicts it. Styles keep
  // their memory one more sweep.
  style_sweep();
  style_sweep();
  StyleMemoryStats swept = style_memory_stats();
  EXPECT(swept.cache_entries == 0 && swept.class_sets <= base.class_sets + 2);
  EXPECT(swept.styles <= base.styles + 4 && swept.scopes <= base.scopes + 4 && swept.var_texts <= base.var_texts + 1);
  EXPECT(swept.shadow_lists <= base.shadow_lists + 1 && swept.pseudo <= base.pseudo + 1);
  EXPECT(swept.quarantined >= 120);
  // Still styled: what the tree uses stays.
  EXPECT(len_is(reader->style->layout.width, 163) && box->style->shadows);
  // Elements the tree destroys release theirs.
  release_tree(t);
  style_sweep();
  StyleMemoryStats empty = style_memory_stats();
  EXPECT(style_generation() > generation);
  EXPECT(empty.styles <= base.styles && empty.scopes <= base.scopes && empty.var_lists <= base.var_lists);
  EXPECT(empty.var_texts <= base.var_texts && empty.class_sets <= base.class_sets);
  EXPECT(empty.shadow_lists <= base.shadow_lists);
  EXPECT(empty.bytes < grown.bytes);
  heap_delete(t);
}

TEST(ui_style_memory_budget) {
  // Above the budget, resolutions sweep by themselves: a value changing every frame through a class
  // string keeps memory bounded.
  BigTree* t = heap_new<BigTree>(8);
  Element* root = t->add(nullptr, "");
  Element* box = t->add(root, "");
  t->resolve();
  style_sweep();
  style_sweep();
  StyleMemoryStats base = style_memory_stats();
  BudgetScope budget(base.bytes + (256 << 10));
  static char buf[2][48];
  for (u32 i = 0; i < 3000; i++) {
    char* s = buf[i & 1];
    snprintf(s, sizeof buf[0], "translate-x-[%u.5px] opacity-90", i);
    box->classes = cstr(s);
    mark_dirty(box, DirtyStyle);
    t->resolve();
  }
  StyleMemoryStats after = style_memory_stats();
  EXPECT(after.sweeps > base.sweeps);
  EXPECT(after.class_sets < base.class_sets + 3000);
  EXPECT(after.bytes < base.bytes * 2 + (1 << 20));
  EXPECT(len_is(box->style->transform.translate_x, 2999.5f));
  EXPECT(classes_stats().freed > 0);
  release_tree(t);
  heap_delete(t);
}
// ---------------------------------------------------------------------------------------------
// Benchmarks (numbers print with -v; meaningful in release builds)

// The runner's -v flag (tests.cpp keeps it to itself): benchmarks print their numbers only then.
bool bench_verbose() {
  static int v = -1;
  if (v >= 0) return v != 0;
  v = 0;
#if IW_OS_WINDOWS
  for (int i = 1; i < __argc; i++) v |= strcmp(__argv[i], "-v") == 0;
#elif IW_OS_MACOS
  for (int i = 1; i < *_NSGetArgc(); i++) v |= strcmp((*_NSGetArgv())[i], "-v") == 0;
#else
  if (FILE* f = fopen("/proc/self/cmdline", "rb")) {
    char buf[4096];
    usize n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    for (usize i = 0; i < n; i += strlen(buf + i) + 1) v |= strcmp(buf + i, "-v") == 0;
  }
#endif
  return v != 0;
}
#define BENCH_PRINT(...) (bench_verbose() ? (void)printf(__VA_ARGS__) : (void)0)

TEST(ui_style_bench_compile) {
  constexpr u32 n = IW_COUNT(test_data::class_samples);
  Str strs[n];
  usize bytes = 0;
  for (u32 i = 0; i < n; i++) strs[i] = cstr(test_data::class_samples[i]), bytes += strs[i].len();
  classes_compile("p-4 hover:bg-accent");  // one-time table setup out of the measurement
  // Cold: every string with k leading spaces (a new cache key, the same work), best of the rounds
  // (the machine may be busy).
  constexpr u32 cold_rounds = 3;
  char* buf = (char*)heap_alloc(bytes + n * cold_rounds);
  Str cold[n];
  f64 cold_us = 1e30;
  ClassStats before = classes_stats(), after = before;
  for (u32 k = 1; k <= cold_rounds; k++) {
    for (u32 i = 0, at = 0; i < n; i++) {
      memset(buf + at, ' ', k);
      memcpy(buf + at + k, strs[i].ptr, strs[i].len());
      cold[i] = Str(buf + at, strs[i].len() + k);
      at += (u32)strs[i].len() + k;
    }
    ClassStats b = classes_stats();
    u64 t0 = time_ns();
    for (u32 i = 0; i < n; i++) classes_compile(cold[i]);
    cold_us = min(cold_us, ms_since(t0) * 1e3 / n);
    if (k == 1) before = b, after = classes_stats();
  }
  // Cached: the hash lookup of a compiled string, best of the rounds.
  for (u32 i = 0; i < n; i++) classes_compile(strs[i]);
  u64 sink = 0;
  f64 hit_ns = 1e30;
  for (u32 r = 0; r < 20; r++) {
    u64 t0 = time_ns();
    for (u32 k = 0; k < 10; k++)
      for (u32 i = 0; i < n; i++) sink += (uintptr_t)classes_compile(strs[i]);
    hit_ns = min(hit_ns, ms_since(t0) * 1e6 / (10 * n));
  }
  EXPECT(sink != 0);
  u32 sets = after.strings - before.strings;
  BENCH_PRINT("  classes_compile: cold %.2f us/string (%u generated strings, %.0f bytes avg), cached %.1f ns/lookup\n",
              cold_us, n, (f64)bytes / n, hit_ns);
  BENCH_PRINT("  compiled sets: %u rules, %u decls, %.1f KB (%.0f bytes/set)\n", after.rules - before.rules,
              after.decls - before.decls, (f64)(after.bytes - before.bytes) / 1024, (f64)(after.bytes - before.bytes) / max(sets, 1u));
  heap_free(buf);
}

// One component card: 20 elements (card, header, title, description, content with a labeled
// input, footer with two buttons and a badge, text leaves and an icon).
Element* add_card(BigTree& t, Element* parent, Element** button_out) {
  Element* card = t.add(parent, "flex flex-col gap-6 rounded-xl border bg-card py-6 text-card-foreground shadow-sm");
  Element* header = t.add(card,
                          "@container/card-header grid auto-rows-min grid-rows-[auto_auto] items-start gap-2 px-6 "
                          "has-data-[slot=card-action]:grid-cols-[1fr_auto] [.border-b]:pb-6");
  t.add(t.add(header, "leading-none font-semibold"), "", Tag::Text);
  t.add(t.add(header, "text-sm text-muted-foreground"), "", Tag::Text);
  Element* content = t.add(card, "px-6");
  Element* field = t.add(content, "grid gap-2");
  t.add(t.add(field,
              "flex items-center gap-2 text-sm leading-none font-medium select-none "
              "group-data-[disabled=true]:pointer-events-none group-data-[disabled=true]:opacity-50 "
              "peer-disabled:cursor-not-allowed peer-disabled:opacity-50",
              Tag::Label),
        "", Tag::Text);
  t.add(field,
        "h-9 w-full min-w-0 rounded-md border border-input bg-transparent px-3 py-1 text-base shadow-xs "
        "transition-[color,box-shadow] outline-none selection:bg-primary selection:text-primary-foreground "
        "placeholder:text-muted-foreground disabled:pointer-events-none disabled:cursor-not-allowed disabled:opacity-50 "
        "md:text-sm dark:bg-input/30 focus-visible:border-ring focus-visible:ring-[3px] focus-visible:ring-ring/50 "
        "aria-invalid:border-destructive aria-invalid:ring-destructive/20 dark:aria-invalid:ring-destructive/40",
        Tag::Input);
  Element* footer = t.add(card, "flex items-center gap-2 px-6 [.border-t]:pt-6");
  static char outline[1024], primary[1024];
  if (!outline[0]) {
    Str o = join(join(kButtonBase,
                      "border bg-background shadow-xs hover:bg-accent hover:text-accent-foreground dark:border-input "
                      "dark:bg-input/30 dark:hover:bg-input/50"),
                 kButtonSize);
    memcpy(outline, o.ptr, o.len());
    Str p = join(join(kButtonBase, "bg-primary text-primary-foreground hover:bg-primary/90"), kButtonSize);
    memcpy(primary, p.ptr, p.len());
  }
  Element* b1 = t.add(footer, cstr(outline), Tag::Button);
  t.add(b1, "", Tag::Icon);
  t.add(b1, "", Tag::Text);
  Element* b2 = t.add(footer, cstr(primary), Tag::Button);
  t.add(b2, "", Tag::Text);
  Element* badge = t.add(footer,
                         "inline-flex w-fit shrink-0 items-center justify-center gap-1 overflow-hidden rounded-full border "
                         "border-transparent px-2 py-0.5 text-xs font-medium whitespace-nowrap transition-[color,box-shadow] "
                         "focus-visible:border-ring focus-visible:ring-[3px] focus-visible:ring-ring/50 "
                         "aria-invalid:border-destructive aria-invalid:ring-destructive/20 "
                         "dark:aria-invalid:ring-destructive/40 [&>svg]:pointer-events-none [&>svg]:size-3 bg-primary "
                         "text-primary-foreground [a&]:hover:bg-primary/90",
                         Tag::Span);
  t.add(badge, "", Tag::Text);
  *button_out = b1;
  return card;
}

TEST(ui_style_bench_resolve_10k) {
  BigTree* t = heap_new<BigTree>(10100);
  Element* root = t->add(nullptr, "");
  Element* page = t->add(root, "flex flex-col gap-4 p-4 md:flex-row md:flex-wrap");
  Element* hover_button = nullptr;
  Element* other_button = nullptr;
  for (u32 i = 0; t->n + 20 <= 10002; i++) {
    Element* b;
    add_card(*t, page, &b);
    if (i == 250) hover_button = b;
    if (i == 251) other_button = b;
  }
  u32 count = t->n;
  u64 t0 = time_ns();
  ResolveStats cold = t->resolve();
  f64 cold_ms = ms_since(t0);
  EXPECT_EQ(cold.resolved, count);
  // Every element restyled again with warm caches (the cost of a full invalidation), best of 5.
  ResolveStats warm;
  f64 warm_ms = 1e30;
  for (u32 r = 0; r < 5; r++) {
    for (u32 i = 0; i < count; i++) mark_dirty(&t->nodes[i], DirtyStyle);
    t0 = time_ns();
    warm = t->resolve();
    warm_ms = min(warm_ms, ms_since(t0));
  }
  EXPECT_EQ(warm.computed, 0);
  // Hover one button: the events module sets the hover bit on it and its ancestors.
  for (Element* e = hover_button; e; e = e->parent) e->state |= StateHover, mark_dirty(e, DirtyStyle);
  t0 = time_ns();
  ResolveStats hover = t->resolve();
  f64 hover_us = ms_since(t0) * 1e3;
  EXPECT_EQ(hover_button->style->background, hex(0xf4f4f5));
  for (Element* e = hover_button; e; e = e->parent) e->state &= ~StateHover, mark_dirty(e, DirtyStyle);
  t0 = time_ns();
  ResolveStats unhover = t->resolve();
  f64 unhover_us = ms_since(t0) * 1e3;
  EXPECT_EQ(hover_button->style->background, hex(0xfafafa));
  // Hover in and out of other buttons: every style is cached now (best of 20 frames).
  ResolveStats hover2;
  f64 hover2_us = 1e30;
  for (u32 r = 0; r < 20; r++) {
    Element* b = r & 1 ? other_button : hover_button;
    for (Element* e = b; e; e = e->parent) e->state |= StateHover, mark_dirty(e, DirtyStyle);
    t0 = time_ns();
    hover2 = t->resolve();
    hover2_us = min(hover2_us, ms_since(t0) * 1e3);
    EXPECT_EQ(hover2.computed, 0);
    for (Element* e = b; e; e = e->parent) e->state &= ~StateHover, mark_dirty(e, DirtyStyle);
    t->resolve();
  }
  // Nothing changed: the walk stops at the root.
  t0 = time_ns();
  ResolveStats idle = t->resolve();
  f64 idle_us = ms_since(t0) * 1e3;
  // Across the md breakpoint: only the responsive elements.
  t->doc.viewport = {700, 800};
  t0 = time_ns();
  ResolveStats vp = t->resolve();
  f64 vp_ms = ms_since(t0);
  // Dark theme on the root: everything inherits new tokens.
  root->classes = "dark";
  mark_dirty(root, DirtyStyle);
  t0 = time_ns();
  ResolveStats dark = t->resolve();
  f64 dark_ms = ms_since(t0);
  EXPECT_EQ(hover_button->style->background, col(0x27, 0x27, 0x2a, 77));
  StyleMemoryStats mem = style_memory_stats();
  BENCH_PRINT("  resolve %u elements: cold %.2f ms (%u computed), all dirty with warm caches %.2f ms (%.0f ns/element)\n",
              count, cold_ms, cold.computed, warm_ms, warm_ms * 1e6 / count);
  BENCH_PRINT("  hover one button: %.1f us (%u visited, %u resolved, %u changed, %u computed); unhover %.1f us (%u resolved)\n",
              hover_us, hover.visited, hover.resolved, hover.changed, hover.computed, unhover_us, unhover.resolved);
  BENCH_PRINT("  hover a button again (all cached, best of 20): %.1f us (%u visited, %u resolved); nothing dirty: %.2f us\n",
              hover2_us, hover2.visited, hover2.resolved, idle_us);
  BENCH_PRINT("  viewport across md: %.2f ms (%u resolved); dark theme toggle: %.2f ms (%u resolved, %u computed)\n", vp_ms,
              vp.resolved, dark_ms, dark.resolved, dark.computed);
  BENCH_PRINT("  interned (process total): %u styles, %u scopes, %u shadow lists, %u cache entries, %.1f KB; sizeof(Style) %zu\n",
              mem.styles, mem.scopes, mem.shadow_lists, mem.cache_entries, (f64)mem.bytes / 1024, sizeof(Style));
  EXPECT(hover.resolved <= 8);
  EXPECT(unhover.resolved <= 8);
  EXPECT_EQ(idle.visited, 0);
  EXPECT(vp.resolved < count / 4);
  heap_delete(t);
}

// 10k rows of a list, flat (one parent) or in 100 groups of 100: the pointer moves from row to row
// (two rows change per frame). Layout and paint clear the bits the cascade leaves between frames
// (outside the timing), as in the frame pipeline. Returns the best frame, us.
f64 bench_rows(u32 groups, ResolveStats* st) {
  constexpr u32 kRows = 10000;
  BigTree* t = heap_new<BigTree>(2 * kRows + groups + 4);
  Element* root = t->add(nullptr, "");
  Element* list = t->add(root, "flex flex-col overflow-auto");
  Array<Element*> rows;
  Element* parent = list;
  for (u32 i = 0; i < kRows; i++) {
    if (groups > 1 && i % (kRows / groups) == 0) parent = t->add(list, "flex flex-col");
    Element* row = t->add(parent, "flex h-8 items-center gap-2 rounded-md px-2 text-sm hover:bg-accent hover:text-accent-foreground");
    t->add(row, "", Tag::Text);
    rows.push(row);
  }
  t->resolve();
  auto settle = [&] {
    for (u32 i = 0; i < t->n; i++) t->nodes[i].dirty &= (u16)~(DirtyLayout | DirtyLayoutBelow | DirtyPaint | DirtyPaintBelow);
  };
  settle();
  Rng rng;
  Element* hovered = nullptr;
  f64 best = 1e30;
  for (u32 frame = 0; frame < 400; frame++) {
    Element* next = rows[rng.below(kRows)];
    if (next == hovered) continue;
    // What the events module does: the bits of the elements the pointer left and entered.
    for (Element* e = hovered; e; e = e->parent) e->state &= ~StateHover, mark_dirty(e, DirtyStyle);
    for (Element* e = next; e; e = e->parent) e->state |= StateHover, mark_dirty(e, DirtyStyle);
    hovered = next;
    u64 t0 = time_ns();
    ResolveStats s = t->resolve();
    f64 us = ms_since(t0) * 1e3;
    if (frame >= 20 && us < best) best = us, *st = s;
    settle();
  }
  EXPECT_EQ(hovered->style->background, hex(0xf4f4f5));
  release_tree(t);
  heap_delete(t);
  return best;
}

TEST(ui_style_bench_rows_10k) {
  ResolveStats flat, grouped;
  f64 flat_us = bench_rows(1, &flat), grouped_us = bench_rows(100, &grouped);
  BENCH_PRINT("  hover across 10k rows: flat %.2f us (%u visited, %u resolved), in 100 groups %.2f us (%u visited, %u resolved)\n",
              flat_us, flat.visited, flat.resolved, grouped_us, grouped.visited, grouped.resolved);
  EXPECT(flat.visited < 16);  // the two rows, their texts and ancestors: not 10k siblings
}

TEST(ui_style_bench_has_scope_hover) {
  // 10k elements under the component's SidebarProvider wrapper, which tests its whole subtree with
  // has-data-[variant=inset]: moving the pointer between buttons of different cards must stay
  // local (no rescan of the wrapper's subtree, no second pass).
  BigTree* t = heap_new<BigTree>(10100);
  Element* root = t->add(nullptr, "");
  Element* wrapper = t->add(root, "group/sidebar-wrapper flex min-h-svh w-full has-data-[variant=inset]:bg-sidebar");
  Element* page = t->add(wrapper, "flex flex-col gap-4 p-4");
  Element* buttons[2] = {};
  for (u32 i = 0; t->n + 20 <= 10003; i++) {
    Element* b;
    add_card(*t, page, &b);
    if (i == 100) buttons[0] = b;
    if (i == 400) buttons[1] = b;
  }
  root->state = wrapper->state = page->state = StateHover;
  t->resolve();
  // The pointer enters a button: it, its footer and its card gain hover; the other button's lose it.
  auto move_to = [&](u32 k) {
    for (u32 j = 0; j < 2; j++)
      for (Element* e = buttons[j]; e != page; e = e->parent) {
        e->state = j == k ? StateHover : 0;
        mark_dirty(e, DirtyStyle);
      }
  };
  ResolveStats st;
  f64 best_us = 1e30;
  u32 worst_resolved = 0, worst_passes = 0;
  for (u32 r = 0; r < 20; r++) {
    move_to(r & 1);
    u64 t0 = time_ns();
    st = t->resolve();
    best_us = min(best_us, ms_since(t0) * 1e3);
    worst_resolved = max(worst_resolved, st.resolved);
    worst_passes = max(worst_passes, st.passes);
  }
  EXPECT_EQ(buttons[1]->style->background, hex(0xf4f4f5));
  EXPECT_EQ(worst_passes, 1);
  EXPECT(worst_resolved <= 12);
  BENCH_PRINT("  hover between buttons under a has-* wrapper (%u elements): %.1f us, %u resolved, %u pass(es)\n", t->n,
              best_us, worst_resolved, worst_passes);
  heap_delete(t);
}

TEST(ui_style_bench_sidebar_width_drag) {
  // Dragging the sidebar's width (SidebarProvider sets --sidebar-width inline) through 300 values
  // on a 3000-element app: only the elements reading it restyle, and memory grows with them (and
  // returns after sweeps), not with the app.
  BudgetScope budget;
  BigTree* t = heap_new<BigTree>(3100);
  Element* root = t->add(nullptr, "");
  Element* wrapper = t->add(root, "group/sidebar-wrapper flex min-h-svh w-full has-data-[variant=inset]:bg-sidebar");
  static char values[300][16];
  static Attr attrs[300][2];
  for (u32 i = 0; i < 300; i++) {
    snprintf(values[i], sizeof values[i], "%upx", 200 + i);
    attrs[i][0] = {"--sidebar-width", cstr(values[i])};
    attrs[i][1] = {"--sidebar-width-icon", "3rem"};
  }
  wrapper->set_attrs(Slice<const Attr>(attrs[0], 2));
  // the component's Sidebar: the gap and the fixed container read the width.
  Element* sidebar = t->add(wrapper, "group peer hidden text-sidebar-foreground md:block");
  Element* gap = t->add(sidebar,
                        "relative w-(--sidebar-width) bg-transparent transition-[width] duration-200 ease-linear "
                        "group-data-[collapsible=offcanvas]:w-0 group-data-[side=right]:rotate-180 "
                        "group-data-[collapsible=icon]:w-(--sidebar-width-icon)");
  Element* fixed = t->add(sidebar,
                          "fixed inset-y-0 z-10 hidden h-svh w-(--sidebar-width) transition-[left,right,width] "
                          "duration-200 ease-linear md:flex left-0");
  Element* inner = t->add(fixed, "flex h-full w-full flex-col bg-sidebar");
  for (u32 i = 0; i < 60; i++)
    t->add(t->add(inner, "flex w-full items-center gap-2 overflow-hidden rounded-md p-2 text-sm hover:bg-sidebar-accent"),
           "", Tag::Text);
  Element* main = t->add(wrapper, "relative flex w-full flex-1 flex-col bg-background");
  Element* b;
  while (t->n + 20 <= 3000) add_card(*t, main, &b);
  t->resolve();
  for (u32 i = 0; i < 3; i++) style_sweep();  // unused entries, then their objects, then freed styles' memory
  StyleMemoryStats m0 = style_memory_stats();
  u32 has_scans = 0;
  auto drag = [&](f64* avg_us, f64* max_us, u32* resolved, u32* computed) {
    *avg_us = 0, *max_us = 0, *resolved = 0, *computed = 0;
    for (u32 i = 1; i < 300; i++) {
      wrapper->set_attrs(Slice<const Attr>(attrs[i], 2));
      mark_dirty(wrapper, DirtyStyle);
      u64 t0 = time_ns();
      ResolveStats st = t->resolve();
      f64 us = ms_since(t0) * 1e3;
      *avg_us += us / 299, *max_us = max(*max_us, us);
      *resolved = max(*resolved, st.resolved), *computed = max(*computed, st.computed);
      has_scans += st.has_scans;
    }
    wrapper->set_attrs(Slice<const Attr>(attrs[0], 2));
    mark_dirty(wrapper, DirtyStyle);
    t->resolve();
  };
  f64 avg1, max1, avg2, max2;
  u32 resolved1, computed1, resolved2, computed2;
  drag(&avg1, &max1, &resolved1, &computed1);
  StyleMemoryStats m1 = style_memory_stats();
  drag(&avg2, &max2, &resolved2, &computed2);  // the same values again: cached
  EXPECT(len_is(gap->style->layout.width, 200) && len_is(fixed->style->layout.width, 200));
  EXPECT(resolved1 <= 4 && computed2 == 0);
  EXPECT_EQ(has_scans, 0);  // the wrapper's has-data-[variant=inset] answers from its cache
  for (u32 i = 0; i < 3; i++) style_sweep();
  StyleMemoryStats m2 = style_memory_stats();
  BENCH_PRINT("  drag --sidebar-width through 300 values (%u elements): %.1f us/step (max %.1f, %u resolved, %u computed); "
              "again (cached) %.1f us/step (%u resolved)\n",
              t->n, avg1, max1, resolved1, computed1, avg2, resolved2);
  BENCH_PRINT("  memory: +%.1f KB after the drag (%.0f bytes/step, +%u cache entries, +%u styles, +%u scopes), "
              "+%.1f KB after sweeps\n",
              ((f64)m1.bytes - (f64)m0.bytes) / 1024, ((f64)m1.bytes - (f64)m0.bytes) / 299,
              m1.cache_entries - m0.cache_entries, m1.styles - m0.styles, m1.scopes - m0.scopes,
              ((f64)m2.bytes - (f64)m0.bytes) / 1024);
  EXPECT(m1.cache_entries - m0.cache_entries <= 4 * 300);
  EXPECT(m2.bytes <= m0.bytes + (64 << 10));
  release_tree(t);
  heap_delete(t);
}

TEST(ui_style_bench_colors) {
  // The whole palette from its oklch source text to sRGB (what the first use of each color costs).
  const char* families[] = {"red",  "orange", "amber", "yellow", "lime",    "green", "emerald", "teal",  "cyan",
                            "sky",  "blue",   "indigo", "violet", "purple", "fuchsia", "pink",  "rose",  "slate",
                            "gray", "zinc",   "neutral", "stone", "mauve",  "olive", "mist",    "taupe"};
  const u32 shades[] = {50, 100, 200, 300, 400, 500, 600, 700, 800, 900, 950};
  Str sources[IW_COUNT(families) * IW_COUNT(shades)];
  u32 n = 0;
  for (const char* f : families)
    for (u32 s : shades) {
      char name[32];
      snprintf(name, sizeof name, "%s-%u", f, s);
      sources[n++] = theme_palette_source(cstr(name));
    }
  u32 sink = 0, ok = 0;
  u64 t0 = time_ns();
  constexpr u32 rounds = 20;
  for (u32 r = 0; r < rounds; r++)
    for (u32 i = 0; i < n; i++) {
      Color c;
      ok += parse_color(sources[i], &c);
      sink += c.r;
    }
  f64 ns = ms_since(t0) * 1e6 / (rounds * n);
  EXPECT_EQ(ok, rounds * n);
  EXPECT(sink != 0);
  BENCH_PRINT("  oklch -> sRGB: %u palette colors, %.0f ns per color (parse + convert, cached after first use)\n", n, ns);
}

TEST(ui_style_bench_ui_distinct_styles) {
  // Every corpus string on its own element, light and dark: how many distinct styles result.
  constexpr u32 n = IW_COUNT(test_data::class_samples);
  BigTree* t = heap_new<BigTree>(2 * n + 4);
  Element* root = t->add(nullptr, "");
  Element* light = t->add(root, "");
  Element* dark = t->add(root, "dark");
  for (const char* classes : test_data::class_samples) t->add(light, cstr(classes));
  for (const char* classes : test_data::class_samples) t->add(dark, cstr(classes));
  StyleMemoryStats before = style_memory_stats();
  t->resolve();
  StyleMemoryStats after = style_memory_stats();
  HashMap<const Style*, u32> distinct;
  for (u32 i = 3; i < t->n; i++) distinct.get_or_add(t->nodes[i].style)++;
  BENCH_PRINT("  generated corpus: %u strings -> %u distinct styles (light and dark), %u newly interned; %.0f bytes per interned style\n",
              n, distinct.len, after.styles - before.styles, (f64)after.style_bytes / max(after.styles, 1u));
  EXPECT(distinct.len > n / 2);
  heap_delete(t);
}

// The hit key is a 32-bit hash of what hit testing reads, not an identity: z-index 9920 and
// 105854 hash alike (every other input at its default), and changing one into the other still
// changes the paint order the hover follows.
namespace cascade_impl {
u32 hit_key(const Style& s);  // cascade.cpp (later in this unity build)
}

TEST(ui_style_hit_inputs_compare_exactly) {
  BigTree t(4);
  Element* root = t.add(nullptr, "");
  Element* el = t.add(root, "relative z-[9920]");
  t.resolve();
  const Style* before = el->style;
  EXPECT_EQ(before->z_index, 9920);
  el->classes = "relative z-[105854]";
  mark_dirty(el, DirtyStyle);
  ResolveStats st = t.resolve();
  EXPECT_EQ(el->style->z_index, 105854);
  EXPECT_EQ(cascade_impl::hit_key(*before), cascade_impl::hit_key(*el->style));
  EXPECT_EQ(st.hit_changed, 1u);
  release_tree(&t);
}

// The compile-time class check (ui/class_check.h) against the run-time compiler. It must accept
// everything the compiler accepts (a valid class never fails to build) and keep its static list exact.
TEST(ui_class_check_static_names) {
  using namespace class_check;
  Array<Str> names;
  classes_static_names(&names);
  EXPECT(names.len > 100);
  String missing;
  for (Str n : names)
    if (!utility_known({n.ptr, (u32)n.len()})) missing.appendf("    \"%.*s\",\n", (int)n.len(), n.ptr);
  EXPECTF(missing.len() == 0, "static utilities the check rejects (add them to src/ui/class_static_names.inc):\n%s",
          missing.c_str());
  for (const char* s : kStaticNames) {
    Span name{s, length(s)};
    bool found = false;
    for (Str n : names) found |= n == Str(name.p, name.n);
    EXPECTF(found, "%s (src/ui/class_static_names.inc) is not a static utility", s);
    EXPECTF(!root_utility(name), "%s (src/ui/class_static_names.inc) is covered by a root: remove it", s);
  }
}

TEST(ui_class_check_accepts_what_compiles) {
  using namespace class_check;
  auto problem = [](Str s) {
    Span bad;
    return first_problem({s.ptr, (u32)s.len()}, &bad);
  };
  // Every static utility and functional root, with variants, negative, important and modifiers.
  Array<Str> names;
  classes_static_names(&names);
  for (Str n : names) {
    String c("hover:md:data-[state=open]:group-hover/item:not-focus:");
    c.append(n);
    c.append("!");
    EXPECTF(problem(c.str()) == kKnown, "%s", c.c_str());
  }
  const char* known[] = {
      "flex items-center gap-2", "-mt-2 p-[3px] w-1/2 bg-muted/50 text-(--x) [mask-type:luminance]",
      "*:p-2 **:text-sm aria-selected:bg-accent nth-3:p-1 supports-[display:grid]:grid max-md:hidden",
      "@container @md:flex @max-[400px]/side:p-2 has-[>svg]:px-2.5 in-data-[side=left]:p-1",
      "group peer group/item peer/x dark not-[.x]:p-1 [&_svg]:size-4 !p-2 p-2! data-open:block",
      "bg-[url(a:b)] rotate-45 -rotate-45 grid-cols-[1fr_auto] text-sm/6 scroll-mt-2 inset-x-0",
      "typeset scrollbar-hover:bg-accent scrollbar-active:bg-muted",
  };
  for (const char* s : known) {
    EXPECTF(problem(cstr(s)) == kKnown, "%s", s);
    EXPECTF(classes_compile(cstr(s))->unknown == 0, "%s compiles", s);
  }
  // Rejected: unknown names, unknown variants (*bad names them), an empty modifier.
  Span bad;
  EXPECT(first_problem({"flex itmes-center", 17}, &bad) == kUnknownClass && Str(bad.p, bad.n) == "itmes-center");
  EXPECT(first_problem({"hovr:bg-muted", 13}, &bad) == kUnknownVariant && Str(bad.p, bad.n) == "hovr");
  EXPECT(first_problem({":flex", 5}, &bad) == kUnknownVariant && Str(bad.p, bad.n) == ":flex");
  EXPECT(first_problem({"hover::flex", 11}, &bad) == kUnknownVariant && Str(bad.p, bad.n) == "hover::flex");
  EXPECT(first_problem({"hover:", 6}, &bad) == kUnknownClass && Str(bad.p, bad.n) == "hover:");
  EXPECT(first_problem({":", 1}, &bad) == kUnknownClass && Str(bad.p, bad.n) == ":");
  EXPECT(problem("pading-4") == kUnknownClass && problem("p-") == kUnknownClass);
  EXPECT(problem("bg-muted/") == kUnknownClass && problem("group-hovr:p-2") == kUnknownVariant);
  EXPECT(problem("hover/x:p-2") == kUnknownVariant);
  EXPECT(cstr(suggest_utility({"itmes-center", 12})) == "items-center");
  EXPECT(cstr(suggest_utility({"!itmes-center", 13})) == "items-center");
  EXPECT(cstr(suggest_utility({"itmes-center!", 13})) == "items-center");
  EXPECT(cstr(suggest_utility({"-bgg-muted", 10})) == "bg");
  EXPECT(cstr(suggest_utility({"bgg-muted", 9})) == "bg");
  EXPECT(!suggest_utility({"hover:", 6}) && !suggest_utility({":", 1}));
  EXPECT(cstr(closest({"hovr", 4}, kVariant)) == "hover");
}

// A literal is hashed at compile time like the run-time map hashes it, and finds the same set as
// the same text from a run-time string, across sweeps.
TEST(ui_class_check_literal_cache) {
  char text[201];
  for (u32 i = 0; i < 200; i++) text[i] = (char)('a' + (i * 7) % 26);
  for (u32 n = 0; n <= 200; n++) {
    EXPECT_EQ(hash_bytes_constexpr(text, n), hash_bytes(text, n));
    EXPECT_EQ(hash_bytes_constexpr(text, n, 77), hash_bytes(text, n, 77));
  }
  constexpr Classes lit = "flex h-8 items-center px-2 text-sm";
  static_assert(lit.hash == hash_fold32(hash_bytes_constexpr("flex h-8 items-center px-2 text-sm", 34)));
  EXPECT_EQ(lit.hash, (HashMap<Str, u32>::hash32(lit.str())));
  String copy(lit.str());
  const ClassSet* a = classes_compile(lit);
  EXPECT(classes_compile(copy.str()) == a && classes_compile(lit) == a);
  EXPECT(a->unknown == 0 && a->utilities == 5);
  // Swept while unreferenced: the literal compiles again, not to the freed set.
  classes_sweep();
  classes_sweep();
  const ClassSet* b = classes_compile(lit);
  EXPECT(b->source == lit.str() && b->utilities == 5);
  EXPECT(classes_compile(copy.str()) == b);
}

TEST(ui_style_calc_recursion_depth_cap) {
  // Deeply nested parentheses must fail cleanly without stack overflow.
  {
    String s;
    s.append("calc(");
    for (u32 i = 0; i < 5000; i++) s.append("(");
    s.append("1px");
    for (u32 i = 0; i < 5000; i++) s.append(")");
    s.append(")");
    EXPECT(css_parse_length(s.str()) == nullptr);
    String cls;
    cls.append("w-[");
    cls.append(s.str());
    cls.append("]");
    EXPECT(S(cls.str())->layout.width.kind == LenKind::Auto);
  }
  // Deeply nested unary minus must fail cleanly without stack overflow.
  {
    String s;
    s.append("calc(");
    for (u32 i = 0; i < 5000; i++) s.append("- ");
    s.append("1px)");
    EXPECT(css_parse_length(s.str()) == nullptr);
  }
  // Deep non-constant sum chain must fail cleanly in persist_expr without stack overflow.
  {
    String s;
    s.append("calc(var(--x)");
    for (u32 i = 0; i < 5000; i++) s.append(" + 1px");
    s.append(")");
    EXPECT(css_parse_length(s.str()) == nullptr);
  }
  // Normal nested calc() within the depth limit continues to resolve.
  EXPECT(len_is(S("w-[calc(((100%_-_1rem)/2)_+_4px)]")->layout.width, -4, 50));
  EXPECT(len_is(S("[--a:10px] w-[calc(var(--a)_+_1px_+_2px_+_3px)]")->layout.width, 16));
}

TEST(ui_style_nth_child_overflow_and_float_cast) {
  // First verify nth_matches signed overflow / INT32_MIN % -1 SIGFPE via valid i32 inputs.
  {
    BigTree t(8);
    Element* root = t.add(nullptr, "");
    Element* c1 = t.add(root, "nth-[-n-2147483647]:opacity-50");
    Element* c2 = t.add(root, "nth-[-n-2147483647]:opacity-50 nth-[2]:opacity-50");
    Element* c3 = t.add(root, "nth-[n-2147483648]:opacity-50");
    t.resolve();
    EXPECT_EQ(c1->style->opacity, 1.0f);
    EXPECT_EQ(c2->style->opacity, 0.5f);
    EXPECT_EQ(c3->style->opacity, 0.5f);
    release_tree(&t);
  }
  // Then verify parse_nth clamps out-of-range floats without UBSan float-cast-overflow.
  {
    BigTree t(8);
    Element* root = t.add(nullptr, "");
    Element* c1 = t.add(root, "nth-[1e30]:opacity-25 nth-[1e30n+1e30]:opacity-25 "
                              "nth-[-1e30n-1e30]:opacity-25 nth-[1e400]:opacity-25");
    t.resolve();
    EXPECT_EQ(c1->style->opacity, 1.0f);
    release_tree(&t);
  }
}

TEST(ui_style_grid_line_and_int_float_cast_bounds) {
  // Negative and zero arbitrary spans are rejected.
  EXPECT(S("col-[span_-5]")->layout.grid_column_start == (GridLine{0, 0}));
  EXPECT(S("col-[span_0]")->layout.grid_column_start == (GridLine{0, 0}));
  EXPECT(S("row-[span_-3]")->layout.grid_row_start == (GridLine{0, 0}));
  EXPECT(S("row-[span_0]")->layout.grid_row_start == (GridLine{0, 0}));
  // Huge float / integer lines and spans clamp without UBSan float-cast-overflow or i16 wrap.
  const Style* s1 = S("col-[span_1e30] row-[1e30]");
  EXPECT(s1->layout.grid_column_start.span > 0 && s1->layout.grid_column_start.span <= 1000);
  EXPECT(s1->layout.grid_row_start.line > 0 && s1->layout.grid_row_start.line <= 1000);
  const Style* s2 = S("col-[-1e30] row-[-32768]");
  EXPECT(s2->layout.grid_column_start.line < 0 && s2->layout.grid_column_start.line >= -1000);
  EXPECT(s2->layout.grid_row_start.line < 0 && s2->layout.grid_row_start.line >= -1000);
  const Style* s3 = S("col-span-40000 row-end-[-1e30] z-[1e30]");
  EXPECT(s3->layout.grid_column_start.span > 0 && s3->layout.grid_column_start.span <= 1000);
  EXPECT(s3->layout.grid_row_end.line < 0 && s3->layout.grid_row_end.line >= -1000);
  EXPECT_EQ(s3->z_index, INT32_MAX);
  const Style* s3b = S("col-start-[1e30]");
  EXPECT(s3b->layout.grid_column_start.line > 0 && s3b->layout.grid_column_start.line <= 1000);
  // Extreme exponent and 0e1000 must not overflow i32 or produce NaN in parse_num.
  const Style* s4 = S("col-[1e99999999999] row-[0e1000]");
  EXPECT(s4->layout.grid_column_start.line > 0 && s4->layout.grid_column_start.line <= 1000);
  EXPECT_EQ(s4->layout.grid_row_start.line, 0);
}

TEST(ui_style_parse_num_inf_times_zero_and_repeat_nan) {
  // Mantissa overflowing to +inf combined with an underflowing negative exponent must yield 0, not NaN.
  String huge;
  huge.append("1");
  for (u32 i = 0; i < 310; i++) huge.append("0");
  huge.append("e-400");

  String w_cls;
  w_cls.append("w-[");
  w_cls.append(huge.str());
  w_cls.append("px]");
  const Style* ws = S(w_cls.str());
  EXPECT_EQ(ws->layout.width.kind, LenKind::Fixed);
  EXPECT(isfinite(ws->layout.width.px));
  EXPECT_EQ(ws->layout.width.px, 0.0f);

  String rep_cls;
  rep_cls.append("grid-cols-[repeat(");
  rep_cls.append(huge.str());
  rep_cls.append(",10px)]");
  const Style* rs = S(rep_cls.str());
  EXPECT(rs->layout.grid_template_columns == nullptr);

  // Ordinary scientific notation still parses normally.
  const Style* ok = S("w-[1.5e2px] grid-cols-[repeat(3e0,10px)]");
  EXPECT_EQ(ok->layout.width.kind, LenKind::Fixed);
  EXPECT_EQ(ok->layout.width.px, 150.0f);
  EXPECT(ok->layout.grid_template_columns != nullptr);
  EXPECT_EQ(ok->layout.grid_template_columns->count, 3u);
}

TEST(ui_style_numeric_style_retains_scrollbar_and_bg_position) {
  BudgetScope budget;
  style_sweep();
  style_sweep();
  BigTree t(4);
  Element* root = t.add(nullptr, "");
  Element* el = t.add(root, "w-(--live-w) overflow-auto scrollbar-thumb-[#13579b] bg-[position:13px_27px]");
  el->cold_block()->numeric = heap_new<detail::NumericData>();
  el->cold->numeric->values.push({25.0f, var_id("--live-w")});
  t.resolve();
  REQUIRE(el->style && el->style->scrollbar && el->style->bg_position);
  EXPECT(len_is(el->style->layout.width, 0, 25));
  EXPECT_EQ(el->style->scrollbar->thumb[0], hex(0x13579b));
  EXPECT(len_is(el->style->bg_position->x, 13) && len_is(el->style->bg_position->y, 27));
  style_sweep();
  style_sweep();
  REQUIRE(el->style->scrollbar && el->style->bg_position);
  EXPECT_EQ(el->style->scrollbar->thumb[0], hex(0x13579b));
  EXPECT(len_is(el->style->bg_position->x, 13) && len_is(el->style->bg_position->y, 27));
  // Exercise both numeric snapshot slots and replacement releases.
  const f32 pcts[] = {50.0f, 75.0f, 60.0f};
  for (f32 pct : pcts) {
    el->cold->numeric->values[0].value = pct;
    mark_dirty(el, DirtyStyle);
    t.resolve();
    style_sweep();
    style_sweep();
    REQUIRE(el->style->scrollbar && el->style->bg_position);
    EXPECT(len_is(el->style->layout.width, 0, pct));
    EXPECT_EQ(el->style->scrollbar->thumb[0], hex(0x13579b));
    EXPECT(len_is(el->style->bg_position->x, 13) && len_is(el->style->bg_position->y, 27));
  }
  release_tree(&t);
  style_sweep();
  style_sweep();
}

TEST(ui_style_calc_nonfinite_rejected) {
  const char* width_cases[] = {
      "w-[calc(1e38px*1e38)]",
      "[--a:1e38px] w-[calc(var(--a)*1e38)]",
      "[--a:1e38px] [--b:1e-38] w-[calc(var(--a)/var(--b))]",
      "[--a:1e38px] [--b:1e38] w-[calc(var(--a)*var(--b)-var(--a)*var(--b))]",
      "[--a:1e38px] [--b:1e38] w-[max(var(--a)*var(--b),10px)]",
      "[--a:1e38px] [--b:1e38] w-[min(var(--a)*var(--b),10px)]",
      "[--a:1e38px] [--b:1e38] w-[clamp(1px,var(--a)*var(--b),10px)]",
  };
  for (const char* cls : width_cases) {
    const Style* s = S(cstr(cls));
    EXPECTF(__builtin_isfinite(s->layout.width.px) && __builtin_isfinite(s->layout.width.pct) &&
                s->layout.width.kind == LenKind::Auto,
            "%s: got kind=%u px=%g pct=%g", cls, (u32)s->layout.width.kind, (f64)s->layout.width.px, (f64)s->layout.width.pct);
  }
  const Style* lh = S("[--a:1e38px] [--b:1e38] leading-[calc(var(--a)*var(--b))]");
  EXPECT(__builtin_isfinite(lh->text.line_height));
  const Style* op = S("[--a:1e38] [--b:1e38] [--o:calc(var(--a)*var(--b))] opacity-(--o)");
  EXPECT(__builtin_isfinite(op->opacity) && op->opacity == 1.0f);
  // eval_expr min/max/clamp: overflowing vw argument rejected at 800x600 still marks viewport
  // dependency so resizing the viewport to a finite value recomputes width.
  {
    Doc d(800, 600);
    Element* root = d.add(nullptr, "");
    Element* el = d.add(root, "[--x:calc(10px+1e38vw)] w-[min(var(--x),100px)]");
    d.resolve();
    EXPECTF(__builtin_isfinite(el->style->layout.width.px) && el->style->layout.width.kind == LenKind::Auto,
            "overflowing vw min() at 800x600: kind=%u px=%g", (u32)el->style->layout.width.kind, (f64)el->style->layout.width.px);
    d.doc.viewport = {0, 600};
    d.resolve();
    EXPECTF(len_is(el->style->layout.width, 10), "vw min() after viewport resize to 0x600: kind=%u px=%g",
            (u32)el->style->layout.width.kind, (f64)el->style->layout.width.px);
  }
}

TEST(ui_style_font_size_and_line_height_nonfinite) {
  // Prop::FontSize: overflow to +Inf (1e38em * 16px) must be rejected and keep inherited size.
  {
    const Style* s = S("text-[1e38em]");
    EXPECTF(__builtin_isfinite(s->text.size) && s->text.size == 16.0f, "text-[1e38em]: size=%g", (f64)s->text.size);
    EXPECT(__builtin_isfinite(s->text.line_height) && __builtin_isfinite(s->text.line_height_ratio));
  }
  // Prop::FontSize: NaN from +Inf - Inf on viewport 800x600 must be rejected and keep inherited size.
  {
    Doc d(800, 600);
    Element* root = d.add(nullptr, "");
    Element* el = d.add(root, "text-[calc(1e38em-1e38vw)]");
    d.resolve();
    EXPECTF(__builtin_isfinite(el->style->text.size) && el->style->text.size == 16.0f, "text-[calc(1e38em-1e38vw)]: size=%g",
            (f64)el->style->text.size);
    EXPECT(__builtin_isfinite(el->style->text.line_height) && __builtin_isfinite(el->style->text.line_height_ratio));
  }
  // Prop::FontSize: viewport-dependent expression rejected at 800x600 still marks viewport dependency
  // so resizing the viewport to a finite value recomputes font size.
  {
    Doc d(800, 600);
    Element* root = d.add(nullptr, "");
    Element* el = d.add(root, "[--fs:calc(10px+1e38vw)] text-[length:var(--fs)]");
    d.resolve();
    EXPECTF(__builtin_isfinite(el->style->text.size) && el->style->text.size == 16.0f,
            "overflowing vw font-size at 800x600: size=%g", (f64)el->style->text.size);
    d.doc.viewport = {0, 600};
    d.resolve();
    EXPECTF(__builtin_isfinite(el->style->text.size) && el->style->text.size == 10.0f,
            "vw font-size after viewport resize to 0x600: size=%g", (f64)el->style->text.size);
  }
  // Prop::LineHeight: large finite font size with inherited ratio 1.5 overflows size * ratio.
  {
    const Style* s = S("text-[3e38px]");
    EXPECTF(__builtin_isfinite(s->text.size) && s->text.size == 3e38f, "text-[3e38px]: size=%g", (f64)s->text.size);
    EXPECTF(__builtin_isfinite(s->text.line_height) && s->text.line_height == 3e38f, "text-[3e38px]: line_height=%g",
            (f64)s->text.line_height);
    EXPECT_EQ(s->text.line_height_ratio, 0.0f);
  }
  // Prop::LineHeight: parent finite ratio (16 * 1e37) inherited into child with larger font size (100 * 1e37 = +Inf).
  {
    Doc d;
    Element* root = d.add(nullptr, "");
    Element* parent = d.add(root, "text-[16px] leading-[1e37]");
    Element* child = d.add(parent, "text-[100px]");
    d.resolve();
    EXPECT(__builtin_isfinite(parent->style->text.line_height));
    EXPECT_EQ(parent->style->text.line_height_ratio, 1e37f);
    EXPECTF(__builtin_isfinite(child->style->text.line_height) && child->style->text.line_height == 100.0f,
            "inherited leading-[1e37] + child text-[100px]: line_height=%g", (f64)child->style->text.line_height);
    EXPECT_EQ(child->style->text.line_height_ratio, 0.0f);
  }
  // Prop::LineHeight: text-[3e38px] [line-height:initial].
  {
    const Style* s = S("text-[3e38px] [line-height:initial]");
    EXPECTF(__builtin_isfinite(s->text.line_height) && s->text.line_height == 3e38f,
            "text-[3e38px] [line-height:initial]: line_height=%g", (f64)s->text.line_height);
    EXPECT_EQ(s->text.line_height_ratio, 0.0f);
  }
  // Prop::LineHeight: DeclKind::VarOr fallback (text-base default ratio 1.5 with arbitrary 3e38px font size).
  {
    Doc d;
    Element* root = d.add(nullptr, "");
    Element* parent = d.add(root, "leading-[20px]");
    Element* child = d.add(parent, "text-base [font-size:3e38px]");
    d.resolve();
    EXPECTF(__builtin_isfinite(child->style->text.line_height) && child->style->text.line_height == 20.0f,
            "VarOr overflow preserves finite length fallback: line_height=%g", (f64)child->style->text.line_height);
    EXPECT_EQ(child->style->text.line_height_ratio, 0.0f);
  }
}

TEST(ui_style_cascade_compute_nonfinite_and_cast_overflow) {
  const Style* ring = S("ring-[3e38px] ring-offset-[3e38px]");
  EXPECT(ring->shadows != nullptr);
  if (ring->shadows) {
    for (u32 i = 0; i < ring->shadows->count; i++) {
      EXPECTF(__builtin_isfinite(ring->shadows->layers[i].spread), "ring spread[%u]=%g", i, (f64)ring->shadows->layers[i].spread);
    }
  }
  const Style* dur = S("[--t:1e38s] duration-(--t)");
  EXPECTF(__builtin_isfinite(dur->transition_ms), "duration-(--t): %g", (f64)dur->transition_ms);
  const Style* rot = S("[--a:1e309deg] rotate-(--a)");
  EXPECTF(__builtin_isfinite(rot->transform.rotate), "rotate-(--a): %g", (f64)rot->transform.rotate);
  const Style* ar = S("[--r:1e38/1e-38] aspect-(--r)");
  EXPECTF(__builtin_isfinite(ar->layout.aspect_ratio), "aspect-(--r): %g", (f64)ar->layout.aspect_ratio);
  const Style* grad = S("bg-[linear-gradient(1e309deg,red,blue)]");
  EXPECT(!grad->gradient || __builtin_isfinite(grad->gradient->angle));
  const Style* cgrad = S("bg-[conic-gradient(from_1e309deg,red,blue)]");
  EXPECT(!cgrad->gradient || __builtin_isfinite(cgrad->gradient->angle));
  const Style* cstop = S("bg-[conic-gradient(red_1e309deg,blue)]");
  EXPECT(cstop->gradient == nullptr);
  const Style* ord = S("[--o:1e30] order-(--o)");
  EXPECT_EQ(ord->layout.order, 2147483520);
  const Style* anim = S("animate-in repeat-70000");
  EXPECT_EQ(anim->animation.iterations, (u16)65535);
  const Style* fw = S("[font-weight:1e400]");
  EXPECT_EQ(fw->text.weight, (u16)400);
}

TEST(ui_style_animation_easing_shadow_nonfinite) {
  // Prop::Animation: non-finite duration_ms falls back to 0.
  {
    const Style* s = S("animate-[spin_1e38s_1]");
    EXPECT(s->animation.name == AnimationName::Spin);
    EXPECTF(__builtin_isfinite(s->animation.duration_ms) && s->animation.duration_ms == 0.0f,
            "animate-[spin_1e38s_1]: duration_ms=%g", (f64)s->animation.duration_ms);
  }
  {
    const Style* s = S("animate-[spin_1e400ms]");
    EXPECT(s->animation.name == AnimationName::Spin);
    EXPECTF(__builtin_isfinite(s->animation.duration_ms) && s->animation.duration_ms == 0.0f,
            "animate-[spin_1e400ms]: duration_ms=%g", (f64)s->animation.duration_ms);
  }
  // Easing: non-finite cubic-bezier coordinates are rejected and keep defaults.
  auto easing_eq = [](Easing a, Easing b) {
    return __builtin_isfinite(a.x1) && __builtin_isfinite(a.y1) && __builtin_isfinite(a.x2) && __builtin_isfinite(a.y2) &&
           a.x1 == b.x1 && a.y1 == b.y1 && a.x2 == b.x2 && a.y2 == b.y2;
  };
  const Easing default_ease{};
  const Easing enter_ease = S("animate-in")->animation.easing;
  {
    const Style* s = S("ease-[cubic-bezier(1e400,0,0,1)]");
    EXPECTF(easing_eq(s->transition_easing, default_ease), "ease-[cubic-bezier(1e400,0,0,1)]: (%g,%g,%g,%g)",
            (f64)s->transition_easing.x1, (f64)s->transition_easing.y1, (f64)s->transition_easing.x2,
            (f64)s->transition_easing.y2);
  }
  {
    const Style* s = S("[--e:cubic-bezier(1e400,0,0,1)] ease-(--e)");
    EXPECTF(easing_eq(s->transition_easing, default_ease), "ease-(--e) +Inf: (%g,%g,%g,%g)", (f64)s->transition_easing.x1,
            (f64)s->transition_easing.y1, (f64)s->transition_easing.x2, (f64)s->transition_easing.y2);
  }
  {
    const Style* s = S("[--e:cubic-bezier(1e400,0,0,1)] ease-(--e) !transition");
    EXPECTF(easing_eq(s->transition_easing, default_ease), "ease-(--e) !transition VarOr +Inf: (%g,%g,%g,%g)",
            (f64)s->transition_easing.x1, (f64)s->transition_easing.y1, (f64)s->transition_easing.x2,
            (f64)s->transition_easing.y2);
  }
  {
    const Style* s = S("animate-in ease-[cubic-bezier(1e400,0,0,1)]");
    EXPECT(s->animation.name == AnimationName::Enter);
    EXPECTF(easing_eq(s->animation.easing, enter_ease), "animate-in ease-[cubic-bezier(1e400,0,0,1)]: (%g,%g,%g,%g)",
            (f64)s->animation.easing.x1, (f64)s->animation.easing.y1, (f64)s->animation.easing.x2, (f64)s->animation.easing.y2);
  }
  {
    const Style* s = S("[--e:cubic-bezier(1e400,0,0,1)] animate-in ease-(--e)");
    EXPECT(s->animation.name == AnimationName::Enter);
    EXPECTF(easing_eq(s->animation.easing, enter_ease), "animate-in ease-(--e) +Inf: (%g,%g,%g,%g)", (f64)s->animation.easing.x1,
            (f64)s->animation.easing.y1, (f64)s->animation.easing.x2, (f64)s->animation.easing.y2);
  }
  {
    const Style* s = S("animate-[spin_1s_cubic-bezier(1e400,0,0,1)]");
    const Easing expected = s->animation.name == AnimationName::None ? default_ease : kEaseCss;
    EXPECTF(easing_eq(s->animation.easing, expected), "animate-[spin_1s_cubic-bezier(1e400,0,0,1)]: (%g,%g,%g,%g)",
            (f64)s->animation.easing.x1, (f64)s->animation.easing.y1, (f64)s->animation.easing.x2, (f64)s->animation.easing.y2);
  }
  // Prop::BoxShadow: layers with non-finite x/y/blur/spread are skipped.
  {
    const Style* s = S("shadow-[1e38em_0_0_red]");
    EXPECTF(s->shadows == nullptr, "shadow-[1e38em_0_0_red]: expected null shadows, got count=%u",
            s->shadows ? (u32)s->shadows->count : 0u);
  }
  {
    const Style* s = S("shadow-[calc(1e38px*1e38-1e38px*1e38)_0_0_red]");
    EXPECTF(s->shadows == nullptr, "shadow-[calc(1e38px*1e38-1e38px*1e38)_0_0_red]: expected null shadows, got count=%u",
            s->shadows ? (u32)s->shadows->count : 0u);
  }
  {
    const Style* s = S("shadow-[1e38em_0_0_red,2px_3px_4px_blue]");
    REQUIRE(s->shadows != nullptr);
    EXPECT_EQ(s->shadows->count, 1);
    if (s->shadows->count == 1) {
      const Shadow& sh = s->shadows->layers[0];
      EXPECT(__builtin_isfinite(sh.x) && __builtin_isfinite(sh.y) && __builtin_isfinite(sh.blur) &&
             __builtin_isfinite(sh.spread));
      EXPECT(sh.x == 2.0f && sh.y == 3.0f && sh.blur == 4.0f && sh.spread == 0.0f);
    }
  }
}

TEST(ui_style_color_overflow_and_nan_guards) {
  Color c;
  EXPECT(!parse_color("rgb(1e9999999999 0 0)", &c));
  EXPECT(!parse_color("hsl(1e400 50% 50%)", &c));
  EXPECT(!parse_color("oklch(0.5 0.2 1e400)", &c));
  EXPECT(!parse_color("oklch(0.5 1e400 0)", &c));
  EXPECT(!parse_color("oklch(1e400 0 0)", &c));
  EXPECT(!parse_color("oklab(0.5 1e400 0)", &c));
  EXPECT(!parse_color("rgb(1e308% 0 0)", &c));
  EXPECT(!parse_color("hsl(1e308turn 50% 50%)", &c));
  EXPECT(parse_color("rgb(1e-9999999999 0 0)", &c) && c == hex(0));
  EXPECT(parse_color("oklch(0.5 1e200 0)", &c));
  f32 lab[3] = {};
  EXPECT(!parse_color_oklab("oklch(0.5 1e200 0)", lab));
  EXPECT(!parse_color_oklab("oklab(0.5 1e200 0)", lab));
  Color mixed = mix_srgb(col(255, 0, 0, 128), hex(0x0000ff), 2.0f);
  EXPECT_EQ(mixed.a, 255);
  EXPECT_EQ(mix_srgb(hex(0xff0000), hex(0x0000ff), __builtin_nanf("")), col(0, 0, 0, 0));
  EXPECT_EQ(mix_oklab(hex(0xff0000), hex(0x0000ff), __builtin_nanf("")), col(0, 0, 0, 0));
  EXPECT_EQ(mix_oklab(col(255, 0, 0, 128), hex(0x0000ff), 2.0f).a, 255);
  Color p0, p1;
  EXPECT(theme_palette("blue-500", &p0) && theme_palette("blue-500", &p1) && p0 == p1 && p0.a == 255);
}

TEST(ui_style_track_list_repeat_depth_cap) {
  auto make_nested = [](u32 levels) {
    String cls;
    cls.append("grid-cols-[");
    for (u32 i = 0; i < levels; i++) cls.append("repeat(1,");
    cls.append("1px");
    for (u32 i = 0; i < levels; i++) cls.append(")");
    cls.append("]");
    return cls;
  };

  // Shallow nesting within the cap continues to parse (including 2-level auto-fill + repeat).
  const Style* two = S("grid-cols-[repeat(auto-fill,repeat(64,1px))]");
  EXPECT(two->layout.grid_template_columns != nullptr);
  if (two->layout.grid_template_columns) {
    EXPECT_EQ(two->layout.grid_template_columns->count, 64u);
    EXPECT_EQ(two->layout.grid_template_columns->repeat_at, 0u);
    EXPECT_EQ(two->layout.grid_template_columns->repeat_count, 64u);
  }
  String three_cls = make_nested(3);
  const Style* three = S(three_cls.str());
  EXPECT(three->layout.grid_template_columns != nullptr);
  if (three->layout.grid_template_columns) EXPECT_EQ(three->layout.grid_template_columns->count, 1u);

  // Nesting beyond kMaxTrackRepeatDepth (4) must fail cleanly without stack overflow.
  String four_cls = make_nested(4);
  EXPECT(S(four_cls.str())->layout.grid_template_columns == nullptr);

  String deep64_cls = make_nested(64);
  EXPECT(S(deep64_cls.str())->layout.grid_template_columns == nullptr);

  String deep300_cls = make_nested(300);
  EXPECT(S(deep300_cls.str())->layout.grid_template_columns == nullptr);
}

}  // namespace iw::ui

// The tests share one translation unit (tests.cpp): S must not reach the files after this one.
#undef S
