Input-method composition hooks, caret blinking options, and programmatic text-field inspection and scrolling for `Input` and `TextArea` controls in `namespace iw::ui`. Public signatures share `u8`, `u32`, `u64`, `f32`, and `f64` (`base/core.h`); `Str` and `String` (`base/str.h`); `Array` and `Slice` (`base/array.h`); `Fn` (`base/fn.h`); `V2` and `Rect` (`base/math.h`); `platform::ImeSegment` (`platform/platform.h`); `Element` (`ui/dom.h`); `Ref` and `Site` (`ui/tree.h`); and the document's `TextInput` module handle. The custom IME editor example also uses `Node`, `use_state_with`, `use_ref`, `div`, and `txt` (`ui/tree.h`) together with `Event` (`ui/events.h`).

Each `Input` and `TextArea` control owns an internal text field backed by `ui/text_edit.h` (UTF-8 value, grapheme-snapped selection, bounded undo/redo history) and `text/text_block.h` (per-paragraph shaping). Custom focusable elements such as grid cell editors or standalone editors opt into the same input-method pipeline via `use_ime`.

## Composition

Owned snapshot of an input-method composition in progress: `bool active = false` (whether composition is underway), `u32 at = 0` (UTF-8 byte offset in the value where preedit displays), `u32 replaced = 0` (value bytes visually replaced until commit), `String text` (preedit UTF-8 bytes, possibly empty while active), `u32 caret = 0` (IME caret byte offset inside `text`), and `Array<platform::ImeSegment> clauses` (clause underline ranges and styles in byte offsets into `text`).

## type_Composition.inc

Reads `value.active` from a `const Composition& value` struct to test whether an input-method preedit is currently displayed inline before painting preedit underlines or deferring normal caret drawing.

## Preedit

Non-owning preedit view passed to `ImeOptions::on_composition_change` for the duration of the callback only: `Str text` (full UTF-8 preedit, empty when the preedit disappears before commit or cancel), `u32 caret = 0` (byte offset into `text`), and `Slice<const platform::ImeSegment> clauses` (ordered clause styles in byte offsets into `text`). Copy into a `Composition` with `composition_update` to retain across renders.

## type_Preedit.inc

Copies a borrowed `const Preedit& p` into an owned `Composition* shown` via `composition_update(shown, p)` and updates `shown->active = p.text.len() != 0` so the component can render the preedit after the callback returns.

## ImeOptions

Per-render configuration for `use_ime`, refreshed on every render and read synchronously during platform composition events: `bool disabled = false` (turns input methods off and cancels any active composition); `Fn<Rect()> caret_rect` (element-local logical pixels from border-box top-left before the element's own scroll, pulled after layout while focused; null or zero-height falls back to the element's left edge); `on_composition_start`; `on_composition_change` (fires with empty `Preedit` just before commit or cancel unless already empty); `on_composition_commit` (receives non-empty committed text and consumes matching `Text` events; when null, committed text arrives through `on_text`); and `on_composition_cancel`.

## Ime

Trivially copyable `8`-byte handle returned by `use_ime` (safe to capture in event callbacks) wrapping a non-owning generational `Ref` slot handle (`state`) tied to the calling component's mounted lifetime. `composing()` returns `true` between `on_composition_start` and the subsequent commit or cancel; `commit()` ends an active composition immediately with its current preedit (or cancels if the preedit is empty); `cancel()` ends an active composition immediately without committing. Calling `commit()` or `cancel()` when unmounted, inactive, or not the current IME owner is a safe no-op.

## use_ime

Hook binding platform input methods to a custom focusable element (not `Tag::Input` or `Tag::TextArea`, which compose natively) whose node binds `el` via `->ref(el)` and can receive focus (`->tab_index(0)`). Registers the seam via a layout effect on the document's `TextInput` (a no-op if none is attached) and unlinks automatically on unmount. While focused and not `disabled`, candidate windows track `caret_rect`, and composition ends automatically on blur (after `Blur`/`FocusOut`), pointer presses (exempting only prevented presses targeting inside the bound element, so the element can end composition itself), `disabled = true`, or element removal.

## use_ime.inc alt="A custom focusable cell editor box with a thin border showing the text Quarterly notes and a muted Quarterly notes saved-value readout underneath" width=280

