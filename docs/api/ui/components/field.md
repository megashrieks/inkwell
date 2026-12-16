# `ui/components/field.h`

Form fields built from small composable parts: a `FieldSet` groups related
inputs under a `FieldLegend`, a `FieldGroup` stacks fields and acts as the
width container for responsive rows, and each `Field` pairs a `FieldLabel` (or
`FieldTitle`) with a control, a `FieldDescription`, and a `FieldError`.
`FieldContent` stacks a label and description beside a checkbox or switch in a
horizontal field, and `FieldSeparator` draws a rule between sections.

Every builder in this header is a plain function taking a props struct
(`FieldPartProps`, `FieldLegendProps`, `FieldProps`, `LabelProps`, or
`FieldErrorProps`), and its children, returning a `Node*` directly without
`component`. None of them keeps state of its own: you pass your controls (`Input`,
`Checkbox`, `Switch`, `Textarea`) inside them, and their classes react to what
is inside (`has-[...]` and `group-*/field` selectors). Your `classes` field is
always merged last and overrides the builder's own classes where both set the
same property.

```cpp
enum class FieldLegendVariant : u8 {
  Legend, Label
};
```

The two text sizes a `FieldLegend` can use:

| Variant | Size | Use it for |
|---|---|---|
| `Legend` | 16 px (`text-base`) | A section heading over a group of text inputs |
| `Label` | 14 px (`text-sm`) | A smaller heading that matches field labels, such as above a list of checkboxes or radios |

Example (`type_FieldLegendVariant.inc`):

```cpp
#include "ui/components/field.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr auto example = FieldLegendVariant::Legend;
```

Stores `FieldLegendVariant::Legend` as a compile-time constant. Pass it to
`FieldLegendProps::variant` when you want the 16 px section-heading size (also
the default), or pass `FieldLegendVariant::Label` for the smaller 14 px size
that matches field labels.

```cpp
enum class FieldOrientation : u8 {
  Vertical, Horizontal, Responsive, Count
};
```

The three layouts a `Field` can arrange its children in:

| Orientation | Layout |
|---|---|
| `Vertical` | Column with 12 px gaps (`gap-3`); every direct child stretches full width except `.sr-only` |
| `Horizontal` | Row with 12 px gaps (`gap-3`), centered vertically; a direct `FieldLabel` stretches (`flex-auto`), and when a direct `FieldContent` is present the row top-aligns (`items-start`) and nudges a direct `role="checkbox"` or `role="radio"` child down 1 px (`mt-px`) |
| `Responsive` | Vertical column below 448 px (`@md/field-group`, 28 rem), switching to the horizontal row layout once the enclosing `FieldGroup` is at least 448 px wide |

`Count` is the number of orientations (3), not a layout; pass only `Vertical`,
`Horizontal` or `Responsive`.

Example (`type_FieldOrientation.inc`):

```cpp
#include "ui/components/field.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return field_classes(FieldOrientation::Vertical);
}
```

Calls `field_classes(FieldOrientation::Vertical)`, which looks up the
compile-time class string combining `kFieldBase` and the vertical column rules
(`group/field flex w-full gap-3 data-[invalid=true]:text-destructive flex-col
[&>*]:w-full [&>.sr-only]:w-auto`) for styling a custom wrapper without
`Field`'s `role="group"` and `data-*` attributes.

```cpp
struct FieldPartProps {
  Str classes;
};
```

Props shared by `FieldSet`, `FieldGroup`, `FieldContent`, `FieldTitle`,
`FieldDescription`, and `FieldSeparator`. Its single `classes` field (default
empty) appends utility classes after each part's built-in layout or typography
classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to customize spacing or width.

```cpp
template<typename... C> Node* FieldSet(const FieldPartProps& p, C&&... children);
```

