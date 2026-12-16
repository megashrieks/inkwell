# Theme

Use semantic classes when a color expresses intent. For example, `bg-primary text-primary-foreground`
keeps an action readable on both the light neutral canvas (#FAFAFA) and the dark canvas (#09090B).
Use `bg-card text-card-foreground` for a resting surface, `bg-popover text-popover-foreground` for
one that floats, and `bg-code` (`--code`, #F4F4F5 light, #27272A dark) for code panels, the surface
every syntax ink reaches 4.5:1 on. Use `text-destructive` for error text and
`bg-destructive-fill text-destructive-foreground` for a filled destructive control. The fill is its
own color (#D51212 light, #F87171 dark), and `--destructive-foreground` is the label for the fill
only: in dark mode #09090B is 7.19:1 on the fill, whereas white is 2.77:1. Do not write `text-white`
on the fill; pair it with `text-destructive-foreground` so every theme stays above 4.5:1.

The named utility ramps share eleven lightness steps (97, 93, 86, 78, 69, 60, 52, 44, 36, 28 and
21 percent). Chroma peaks at step 500 and recedes toward both ends. The same named color means the
same thing in both modes; semantic roles, not individual ramp entries, switch with the mode.

At the default root size, the corner scale from `rounded-xs` to `rounded-4xl` is 2, 4, 7, 9,
13, 19, 27 and 37 px. The 2 px corner stays fixed; the rest scale with `--radius` (9 px initially).
Controls and standard overlays use sharp corners (`rounded-none`) by default; specialized surfaces
such as message bubbles or chart tooltips opt into rounded radii. Use one shadow for elevation: `shadow-sm`
lifts an edge, `shadow-md` separates a floating control, and `shadow-lg` separates a larger panel.
In dark mode the surface fill and divider also convey depth.

Use `font-sans` for controls, `font-serif` for reading, and `font-mono` for aligned figures or code.
Their theme stacks are `system-ui, sans-serif`, `ui-serif, serif`, and `ui-monospace, monospace`.
All three use the existing native family resolver and local script fallback in both modes. No font
download, face bundle, or per-element stack is needed.

Decision [#163, option c](https://github.com/megashrieks/inkwell/issues/163) keeps the inherited
4 px spacing unit and type sizes (for example, 12, 14, 16, 20 and 24 px). Neither a 4 px grid
nor a generic size ladder is distinctive. The [#165 audit](https://github.com/megashrieks/inkwell/issues/165)
changed only two default line heights: 28 to 26 px for 18 px text and 36 to 38 px for 30 px text.
From `text-base` through `text-3xl`, the default line is now 8 px taller than the type in both themes.
Use an explicit leading utility for tighter or looser lines.

## Themes

The zinc-and-blue colors above are Inkwell's, the default of the 206 named themes in `themes()`
([ui/theme.h](api/ui/theme.md)). The warm paper-and-leaf palette is preserved as the named theme
`"paper-leaf"` (`"Paper & Leaf"`). A theme has a light row, a dark row or both, each with 37 colors,
one per token from `background` to `code`: Inkwell's light row paints `bg-background` #FAFAFA and
`bg-primary` #2563EB, where Paper & Leaf paints #F4F1E9 and #176557. Pick one for the whole window,
including menus, dialogs, other portals and the window chrome, either on the host `Runtime` or inside
a component (such as `PickTheme` below) that reads `use_theme` ([ui/runtime.h](api/ui/runtime.md)) and
updates it from a [`Button`](api/ui/components/button.md) click handler:

```cpp
void pick_on_host(Runtime& rt) {
  rt.theme.set_row(*theme_find("paper-leaf"));  // before or after the first frame
}
Node* PickTheme() {
  Theme* theme = use_theme();  // in a component, from a handler, not during a render
  return Button({.on_click = [theme] { theme->set_row(*theme_find("graphite-lime")); }}, "Graphite Lime");
}
```

- The ready-made [`ThemePicker`](api/ui/components/theme_picker.md) component (`ui/components/theme_picker.h`)
  searches all 206 themes under `Light and dark (43)`, `Dark only (105)` and `Light only (58)`, previews
  the highlighted theme on arrow keys, commits on Enter or click, restores the committed theme on Escape
  or unmount, and switches between Light, Dark and System mode (disabling the mode control beside a hint
  under a one-mode theme).
- The mode picks the row: in Dark mode Inkwell paints its dark row (`bg-background` #09090B).
- A theme with one mode keeps it in every mode. Graphite Lime is dark only: `dark()` is true in
  Light mode too, while `mode()` stays Light, so picking Paper & Leaf next shows Paper & Leaf light.
  Chalk Teal is light only: in Dark mode the window stays light, and a subtree with the class
  `dark`, such as a code sample, reads Inkwell's dark row.
- A list of themes shows each one in the row the mode gives it: `theme->dark(row)`. Under Graphite
  Lime in Light mode, `dark()` is true and `dark(*theme_find("blue"))` is false, so Blue's swatch
  shows its light background #FAFAFA. In System mode the `use_theme` readers render again when the
  system turns dark or light, even when the window stays as it was, as under Graphite Lime.
- A declaration wins over the rows: under Blue, a button inside `div("[--primary:#b91c1c]", ...)`
  paints #B91C1C, and the brand colors below apply over any theme.
- A switch restyles every element in one frame, without layout or transitions: a button with
  `transition-colors` changes at once. Going back and forth between 2 themes already shown finds
  every style in the cache and allocates nothing.
- Keep the choice as 2 words: the id (`rt.theme.row().id`, for example "blue") and the mode
  (`theme_mode_name(rt.theme.mode())`, for example "dark"). On load, `theme_find` returns null for
  an unknown id and `theme_mode_parse` returns false for an unknown word, so a value saved by
  another version keeps the default.
- Previews, one `set_row` per arrow key in a picker, intern each theme's styles until the style
  sweeps free them. Sweeps run as the held style memory grows (`Footprint::style_held` against
  `style_sweep_at`, [ui/footprint.h](api/ui/footprint.md)). After a walk through all 206 themes and
  back to Blue, 3 sweeps leave the styles a window that only ever showed Blue holds.
- `set_row` takes a row of `themes()` itself: a copy, such as `ThemeRow copy = *theme_find("blue")`,
  panics.

## Brand color

The action color is the `--primary` token: `bg-primary` buttons and checked controls use it,
with `--primary-foreground` for text on it and `--ring` for focus rings (`--sidebar-primary` and
`--sidebar-ring` in a sidebar). Links and other text in the brand hue use `--primary-text`
(`text-primary-text`), a shade that stays at least 4.5:1 on every theme surface where the fill may
not: in Inkwell dark, `--primary` (#2563EB) is 3.85:1 on #09090B while `--primary-text` (#60A5FA)
is 7.83:1 (and under Paper & Leaf dark's #2A4039 popover, the violet-400 fill below is 3.82:1
whereas violet-300 is 5.35:1). `--accent` is
not the brand color: it is the quiet hover and selection surface behind `bg-accent`. Override the
tokens on the root with `Theme::set_root_classes` so menus, dialogs and other portals and the window
chrome follow too, and give the dark mode its own values with the `dark:` variant:

```cpp body
Theme* theme = use_theme();  // in a component; a host calls rt.theme.set_root_classes(...)
return Button({.on_click = [theme] {
  theme->set_root_classes("[--primary:var(--color-violet-600)] [--primary-foreground:#fff] "
                          "[--primary-text:var(--color-violet-600)] [--ring:var(--color-violet-400)] "
                          "dark:[--primary:var(--color-violet-400)] "
                          "dark:[--primary-foreground:var(--color-violet-950)] "
                          "dark:[--primary-text:var(--color-violet-300)]");
}}, "Violet");
```

Call it from a handler, an effect or the host before the first frame, not during a render. Each call
replaces the previous classes, and an empty string removes them, leaving the theme's rows (Inkwell's
until `set_row` picks another). A subtree can use the same classes on its own element
(`div("[--primary:#7c3aed] ...")`) when only that part changes. Custom properties set per element
take the `--` prefix: `->var("--primary", "#7c3aed")`. Debug builds log a `var()` name without it.

## Animation classes

Transitions ease a property from its old value when the classes change (`transition-colors
duration-200`). Enter and exit animations play when an element appears or its state flips, for example
`data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95
data-[state=closed]:animate-out data-[state=closed]:fade-out-0 duration-150`. Users who ask for
reduced motion get the end state without the motion.

<!-- Animation classes: generated from src/ui/classes.cpp and src/ui/theme.cpp by tests/test_consumer_reference.py --update-reviewed. Do not edit by hand. -->
| Family | Classes | Meaning |
|---|---|---|
| Transition: animate style changes | `transition`, `transition-all`, `transition-colors`, `transition-opacity`, `transition-shadow`, `transition-transform`, `transition-none`, `transition-[opacity,scale]` | Which properties ease to their new value; 150 ms and cubic-bezier(0.4, 0, 0.2, 1) unless `duration-*` or `ease-*` is set. |
| Duration | `duration-<ms>`, `duration-[0.3s]`, `duration-(--name)`, `duration-initial` | Bare numbers are milliseconds (`duration-200`). Also sets the enter and exit length. |
| Delay | `delay-<ms>`, `delay-[0.1s]`, `delay-(--name)` | Waits before the transition or animation. |
| Easing | `ease-linear`, `ease-in`, `ease-out`, `ease-in-out`, `ease-initial`, `ease-[cubic-bezier(0.2,0,0,1)]` | The timing curve of transitions and of the enter and exit presets. |
| Animation | `animate-none`, `animate-spin`, `animate-ping`, `animate-pulse`, `animate-bounce`, `animate-in`, `animate-out`, `animate-accordion-down`, `animate-accordion-up`, `animate-collapsible-down`, `animate-collapsible-up`, `animate-caret-blink`, `animate-shimmer`, `animate-[spin_2s_linear_infinite]` | `animate-in` and `animate-out` play an enter or exit built from the parameters below; the others are complete keyframe animations. |
| Enter and exit parameters | `fade-in`, `fade-out`, `zoom-in`, `zoom-out`, `spin-in`, `spin-out` | Starting (enter) or ending (exit) opacity, scale or rotation: `fade-in-0`, `zoom-in-95` (95 percent), `spin-in-6` (degrees). Bare `fade-in` starts at 0. |
| Enter and exit offsets | `slide-in-from-top`, `slide-in-from-bottom`, `slide-in-from-left`, `slide-in-from-right`, `slide-in-from-start`, `slide-in-from-end`, `slide-out-to-top`, `slide-out-to-bottom`, `slide-out-to-left`, `slide-out-to-right`, `slide-out-to-start`, `slide-out-to-end` | Translate from or to a side: bare is 100 percent; `-2` spacing steps, `-1/2`, `-full` or `-[10px]`. |
| Animation timing | `animation-duration-<ms>`, `repeat-<n>`, `repeat-infinite`, `direction-normal`, `direction-reverse`, `direction-alternate`, `direction-alternate-reverse`, `fill-mode-none`, `fill-mode-forwards`, `fill-mode-backwards`, `fill-mode-both` | Length, iteration count, direction and fill of the current animation. |
<!-- End of the generated animation classes. -->
