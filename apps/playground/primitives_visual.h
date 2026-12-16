#pragma once
// Primitives: colors and theme tokens, the inkwell icons icon browser, shadows, rings, radii and other
// effects, transforms.
#include "examples.h"

namespace playground {

// ---------------------------------------------------------------------------------------------
// Colors and theme tokens

constexpr Str kSwatchBox = "h-10 w-full rounded-md border bg-(--swatch)";

// the component's theme tokens: the swatch reads the token (var(--name)), so it follows the theme.
inline Node* token_swatches() {
  Slice<const ThemeToken> tokens = ui_tokens();
  return div("grid gap-3 sm:grid-cols-2 lg:grid-cols-4",
                map(tokens, [&](const ThemeToken& t, u32 i) {
                  Str name = cstr(t.name);
                  return div("flex min-w-0 flex-col gap-1.5",
                                name == "radius" ? div("h-10 w-full rounded-lg border-2 border-primary")->test_id("token-radius")
                                                 : div(kSwatchBox)->var("--swatch", fmt("var(--%s)", t.name))->test_id(fmt("token-%s", t.name)),
                                txt("truncate font-mono text-xs", fmt("--%.*s", (int)name.len(), name.ptr)),
                                txt("truncate font-mono text-[10px] text-muted-foreground", cstr(t.light)),
                                t.dark ? txt("truncate font-mono text-[10px] text-muted-foreground", fmt("dark: %s", t.dark)) : nullptr)
                      ->key(i);
                }));
}

constexpr const char* kPaletteFamilies[] = {"slate", "gray",    "zinc",   "neutral", "stone", "red",  "orange", "amber",
                                            "yellow", "lime",   "green",  "emerald", "teal",  "cyan", "sky",    "blue",
                                            "indigo", "violet", "purple", "fuchsia", "pink",  "rose"};
constexpr u32 kPaletteShades[] = {50, 100, 200, 300, 400, 500, 600, 700, 800, 900, 950};

// the compiler's palette: each swatch reads the theme variable (var(--color-red-500)).
inline Node* palette() {
  return div("flex flex-col gap-1.5",
                repeat(IW_COUNT(kPaletteFamilies), [&](u32 f) {
                  return div("grid grid-cols-[4.5rem_repeat(11,minmax(0,1fr))] items-center gap-1.5",
                                txt("font-mono text-xs text-muted-foreground", cstr(kPaletteFamilies[f])),
                                repeat(IW_COUNT(kPaletteShades), [&](u32 s) {
                                  return div("h-7 rounded-sm bg-(--swatch)")
                                      ->var("--swatch", fmt("var(--color-%s-%u)", kPaletteFamilies[f], kPaletteShades[s]))
                                      ->attr("title", fmt("%s-%u", kPaletteFamilies[f], kPaletteShades[s]));
                                }))
                      ->key(f);
                }));
}

inline constexpr ClassExample kOpacityExamples[] = {
    {"bg-primary/10", "", "h-12 w-full rounded-md bg-primary/10", ExampleContent::None},
    {"bg-primary/50", "", "h-12 w-full rounded-md bg-primary/50", ExampleContent::None},
    {"bg-primary", "", "h-12 w-full rounded-md bg-primary", ExampleContent::None},
    {"text-destructive bg-destructive/10", "", "rounded-md bg-destructive/10 px-3 py-2 text-sm text-destructive", ExampleContent::Text},
    {"bg-[oklch(0.7_0.15_250)]", "", "h-12 w-full rounded-md bg-[oklch(0.7_0.15_250)]", ExampleContent::None},
    {"bg-[color-mix(...)]", "", "h-12 w-full rounded-md bg-[color-mix(in_oklab,var(--primary)_40%,transparent)]", ExampleContent::None},
};

inline Node* ColorsPage() {
  return page(page_header("Colors and theme tokens",
                          "the component's tokens (switch the theme in the header: every swatch follows), the compiler's palette and opacity "
                          "modifiers."),
              block("Theme tokens", "The :root and .dark values of inkwell ui (neutral).", token_swatches()),
              block("Palette", "utility class's colors, converted from OKLCh.", palette()),
              block("Modifiers and arbitrary colors", "", example_grid(kOpacityExamples)));
}

// ---------------------------------------------------------------------------------------------
// Icons

// PascalCase's names of the icons, by id (1-based).
constexpr const char* kIconNames[] = {
#define IW_ICON(name, kebab, data) #name,
#define IW_ICON_ALIAS(name, icon, kebab)
#include "ui/icons_data.inc"
#undef IW_ICON
#undef IW_ICON_ALIAS
};
static_assert(IW_COUNT(kIconNames) == kIconCount, "a name per icon");

constexpr Str kIconSizeNames[] = {"size-4", "size-5", "size-6", "size-8"};
constexpr Str kIconCells[] = {"size-4", "size-5", "size-6", "size-8"};
constexpr Str kStrokeNames[] = {"1", "1.5", "2", "2.5"};
constexpr Str kIconStrokes[4][4] = {
    {"size-4 stroke-1", "size-4 stroke-[1.5]", "size-4 stroke-2", "size-4 stroke-[2.5]"},
    {"size-5 stroke-1", "size-5 stroke-[1.5]", "size-5 stroke-2", "size-5 stroke-[2.5]"},
    {"size-6 stroke-1", "size-6 stroke-[1.5]", "size-6 stroke-2", "size-6 stroke-[2.5]"},
    {"size-8 stroke-1", "size-8 stroke-[1.5]", "size-8 stroke-2", "size-8 stroke-[2.5]"},
};

// Case-insensitive substring match of ASCII names.
inline bool name_matches(Str name, Str query) {
  if (!query.len()) return true;
  for (usize i = 0; i + query.len() <= name.len(); i++) {
    usize j = 0;
    for (; j < query.len(); j++) {
      char a = name[i + j], b = query[j];
      if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
      if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
      if (a != b) break;
    }
    if (j == query.len()) return true;
  }
  return false;
}

constexpr Str kIconCell =
    "flex h-20 min-w-0 flex-col items-center justify-center gap-2 rounded-md border bg-background p-2 text-center outline-none "
    "hover:bg-accent focus-visible:ring-[3px] focus-visible:ring-ring/50 data-[selected=true]:border-primary "
    "data-[selected=true]:bg-accent";

inline Node* IconsPage() {
  Tools* tools = use_context(kToolsContext);
  StateHandle<String> query = use_state(String());
  StateHandle<u32> size = use_state(1u);
  StateHandle<u32> stroke = use_state(2u);
  StateHandle<u32> selected = use_state((u32)icons::Search);
  Str q = query.get().str();
  ArenaScope scope(scratch());
  IconId* ids = arena_array<IconId>(scratch(), kIconCount);
  u32 n = 0;
  for (IconId id = 1; id <= kIconCount; id++)
    if (name_matches(icon_name(id), q) || name_matches(cstr(kIconNames[id - 1]), q)) ids[n++] = id;
  Str icon_cls = kIconStrokes[size.get()][stroke.get()];
  IconId sel = selected.get();
  Str cpp = cstr(kIconNames[sel - 1]);
  Node* detail = div(
      "flex items-center gap-4 rounded-xl border p-4",
      div("flex size-20 items-center justify-center rounded-lg bg-muted", icon(kIconStrokes[3][stroke.get()], sel)),
      div("flex min-w-0 flex-1 flex-col gap-1", txt("font-mono text-sm font-semibold", icon_name(sel))->test_id("icon-selected"),
             txt("font-mono text-xs text-muted-foreground", fmt("icon(\"size-4\", icons::%.*s)  // id %u", (int)cpp.len(), cpp.ptr, sel))),
      tools ? Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm,
                          .on_click = [tools, sel] {
                            TextInputHost& h = tools->rt->text_input.host;
                            if (h.clipboard_write) h.clipboard_write(cstr(kIconNames[sel - 1]), platform::Selection::Clipboard);
                          }},
                     icon("", icons::Copy), "Copy name")
            : nullptr);
  Node* controls = div(
      "flex flex-wrap items-end gap-4",
      div("grid w-64 gap-1.5", Label({.for_id = "icon-search"}, "Search"),
             Input({.classes = "h-8", .placeholder = "chevron, arrow...", .type = "search", .id = "icon-search", .value = q,
                        .on_input = [query](Event& e) { query.set(String(e.text)); }})),
      OptionsControl("size", kIconSizeNames, size), OptionsControl("stroke width", kStrokeNames, stroke),
      txt("pb-2 text-xs text-muted-foreground", fmt("%u of %u icons", n, kIconCount))->test_id("icon-count"));
  Node* grid = div("grid grid-cols-[repeat(auto-fill,minmax(6.5rem,1fr))] gap-2",
                      map(Slice<const IconId>(ids, n), [&](const IconId& id) {
                        return el(Tag::Button, kIconCell, icon(icon_cls, id),
                                     txt("w-full truncate text-[10px] text-muted-foreground", icon_name(id)))
                            ->key(id)
                            ->attr("type", "button")
                            ->attr("title", cstr(kIconNames[id - 1]))
                            ->data("selected", id == sel ? Str("true") : Str("false"))
                            ->on_click([selected, id] { selected.set(id); });
                      }))
                   ->test_id("icon-grid");
  return page(page_header("Icons", "Every inkwell icons icon the library embeds, rasterized into the glyph atlas at the size it shows."),
              detail, controls, grid);
}