Builds a `<fieldset>` element (`Tag::Fieldset`) with `data-slot="field-set"`
and returns its node. It lays out its children in a column with 24 px gaps
(`gap-6`), tightening to 12 px (`gap-3`) when a direct child has
`data-slot="checkbox-group"` or `data-slot="radio-group"`. Put a `FieldLegend`
as its first child: assistive tools read that legend as the group's name, and
in a column `<fieldset>` the flex gap after the first-child legend is dropped
so only the legend's 12 px bottom margin separates it from what follows.
Chaining `->disabled()` on the returned node disables controls inside the
fieldset.

Example (`FieldSet.inc`):

```cpp
#include "ui/components/field.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldSet({.classes = "w-full"}, FieldLegend({}, "Shipping address"),
      FieldDescription({}, "Where we deliver printed copies."),
      FieldGroup({},
          Field({}, FieldLabel({.for_id = "street"}, "Street"),
                Input({.placeholder = "214 Cedar St", .id = "street"})),
          div("grid grid-cols-2 gap-4",
                 Field({}, FieldLabel({.for_id = "city"}, "City"), Input({.placeholder = "Portland", .id = "city"})),
                 Field({}, FieldLabel({.for_id = "postal"}, "Postal code"),
                       Input({.placeholder = "97205", .id = "postal"})))));
}
```

A `FieldSet` holding a `FieldLegend`, a `FieldDescription`, and a `FieldGroup`
of three `Input` fields from `ui/components/input.h`. The last two fields sit
in a two-column row built with `div("grid grid-cols-2 gap-4", ...)`.

```cpp
struct FieldLegendProps {
  FieldLegendVariant variant = FieldLegendVariant::Legend;
  Str classes;
};
```

Options for `FieldLegend`:

- `variant` (`FieldLegendVariant`, default `Legend`): `Legend` draws at 16 px
  (`text-base`); `Label` draws at 14 px (`text-sm`).
- `classes` (`Str`, default empty): extra classes merged after the legend's
  defaults.

```cpp
template<typename... C> Node* FieldLegend(const FieldLegendProps& p, C&&... children);
```

Builds a `<legend>` element (`Tag::Legend`) with `data-slot="field-legend"`
and `data-variant="legend"` or `"label"`, and returns its node. It is medium
weight (`font-medium`) with 12 px of bottom margin (`mb-3`). Place it as the
first child of a `FieldSet` so assistive tools use it as the fieldset's
accessible name.

Example (`type_FieldLegendProps.inc`):

```cpp
#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full"},
      FieldSet({}, FieldLegend({.variant = FieldLegendVariant::Legend}, "Account details"),
               FieldDescription({}, "Shown on shared folders and invitations."),
               Field({}, FieldLabel({.for_id = "display-name"}, "Display name"),
                     Input({.placeholder = "Ana Lin", .id = "display-name"}))),
      FieldSet({}, FieldLegend({.variant = FieldLegendVariant::Label}, "Notification channels"),
               FieldDescription({}, "Choose where updates are sent."),
               FieldGroup({},
                          Field({.orientation = FieldOrientation::Horizontal},
                                Checkbox({.default_checked = true, .id = "ch-email"}),
                                FieldLabel({.for_id = "ch-email", .classes = "font-normal"}, "Email")),
                          Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.id = "ch-desktop"}),
                                FieldLabel({.for_id = "ch-desktop", .classes = "font-normal"}, "Desktop alert")))
                   ->data("slot", "checkbox-group")));
}
```

Compares both `FieldLegendVariant` values inside one `FieldGroup`. The top
`FieldSet` uses `FieldLegendVariant::Legend` (16 px) above an `Input`; the
bottom `FieldSet` uses `FieldLegendVariant::Label` (14 px) above two
`Checkbox` controls from `ui/components/form.h` inside a `FieldGroup` tagged
with `->data("slot", "checkbox-group")`.

```cpp
template<typename... C> Node* FieldGroup(const FieldPartProps& p, C&&... children);
```

