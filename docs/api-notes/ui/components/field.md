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

## FieldLegendVariant

The two text sizes a `FieldLegend` can use:

| Variant | Size | Use it for |
|---|---|---|
| `Legend` | 16 px (`text-base`) | A section heading over a group of text inputs |
| `Label` | 14 px (`text-sm`) | A smaller heading that matches field labels, such as above a list of checkboxes or radios |

## type_FieldLegendVariant.inc

Stores `FieldLegendVariant::Legend` as a compile-time constant. Pass it to
`FieldLegendProps::variant` when you want the 16 px section-heading size (also
the default), or pass `FieldLegendVariant::Label` for the smaller 14 px size
that matches field labels.

## FieldOrientation

The three layouts a `Field` can arrange its children in:

| Orientation | Layout |
|---|---|
| `Vertical` | Column with 12 px gaps (`gap-3`); every direct child stretches full width except `.sr-only` |
| `Horizontal` | Row with 12 px gaps (`gap-3`), centered vertically; a direct `FieldLabel` stretches (`flex-auto`), and when a direct `FieldContent` is present the row top-aligns (`items-start`) and nudges a direct `role="checkbox"` or `role="radio"` child down 1 px (`mt-px`) |
| `Responsive` | Vertical column below 448 px (`@md/field-group`, 28 rem), switching to the horizontal row layout once the enclosing `FieldGroup` is at least 448 px wide |

`Count` is the number of orientations (3), not a layout; pass only `Vertical`,
`Horizontal` or `Responsive`.

## type_FieldOrientation.inc

Calls `field_classes(FieldOrientation::Vertical)`, which looks up the
compile-time class string combining `kFieldBase` and the vertical column rules
(`group/field flex w-full gap-3 data-[invalid=true]:text-destructive flex-col
[&>*]:w-full [&>.sr-only]:w-auto`) for styling a custom wrapper without
`Field`'s `role="group"` and `data-*` attributes.

## FieldPartProps

Props shared by `FieldSet`, `FieldGroup`, `FieldContent`, `FieldTitle`,
`FieldDescription`, and `FieldSeparator`. Its single `classes` field (default
empty) appends utility classes after each part's built-in layout or typography
classes so yours win on conflict. Pass `{}` for defaults or
`{.classes = "..."}` to customize spacing or width.

## FieldSet

Builds a `<fieldset>` element (`Tag::Fieldset`) with `data-slot="field-set"`
and returns its node. It lays out its children in a column with 24 px gaps
(`gap-6`), tightening to 12 px (`gap-3`) when a direct child has
`data-slot="checkbox-group"` or `data-slot="radio-group"`. Put a `FieldLegend`
as its first child: assistive tools read that legend as the group's name, and
in a column `<fieldset>` the flex gap after the first-child legend is dropped
so only the legend's 12 px bottom margin separates it from what follows.
Chaining `->disabled()` on the returned node disables controls inside the
fieldset.

## FieldSet.inc alt="A form section headed Shipping address with the muted line Where we deliver printed copies., a full-width Street text box showing placeholder 214 Cedar St, and two side-by-side text boxes underneath for City (Portland) and Postal code (97205)" width=360

A `FieldSet` holding a `FieldLegend`, a `FieldDescription`, and a `FieldGroup`
of three `Input` fields from `ui/components/input.h`. The last two fields sit
in a two-column row built with `div("grid grid-cols-2 gap-4", ...)`.

## FieldLegendProps

Options for `FieldLegend`:

- `variant` (`FieldLegendVariant`, default `Legend`): `Legend` draws at 16 px
  (`text-base`); `Label` draws at 14 px (`text-sm`).
- `classes` (`Str`, default empty): extra classes merged after the legend's
  defaults.

## FieldLegend

Builds a `<legend>` element (`Tag::Legend`) with `data-slot="field-legend"`
and `data-variant="legend"` or `"label"`, and returns its node. It is medium
weight (`font-medium`) with 12 px of bottom margin (`mb-3`). Place it as the
first child of a `FieldSet` so assistive tools use it as the fieldset's
accessible name.

## type_FieldLegendProps.inc alt="Two stacked form sections: Account details in larger medium text above a Display name input showing Ana Lin, and Notification channels in smaller label-sized medium text above two checkboxes for Email (checked) and Desktop alert (unchecked)" width=360

Compares both `FieldLegendVariant` values inside one `FieldGroup`. The top
`FieldSet` uses `FieldLegendVariant::Legend` (16 px) above an `Input`; the
bottom `FieldSet` uses `FieldLegendVariant::Label` (14 px) above two
`Checkbox` controls from `ui/components/form.h` inside a `FieldGroup` tagged
with `->data("slot", "checkbox-group")`.