// ---------------------------------------------------------------------------------------------
// Effects: shadows, rings, radii, opacity, blur, borders and outlines

inline constexpr ClassExample kShadowExamples[] = {
    {"shadow-2xs", kEffectStage, "size-16 rounded-lg bg-background shadow-2xs", ExampleContent::None},
    {"shadow-sm", kEffectStage, "size-16 rounded-lg bg-background shadow-sm", ExampleContent::None},
    {"shadow-md", kEffectStage, "size-16 rounded-lg bg-background shadow-md", ExampleContent::None},
    {"shadow-lg", kEffectStage, "size-16 rounded-lg bg-background shadow-lg", ExampleContent::None},
    {"shadow-2xl", kEffectStage, "size-16 rounded-lg bg-background shadow-2xl", ExampleContent::None},
    {"inset-shadow-sm", kEffectStage, "size-16 rounded-lg bg-background inset-shadow-sm", ExampleContent::None},
    {"shadow-lg shadow-primary/40", kEffectStage, "size-16 rounded-lg bg-primary shadow-lg shadow-primary/40", ExampleContent::None},
    {"shadow-[0_8px_0_0] shadow-sky-500", kEffectStage, "size-16 rounded-lg bg-sky-300 shadow-[0_8px_0_0] shadow-sky-500",
     ExampleContent::None},
};