Builds a column container (`div`) with `data-slot="field-group"`,
`group/field-group`, and `@container/field-group`, and returns its node. It
puts 28 px (`gap-7`) between stacked fields and serves as the named container
whose width drives `FieldOrientation::Responsive` (`@md/field-group` at 448 px).
A nested direct-child `FieldGroup` gets 16 px gaps (`gap-4`), and adding
`->data("slot", "checkbox-group")` to a `FieldGroup` tightens its gap to 12 px
(`gap-3`) for compact checkbox lists.

Example (`FieldGroup.inc`):

```cpp
#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full"},
      Field({}, FieldLabel({.for_id = "folder-name"}, "Folder name"),
            Input({.placeholder = "Quarterly plans", .id = "folder-name"})),
      FieldSeparator({}),
      FieldSet({}, FieldLegend({.variant = FieldLegendVariant::Label}, "Alerts"),
               FieldGroup({},
                          Field({.orientation = FieldOrientation::Horizontal},
                                Checkbox({.default_checked = true, .id = "al-digest"}),
                                FieldLabel({.for_id = "al-digest", .classes = "font-normal"}, "Daily digest")),
                          Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.id = "al-mentions"}),
                                FieldLabel({.for_id = "al-mentions", .classes = "font-normal"}, "Mentions")))
                   ->data("slot", "checkbox-group")));
}
```

An outer `FieldGroup` stacking a text field, a `FieldSeparator`, and a
`FieldSet` whose inner `FieldGroup` carries `->data("slot", "checkbox-group")`
so the `Checkbox` rows (`ui/components/form.h`) sit 12 px apart instead of
28 px.

```cpp
struct FieldProps {
  FieldOrientation orientation = FieldOrientation::Vertical;
  bool invalid = false;
  bool disabled = false;
  Str classes;
};
```

Options for `Field`:

- `orientation` (`FieldOrientation`, default `Vertical`): column, row, or
  responsive (switches to row when the enclosing `FieldGroup` is at least
  448 px wide).
- `invalid` (`bool`, default `false`): adds `data-invalid="true"`, turning
  the field's text (such as its label) destructive. Pass `.invalid = true` on
  the control (`Input`, `Checkbox`, `Switch`) as well so its border turns
  destructive too.
- `disabled` (`bool`, default `false`): adds `data-disabled="true"`, dimming
  `FieldLabel` and `FieldTitle` children to 50% opacity. It does not disable
  the control itself; set `.disabled = true` on the control as well.
- `classes` (`Str`, default empty): extra classes merged after the field's
  defaults.

Example (`type_FieldProps.inc`):

```cpp
#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full"},
      Field({.orientation = FieldOrientation::Responsive},
            FieldContent({}, FieldLabel({.for_id = "profile-name"}, "Full name"),
                         FieldDescription({}, "Shown beside your comments.")),
            Input({.placeholder = "Ana Lin", .id = "profile-name"})),
      Field({.invalid = true}, FieldLabel({.for_id = "handle"}, "Handle"),
            Input({.id = "handle", .default_value = "ana lin", .invalid = true}),
            FieldError({}, "Spaces are not allowed.")),
      Field({.orientation = FieldOrientation::Horizontal, .disabled = true},
            Checkbox({.default_checked = true, .disabled = true, .id = "audit-lock"}),
            FieldLabel({.for_id = "audit-lock"}, "Keep audit log (locked by team)")));
}
```

Demonstrates `FieldProps::orientation`, `invalid` and `disabled` in one 480 px
`FieldGroup`. Because 480 px exceeds the 448 px `@md/field-group` width, the
first `Field` (`FieldOrientation::Responsive`) lays out as a row. The second
sets `.invalid = true` on both `Field` and `Input` and adds a `FieldError`.
The third sets `.disabled = true` on both `Field` and `Checkbox`
(`ui/components/form.h`), dimming the `FieldLabel` to 50% opacity.