Mounts a custom cell editor with `use_ime` bound to a focusable `div` via `->ref(view)` and `->tab_index(0)`. `on_composition_change` copies each `Preedit` into state with `composition_update`, `caret_rect` reports the right edge of the underlined preedit text node, `on_text` appends non-IME input, and `on_blur` calls `ime.commit()` before recording `saved` so an active preedit is included.

## composition_update

Copies a borrowed `const Preedit& p` into an owned `Composition* c`: replaces `c->text` with `p.text`, clamps `c->caret` to `min(p.caret, p.text.len())`, and copies `p.clauses` into `c->clauses`, reusing existing buffer capacities while leaving `c->active`, `c->at`, and `c->replaced` untouched.

## InputType

Scoped `u8` enum classifying `Tag::Input` controls from their `type` attribute: `Text` (default and fallback for unrecognized types), `Password` (masked with one bullet per grapheme cluster, copy/cut blocked, IME disabled), `Email`, `Number` (accepts digits, signs, exponents, and separators; Up/Down step), `Search` (Escape clears), `Tel`, and `Url`.

## type_InputType.inc

Defines `constexpr auto example = InputType::Text`, the default `InputType` selected for single-line `Tag::Input` controls that omit a `type` attribute or specify an unrecognized HTML input type string.

## TextInputOptions

Document-wide caret and undo settings for `TextInput`: `f64 caret_blink_ms = 0` (half-period in milliseconds; `0` uses platform defaults of `530` ms on Windows, `500` ms on macOS, and `600` ms on Linux; `< 0` disables blinking); `f64 caret_blink_stop_ms = 0` (idle timeout after which the caret stays steadily shown; `0` uses `5000` ms on Windows and `10000` ms on macOS/Linux); `f32 caret_width = 1` (logical pixels, falling back to `1` if `<= 0` and snapped to at least `1` device pixel); `u32 undo_records = 1000` (per-field `TextEdit::max_records`); and optional `caret_opacity` / `caret_next` callbacks (taking nanoseconds since blink phase start; `caret_next` returning `0` stops scheduling further wakes).

## type_TextInputOptions.inc

Reads `value.caret_blink_ms` from a `const TextInputOptions& value` struct to inspect the configured half-blink interval in milliseconds (`0` selects the platform default, while negative values disable caret blinking entirely).

## text_field_select

Sets the selection of `Input` or `TextArea` element `el` to UTF-8 value byte offsets `[anchor, focus]`, clamping both to `value.len()` and snapping backward to grapheme cluster boundaries (`text/boundaries.h`), then running selection-change hooks and scheduling damage/reveal. Returns `false` for `input[type=file]`, non-text controls, or when a selection callback destroys the field, its element, or the runtime (in which case `el` and `ti` may no longer be valid).

## text_field_select.inc

Calls `text_field_select(ti, el, 1, 1)` to place a collapsed caret at byte offset `1` (clamped and cluster-snapped) on text control `el`, returning `true` when the field remained live after callbacks.

## text_field_insert

Replaces `el`'s current selection with `text` as a paste (`EditKind::Paste`: strips line breaks in single-line inputs, normalizes CR LF and CR to LF in text areas, enforces UTF-16 `maxlength`, applies input-type and custom filters) and dispatches `EventType::Input`. Returns `false` when `el` is not an editable text control (`readonly`, disabled or inside a disabled ancestor, `input[type=file]`), when an IME composition is active on `el`, when a custom `filter_insert` callback returns an empty string (unconditionally, even on a non-collapsed selection), or when built-in filtering leaves nothing to insert on a collapsed selection.

## text_field_insert.inc

Calls `text_field_insert(ti, el, "Notes")` to replace the current selection in text control `el` with `"Notes"` using paste filtering and `Input` event dispatch, returning `false` if the control rejects input.

## text_field_caret_rect

Returns the caret rectangle of text control `el` in window logical pixels (`{x0, y0, x0 + caret_width, y1}`, using `options.caret_width` or `1` px when non-positive). Returns an empty `Rect{}` if `el` is not a text control or has no built text layout yet.

## text_field_caret_rect.inc

Calls `text_field_caret_rect(ti, el)` to query the caret's window logical-pixel bounding box for candidate-window placement, floating overlay alignment, or accessibility bounds reporting, receiving an empty `Rect{}` before layout is built.

## text_field_caret_visible

