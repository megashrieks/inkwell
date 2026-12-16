Incremental frame pipeline, input routing, theme controller, and per-frame instrumentation for a single Inkwell UI instance.

`Runtime` owns the `Document`, component tree (`Ui`), glyph atlas (`text::GlyphAtlas`), frame draw list (`gpu::DrawList`), and `TextInput` controller, wiring rendering, style resolution, container queries, layout, overlays, animations, images, paint damage, GPU submission, hover updates, and accessibility into one single-threaded (UI thread) pipeline. When nothing is dirty, no timers are due, and no on-screen animations or caret blinks are active, `pending()` is `false` and `wake_at()` is `0`, so idle applications consume no CPU.

- **Pipeline lifecycle (`Runtime`, `RuntimeOptions`, `FrameStats`)**: construct a `Runtime`, call `resize(viewport, scale)` and `mount(...)`, pass platform input to `input(e)`, run `frame(backend)` whenever `pending()` holds or `request_frame` fires, and call `trim_idle(backend)` on timed wakes before falling back to `frame(backend)` so idle GPU layer targets release cleanly after `kTrimIdleNs` (`2` seconds) without running a frame.
- **Theme and chrome (`Theme`, `ThemeMode`, `use_theme`, `chrome_of`, `theme_mode_name`, `theme_mode_parse`)**: one `Runtime::theme` controller manages light/dark/system appearance, built-in palette rows (`ui/theme.h`), and custom root utility classes. Switching mode or palette row restyles the document in one frame while skipping CSS transitions, updates `Runtime::chrome` via `chrome_of`, and notifies `use_theme` subscribers.
- **Host integration (`ui/app_window.h`, `ui/testing.h`)**: `AppWindow` drives a `Runtime` inside a native OS window, while `Screen` in `ui/testing.h` drives one headless with a fake clock and optional CPU rasterizer.

Public signatures and examples share `u8`, `u32`, `u64`, `i32`, `f32`, `f64` (`base/core.h`), `Str`, `cstr` (`base/str.h`), `Slice` (`base/array.h`), `Fn` (`base/fn.h`), `V2`, `Rect` (`base/math.h`), `gpu::Backend`, `gpu::DrawList` (`gpu/gpu.h`), `platform::Event`, `platform::Cursor`, `platform::SystemTheme`, `platform::WindowChrome`, `platform::WindowFrame`, `platform::HitRegion` (`platform/platform.h`), `text::FontCollection` (`text/fonts.h`), `text::GlyphAtlas` (`text/glyph_atlas.h`), `Style` (`ui/style.h`), `Document`, `Element` (`ui/dom.h`), `EventResult` (`ui/events.h`), `ResolveStats`, `MediaPrefs` (`ui/cascade.h`), `LayoutStats` (`ui/layout.h`), `PaintStats` (`ui/paint.h`), `AnimStats` (`ui/anim.h`), `TextInput` (`ui/text_input.h`), `ThemeRow`, `ThemeGroup`, `themes`, `theme_find`, `theme_palette` (`ui/theme.h`), `WindowCommand` (`ui/window.h`), `DatePicker` (`ui/components/date_picker.h`), and `Ui`, `Node`, `Site`, `RenderStats`, `LibraryComponent`, `ComponentProps` (`ui/tree.h`), along with `Ui` render helpers `div`, `txt`, and `fmt`.

## RuntimeOptions

Configuration passed to `Runtime`'s constructor:

- `fonts` (`nullptr`): `text::FontCollection*` used for text and icons; `nullptr` uses the process-wide system fonts (`text::fonts_system()`).
- `atlas_size` (`1024`) and `atlas_max` (`4096`): initial and maximum square glyph atlas dimensions in texels passed to `text::atlas_init`.
- `media`: initial `MediaPrefs` (`reduced_motion` and coarse-pointer preferences). `Runtime::set_system_theme` updates `media.reduced_motion` live from the platform setting.
- `instant_animations` (`false`): snaps transitions, finite keyframe animations, and animated scroll motion directly to their end state (matching `reduced_motion`, while infinite keyframe animations continue running). Used by headless tests to reach end states without stepping time.
- `stage_times` (`false`): enables per-stage wall-clock timing in `FrameStats` (roughly 14 clock reads per frame). When `false`, only `FrameStats::total_ms` is measured and per-stage millisecond fields remain `0`.
- `now`: optional `Fn<u64()>` clock in `time_ns()` nanoseconds used by timers, animations, overlay scrollbars, caret blinking, idle trim, and unstamped input events (also installed as `ui.options.now` when set). Defaults to `time_ns()` when empty.

## type_RuntimeOptions.inc

Reads `value.fonts` from a `const RuntimeOptions&` to inspect the configured `text::FontCollection*` pointer used for text shaping and icons (`nullptr` selects the default system font collection during `Runtime` construction).

## ThemeMode

`u8` enum selecting how `Theme` chooses between light and dark appearances:

- `ThemeMode::System` (default): follows `Runtime::system_theme.dark` live as delivered by `Runtime::set_system_theme`.
- `ThemeMode::Light`: forces light appearance for themes that support both modes.
- `ThemeMode::Dark`: forces dark appearance for themes that support both modes.

Single-mode themes (`ThemeGroup::DarkOnly` or `ThemeGroup::LightOnly`) keep their sole supported appearance regardless of `ThemeMode`, while preserving `mode()` so switching later to a dual-mode theme honors the user's selected mode.

## type_ThemeMode.inc

Calls `self.set_mode(ThemeMode::System)` on a `Theme&` controller to opt into managed root classes and follow the operating system's light or dark appearance preference live across system theme changes.

## theme_mode_name

Returns the lowercase canonical settings string for `mode`: `"system"` for `ThemeMode::System`, `"light"` for `ThemeMode::Light`, and `"dark"` for `ThemeMode::Dark`. Suitable for persisting user preferences alongside `Theme::row().id`.

## theme_mode_name.inc

Calls `theme_mode_name(theme.mode())` on a `const Theme&` to obtain the canonical lowercase settings word (`"system"`, `"light"`, or `"dark"`) suitable for saving to a user configuration file or status label.

## theme_mode_parse

Parses an exact lowercase settings word (`"system"`, `"light"`, or `"dark"`) into `*mode` and returns `true`. Any other text (including mixed case such as `"Dark"` or unrelated words such as `"blue"`) returns `false` and leaves `*mode` unchanged.

## theme_mode_parse.inc

Parses a saved settings string with `theme_mode_parse(saved, &mode)` and calls `theme.set_mode(mode)` only on success, leaving the current theme mode untouched when the string is unrecognized or incorrectly cased.

## Theme

Non-copyable per-runtime theme controller exposed as `Runtime::theme` and observed from components via `use_theme()`. Controls the active `ThemeMode`, the active built-in `ThemeRow` (`ui/theme.h`, defaulting to `themes()[0]`, Inkwell), and optional extra root utility classes.

Calling `set_mode`, `set_row`, `set_root_classes`, or subscribing with `use_theme` opts the runtime into managing the root element's classes (automatically adding or removing the `"dark"` token while preserving caller-provided root classes). Mode and palette changes call `anim_skip_transitions` so every color switches atomically in one frame without starting transitions.

## type_Theme.inc

Calls `theme.set_mode(ThemeMode::Dark)` on a `Theme&` controller to switch the runtime into explicit dark mode, adding the managed `"dark"` class on the root element and notifying `use_theme` subscribers.

## Theme::mode

Returns the currently configured `ThemeMode` (`System`, `Light`, or `Dark`, initially `ThemeMode::System`). Reflects the user's chosen mode even when a single-mode theme row overrides the effective appearance returned by `dark()`.

## Theme_mode.inc