```cpp
inline constexpr Str field_classes(FieldOrientation o);
```

Returns the compiled class string for a `Field` in the given
`FieldOrientation` (`kFieldBase` joined with that orientation's classes at
compile time). `Field` calls it for you; call it directly only when styling a
custom wrapper like a `Field` without `Field`'s `role="group"` and `data-*`
attributes. Pass `Vertical`, `Horizontal` or `Responsive`, not `Count`.

Example: `type_FieldOrientation.inc`, above.

```cpp
template<typename... C> Node* Field(const FieldProps& p, C&&... children);
```

Builds the `role="group"` container (`div`) for one form field, with
`data-slot="field"`, `data-orientation` (`"vertical"`, `"horizontal"` or
`"responsive"`), and optional `data-invalid="true"` and `data-disabled="true"`,
and returns its node. `FieldOrientation::Responsive` needs an enclosing
`FieldGroup` (or another `@container/field-group` ancestor) to switch to a row
at 448 px; without one it stays vertical.

Example: `type_FieldProps.inc`, above.

```cpp
template<typename... C> Node* FieldContent(const FieldPartProps& p, C&&... children);
```

Builds a flex column (`div`) with `data-slot="field-content"` and
`group/field-content` (`flex-1`, 6 px gap, 1.375 line height) and returns its
node. Put a `FieldLabel` (or `FieldTitle`) and `FieldDescription` inside it
when placing them beside a `Checkbox` or `Switch` in a horizontal or
responsive `Field`: its presence switches the parent `Field` to top-aligned
(`items-start`) and nudges a direct `role="checkbox"` or `role="radio"` sibling
down 1 px so the box lines up with the first line of text.

Example (`FieldContent.inc`):

```cpp
#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.default_checked = true, .id = "sync-notes"}),
      FieldContent({}, FieldLabel({.for_id = "sync-notes"}, "Sync notes across devices"),
                   FieldDescription({}, "Keep a copy of every folder on your phone and laptop.")));
}
```

A horizontal `Field` pairing a checked `Checkbox` (`ui/components/form.h`)
with `FieldContent` holding `FieldLabel` and `FieldDescription`. Because
`FieldContent` is a direct child of `Field`, the checkbox aligns with the top
line instead of floating in the vertical middle.

```cpp
inline Str field_label_classes();
```

Returns the default class string for `FieldLabel`, joining `kLabel` (from
`ui/components/label.h`) with `kFieldLabel` at compile time. Call it only when
building a custom `<label>` that should match `FieldLabel` without its
`data-slot="field-label"` attribute.

Example (`field_label_classes.inc`):

```cpp
#include "ui/components/field.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return field_label_classes();
}
```

Calls `field_label_classes()` and returns the combined label class string,
carrying the base `Label` typography, `Field` disabled dimming, and the
choice-card rules that activate when a `FieldLabel` wraps a `Field`.

```cpp
template<typename... C> Node* FieldLabel(const LabelProps& p, C&&... children);
```

Builds a `<label>` element (`Tag::Label`) with `data-slot="field-label"` from
`LabelProps` (`ui/components/label.h`: `for_id` names the target control's
`id`, and `classes` merges after `field_label_classes()`) and returns its
node. Clicking the label focuses and activates the control named by `for_id`,
or the first labelable control (`Input`, `Textarea` or `Button`, including
`Checkbox` and `Switch`) inside it when `for_id` is empty. Inside a disabled
`Field` it dims to 50% opacity.

When a `FieldLabel` directly wraps a `Field`, it turns into a full-width
bordered choice card (`rounded-md border`, 16 px padding on the inner `Field`)
whose border switches to `border-primary` and background tints softly
(`bg-primary/5`, or `bg-primary/10` in dark mode) whenever a control inside has
`data-state="checked"`.

Example (`FieldLabel.inc`):

