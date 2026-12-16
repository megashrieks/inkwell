# `ui/components/otp_input.h`

One-time passcode and short verification-code input built from a single invisible `<input type="text" autocomplete="one-time-code">` overlaid on visual character tiles (`OTPInputSlot`), optionally clustered with `OTPInputGroup` and divided by `OTPInputSeparator`.

All native text editing, pasting, selection, autofill, and keyboard navigation run on the single underlying `<input>` (which sets `inputmode="numeric"` when `pattern` is `OTPInputPattern::Digits`), while the visual slots stay `aria-hidden="true"` and mirror one grapheme cluster each. Clicking a slot focuses the hidden input and selects that slot's grapheme (or places the caret at the end if empty); while focused, the active slot (or selected range) inverts to `bg-foreground text-background ring-2 ring-ring` (`data-active="true"`), and an active empty slot displays a blinking 2x16 px fake caret. Call `OTPInput`, `OTPInputGroup`, `OTPInputSlot`, and `OTPInputSeparator` directly without `component`. The examples below use `use_state`, `String`, `Str`, and `u32`.

```cpp
enum class OTPInputPattern : u8 {
  Any, Digits, DigitsAndChars
};
```

Character filter applied to typed, pasted, and initial characters in `OTPInputProps::pattern`:

- `OTPInputPattern::Any`: accepts any grapheme cluster up to `max_length` (default).
- `OTPInputPattern::Digits`: accepts ASCII digits `'0'`-`'9'` only and sets `inputmode="numeric"` on the hidden `<input>`.
- `OTPInputPattern::DigitsAndChars`: accepts ASCII digits `'0'`-`'9'` and ASCII letters `'a'`-`'z'` / `'A'`-`'Z'`.

Example (`type_OTPInputPattern.inc`):

```cpp
#include "ui/components/otp_input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = OTPInputPattern::Digits;
```

Selects `OTPInputPattern::Digits` for numeric verification codes so non-digit keystrokes and pasted separators (such as hyphens or spaces) are stripped automatically and numeric virtual keyboards are requested via `inputmode="numeric"`.

```cpp
struct OTPInputProps {
  Str classes;
  Str container_classes;
  Str id;
  Str name;
  overlay::Controlled<Str> value;
  Str default_value;
  bool disabled = false;
  bool invalid = false;
  bool required = false;
  u32 max_length = 6;
  OTPInputPattern pattern = OTPInputPattern::Any;
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  void own();  // component() calls it: copies a String value (overlay::Controlled)
};
```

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

Example (`type_OTPInputProps.inc`):

```cpp
#include "ui/components/otp_input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto code = use_state(String("482"));
  return OTPInput({.id = "verify-code",
          .value = code.get().str(),
          .max_length = 6,
          .pattern = OTPInputPattern::Digits,
          .on_value_change = [code](Str v) { code.set(String(v)); }},
      OTPInputGroup({},
          OTPInputSlot({.index = 0}),
          OTPInputSlot({.index = 1}),
          OTPInputSlot({.index = 2})),
      OTPInputSeparator(),
      OTPInputGroup({},
          OTPInputSlot({.index = 3}),
          OTPInputSlot({.index = 4}),
          OTPInputSlot({.index = 5})));
}
```

Builds a controlled 6-digit `OTPInput` (`OTPInputPattern::Digits`) prefilled with `"482"` and split into two `OTPInputGroup` clusters by `OTPInputSeparator`. Focusing `#verify-code` highlights the next empty tile (index 3) with inverted contrast and the blinking caret.

```cpp
struct OTPInputSlotProps {
  u32 index = 0;
  bool invalid = false;
  Str classes;
};
```

Configuration for `OTPInputSlot`:

- `index`: 0-based grapheme cluster index into the enclosing `OTPInput`'s value (`0` by default).
- `invalid`: sets `aria-invalid="true"` on this individual slot in addition to `OTPInputProps::invalid`, highlighting its bottom border with `border-destructive` (`false` by default).
- `classes`: utility classes merged after `kOTPInputSlot` (`h-9 w-9`, ruled `border-b-2 border-muted-foreground bg-muted`).

Example (`type_OTPInputSlotProps.inc`):

