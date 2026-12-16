One-time passcode and short verification-code input built from a single invisible `<input type="text" autocomplete="one-time-code">` overlaid on visual character tiles (`OTPInputSlot`), optionally clustered with `OTPInputGroup` and divided by `OTPInputSeparator`.

All native text editing, pasting, selection, autofill, and keyboard navigation run on the single underlying `<input>` (which sets `inputmode="numeric"` when `pattern` is `OTPInputPattern::Digits`), while the visual slots stay `aria-hidden="true"` and mirror one grapheme cluster each. Clicking a slot focuses the hidden input and selects that slot's grapheme (or places the caret at the end if empty); while focused, the active slot (or selected range) inverts to `bg-foreground text-background ring-2 ring-ring` (`data-active="true"`), and an active empty slot displays a blinking 2x16 px fake caret. Call `OTPInput`, `OTPInputGroup`, `OTPInputSlot`, and `OTPInputSeparator` directly without `component`. The examples below use `use_state`, `String`, `Str`, and `u32`.

## OTPInputPattern

Character filter applied to typed, pasted, and initial characters in `OTPInputProps::pattern`:

- `OTPInputPattern::Any`: accepts any grapheme cluster up to `max_length` (default).
- `OTPInputPattern::Digits`: accepts ASCII digits `'0'`-`'9'` only and sets `inputmode="numeric"` on the hidden `<input>`.
- `OTPInputPattern::DigitsAndChars`: accepts ASCII digits `'0'`-`'9'` and ASCII letters `'a'`-`'z'` / `'A'`-`'Z'`.

## type_OTPInputPattern.inc

Selects `OTPInputPattern::Digits` for numeric verification codes so non-digit keystrokes and pasted separators (such as hyphens or spaces) are stripped automatically and numeric virtual keyboards are requested via `inputmode="numeric"`.

## OTPInputProps

Configuration for `OTPInput`:

- `classes`: utility classes merged last onto the hidden `<input>` after `kOTPInputInput`.
- `container_classes`: utility classes merged last onto the outer container after `kOTPInputContainer` (`flex items-center gap-2 has-disabled:opacity-50`).
- `id`: element ID attached to the hidden `<input>` so `<label htmlFor>` can name and focus the code field.
- `name`: form field name submitted with the hidden `<input>`.
- `value`: `overlay::Controlled<Str>` (unset by default); assign a string to control the code from parent state (copied into arena memory via `own()` before mount), or leave unset for uncontrolled state.
- `default_value`: initial code string when uncontrolled (filtered by `pattern` and capped at `max_length`).
- `disabled`: disables the hidden `<input>` and dims the container (`has-disabled:opacity-50`; `false` by default).
- `invalid`: sets `aria-invalid="true"` on the hidden `<input>` as well as on every descendant `OTPInputSlot`, switching each slot's bottom rule to `border-destructive` (`false` by default).
- `required`: sets the HTML `required` attribute on the hidden `<input>` (`false` by default).
- `max_length`: maximum number of grapheme clusters accepted (`6` by default).
- `pattern`: `OTPInputPattern` character filter (`OTPInputPattern::Any` by default).
- `on_value_change`: callback receiving the filtered `Str` value on each edit. The view is borrowed for the duration of the call; copy it into a `String` (`[s](Str v) { s.set(String(v)); }`) if you keep it.

## type_OTPInputProps.inc alt="Six-digit verification code split 3-3 by a dash separator: slots 0-2 show 4, 8, 2, focused slot 3 is inverted with a center caret, and slots 4-5 are empty" width=340 focus="#verify-code"

Builds a controlled 6-digit `OTPInput` (`OTPInputPattern::Digits`) prefilled with `"482"` and split into two `OTPInputGroup` clusters by `OTPInputSeparator`. Focusing `#verify-code` highlights the next empty tile (index 3) with inverted contrast and the blinking caret.

## OTPInputSlotProps

Configuration for `OTPInputSlot`:

- `index`: 0-based grapheme cluster index into the enclosing `OTPInput`'s value (`0` by default).
- `invalid`: sets `aria-invalid="true"` on this individual slot in addition to `OTPInputProps::invalid`, highlighting its bottom border with `border-destructive` (`false` by default).
- `classes`: utility classes merged after `kOTPInputSlot` (`h-9 w-9`, ruled `border-b-2 border-muted-foreground bg-muted`).

## type_OTPInputSlotProps.inc alt="Four-digit OTP input showing ruled tiles 7, 3, 1 with muted bottom borders and tile 9 highlighted with a red invalid bottom border" width=260

Uses `OTPInputSlot` with `OTPInputSlotProps` to mark only the fourth slot (`index = 3`) with `invalid = true`, highlighting that single tile's bottom border in `border-destructive` while leaving the earlier digits neutral.

## OTPInputPartProps

Props shared by `OTPInputGroup` and `OTPInputSeparator`. Its single `classes` field (default empty) appends utility classes after the part's built-in flex or separator classes so yours win on conflict. Pass `{}` for defaults or `{.classes = "..."}` to override spacing or color.

## OTPInput

Direct-call component (`LibraryComponent`) that owns `value` into UI memory before mounting the internal root component. Renders the outer container `<div>`, the overlaid `opacity-0` `<input type="text" autocomplete="one-time-code" data-slot="otp-input">`, and its child slots inside an `OTPInputContext` that normalizes collapsed selections to cover one grapheme cluster at a time.

## OTPInputGroup

Plain builder emitting `<div data-slot="otp-input-group">` styled with `kOTPInputGroup` (`flex items-center gap-0.5`), taking `OTPInputPartProps` and child `OTPInputSlot` nodes. Tightly clusters related tiles 2 px apart so groups separated by `OTPInput`'s 8 px `gap-2` or an `OTPInputSeparator` read clearly as chunks.

## OTPInputGroup.inc alt="Six-character alphanumeric recovery code K7M 2Q9 grouped into two tight three-tile OTPInputGroup clusters separated by a wider gap" width=300

Clusters a 6-character `OTPInputPattern::DigitsAndChars` recovery code (`"K7M2Q9"`) into two three-tile `OTPInputGroup` sections, relying on `OTPInput`'s container `gap-2` to create visual separation between the two halves without a dash separator.

## OTPInputSlot

Direct-call component (`LibraryComponent`) taking `OTPInputSlotProps`. Reads grapheme `p.index` and selection state from `OTPInputContext`, renders `data-slot="otp-input-slot"` (`aria-hidden="true"`, `data-active="true"|"false"`), displays the blinking fake caret when active and empty, and focuses/selects that grapheme on left pointer down.

## OTPInputSeparator

Plain builder emitting `<div role="separator" data-slot="otp-input-separator">` containing `icons::Minus` with optional `OTPInputPartProps` (defaulting to `{}`). Place it between two `OTPInputGroup` chunks inside `OTPInput` to visually split longer verification codes.

## OTPInputSeparator.inc alt="Six-digit verification code 318-492 arranged in two three-digit groups divided by a centered horizontal minus separator" width=340

Places `OTPInputSeparator` between two three-tile `OTPInputGroup` halves inside a 6-digit `OTPInput` (`"318492"`), rendering a centered `icons::Minus` divider with `role="separator"` between the first and second halves.