```cpp
#include "ui/components/field.h"
#include "ui/components/form.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full gap-4"},
      Field({}, FieldLabel(LabelProps{.for_id = "reply-email"}, "Reply-to address"),
            Input({.placeholder = "ana@example.com", .type = "email", .id = "reply-email"})),
      Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.default_checked = true, .id = "weekly"}),
            FieldLabel(LabelProps{.for_id = "weekly", .classes = "font-normal"}, "Send a weekly summary")));
}
```

Uses `FieldLabel` with `LabelProps` (`ui/components/label.h`) twice: first with
`{.for_id = "reply-email"}` keeping the default `font-medium` weight above an
`Input`, and second with `{.for_id = "weekly", .classes = "font-normal"}`
overriding the weight to regular beside a `Checkbox` (`ui/components/form.h`).

```cpp
template<typename... C> Node* FieldTitle(const FieldPartProps& p, C&&... children);
```

Builds a heading `div` (`data-slot="field-label"`) with the same 14 px medium
weight and 1.375 line height (`leading-snug`) as `FieldLabel`, and dims to 50%
opacity inside a disabled `Field`. Because it is a `div` rather than a
`<label>`, clicking it does not activate a control. Use it inside a choice card
(where the outer `FieldLabel` is already the `<label>`) or over a group of
controls that no single `for_id` can name.