Calls `self.mode()` on a `const Theme&` controller to inspect the configured `ThemeMode` preference (`System`, `Light`, or `Dark`) independently of the effective appearance forced by single-mode themes.

## Theme::dark

Returns the effective dark-mode state for the active theme row (`dark(row())`): `true` when the active theme is dark-only, `false` when it is light-only, or determined by `mode()` (and `Runtime::system_theme.dark` in `ThemeMode::System`) for dual-mode themes.

## Theme_dark.inc

Calls `self.dark()` on a `const Theme&` controller to check whether the currently active theme row is effectively rendering in dark appearance or light appearance under the current mode and system preference.

## Theme::dark-1

Overload `bool dark(const ThemeRow& row) const` returning the appearance that a specific `row` would take under the current `ThemeMode` and system preference: `true` for `ThemeGroup::DarkOnly`, `false` for `ThemeGroup::LightOnly`, and the mode-resolved flag for `ThemeGroup::Both`. Useful in theme pickers so each theme's swatches reflect its own effective mode even when the currently active theme is single-mode (such as dark-only Graphite Lime).

## Theme_dark2.inc

Selects the palette index (`row.dark` vs `row.light`) for a candidate `ThemeRow` using `self.dark(row)` and reads its background color from `theme_palette(...)`, ensuring dual-mode swatches such as Blue show light colors in Light mode even while dark-only Graphite Lime is active.

## Theme::set_mode

Sets the active `ThemeMode`, opts the runtime into managed root classes, reapplies root classes immediately if mounted (skipping color transitions), notifies `use_theme` watchers when `mode` changed, and requests a frame if the root restyled.

## Theme::set_root_classes

Copies `classes` as the root element's base utility classes alongside the managed `"dark"` token (precomputing `"dark " + classes` once so subsequent mode switches allocate no memory). Opts into managed root classes, applies immediately if mounted (skipping transitions), notifies `use_theme` watchers on change, and requests a frame when the root's class string changes.

## Theme_set_root_classes.inc

Calls `self.set_root_classes(...)` on a `Theme&` controller to override brand CSS custom properties (`--primary`, `--primary-foreground`, `--primary-text`, `--ring`) for both light and `dark:` modes across all components, portals, and window chrome.

## Theme::row

Returns a reference to the currently selected `const ThemeRow&` palette descriptor from `themes()` (`ui/theme.h`), defaulting to `themes()[0]` (Inkwell) until `set_row` selects another built-in theme row.

## Theme_row.inc

Reads `self.row().id` from a `const Theme&` controller to obtain the active theme's stable identifier (`"inkwell"` initially, or `"blue"` after selecting Blue) for persisting to user settings.

## Theme::set_row

Selects a built-in palette row from `themes()` (`ui/theme.h`) in `O(1)` time with zero allocations. The argument must be an element of `themes()`; passing any other `ThemeRow` address panics. Updates `Document::palette[0]` (light, falling back to `row.dark` for dark-only themes) and `Document::palette[1]` (dark, falling back to `themes()[0].dark` for light-only themes so explicit `.dark` subtrees remain readable), skips transitions, marks the root `DirtyStyle` when palette indices change, notifies `use_theme` watchers, and requests a frame.

## Theme_set_row.inc

Looks up a persisted theme identifier with `theme_find(saved_id)` and passes `*row` to `self.set_row(*row)` only when found, keeping the current theme safely when an older settings file names a removed theme id.

## use_theme

Component hook returning the owning runtime's `Theme*` and subscribing the calling component to changes in `mode`, `row`, effective `dark()`, root classes, and (while in `ThemeMode::System`) changes to `Runtime::system_theme.dark`. The first subscription opts the runtime into managed root classes and applies the theme immediately; unlinks in `O(1)` when the component unmounts or stops calling `use_theme`. Returns `nullptr` for a standalone `Ui` without a `Runtime`, and panics in debug builds if called inside `once`.

