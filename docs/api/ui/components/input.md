# `ui/components/input.h`

A single-line text input element (`<input>`, `data-slot="input"`) with
uncontrolled or controlled state, input types including password masking and
native file picking, UTF-16 length limits, and validation styling.
`InputProps` is also reused by `Textarea` (`ui/components/textarea.h`).

Unlike component controls such as `Checkbox`, `Input` returns a mutable
`Node*`, so you can chain additional attributes such as `->required()`,
`->aria("label", ...)`, or `->attr("autocomplete", ...)` on its return value.

```cpp
struct InputProps {
  Str classes;
  Str placeholder;
  Str type = "text";
  Str id;
  Str name;
  overlay::Controlled<Str> value;
  Str default_value;
  bool disabled = false;
  bool read_only = false;
  bool invalid = false;
  u32 max_length = 0;
  // e.text is valid during the call only: copy it to keep it, e.g. [s](Event& e) { s.set(String(e.text)); }
  Fn<void(Event&)> on_input;
  Fn<void(Event&)> on_change;
  Fn<void(Event&)> on_text;
};
```

Options shared by `Input` (and `Textarea`):

- `classes` (`Str`, default empty): extra utility classes merged after
  `kInput`.
- `placeholder` (`Str`, default empty): muted hint text shown when the field
  is empty. For `type = "file"`, an empty `placeholder` falls back to
  `"Choose file"`.
- `type` (`Str`, default `"text"`): sets the `type` attribute. Built-in input
  types are `"text"`, `"password"` (masks each grapheme cluster with a bullet
  `U+2022`), `"email"`, `"number"` (restricts inserted characters to digits
  `0-9`, `+`, `-`, `.`, `,`, `e`, and `E`), `"search"`, `"tel"`, `"url"`, and
  `"file"` (opens the host file chooser on activation, displays the selected
  file's basename, sends the full path to `on_change`, and emits no event if
  cancelled). Unknown type strings behave like `"text"`.
- `id`, `name` (`Str`, default empty): HTML `id` (matched by `Label` and
  `FieldLabel` `for_id`) and form field `name`.
- `value` (`overlay::Controlled<Str>`, default unset), `default_value`
  (`Str`, default empty): uncontrolled by default, initializing from
  `default_value` when non-empty and keeping user edits internally. Assign
  `value` (for example `.value = title.get()`) to drive the displayed text
  from your state on every render; store the new text from `on_input` for
  edits to persist. Setting `value` without `on_input` (or `on_change` for
  `type = "file"`) unless `read_only` or `disabled` is flagged in debug
  builds.
- `disabled` (`bool`, default `false`): disables focus, editing, and pointer
  events, dimming the input to 50% opacity.
- `read_only` (`bool`, default `false`): blocks edits while keeping the field
  focusable and its text selectable.
- `invalid` (`bool`, default `false`): sets `aria-invalid="true"`, turning
  the border destructive.
- `max_length` (`u32`, default `0`): sets `maxlength` in UTF-16 code units
  (`0` means no limit). Inserted text is cut at grapheme cluster boundaries so
  multi-code-unit characters are never split.
- `on_input` (`Fn<void(Event&)>`): fires on every edit with `e.text` holding
  the updated value. `e.text` is borrowed only during the callback; copy it
  into an owning `String` (for example `String(e.text)`) to keep it in state.
- `on_change` (`Fn<void(Event&)>`): fires when a modified value is committed
  on blur or Enter (and for `type = "file"`, when a file is chosen, carrying
  the full path in `e.text`).
- `on_text` (`Fn<void(Event&)>`): fires before typed text is inserted; call
  `e.prevent_default()` to reject the characters.

Example (`type_InputProps.inc`):

```cpp
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

InputProps example() { return {.id = "title"}; }
```

Constructs an `InputProps` value with `.id = "title"` and all other fields at
their defaults: uncontrolled, `type = "text"`, no length limit, enabled, and
editable. Pass it to `Input(props)` and match `"title"` in a `Label` or
`FieldLabel` so clicking the label focuses the input.

```cpp
inline Node* Input(const InputProps& p);
```

Renders a single-line `<input>` element (`Node*`, `data-slot="input"`) with
`kInput` styling: 36 px tall (`h-9`), full container width (`w-full min-w-0`),
7 px rounded corners (`rounded-md`), 16 px text (`text-base`, switching to
14 px at `md:text-sm`), a 2 px foreground focus-visible ring, and destructive
border styling when `invalid` is `true`. Line breaks in pasted text are
stripped automatically in single-line inputs.

Example (`Input.inc`):

```cpp
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div(
      "flex flex-col gap-3",
      Input({.placeholder = "name@example.com", .type = "email", .id = "email"}),
      Input({.type = "password", .default_value = "s3cr3t-key"}),
      Input({.type = "file"}),
      Input({.default_value = "not-an-email", .invalid = true}),
      Input({.default_value = "Archived workspace", .disabled = true}));
}
```

Shows five `Input` controls stacked in a `div` column: an email input with
placeholder text, a prefilled password input masked with bullets, a native
file picker input showing its default `"Choose file"` label, an invalid input
with a destructive border, and a disabled input dimmed to half opacity.
