# `ui/components/questionnaire.h`

Minimal vertical container that groups caller-owned question fields above a single submit button.

`Questionnaire` intentionally holds no form or answer state of its own. Each question control reads and writes its own state handles, and `Questionnaire` renders a trailing `Button` internally that invokes `on_submit` when clicked so the caller can read the current answers on activation.

Call `Questionnaire` directly without `component`. The example below also uses `div`, `Input`, `Checkbox`, and `Label`.

```cpp
struct QuestionnaireProps {
  Fn<void()> on_submit;
  Str submit_label = "Submit";
};
```

Configuration for `Questionnaire`:

- `on_submit`: `Fn<void()>` called when the trailing submit `Button` is clicked. When empty (default), the submit button renders disabled (`disabled = true`), and in debug builds (`IW_DEBUG`) `Questionnaire` logs a one-time warning per mounted instance recommending a submit callback.
- `submit_label`: text displayed inside the trailing submit `Button` (`"Submit"` by default).

Example (`type_QuestionnaireProps.inc`):

```cpp
#include "ui/components/questionnaire.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

QuestionnaireProps example() { return {.on_submit = [] {}}; }
```

Constructs a `QuestionnaireProps` value with a non-empty `on_submit` callback and the default `"Submit"` `submit_label`. Because `on_submit` is populated, `Questionnaire` leaves the trailing submit button enabled and suppresses the debug missing-callback warning.

```cpp
template<typename... C> Node* Questionnaire(const QuestionnaireProps& props, C&&... questions);
```

Plain variadic template builder (call directly without `component`) emitting `<div data-slot="questionnaire" class="flex flex-col items-start gap-4">` containing all forwarded `questions...` followed by a default-variant `Button` (`type="button"`, `disabled = !props.on_submit`, `on_click = props.on_submit`) labeled with `props.submit_label`.

In debug builds (`IW_DEBUG`), the children and submit button pass through an internal memoized fragment that warns once per mount if `on_submit` is unset; in release builds the `<div>` directly wraps `questions...` and the submit button with no extra component node.

Example (`Questionnaire.inc`):

```cpp
#include "ui/components/form.h"
#include "ui/components/input.h"
#include "ui/components/label.h"
#include "ui/components/questionnaire.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Questionnaire(QuestionnaireProps{.on_submit = [] {}, .submit_label = "Save answers"},
      div("flex w-72 flex-col gap-1.5",
          Label({.for_id = "q-workspace"}, "Workspace name"),
          Input({.id = "q-workspace", .default_value = "Studio Docs"})),
      div("flex items-center gap-2",
          Checkbox({.default_checked = true, .id = "q-digest"}),
          Label({.for_id = "q-digest"}, "Include weekly summary")));
}
```

Stacks a labeled `Input` and a labeled `Checkbox` inside `Questionnaire` with a custom `submit_label` (`"Save answers"`) and an `on_submit` callback so the trailing submit button renders enabled in the column below both questions.