## use_theme.inc alt="A rounded card showing the active Inkwell theme name and current light or dark mode on the left with a Light or Dark status badge on the right" width=320

Calls `use_theme()` inside a component to read `theme->row().name`, `theme_mode_name(theme->mode())`, and `theme->dark()`, rendering a live theme status card that automatically updates whenever theme mode, palette row, or system appearance changes.

## chrome_of

Computes `platform::WindowChrome` from a resolved root `Style`: composites `root.background` over opaque white (`0xFFFFFF`) for `caption`, composites `root.text.color` over `caption` for `text`, composites `root.border_color[0]` over `caption` for `border`, and sets `dark` to `true` when `caption`'s sRGB relative luminance is below `0.179f`.

## chrome_of.inc

Calls `chrome_of(root)` on a resolved root `const Style&` to derive opaque caption, title text, border colors, and the dark-chrome flag suitable for configuring native window chrome.

## FrameStats

Timing, per-stage breakdown, and deterministic work counters populated in `Runtime::stats` at the end of every `Runtime::frame`:

- **Frame identity and timings**: `frame` (`Document::frame`), `at` (runtime clock timestamp in ns), `total_ms` (always measured), `timed` (`true` when `RuntimeOptions::stage_times` was enabled), and per-stage wall-clock times (`timers_ms`, `anim_ms`, `render_ms`, `style_ms`, `layout_ms`, `paint_ms`, `gpu_ms`, `effects_ms`, `access_ms`, all `0` when `timed` is `false`).
- **Stage aggregates**: `passes` (number of render/style/layout convergence iterations, capped at `8`), plus summed `RenderStats render`, `ResolveStats style`, `LayoutStats layout`, `PaintStats paint`, and end-of-frame `AnimStats anim`.
- **Deterministic work counters**: `text_sets`, `glyph_rasters`, `allocs` (UI-thread heap allocations during the frame, `0` in steady state), `glyph_lookups`, `text_shapes`, `text_lines`, `rendered` (`true` when the backend received damage), and `rebuilt` (`true` when glyph atlas growth or eviction triggered a second paint pass).

## type_FrameStats.inc

Reads `value.frame` from a `const FrameStats&` snapshot to obtain the monotonically incrementing frame counter recorded at the end of the runtime's most recent `frame()` call.

## Runtime

Non-copyable, single-threaded (UI thread) owner of the full UI frame pipeline (`doc`, `ui`, `atlas`, `dl`, `fonts`, `options`, `text_input`, `stats`, `cursor`, `visible`, `theme`, `system_theme`, `chrome`, and host callbacks `request_frame`, `on_frame_start`, `on_paint`, `on_frame_end`, `on_chrome`, `on_hit_regions`, `on_window_command`).

Destruction disables accessibility first, unmounts `ui` (running `element_destroyed` across all elements so every subsystem releases per-element state), shuts down animations, overlays, window state, text input, paint, events, images, and destroys the glyph atlas. If a live `gpu::Backend` has rendered this `Runtime`, call `detach_backend(backend)` before destroying that backend, or ensure the backend outlives `Runtime`.

## type_Runtime.inc

Calls `self.pending()` on a `Runtime&` to test whether the runtime has immediate work (dirty renders, effects, styles, layout, damage, decoded images, or due timers) requiring a `frame()` call now.

## Runtime::set_visible

Sets `Runtime::visible` to `v` and notifies components reading `use_window_visible` (`ui/window.h`) at `now()`. While `visible` is `false` (minimized, fully occluded, or display off), animations ask for no frames (`anim_wake_at()` returns `0` and `animating()` returns `false`), while their clock continues advancing so the first frame after becoming visible jumps to the current elapsed time. Timers, input, and state updates still run frames normally.

## Runtime_set_visible.inc

Calls `self.set_visible(true)` on a `Runtime&` when the host window becomes visible or unoccluded, resuming animation frame wakes (`anim_wake_at`) and notifying mounted `use_window_visible` subscribers with the current timestamp.

