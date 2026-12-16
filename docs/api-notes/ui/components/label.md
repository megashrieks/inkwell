Form control caption (`<label data-slot="label">`, `Tag::Label`) that names a
labelable control either by `for_id` (HTML `for` attribute) or by wrapping
the control directly. Clicking the label (outside an interactive descendant
such as a nested control or `<a href>`) resolves the target control
(`Tag::Input`, `Tag::TextArea`, or `Tag::Button`, including `Checkbox`,
`Switch`, and `RadioGroupItem`), moves focus to it, and dispatches a click so
text fields take focus and toggles flip.

Captions inherit surface foreground ink (`text-sm font-medium leading-[1.35]
select-none`) and dim automatically to 70% opacity when disabled: either
after a disabled sibling carrying `.peer` (`peer-disabled:opacity-70
peer-disabled:cursor-not-allowed`, built into `Checkbox` and `Switch`), or
inside an ancestor `.group` with `data-disabled="true"`
(`group-data-[disabled=true]:opacity-70
group-data-[disabled=true]:pointer-events-none`). The accessibility tree also
uses `Label` text as the associated control's accessible name. Examples below
pair `Label` with `Input`, `Checkbox`, `div`, and `el`.

## LabelProps

Configuration struct for `Label(p, ...)`:

- `for_id`: element `id` of the control this label names, emitted as the
  HTML `for` attribute only when non-empty. Leave empty when wrapping the
  control inside the `Label` (click activation and accessible naming then
  pick the first labelable descendant).
- `classes`: utility classes merged last over `kLabel` via `detail::merge`
  (for example `"sr-only"` for screen-reader-only captions, custom spacing,
  or uppercase metadata styling).

## Label

Builder `Label(const LabelProps& p, children...)` emitting
`<label data-slot="label">` with `flex items-center gap-1.5 font-medium
text-sm leading-[1.35] select-none` plus peer-disabled and group-disabled
rules. Sets `for="<for_id>"` when `p.for_id` is non-empty and returns the
mutable `Node*` for extra attributes or handlers.

## type_LabelProps.inc alt="Three labeled controls stacked vertically: an uppercase muted Workspace email label above an empty email input showing placeholder you@example.com, a wrapping label holding a checked checkbox beside Enable desktop alerts, and a dimmed disabled group showing Archived key above a disabled input containing ink_live_9842" width=360

Demonstrates all three `LabelProps` patterns: pairing `for_id` with custom
`classes` above an `Input`, omitting `for_id` to wrap a checked `Checkbox`
and caption (`Tag::Span` via `el`), and dimming a label automatically
inside a `.group` container carrying `data-disabled="true"`.