inline constexpr ClassExample kRingExamples[] = {
    {"ring-1", kEffectStage, "size-16 rounded-lg bg-background ring-1 ring-border", ExampleContent::None},
    {"ring-2 ring-primary", kEffectStage, "size-16 rounded-lg bg-background ring-2 ring-primary", ExampleContent::None},
    {"ring-[3px] ring-ring/50", kEffectStage, "size-16 rounded-lg border border-ring bg-background ring-[3px] ring-ring/50",
     ExampleContent::None},
    {"ring-2 ring-offset-2", kEffectStage, "size-16 rounded-lg bg-primary ring-2 ring-primary ring-offset-2 ring-offset-background",
     ExampleContent::None},
    {"inset-ring-2", kEffectStage, "size-16 rounded-lg bg-background inset-ring-2 inset-ring-destructive", ExampleContent::None},
    {"outline-2 outline-offset-2 outline-dashed", kEffectStage,
     "size-16 rounded-lg bg-background outline-2 outline-offset-2 outline-primary outline-dashed", ExampleContent::None},
};

inline constexpr ClassExample kRadiusExamples[] = {
    {"rounded-none", kEffectStage, "size-16 rounded-none bg-primary", ExampleContent::None},
    {"rounded-sm", kEffectStage, "size-16 rounded-sm bg-primary", ExampleContent::None},
    {"rounded-lg", kEffectStage, "size-16 rounded-lg bg-primary", ExampleContent::None},
    {"rounded-2xl", kEffectStage, "size-16 rounded-2xl bg-primary", ExampleContent::None},
    {"rounded-full", kEffectStage, "size-16 rounded-full bg-primary", ExampleContent::None},
    {"rounded-t-2xl rounded-br-[2rem]", kEffectStage, "size-16 rounded-t-2xl rounded-br-[2rem] bg-primary", ExampleContent::None},
};