## Runtime::wants_visibility

Returns `true` if the host should monitor window occlusion and forward visibility changes into `set_visible`: specifically when `anim_active()` is `true` or any mounted component subscribes to `use_window_visible` (`ui/window.h`).

## Runtime_wants_visibility.inc

Calls `self.wants_visibility()` on a `const Runtime&` so a window host can enable native occlusion tracking only while animations or `use_window_visible` readers actually need visibility updates.

## Runtime::set_system_theme

Delivers the platform's current `platform::SystemTheme` (before the first frame and after each `EventKind::SystemTheme`). Updates `options.media.reduced_motion` from `t.reduced_motion` (marking the root `DirtyStyle` if changed), reapplies root classes when `theme.dark()` flips under managed theming, and notifies `use_theme` subscribers whenever `theme.dark()` changed or (`theme.mode() == ThemeMode::System` and system `dark` flipped, updating `Theme::dark(row)` for other theme rows). Changes that affect nothing schedule no frame.

## Runtime_set_system_theme.inc

Calls `self.set_system_theme(theme)` on a `Runtime&` when the platform reports an operating system light/dark appearance or reduced-motion preference change, synchronizing `ThemeMode::System`, `MediaPrefs::reduced_motion`, and `use_theme` subscribers live.

## Runtime::set_window_frame

Delivers the host window's current `platform::WindowFrame` state (maximized, fullscreen, active, inset metrics) to `ui/window.h`, rerendering components subscribed via `use_window_frame` (such as `TitleBar`) only when the frame state actually changed.

## Runtime_set_window_frame.inc

Calls `self.set_window_frame(f)` on a `Runtime&` during startup and on `EventKind::WindowState` events so custom title bars and `use_window_frame` hooks stay synchronized with the native window's current state.

## Runtime::mount

Props-taking function-pointer overload `template<typename P> void mount(Node* (*root)(const P&), const P& props)` mounting `root` with `props` onto `doc` via `ui.mount`. If the runtime already opted into managed theming, marks `theme_pending` so the root element receives managed theme classes on the next frame (or `update_chrome`).

## Runtime_mount.inc

Mounts a props-taking root component function pointer onto a `Runtime&` with an integer prop `2`, rendering formatted text via `fmt("%d", i)` and `txt(...)` when the runtime runs its first frame.

## Runtime::mount-1

Props-free function-pointer overload `void mount(Node* (*root)())` mounting `root` onto `doc` via `ui.mount` and marking `theme_pending` so managed theme classes apply on the next frame when theming is active.

## Runtime_mount2.inc

Mounts a stateless props-free root component lambda onto a `Runtime&`, returning a `"Notes"` text node via `txt` once the runtime executes its initial render, style, and layout pass.

## Runtime::mount-2

Compile-time function-pointer template overload `template<auto F> void mount(const ComponentProps<F>& props = {})` forwarding directly to `ui.mount<F>(&doc, props)` so `props` defaults automatically for props-free components (such as `Page` below) or default-constructible prop structs.

## Runtime_mount3.inc

Defines a static props-free `Page()` component returning `txt("", "Notes")` and mounts it onto a `Runtime&` with `host.mount<Page>()` using the compile-time component template overload without passing an explicit props argument.

## Runtime::mount-3

Library-component overload `template<auto F> void mount(const LibraryComponent<F>&, const ComponentProps<F>& props = {})` allowing library component objects (such as `DatePicker`) to be mounted directly as the runtime's root component with designated-initializer props.

## Runtime_mount4.inc

Mounts the built-in `DatePicker` library component directly as the root of a `Runtime&` using designated-initializer props (`{.placeholder = "Choose a due date"}`), illustrating the `LibraryComponent` mount overload.

## Runtime::resize