## FieldGroup

Builds a column container (`div`) with `data-slot="field-group"`,
`group/field-group`, and `@container/field-group`, and returns its node. It
puts 28 px (`gap-7`) between stacked fields and serves as the named container
whose width drives `FieldOrientation::Responsive` (`@md/field-group` at 448 px).
A nested direct-child `FieldGroup` gets 16 px gaps (`gap-4`), and adding
`->data("slot", "checkbox-group")` to a `FieldGroup` tightens its gap to 12 px
(`gap-3`) for compact checkbox lists.

## FieldGroup.inc alt="A Folder name text box showing Quarterly plans, a thin horizontal rule below it, and an Alerts section holding two tightly spaced checkboxes: Daily digest (checked) and Mentions (unchecked)" width=360

An outer `FieldGroup` stacking a text field, a `FieldSeparator`, and a
`FieldSet` whose inner `FieldGroup` carries `->data("slot", "checkbox-group")`
so the `Checkbox` rows (`ui/components/form.h`) sit 12 px apart instead of
28 px.

## FieldProps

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

## field_classes

Returns the compiled class string for a `Field` in the given
`FieldOrientation` (`kFieldBase` joined with that orientation's classes at
compile time). `Field` calls it for you; call it directly only when styling a
custom wrapper like a `Field` without `Field`'s `role="group"` and `data-*`
attributes. Pass `Vertical`, `Horizontal` or `Responsive`, not `Count`.

## Field

Builds the `role="group"` container (`div`) for one form field, with
`data-slot="field"`, `data-orientation` (`"vertical"`, `"horizontal"` or
`"responsive"`), and optional `data-invalid="true"` and `data-disabled="true"`,
and returns its node. `FieldOrientation::Responsive` needs an enclosing
`FieldGroup` (or another `@container/field-group` ancestor) to switch to a row
at 448 px; without one it stays vertical.

## type_FieldProps.inc alt="Three fields stacked in a 480 px wide group: a horizontal Full name row with a description on the left and an input showing Ana Lin on the right; a vertical Handle field with red label, red-bordered input showing ana lin, and the red error Spaces are not allowed.; and a dimmed horizontal checked checkbox reading Keep audit log (locked by team)" width=480

Demonstrates `FieldProps::orientation`, `invalid` and `disabled` in one 480 px
`FieldGroup`. Because 480 px exceeds the 448 px `@md/field-group` width, the
first `Field` (`FieldOrientation::Responsive`) lays out as a row. The second
sets `.invalid = true` on both `Field` and `Input` and adds a `FieldError`.
The third sets `.disabled = true` on both `Field` and `Checkbox`
(`ui/components/form.h`), dimming the `FieldLabel` to 50% opacity.

## FieldContent

Builds a flex column (`div`) with `data-slot="field-content"` and
`group/field-content` (`flex-1`, 6 px gap, 1.375 line height) and returns its
node. Put a `FieldLabel` (or `FieldTitle`) and `FieldDescription` inside it
when placing them beside a `Checkbox` or `Switch` in a horizontal or
responsive `Field`: its presence switches the parent `Field` to top-aligned
(`items-start`) and nudges a direct `role="checkbox"` or `role="radio"` sibling
down 1 px so the box lines up with the first line of text.

## FieldContent.inc alt="A checked checkbox top-aligned beside two stacked lines of text: the medium label Sync notes across devices above the muted description Keep a copy of every folder on your phone and laptop." width=380

A horizontal `Field` pairing a checked `Checkbox` (`ui/components/form.h`)
with `FieldContent` holding `FieldLabel` and `FieldDescription`. Because
`FieldContent` is a direct child of `Field`, the checkbox aligns with the top
line instead of floating in the vertical middle.

## field_label_classes

Returns the default class string for `FieldLabel`, joining `kLabel` (from
`ui/components/label.h`) with `kFieldLabel` at compile time. Call it only when
building a custom `<label>` that should match `FieldLabel` without its
`data-slot="field-label"` attribute.

## field_label_classes.inc

Calls `field_label_classes()` and returns the combined label class string,
carrying the base `Label` typography, `Field` disabled dimming, and the
choice-card rules that activate when a `FieldLabel` wraps a `Field`.

## FieldLabel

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

## FieldLabel.inc alt="A Reply-to address field with a bold label above an email input showing ana@example.com, followed below by a checked checkbox beside the normal-weight label Send a weekly summary" width=360