inline constexpr ClassExample kBorderExamples[] = {
    {"border-2 border-dashed", kEffectStage, "size-16 rounded-lg border-2 border-dashed border-primary", ExampleContent::None},
    {"border-4 border-dotted", kEffectStage, "size-16 rounded-lg border-4 border-dotted border-sky-500", ExampleContent::None},
    {"border-x-4 border-y", kEffectStage, "size-16 rounded-lg border-x-4 border-y border-emerald-500", ExampleContent::None},
    {"opacity-50", kEffectStage, "size-16 rounded-lg bg-primary opacity-50", ExampleContent::None},
    {"blur-sm", kEffectStage, "size-16 rounded-lg bg-primary blur-sm", ExampleContent::None},
    {"divide-y", "flex h-28 w-full items-center justify-center rounded-lg bg-muted/40 p-4",
     "flex w-40 flex-col divide-y rounded-md border bg-background text-sm [&>*]:px-3 [&>*]:py-1", ExampleContent::Boxes},
};

inline Node* EffectsPage() {
  return page(page_header("Shadows, rings, radii and borders",
                          "Box shadows are Gaussian blurs in the renderer, rings are spread shadows, borders and outlines may be "
                          "dashed or dotted."),
              block("Shadows", "", example_grid(kShadowExamples, "grid gap-6 sm:grid-cols-2 lg:grid-cols-4")),
              block("Rings and outlines", "", example_grid(kRingExamples)),
              block("Radii", "Theme radii follow --radius.", example_grid(kRadiusExamples)),
              block("Borders, opacity and blur", "", example_grid(kBorderExamples)));
}

// ---------------------------------------------------------------------------------------------
// Transforms

inline constexpr ClassExample kTransformExamples[] = {
    {"translate-x-6", kEffectStage, "size-14 translate-x-6 rounded-lg bg-primary", ExampleContent::None},
    {"-translate-y-4", kEffectStage, "size-14 -translate-y-4 rounded-lg bg-primary", ExampleContent::None},
    {"rotate-45", kEffectStage, "size-14 rotate-45 rounded-lg bg-primary", ExampleContent::None},
    {"scale-75", kEffectStage, "size-14 scale-75 rounded-lg bg-primary", ExampleContent::None},
    {"skew-x-12", kEffectStage, "size-14 skew-x-12 rounded-lg bg-primary", ExampleContent::None},
    {"origin-top-left rotate-12", kEffectStage, "size-14 origin-top-left rotate-12 rounded-lg bg-primary", ExampleContent::None},
};

// Rotation, scale and translation from custom properties the steppers set: one class string, the
// values change inline (like style={{"--r": ...}}), so nothing is compiled while they change.
constexpr Str kTransformBox =
    "flex size-24 items-center justify-center rounded-xl bg-primary text-sm font-medium text-primary-foreground shadow-lg "
    "translate-x-(--tx) translate-y-(--ty) rotate-(--r) scale-(--s) transition-transform duration-300";

inline Node* TransformExplorer() {
  StateHandle<f32> rotate = use_state(0.0f);
  StateHandle<f32> scale = use_state(1.0f);
  StateHandle<f32> tx = use_state(0.0f);
  StateHandle<f32> ty = use_state(0.0f);
  Node* box = div(kTransformBox, "inkwell")
                  ->var("--r", fmt("%gdeg", (f64)rotate.get()))
                  ->var("--s", fmt("%g", (f64)scale.get()))
                  ->var("--tx", fmt("%gpx", (f64)tx.get()))
                  ->var("--ty", fmt("%gpx", (f64)ty.get()))
                  ->test_id("transform-box");
  Node* controls = fragment(StepperControl<{-180, 180, 15}>("rotate", rotate, fmt("%.0f deg", (f64)rotate.get())),
                               StepperControl<{0.25f, 2, 0.25f}>("scale", scale, fmt("%.2f", (f64)scale.get())),
                               StepperControl<{-96, 96, 16}>("translate x", tx, fmt("%.0f px", (f64)tx.get())),
                               StepperControl<{-48, 48, 16}>("translate y", ty, fmt("%.0f px", (f64)ty.get())));
  return story("Transform", div("flex h-56 w-full items-center justify-center", box), controls,
               fmt("div(\"... rotate-(--r) scale-(--s) ...\")->var(\"--r\", \"%gdeg\")->var(\"--s\", \"%g\")", (f64)rotate.get(),
                      (f64)scale.get()));
}

inline Node* TransformsPage() {
  return page(page_header("Transforms",
                          "Translate, rotate, scale and skew around the transform origin; rotations and scales put the subtree in a "
                          "space of its own, hit testing included."),
              block("Explorer", "The steppers set custom properties; the transition animates every change.", component(TransformExplorer)),
              block("Utilities", "", example_grid(kTransformExamples)));
}

}  // namespace playground
