Dashed-border static callout block with a `2px` colored logical-start accent and variant icon in `namespace iw::ui::components`.

`Callout` renders a single-container `role="note"` box (`bg-card`, `rounded-none`, `1px` dashed `border-border` on three sides, `2px` dashed variant color on the logical start edge) holding a `20px` icon beside an optional heading and arbitrary body children. Unlike [`Alert`](alert.md), which uses `role="alert"` for live-region announcements, `Callout` is a passive note block for inline documentation tips, warnings, and notices. Call `Callout` directly without `component`; it stores no internal state.

Public signatures share `u8` (`base/core.h`), `Str` (`base/str.h`), `Node` (`ui/tree.h`), and `IconId` / `icons::None` (`ui/icons.h`).

## CalloutVariant

Scoped `u8` enum selecting a callout's dashed start border accent, icon tint, default glyph, and `data-variant` attribute:

| Variant | `data-variant` | Accent color (light / dark) | Default icon (`ui/icons.h`) |
|---|---|---|---|
| `Info` (`0`) | `"info"` | `#1D4ED8` / `#60A5FA` | `icons::Info` |
| `Warning` (`1`) | `"warning"` | `#B45309` / `#F59E0B` | `icons::TriangleAlert` |
| `Tip` (`2`) | `"tip"` | `#047857` / `#10B981` | `icons::Lightbulb` |
| `Danger` (`3`) | `"danger"` | `destructive` token (`#D51212` / `#F87171` in Inkwell) | `icons::CircleX` |

`Count` (`4`) is a sentinel equal to the number of variants, not a renderable style. Passing `Count` or any out-of-range value to `Callout` or any of the `callout_*` lookup helpers safely falls back to `Info`.

## type_CalloutVariant.inc

Exercises all four compile-time `CalloutVariant` lookup helpers (`callout_icon_classes`, `callout_default_icon`, `callout_variant_name`, and `callout_classes`) across `Tip`, `Warning`, `Danger`, and `Info`. Every helper evaluates in `O(1)` without heap allocation and returns either a static `Str` view or an `IconId`, with `callout_classes(CalloutVariant::Info)` returned as the example result.

## CalloutProps

Configuration struct passed to `Callout` (multiple callouts can be stacked vertically inside a flex column using `div`):

| Field | What it does | Default |
|---|---|---|
| `variant` | Visual style from `CalloutVariant` controlling the `2px` dashed start border, icon tint, default glyph, and `data-variant` | `CalloutVariant::Info` |
| `title` | Optional heading text rendered above the body inside `<p data-slot="callout-title">`; omitted when empty so body content aligns directly beside the icon | empty (`""`) |
| `icon` | Optional `IconId` from [`ui/icons.h`](../icons.md). When `icons::None`, renders `callout_default_icon(variant)` with two-tone filled styling (`callout_icon_classes(variant)`); any other `IconId` renders stroke-only in the variant's text color | `icons::None` |
| `classes` | Extra utility classes merged last onto the outer callout box after `callout_classes(variant)` so caller utilities win on conflicts | empty (`""`) |

## type_CalloutProps.inc alt="Four stacked dashed-border callouts on a card surface: a blue Info callout titled Theme tokens with a filled info icon, an amber Warning callout titled Scale override with a filled triangle alert icon, an emerald Tip callout titled Custom icon with a stroke-only sparkles icon, and a red Danger callout titled Permanent deletion with a filled circle-x icon" size=520x460 width=480

Uses `div` with `flex flex-col gap-3` to stack all four `CalloutVariant` styles (`Info`, `Warning`, `Tip`, and `Danger`) vertically with `12px` spacing inside a `480px` container. `Info`, `Warning`, and `Danger` leave `icon` defaulted to `icons::None` to display their two-tone filled glyphs (`icons::Info`, `icons::TriangleAlert`, `icons::CircleX`), while `Tip` sets `.icon = icons::Sparkles` to demonstrate the stroke-only custom icon override.

## callout_classes

Compile-time `O(1)` lookup (zero allocation) returning the complete base-plus-accent utility class string for `v`: `flex w-full items-start gap-3 rounded-none border border-s-2 border-dashed border-border bg-card p-4 text-sm text-card-foreground shadow-sm` joined with the variant's `border-s-*` accent class via `class_literals::variants` (`ui/class_literals.h`). Callers building a custom container can merge extra utilities after the returned `Str`. Values `>= CalloutVariant::Count` clamp to `CalloutVariant::Info`.

## callout_icon_classes

Compile-time `O(1)` lookup (zero allocation) returning the two-tone default icon class string (`mt-0.5 size-5 shrink-0` plus `text-card` and the variant's `fill-*` class) used by `Callout` when `CalloutProps::icon == icons::None`. This paints the outer icon shape in the variant accent while keeping interior marks in `--card` so the glyph reads cleanly in both light and dark modes. Custom icon overrides use stroke-only variant text color internally instead. Values `>= CalloutVariant::Count` clamp to `CalloutVariant::Info`.

## callout_default_icon

Compile-time `O(1)` lookup returning the default `IconId` (`ui/icons.h`) paired with `v` when `CalloutProps::icon` is left at `icons::None`: `icons::Info` for `Info`, `icons::TriangleAlert` for `Warning`, `icons::Lightbulb` for `Tip`, and `icons::CircleX` for `Danger`. Useful when custom callout wrappers want the same glyph mapping without re-implementing the switch. Out-of-range values (including `CalloutVariant::Count`) return `icons::Info`.

## callout_variant_name

Compile-time `O(1)` lookup returning the lowercase ASCII string written to the `data-variant` attribute on the callout root (`"info"`, `"warning"`, `"tip"`, or `"danger"`). Tests and custom styling selectors can match on this string directly instead of branching on numeric enum values. Out-of-range values (including `CalloutVariant::Count`) return `"info"`.

## Callout

Plain variadic function template (call directly without `component`) that builds and returns the callout `Node*`.

- **Outer container**: `<div role="note" data-slot="callout" data-variant="info"|"warning"|"tip"|"danger">` styled with `callout_classes(p.variant)` merged with `p.classes`. Because the `2px` accent uses logical `border-s-2`, it paints on the left in LTR layouts and mirrors automatically to the right under `dir="rtl"`.
- **Icon**: `<svg data-slot="callout-icon">` sized to `20x20 px` (`size-5 shrink-0 mt-0.5`). Default glyphs (`p.icon == icons::None`) paint two-tone (`text-card` inner marks over the variant's `fill-*` shape); explicit `p.icon` overrides paint stroke-only in the variant's foreground hue (switching automatically for `dark:` mode, with `Danger` following the theme's `--destructive` token).
- **Text column**: `<div class="min-w-0 flex-1">` containing an optional `<p data-slot="callout-title" class="mb-1 font-semibold leading-5 text-card-foreground">` (only when `p.title` is non-empty) followed by `<div data-slot="callout-content" class="leading-5 text-muted-foreground">` wrapping `children...`. Title ink tracks `--card-foreground` rather than `--foreground`.