Uses `FieldLabel` with `LabelProps` (`ui/components/label.h`) twice: first with
`{.for_id = "reply-email"}` keeping the default `font-medium` weight above an
`Input`, and second with `{.for_id = "weekly", .classes = "font-normal"}`
overriding the weight to regular beside a `Checkbox` (`ui/components/form.h`).

## FieldTitle

Builds a heading `div` (`data-slot="field-label"`) with the same 14 px medium
weight and 1.375 line height (`leading-snug`) as `FieldLabel`, and dims to 50%
opacity inside a disabled `Field`. Because it is a `div` rather than a
`<label>`, clicking it does not activate a control. Use it inside a choice card
(where the outer `FieldLabel` is already the `<label>`) or over a group of
controls that no single `for_id` can name.

## FieldTitle.inc alt="A Workspace role heading above the muted line Applies to every folder in this space., with two small buttons side by side below: a filled Editor button and an outline Viewer button" width=360

`FieldTitle` naming a two-button choice built with `Button` from
`ui/components/button.h` (`ButtonSize::Sm`, default filled vs
`ButtonVariant::Outline`) in a `div("flex gap-2", ...)` row. No single input
has an `id` to bind with `FieldLabel`, so `FieldTitle` gives the group a
matching label style.

## FieldDescription

Builds a `<p>` element (`Tag::P`) with `data-slot="field-description"` and
returns its node: 14 px regular muted text on a 21 px line (`leading-normal`,
1.5). It pulls 6 px closer when placed right after a `FieldLegend`
(`-mt-1.5`), pulls 4 px closer when it is the second-to-last child in a field
(`nth-last-2:-mt-1`, such as above a `FieldError`), and resets top margin to 0
when last (`last:mt-0`). Direct link children (`Tag::A`) are underlined 4 px
below the baseline (`underline-offset-4`) and shift to `text-primary-text` on hover.

## FieldDescription.inc alt="An Export slug fieldset with the muted description Used in the file name when you share a folder. pulled closely beneath the heading, a Slug text input showing field-notes, and a muted description below reading Read the naming rules, or leave blank to use the folder title. with Read the naming rules underlined" width=380

Shows `FieldDescription` both directly under a `FieldLegend` and under an
`Input` (`ui/components/input.h`) with a direct `Tag::A` link built via
`el(Tag::A, "", "Read the naming rules")->attr("href", "#rules")`. The link
gets its underline and hover color automatically, and the text after it starts
with a comma so no space sits at the boundary before the link.

## FieldSeparator

Builds a 20 px tall horizontal divider (`div`, `data-slot="field-separator"`)
between fields, with `-8 px` vertical margin (`-my-2`) and a decorative
horizontal `Separator` (`ui/components/layout.h`) centered across its middle.
Without children it sets `data-content="false"` and draws a plain rule. When
children are passed it sets `data-content="true"` and centers them inside a
`Span` (`data-slot="field-separator-content"`, `bg-background px-2
text-muted-foreground`) over the line. Because that label pill uses
`bg-background`, place labeled separators on a `bg-background` surface (or
style the surface to match).

## FieldSeparator.inc alt="An Email text input showing ana@example.com, a horizontal rule with Or continue with centered over it, a full-width outline button labeled Sign in with passkey, a plain horizontal rule below it, and the muted line Passkeys work on this device without a password." width=360

Shows both forms of `FieldSeparator` inside one `FieldGroup`: a labeled rule
(`FieldSeparator({}, "Or continue with")`) separating an `Input`
(`ui/components/input.h`) from a full-width outline `Button`
(`ui/components/button.h`), and a plain rule (`FieldSeparator({})`)
separating the button from a `FieldDescription`.

## FieldErrorProps

Options for `FieldError`:

- `errors` (`Slice<const Str>`, default empty): validation messages shown when
  no children are passed. Duplicates are removed in first-seen order and empty
  strings are skipped when building items. One unique message renders as plain
  text; two or more unique entries render as a bulleted list (`list-disc`).
- `classes` (`Str`, default empty): extra classes merged after the error
  container's defaults (`text-sm font-normal text-destructive`).

## FieldError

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

## type_FieldErrorProps.inc alt="Two invalid form fields stacked: an Email field with red label, red-bordered input showing ana@example.com, and the plain red message Enter an email address.; below it a Password field with red label, red-bordered masked password input, and a red two-item bulleted list reading Use at least 8 characters. and Add one number." width=360

Both automatic formats of `FieldError` using `Slice<const Str>` (`base/array.h`,
a pointer-and-length view over an array): the Email field passes one message
and renders plain text, while the Password field passes three strings with a
duplicate (`"Use at least 8 characters."` repeated) and renders a deduplicated
two-bullet list. Both `Field` and `Input` (`ui/components/input.h`) set
`.invalid = true`.