```cpp
#include "ui/components/otp_input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return OTPInput({.default_value = "7319",
          .max_length = 4,
          .pattern = OTPInputPattern::Digits},
      OTPInputGroup({},
          OTPInputSlot(OTPInputSlotProps{.index = 0}),
          OTPInputSlot(OTPInputSlotProps{.index = 1}),
          OTPInputSlot(OTPInputSlotProps{.index = 2}),
          OTPInputSlot(OTPInputSlotProps{.index = 3, .invalid = true})));
}
```

Uses `OTPInputSlot` with `OTPInputSlotProps` to mark only the fourth slot (`index = 3`) with `invalid = true`, highlighting that single tile's bottom border in `border-destructive` while leaving the earlier digits neutral.

```cpp
template<typename... C> Node* OTPInput(const OTPInputProps& p, C&&... children);
```

Direct-call component (`LibraryComponent`) that owns `value` into UI memory before mounting the internal root component. Renders the outer container `<div>`, the overlaid `opacity-0` `<input type="text" autocomplete="one-time-code" data-slot="otp-input">`, and its child slots inside an `OTPInputContext` that normalizes collapsed selections to cover one grapheme cluster at a time.

Example: `type_OTPInputProps.inc`, above.

```cpp
struct OTPInputPartProps {
  Str classes;
};
```

Props shared by `OTPInputGroup` and `OTPInputSeparator`. Its single `classes` field (default empty) appends utility classes after the part's built-in flex or separator classes so yours win on conflict. Pass `{}` for defaults or `{.classes = "..."}` to override spacing or color.

```cpp
template<typename... C> Node* OTPInputGroup(const OTPInputPartProps& p, C&&... children);
```

Plain builder emitting `<div data-slot="otp-input-group">` styled with `kOTPInputGroup` (`flex items-center gap-0.5`), taking `OTPInputPartProps` and child `OTPInputSlot` nodes. Tightly clusters related tiles 2 px apart so groups separated by `OTPInput`'s 8 px `gap-2` or an `OTPInputSeparator` read clearly as chunks.

Example (`OTPInputGroup.inc`):

```cpp
#include "ui/components/otp_input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return OTPInput({.default_value = "K7M2Q9",
          .max_length = 6,
          .pattern = OTPInputPattern::DigitsAndChars},
      OTPInputGroup({},
          OTPInputSlot({.index = 0}),
          OTPInputSlot({.index = 1}),
          OTPInputSlot({.index = 2})),
      OTPInputGroup({},
          OTPInputSlot({.index = 3}),
          OTPInputSlot({.index = 4}),
          OTPInputSlot({.index = 5})));
}
```

Clusters a 6-character `OTPInputPattern::DigitsAndChars` recovery code (`"K7M2Q9"`) into two three-tile `OTPInputGroup` sections, relying on `OTPInput`'s container `gap-2` to create visual separation between the two halves without a dash separator.

```cpp
template<typename... C> LibraryNode<detail::otp_slot> OTPInputSlot(const OTPInputSlotProps& p, C&&... children);
```

Direct-call component (`LibraryComponent`) taking `OTPInputSlotProps`. Reads grapheme `p.index` and selection state from `OTPInputContext`, renders `data-slot="otp-input-slot"` (`aria-hidden="true"`, `data-active="true"|"false"`), displays the blinking fake caret when active and empty, and focuses/selects that grapheme on left pointer down.

Example: `type_OTPInputSlotProps.inc`, above.

```cpp
inline Node* OTPInputSeparator(const OTPInputPartProps& p = {});
```

Plain builder emitting `<div role="separator" data-slot="otp-input-separator">` containing `icons::Minus` with optional `OTPInputPartProps` (defaulting to `{}`). Place it between two `OTPInputGroup` chunks inside `OTPInput` to visually split longer verification codes.

Example (`OTPInputSeparator.inc`):

```cpp
#include "ui/components/otp_input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return OTPInput({.default_value = "318492",
          .max_length = 6,
          .pattern = OTPInputPattern::Digits},
      OTPInputGroup({},
          OTPInputSlot({.index = 0}),
          OTPInputSlot({.index = 1}),
          OTPInputSlot({.index = 2})),
      OTPInputSeparator(),
      OTPInputGroup({},
          OTPInputSlot({.index = 3}),
          OTPInputSlot({.index = 4}),
          OTPInputSlot({.index = 5})));
}
```

Places `OTPInputSeparator` between two three-tile `OTPInputGroup` halves inside a 6-digit `OTPInput` (`"318492"`), rendering a centered `icons::Minus` divider with `role="separator"` between the first and second halves.