Sets `doc.viewport` (in logical pixels) and `doc.scale` (device pixel ratio; non-positive values clamp to `1.0f`). Viewport changes invalidate cached animation deadlines and notify viewport-width observers; scale changes invalidate layout from `doc.root` and clear the font strut-metrics cache because line boxes and glyph positions snap in device pixels. Coalesces any resulting frame/wake requests into one host notification.

## Runtime_resize.inc

Calls `self.resize(viewport, 1.f)` on a `Runtime&` to set the document's logical viewport dimensions at `1.0` device scale, updating layout and viewport-dependent styles on the next frame.

## Runtime::input

Routes a single `platform::Event` (keyboard, text, pointer, wheel, or window focus; window lifecycle events such as resize, scale, close, and expose belong to the host):

1. Stamps `ev.time = now()` if `ev.time == 0`.
2. Consumes synthetic IME commit text events already handled by `use_ime` callbacks.
3. Dispatches DOM events (`events_handle`), initiates touch scroll fling on release if moving, executes text-control default actions (`text_input_event`), and runs static text selection (`static_selection::input`).
4. Updates `Runtime::cursor` from the returned `EventResult`.

Safely handles event handlers that destroy the `Runtime` mid-dispatch (for example closing a window inside `on_click`) without touching freed state afterward.

## Runtime_input.inc

Forwards a `const platform::Event&` to `self.input(e)` on a `Runtime&`, running hit testing, DOM event dispatch, text-control editing, and static text selection while returning the resulting `EventResult`.

## Runtime::frame

Runs one incremental frame and submits damaged regions to `backend` (pass `nullptr` for headless layout/paint without GPU submission):

1. Applies pending managed theme classes, invokes `on_frame_start`, polls finished image decodes, runs due UI timers, ticks scroll motion and animations at the frame timestamp (so finished exits unmount before paint).
2. Iterates up to `8` convergence passes of component render, style cascade, layout with container-query rechecks, layout effects, overlay anchor/focus updates, text input, and static selection while absorbing re-entrant `request_frame` calls.
3. Uploads glyph atlas and image textures, paints damaged regions (automatically running a second paint pass and setting `stats.rebuilt = true` if atlas growth or eviction occurred), invokes `on_paint` if damaged, and submits the `DrawList` to `backend`.
4. Flushes effects, refreshes hover and cursor under a stationary pointer if geometry, styles, scrolling, overlays, or animations moved content, updates the accessibility tree if active, records `stats`, schedules or executes idle backend trimming after `kTrimIdleNs`, flushes `backend`, reports `on_chrome` and `on_hit_regions` changes, and calls `on_frame_end`.

Safely aborts remaining stages if any callback destroys the `Runtime` or detaches/swaps the backend mid-frame.

## Runtime_frame.inc

Calls `self.frame(backend)` on a `Runtime&` to run one full incremental pipeline pass and submit damaged draw-list quads to `backend` (or run headless when `backend` is `nullptr`).

## Runtime::trim_idle

Called by hosts on timed wakes (`wake_at()`) before deciding whether to run `frame()`. If an idle trim deadline (`trim_at`, set `kTrimIdleNs` = `2` seconds after the last rendered frame with active backend layers) has elapsed and neither `pending()` nor any content wake is due, clears `trim_at`, calls `backend->trim()` and `backend->flush()` (when `backend` is non-null), trims cached positioned glyphs, and returns `true` so the host skips running a full frame. Returns `false` when a real frame should run instead.

## Runtime_trim_idle.inc

Calls `self.trim_idle(backend)` on a `Runtime&` when a timed wake fires, releasing idle GPU layer targets and positioned glyphs without executing a full frame when `true` is returned.

## Runtime::pending

Returns `true` when the runtime has immediate work for `frame()` right now: dirty component renders, queued effects, `repaint_all`, dirty document bits (ignoring sleeping or mid-delivery accessibility bits), an unresolved root style, pending paint damage, a viewport size not yet resolved by styles, pending text-input or static-selection work, newly decoded images, or a UI timer due at or before `now()`. Running animations do not make `pending()` return `true`; they request frames via `wake_at()`.