Example (`FieldTitle.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/field.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return Field({}, FieldTitle({}, "Workspace role"),
      FieldDescription({}, "Applies to every folder in this space."),
      div("flex gap-2", Button({.size = ButtonSize::Sm}, "Editor"),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Viewer")));
}
```

`FieldTitle` naming a two-button choice built with `Button` from
`ui/components/button.h` (`ButtonSize::Sm`, default filled vs
`ButtonVariant::Outline`) in a `div("flex gap-2", ...)` row. No single input
has an `id` to bind with `FieldLabel`, so `FieldTitle` gives the group a
matching label style.

```cpp
template<typename... C> Node* FieldDescription(const FieldPartProps& p, C&&... children);
```

Builds a `<p>` element (`Tag::P`) with `data-slot="field-description"` and
returns its node: 14 px regular muted text on a 21 px line (`leading-normal`,
1.5). It pulls 6 px closer when placed right after a `FieldLegend`
(`-mt-1.5`), pulls 4 px closer when it is the second-to-last child in a field
(`nth-last-2:-mt-1`, such as above a `FieldError`), and resets top margin to 0
when last (`last:mt-0`). Direct link children (`Tag::A`) are underlined 4 px
below the baseline (`underline-offset-4`) and shift to `text-primary-text` on hover.

Example (`FieldDescription.inc`):

```cpp
#include "ui/components/field.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldSet({.classes = "w-full"}, FieldLegend({}, "Export slug"),
      FieldDescription({}, "Used in the file name when you share a folder."),
      Field({}, FieldLabel({.for_id = "slug"}, "Slug"), Input({.placeholder = "field-notes", .id = "slug"}),
            FieldDescription({}, el(Tag::A, "", "Read the naming rules")->attr("href", "#rules"),
                             ", or leave blank to use the folder title.")));
}
```

Shows `FieldDescription` both directly under a `FieldLegend` and under an
`Input` (`ui/components/input.h`) with a direct `Tag::A` link built via
`el(Tag::A, "", "Read the naming rules")->attr("href", "#rules")`. The link
gets its underline and hover color automatically, and the text after it starts
with a comma so no space sits at the boundary before the link.

```cpp
template<typename... C> Node* FieldSeparator(const FieldPartProps& p, C&&... children);
```

Builds a 20 px tall horizontal divider (`div`, `data-slot="field-separator"`)
between fields, with `-8 px` vertical margin (`-my-2`) and a decorative
horizontal `Separator` (`ui/components/layout.h`) centered across its middle.
Without children it sets `data-content="false"` and draws a plain rule. When
children are passed it sets `data-content="true"` and centers them inside a
`Span` (`data-slot="field-separator-content"`, `bg-background px-2
text-muted-foreground`) over the line. Because that label pill uses
`bg-background`, place labeled separators on a `bg-background` surface (or
style the surface to match).

Example (`FieldSeparator.inc`):

```cpp
#include "ui/components/button.h"
#include "ui/components/field.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  return FieldGroup({.classes = "w-full"},
      Field({}, FieldLabel({.for_id = "signin-email"}, "Email"),
            Input({.placeholder = "ana@example.com", .type = "email", .id = "signin-email"})),
      FieldSeparator({}, "Or continue with"),
      Button({.variant = ButtonVariant::Outline, .classes = "w-full"}, "Sign in with passkey"),
      FieldSeparator({}),
      FieldDescription({}, "Passkeys work on this device without a password."));
}
```

Shows both forms of `FieldSeparator` inside one `FieldGroup`: a labeled rule
(`FieldSeparator({}, "Or continue with")`) separating an `Input`
(`ui/components/input.h`) from a full-width outline `Button`
(`ui/components/button.h`), and a plain rule (`FieldSeparator({})`)
separating the button from a `FieldDescription`.

```cpp
struct FieldErrorProps {
  Slice<const Str> errors;
  Str classes;
};
```

Options for `FieldError`:

- `errors` (`Slice<const Str>`, default empty): validation messages shown when
  no children are passed. Duplicates are removed in first-seen order and empty
  strings are skipped when building items. One unique message renders as plain
  text; two or more unique entries render as a bulleted list (`list-disc`).
- `classes` (`Str`, default empty): extra classes merged after the error
  container's defaults (`text-sm font-normal text-destructive`).

```cpp
template<typename... C> Node* FieldError(const FieldErrorProps& p, C&&... children);
```

Builds a `role="alert"` message block (`div`, `data-slot="field-error"`) in
14 px destructive text, or returns `nullptr` when there is nothing to show (no
children and `errors` is empty or holds only empty strings). Returning
`nullptr` lets you pass `FieldError({.errors = errs})` unconditionally
inside `Field` without leaving an empty gap when the field is valid.

When you pass children, `FieldError` renders them in a fragment and ignores
`p.errors`. When you pass no children, it deduplicates `p.errors` preserving
first-seen order: one non-empty message renders as text, and more than one
unique entry renders as a `<ul>` (`ml-4 flex list-disc flex-col gap-1`)
omitting empty strings. (Note: filter out empty strings before passing `errors`
if only one real message may be present alongside an empty entry, since an
empty entry still counts toward the two-entry threshold for switching to a
list.)

Example (`type_FieldErrorProps.inc`):

```cpp
#include "ui/components/field.h"
#include "ui/components/input.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  static constexpr Str kEmailErrors[] = {Str("Enter an email address.")};
  static constexpr Str kPassErrors[] = {Str("Use at least 8 characters."), Str("Add one number."),
                                        Str("Use at least 8 characters.")};
  return FieldGroup({.classes = "w-full"},
      Field({.invalid = true}, FieldLabel({.for_id = "err-email"}, "Email"),
            Input({.placeholder = "ana@example.com", .type = "email", .id = "err-email", .invalid = true}),
            FieldError({.errors = Slice<const Str>{kEmailErrors, 1}})),
      Field({.invalid = true}, FieldLabel({.for_id = "err-pass"}, "Password"),
            Input({.type = "password", .id = "err-pass", .default_value = "short", .invalid = true}),
            FieldError({.errors = Slice<const Str>{kPassErrors, 3}})));
}
```

Both automatic formats of `FieldError` using `Slice<const Str>` (`base/array.h`,
a pointer-and-length view over an array): the Email field passes one message
and renders plain text, while the Password field passes three strings with a
duplicate (`"Use at least 8 characters."` repeated) and renders a deduplicated
two-bullet list. Both `Field` and `Input` (`ui/components/input.h`) set
`.invalid = true`.
