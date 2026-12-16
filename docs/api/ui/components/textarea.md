# `ui/components/textarea.h`

Multi-line ruled text area that grows vertically with its content from a `4rem` (`64px`) minimum height.

`Textarea` shares `InputProps` (`ui/components/input.h`) with `Input` and delegates attribute and event wiring (`placeholder`, `id`, `name`, controlled `value` or uncontrolled `default_value`, `disabled`, `read_only`, `invalid` as `aria-invalid="true"`, `max_length` as `maxlength` in UTF-16 code units, and `on_input`/`on_change`/`on_text`) to `detail::text_control`. `InputProps::type` is used only by `Input` and is ignored by `Textarea`. Disabled ink remains visually distinct (`disabled:border-dashed disabled:opacity-70`) even when an `InputGroup` (`ui/components/input_group.h`) strips the field's own border.

Public signatures share core UI types `Node` and `InputProps` (`ui/components/input.h`). Call `Textarea` directly without `component`; the rendered example below also uses `div` and `Label` (`ui/components/label.h`).

```cpp
inline Node* Textarea(const InputProps& p);
```

Plain builder (call directly without `component`) emitting `<textarea data-slot="textarea">` styled with `kTextarea` (`flex w-full min-h-16 field-sizing-content rounded-sm border border-s-4 border-secondary-foreground/60 bg-secondary text-secondary-foreground px-4 py-2 text-base md:text-sm placeholder:text-secondary-foreground/80 outline-none focus-visible:ring-2 focus-visible:ring-foreground aria-invalid:border-destructive disabled:border-dashed disabled:opacity-70 disabled:cursor-not-allowed`) merged with `p.classes`. Because `w-full` fills its container, constrain the parent width when laying out forms.

Example (`Textarea.inc`):

```cpp
#include "ui/components/label.h"
#include "ui/components/textarea.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("flex w-80 flex-col gap-3",
      div("flex flex-col gap-1.5",
          Label({.for_id = "notes"}, "Release notes"),
          Textarea(InputProps{.id = "notes",
                                  .default_value = "Added dark-mode theme preview.\nFixed table footer alignment."})),
      div("flex flex-col gap-1.5",
          Label({.for_id = "summary"}, "Summary"),
          Textarea(InputProps{.placeholder = "Enter a short summary...", .id = "summary", .invalid = true})),
      div("flex flex-col gap-1.5",
          Label({.for_id = "locked"}, "Archived comment"),
          Textarea(InputProps{.id = "locked", .default_value = "Read-only historical note.", .disabled = true})));
}
```

Stacks three labeled `Textarea` controls inside a `w-80` column: an uncontrolled two-line field using `default_value`, an invalid field (`invalid = true`) showing placeholder text and the destructive border, and a disabled field (`disabled = true`) with dashed border and reduced opacity.