## Runtime::wake_at

Returns the earliest upcoming timestamp (in `time_ns()` units) when the host should wake the runtime, or `0` if completely idle. Takes the minimum non-zero deadline across paint wakes (such as fading overlay scrollbars), UI timers, `anim_wake_at()`, text caret blink, static-selection drag auto-scroll, glyph atlas texture failure retry, and the idle layer trim deadline (`trim_at`).

## Runtime_wake_at.inc

Calls `self.wake_at()` on a `const Runtime&` to retrieve the next absolute nanosecond timestamp at which the host event loop should wake for timers, animations, caret blinks, or idle trimming (`0` when idle).

## Runtime::anim_wake_at

Returns the animation portion of `wake_at()` in `time_ns()` units: `0` when `!visible` or when no on-screen animation has a next change deadline, otherwise `max(deadline, stats.at + kAnimFrameNs)` (throttled to `60` Hz when not paced by vsync).

## Runtime_anim_wake_at.inc

Calls `self.anim_wake_at()` on a `const Runtime&` to read the next nanosecond deadline required by active on-screen animations (`0` when hidden or when nothing is animating).

## Runtime::animating

Returns `true` when `visible` is `true` and an active on-screen animation or transition is past its delay (`deadline != 0 && deadline <= stats.at`), meaning the next frame will visually advance animation state; returns `false` while hidden or idle.

## Runtime_animating.inc

Calls `self.animating()` on a `const Runtime&` to check whether a visible host should request continuous vsync-paced frames for transitions or keyframes actively moving on screen.

## Runtime::anim_active

Returns `true` whenever any on-screen animation in the document has an active deadline (`deadline != 0`), regardless of `Runtime::visible`. Used with `wants_visibility()` so hosts keep tracking window occlusion while animations are alive in a hidden window.

## Runtime_anim_active.inc

Calls `self.anim_active()` on a `const Runtime&` to determine whether the document has live on-screen animations regardless of whether the host window is currently visible or occluded.

## Runtime::backend_changed

Notifies the runtime that its GPU backend was lost or replaced (for example device loss or GPU takeover). Increments the backend generation, drops glyph atlas and image texture handles without calling into the lost backend, sets `repaint_all = true`, and damages the entire viewport so the next frame uploads fresh textures and redraws everything.

## Runtime_backend_changed.inc

Calls `self.backend_changed()` on a `Runtime&` after GPU device loss or backend replacement so the runtime drops stale texture handles and redraws the full viewport on the next frame.

## Runtime::detach_backend

Releases GPU textures owned by the glyph atlas and image cache on a live `backend` before that backend is destroyed, increments the backend generation, drops atlas texture handles, and sets `repaint_all = true`. Call this before destroying a live backend that rendered this runtime; for an already-lost backend, call `backend_changed()` instead.

## Runtime_detach_backend.inc

Calls `self.detach_backend(backend)` on a `Runtime&` before tearing down a live `gpu::Backend*` that has rendered frames, releasing cached glyph atlas and image GPU textures cleanly before destruction.

## Runtime::repaint

Forces the next `frame()` to repaint the entire viewport by setting `repaint_all = true` and invalidating cached paint state (for example after a native expose event).

## Runtime_repaint.inc

Calls `self.repaint()` on a `Runtime&` after a window expose event or external surface invalidation to mark the entire viewport for full redraw on the next frame.

## Runtime::now

Returns the runtime's current timestamp in nanoseconds: invokes `options.now()` when installed, otherwise calls `time_ns()`. Used consistently across timers, animations, caret blink, idle trim, visibility updates, and unstamped input events.

## Runtime_now.inc

Calls `self.now()` on a `const Runtime&` to read the runtime's active nanosecond clock, returning either the fake clock installed in `RuntimeOptions::now` or the real wall-clock `time_ns()`.