Returns `true` when `el` is a text control that currently has focus inside an active window, either has a collapsed selection (outside composition) or is composing with at most one clause (multi-clause conversions highlight the target clause instead), and whose blink opacity at the current runtime clock is greater than `0`.

## text_field_caret_visible.inc

Calls `text_field_caret_visible(ti, el)` to check whether text control `el`'s caret is presently focused, unhidden by a non-collapsed selection or multi-clause conversion, and in its visible blink phase.

## TextFieldState

Read-only accessibility and inspection snapshot returned by `text_field_state`: borrowed `Str value` (UTF-8 field text), normalized `u32 selection_start` and `selection_end`, `bool backward` (`true` when `focus < anchor`), `bool composing`, `u32 composition_at`, borrowed `Str composition` (preedit text), and window logical-pixel `Rect caret`. Borrowed `Str` views stay valid until the field mutates or is released.

## type_TextFieldState.inc

Reads `value.value` from a `const TextFieldState& value` snapshot to inspect the control's current UTF-8 text view directly without copying the underlying buffer (valid until the next field mutation or release).

## text_field_state

Synchronizes and returns a `TextFieldState` snapshot for `Input` or `TextArea` element `el` (value, selection bounds and orientation, composition status and preedit slice, and window logical-pixel caret rectangle). Returns a default-initialized empty `TextFieldState` when `el` is not a text control.

## text_field_state.inc

Calls `text_field_state(ti, el)` to retrieve the control's current value, normalized selection offsets, composition status and preedit view, and window-space caret rectangle in a single read-only snapshot (default-zeroed for non-controls).

## text_field_range_rects

Clears `out` and fills it with window logical-pixel `Rect` highlights covering value byte range `[from, to)` of text control `el` (one rectangle per visual line, clipped to the control's visible view). Clamps and orders `from` and `to`; leaves `out` empty if `el` is not a text control or has no built layout. When the mapped display range is empty, emits a single zero-width caret-line rectangle if it falls inside the visible view.

## text_field_offset_at

Hit-tests window logical-pixel point `pos` against text control `el` and returns the nearest UTF-8 value byte offset. Returns `0` when `el` is not a text control, has no built layout, or is currently showing its placeholder. For single-line inputs, only `pos.x` affects the hit offset.

## text_field_line

Writes the UTF-8 value byte bounds `[*start, *end]` of the visual line containing `offset` (clamped to `value.len()`; `start` and `end` must be non-null, initialized to `0`). Returns `[0, value.len()]` for single-line inputs; for multi-line text areas, returns the wrapped visual line's range once built, or paragraph boundaries if layout is unbuilt or the placeholder is showing.

## line_bounds.inc

Combines `text_field_offset_at`, `text_field_line`, and `text_field_range_rects` to map a window logical-pixel point `window_point` to its nearest byte offset, find that visual line's `[begin, end]` value offsets, and populate `boxes` with its clipped window-space highlight rectangles.

## TextReveal

Scoped `u8` enum returned by `text_field_reveal`: `Shown` (scrolled the field and its enclosing scroll containers as requested), `NoLayout` (`el` is not a text control or has no built layout yet; nothing scrolled), and `Cancelled` (a dispatched `Scroll` handler removed the field, its element, or the runtime, so scrolling stopped early).

## text_field_reveal

Scrolls text control `el` and its enclosing scroll containers so value byte range `[from, to)` (clamped and ordered) becomes visible: aligns the range's start with the top/leading edge when `align_to_top` is `true`, or its end with the bottom/trailing edge when `false`. Returns `TextReveal::NoLayout` if `el` is not a text control or lacks a built layout, `TextReveal::Cancelled` if a `Scroll` event handler removes the field or runtime mid-scroll, or `TextReveal::Shown` on completion.

## text_field_visible

Writes the enclosing UTF-8 value byte interval `[*from, *to]` currently visible inside text control `el` after clipping against the control's view, ancestor scroll containers, and the document viewport (`from` and `to` must be non-null; initialized to `0`). Returns `[0, value.len()]` when layout is unbuilt, and `[0, 0]` when empty or clipped out of view; wrapped or clipped multi-line views may contain non-visible gaps inside `[*from, *to]`.

## reveal.inc

Checks whether match range `[match, end]` already lies inside `[first, last]` from `text_field_visible(input, field, &first, &last)`, returning `TextReveal::Shown` immediately if visible or calling `text_field_reveal(input, field, match, end, true)` to align the match to the top/leading edge.
