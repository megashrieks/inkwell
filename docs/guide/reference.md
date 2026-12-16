# Consumer API reference

Use the header path as the include name with `src` on your include path. Each page pairs declarations with C++ examples. Record listings show the consumer members, not the storage layout. Overloads are separate where their calls differ. Component parts that consume context belong under their corresponding provider. Borrowed inputs must remain live for the lifetime required by the header.

This explicit inventory covers consumer-facing values, UI construction, components, window and input descriptors, and headless tests. Implementation helpers, backing tables, backend loaders, the editor model, codecs, graphics paths, and low-level platform services are outside this edition. An omitted implementation symbol is not a consumer contract.

Start with the [runnable gallery guide](gallery.md) for a complete application workflow. For offline reading, the [combined text](../../llms-full.txt) contains the guide, this index and the same API pages.

## Using the examples

- Components follow three call rules. Every component is called `X({...}, children...)`, as in `Tabs({.default_value = "general"}, TabsList({}, ...))`; `component(Row, RowProps{id})` is for your own components. First come the props, with the classes in `.classes`, then the children; anything that is not a child is a prop, so no class string, text or flag sits between them: `Label({.for_id = "email"}, "Email")` (the text is its child), `Separator({.orientation = Orientation::Vertical})`. A value the parent can control is a prop with its change callback, `.value` with `.on_value_change` (`.on_input` for Input and Textarea; `.open`, `.checked` and `.pressed` likewise): set, it controls, so the component shows it and keeps a change only when the callback stores it; `.default_value` (`.default_open`, `.default_checked`, `.default_pressed`) is where an uncontrolled one starts. In debug, a `.value` that no change can reach (no change callback, and neither `.read_only` nor `.disabled`) is reported once per call site: `Input({.value = "fixed"})` logs "Input: .value with no on_input drops every edit; use .default_value for a starting value".
- A library component call mounts the component: `Tabs({...})` renders `detail::Tabs` as a component of its own, which keeps its hooks' state and sees only the children passed to it. It returns a [`LibraryNode`](../api/ui/tree.md), which takes `->key()` and converts to `Node*` as a child or a return value, but has no element modifiers: `Tabs({})->test_id("x")` does not compile. Put the modifier on an element of yours, as in `div("", Tabs({...}))->test_id("x")`, or call the body in place, `detail::Tabs({...})`, to get the element it renders (its hooks then run in your component). A lambda or `auto` function that returns a library call and is used as a component declares `Node*` as its return type, as the layer examples do: `Node* example(const PresenceProps& p) { return Presence(p, div("", "Shown")); }`. Without it, `component` and `mount` stop with "a component that returns a library call returns Node*: auto X(const P& p) -> Node* { ... }".
- `component(Tabs, {...})` and `component<Tabs>({...})` do not compile: "call library components directly: X({...}, children...)". Write `Tabs({...})`.
- A [`Controlled<Str>`](../api/ui/overlay.md) takes a literal, a `Str` or a `String`. The component copies a `String` when it is called, so a local `String` is fine; a temporary `String` is refused. With `String v = label_for(x);`, `.value = v` compiles, and `.value = label_for(x)` stops with "a temporary String cannot be a controlled value".
- [Buttons](../api/ui/components/button.md) can render directly. Context-dependent [accordion parts](../api/ui/components/accordion.md) render inside the same accordion, as in `Accordion({}, AccordionItem({.value = "a"}, ...))`; rendering the trigger alone does not provide its open state.
- [Callbacks](../api/base/fn.md) copy their captures, not the objects a pointer or reference refers to. Capture [state handles](../api/ui/tree.md) by value when an event can outlive the render.
- Text a callback receives (the `Str` in `on_value_change` or `on_change`, `e.text` in an input handler, a DataTable filter query) is valid only during the call. Copy it to keep it: `.on_value_change = [s](Str v) { s.set(String(v)); }` with `s` a `StateHandle<String>`.
- [Virtual lists](../api/ui/virtual_list.md) ask for an individual row by index. Provide stable identity for reorderable items. Keep source data alive for as long as a stored callback reads it.
- A signature taking an existing document, arena, mounted element, router or font collection assumes a live instance. The example is not permission to retain a borrowed pointer after its owner is destroyed.
- [Charts](../api/ui/components/charts.md) are opt-in. Include `ui/layout.h` before `ui/components/charts.h` for layout observation. Sample slices are consumed during the call; if you set `data_revision`, bump it whenever the input data changes.
- Use [Table](../api/ui/components/table.md) when every row should exist. For a large collection, give [DataTable](../api/ui/components/data_table.md) a bounded height and column definitions that outlive the table. Its callbacks receive item indices, not sorted row numbers.

## Values and storage

- [`base/array.h`](../api/base/array.md): Borrowed slices and growable arrays. [Header](../../src/base/array.h)
- [`base/base.h`](../api/base/base.md): File buffers, synchronization, threads and random values. [Header](../../src/base/base.h)
- [`base/core.h`](../api/base/core.md): Scalar types, arithmetic helpers, diagnostics and the monotonic clock. [Header](../../src/base/core.h)
- [`base/date.h`](../api/base/date.md): Calendar arithmetic, ranges and locale-aware formatting. [Header](../../src/base/date.h)
- [`base/fn.h`](../api/base/fn.md): Inline callbacks and capture storage. [Header](../../src/base/fn.h)
- [`base/hash.h`](../api/base/hash.md): Hashing and key/value maps. [Header](../../src/base/hash.h)
- [`base/math.h`](../api/base/math.md): Coordinates, rectangles and colors. [Header](../../src/base/math.h)
- [`base/memory.h`](../api/base/memory.md): Heap and arena lifetimes. [Header](../../src/base/memory.h)
- [`base/profile.h`](../api/base/profile.md): Profiling zones and counters. [Header](../../src/base/profile.h)
- [`base/str.h`](../api/base/str.md): Borrowed UTF-8 views and owned strings. [Header](../../src/base/str.h)

## Serialization

- [`format/json.h`](../api/format/json.md): Parse, inspect and write JSON. [Header](../../src/format/json.h)
- [`format/markdown.h`](../api/format/markdown.md): Walk a parsed Markdown document or render a size-limited preview. [Header](../../src/format/markdown.h)

## App-facing platform services

- [`platform/platform.h`](../api/platform/platform.md): Application loop, window options, user input and file dialogs. [Header](../../src/platform/platform.h)

## Text and fonts

- [`text/bidi.h`](../api/text/bidi.md): Resolve embedding levels and visual order for mixed-direction text. [Header](../../src/text/bidi.h)
- [`text/boundaries.h`](../api/text/boundaries.md): Move across words and grapheme clusters. [Header](../../src/text/boundaries.h)
- [`text/color_run.h`](../api/text/color_run.md): Color spans at UTF-8 byte offsets. [Header](../../src/text/color_run.h)
- [`text/direction.h`](../api/text/direction.md): Choose a paragraph base direction or infer it from its text. [Header](../../src/text/direction.h)
- [`text/font.h`](../api/text/font.md): Font loading, glyph lookup and metrics. [Header](../../src/text/font.h)
- [`text/fonts.h`](../api/text/fonts.md): System font selection and fallback. [Header](../../src/text/fonts.h)
- [`text/linebreak.h`](../api/text/linebreak.md): Line-breaking opportunities. [Header](../../src/text/linebreak.h)
- [`text/shape.h`](../api/text/shape.md): Shape characters into positioned glyphs. [Header](../../src/text/shape.h)
- [`text/syntax.h`](../api/text/syntax.md): Highlight source and terminal text. [Header](../../src/text/syntax.h)
- [`text/text_block.h`](../api/text/text_block.md): Edit and measure paragraphs. [Header](../../src/text/text_block.h)
- [`text/text_layout.h`](../api/text/text_layout.md): Measure, hit-test and draw text. [Header](../../src/text/text_layout.h)
- [`text/unicode.h`](../api/text/unicode.md): Unicode classes and case mapping. [Header](../../src/text/unicode.h)

## UI construction and interaction

- [`ui/a11y.h`](../api/ui/a11y.md): Inspect roles, accessible names and the accessibility tree. [Header](../../src/ui/a11y.h)
- [`ui/anim.h`](../api/ui/anim.md): Observe motion and keep closing content mounted. [Header](../../src/ui/anim.h)
- [`ui/app_window.h`](../api/ui/app_window.md): Open, show and close an application window. [Header](../../src/ui/app_window.h)
- [`ui/cascade.h`](../api/ui/cascade.md): Style preferences, resolve options and statistics. [Header](../../src/ui/cascade.h)
- [`ui/class_literals.h`](../api/ui/class_literals.md): Combine complete utility-class literals at compile time. [Header](../../src/ui/class_literals.h)
- [`ui/classes.h`](../api/ui/classes.md): Utility-class diagnostics and value parsing. [Header](../../src/ui/classes.h)
- [`ui/dom.h`](../api/ui/dom.md): Inspect elements and handle dispatched events. [Header](../../src/ui/dom.h)
- [`ui/events.h`](../api/ui/events.md): Focus, scrolling, pointer capture and dispatch. [Header](../../src/ui/events.h)
- [`ui/footprint.h`](../api/ui/footprint.md): Inspect memory held by a UI. [Header](../../src/ui/footprint.h)
- [`ui/gesture.h`](../api/ui/gesture.md): Drag thresholds, snapping and momentum. [Header](../../src/ui/gesture.h)
- [`ui/icons.h`](../api/ui/icons.md): Look up named icons and caption glyph IDs. [Header](../../src/ui/icons.h)
- [`ui/images.h`](../api/ui/images.md): Register images and observe load status. [Header](../../src/ui/images.h)
- [`ui/layout.h`](../api/ui/layout.md): Layout statistics and scroll containers. [Header](../../src/ui/layout.h)
- [`ui/overlay.h`](../api/ui/overlay.md): Portals, dismissal, focus scopes and anchor placement. [Header](../../src/ui/overlay.h)
- [`ui/paint.h`](../api/ui/paint.md): Hit testing, local coordinates, scrolling geometry, scrollbar markers and custom scrollbar paint. [Header](../../src/ui/paint.h)
- [`ui/router.h`](../api/ui/router.md): Declare routes, navigate, load data and block transitions. [Header](../../src/ui/router.h)
- [`ui/runtime.h`](../api/ui/runtime.md): Mount a UI, drive frames and apply themes. [Header](../../src/ui/runtime.h)
- [`ui/style.h`](../api/ui/style.md): Computed layout, text and paint values. [Header](../../src/ui/style.h)
- [`ui/testing.h`](../api/ui/testing.md): Query and interact with a private headless screen. [Header](../../src/ui/testing.h)
- [`ui/text_edit.h`](../api/ui/text_edit.md): Selections, editing and undo. [Header](../../src/ui/text_edit.h)
- [`ui/text_input.h`](../api/ui/text_input.md): Text field state, selection and caret controls, and input methods for custom editable elements. [Header](../../src/ui/text_input.h)
- [`ui/theme.h`](../api/ui/theme.md): Palette, theme tokens, named themes and dimensions. [Header](../../src/ui/theme.h)
- [`ui/tree.h`](../api/ui/tree.md): Build nodes, handle events and keep component state. [Header](../../src/ui/tree.h)
- [`ui/virtual_list.h`](../api/ui/virtual_list.md): Windowed rows, selection and virtual tables. [Header](../../src/ui/virtual_list.h)
- [`ui/window.h`](../api/ui/window.md): Observe window state and request window actions. [Header](../../src/ui/window.h)

## Components

- [`ui/components/accordion.h`](../api/ui/components/accordion.md): Accordion items, triggers and collapsible panels. [Header](../../src/ui/components/accordion.h)
- [`ui/components/alert.h`](../api/ui/components/alert.md): Alert components and options. [Header](../../src/ui/components/alert.h)
- [`ui/components/aspect_ratio.h`](../api/ui/components/aspect_ratio.md): Aspect ratio components and options. [Header](../../src/ui/components/aspect_ratio.h)
- [`ui/components/attachment.h`](../api/ui/components/attachment.md): Attachment components and options. [Header](../../src/ui/components/attachment.h)
- [`ui/components/avatar.h`](../api/ui/components/avatar.md): Avatar images, fallbacks and groups. [Header](../../src/ui/components/avatar.h)
- [`ui/components/badge.h`](../api/ui/components/badge.md): Badge components and options. [Header](../../src/ui/components/badge.h)
- [`ui/components/breadcrumb.h`](../api/ui/components/breadcrumb.md): Compose a navigation trail or render one from matched routes. [Header](../../src/ui/components/breadcrumb.h)
- [`ui/components/bubble.h`](../api/ui/components/bubble.md): Bubble components and options. [Header](../../src/ui/components/bubble.h)
- [`ui/components/button.h`](../api/ui/components/button.md): Button sizes, variants and class selection. [Header](../../src/ui/components/button.h)
- [`ui/components/button_group.h`](../api/ui/components/button_group.md): Button group components and options. [Header](../../src/ui/components/button_group.h)
- [`ui/components/calendar.h`](../api/ui/components/calendar.md): Date matching, controlled selections and calendar views. [Header](../../src/ui/components/calendar.h)
- [`ui/components/callout.h`](../api/ui/components/callout.md): Dashed-border callout blocks with variant start accents and icons. [Header](../../src/ui/components/callout.h)
- [`ui/components/card.h`](../api/ui/components/card.md): Card components and options. [Header](../../src/ui/components/card.h)
- [`ui/components/carousel.h`](../api/ui/components/carousel.md): Carousel components and options. [Header](../../src/ui/components/carousel.h)
- [`ui/components/charts.h`](../api/ui/components/charts.md): Plot numeric series on Cartesian or polar axes with optional tooltips and legends. [Header](../../src/ui/components/charts.h)
- [`ui/components/code_block.h`](../api/ui/components/code_block.md): Display code files with syntax highlighting. [Header](../../src/ui/components/code_block.h)
- [`ui/components/command.h`](../api/ui/components/command.md): Search and choose actions from a palette, inline or in a dialog. [Header](../../src/ui/components/command.h)
- [`ui/components/components.h`](../api/ui/components/components.md): Include the public component collection. [Header](../../src/ui/components/components.h)
- [`ui/components/data_table.h`](../api/ui/components/data_table.md): Sort, filter and select virtual rows using stable item keys. [Header](../../src/ui/components/data_table.h)
- [`ui/components/date_picker.h`](../api/ui/components/date_picker.md): Pick a calendar date, range or preset, or enter a date in a text field. [Header](../../src/ui/components/date_picker.h)
- [`ui/components/dialog.h`](../api/ui/components/dialog.md): Dialog, alert dialog and sheet composition. [Header](../../src/ui/components/dialog.h)
- [`ui/components/direction.h`](../api/ui/components/direction.md): Reading direction shared with a subtree's components and their anchored content. [Header](../../src/ui/components/direction.h)
- [`ui/components/empty.h`](../api/ui/components/empty.md): Empty components and options. [Header](../../src/ui/components/empty.h)
- [`ui/components/feedback.h`](../api/ui/components/feedback.md): Loading spinners and skeletons. [Header](../../src/ui/components/feedback.h)
- [`ui/components/field.h`](../api/ui/components/field.md): Form field groups, labels, descriptions and errors. [Header](../../src/ui/components/field.h)
- [`ui/components/form.h`](../api/ui/components/form.md): Controlled and uncontrolled checkboxes and switches. [Header](../../src/ui/components/form.h)
- [`ui/components/hover_card.h`](../api/ui/components/hover_card.md): Hover card components and options. [Header](../../src/ui/components/hover_card.h)
- [`ui/components/input.h`](../api/ui/components/input.md): Input components and options. [Header](../../src/ui/components/input.h)
- [`ui/components/input_group.h`](../api/ui/components/input_group.md): Input group components and options. [Header](../../src/ui/components/input_group.h)
- [`ui/components/item.h`](../api/ui/components/item.md): Item components and options. [Header](../../src/ui/components/item.h)
- [`ui/components/kbd.h`](../api/ui/components/kbd.md): Kbd components and options. [Header](../../src/ui/components/kbd.h)
- [`ui/components/label.h`](../api/ui/components/label.md): Associate text with an input. [Header](../../src/ui/components/label.h)
- [`ui/components/layout.h`](../api/ui/components/layout.md): Separators and scroll areas. [Header](../../src/ui/components/layout.h)
- [`ui/components/marker.h`](../api/ui/components/marker.md): Marker components and options. [Header](../../src/ui/components/marker.h)
- [`ui/components/menu.h`](../api/ui/components/menu.md): Dropdown and context menus, items and submenus. [Header](../../src/ui/components/menu.h)
- [`ui/components/menubar.h`](../api/ui/components/menubar.md): Compose keyboard-operated application menus from triggers, items and submenus. [Header](../../src/ui/components/menubar.h)
- [`ui/components/message.h`](../api/ui/components/message.md): Message components and options. [Header](../../src/ui/components/message.h)
- [`ui/components/message_scroller.h`](../api/ui/components/message_scroller.md): Message scroller components and options. [Header](../../src/ui/components/message_scroller.h)
- [`ui/components/multi_select.h`](../api/ui/components/multi_select.md): Pill-based multi-select combobox with inline search, removal, and optional custom tags. [Header](../../src/ui/components/multi_select.h)
- [`ui/components/native_select.h`](../api/ui/components/native_select.md): Native select components and options. [Header](../../src/ui/components/native_select.h)
- [`ui/components/navigation_menu.h`](../api/ui/components/navigation_menu.md): Group navigation links under triggers with a shared or per-item viewport. [Header](../../src/ui/components/navigation_menu.h)
- [`ui/components/otp_input.h`](../api/ui/components/otp_input.md): Otp input components and options. [Header](../../src/ui/components/otp_input.h)
- [`ui/components/pagination.h`](../api/ui/components/pagination.md): Link to pages directly or render a controlled paginator. [Header](../../src/ui/components/pagination.h)
- [`ui/components/popover.h`](../api/ui/components/popover.md): Popover components and options. [Header](../../src/ui/components/popover.h)
- [`ui/components/progress.h`](../api/ui/components/progress.md): Progress components and options. [Header](../../src/ui/components/progress.h)
- [`ui/components/questionnaire.h`](../api/ui/components/questionnaire.md): Questionnaire components and options. [Header](../../src/ui/components/questionnaire.h)
- [`ui/components/radio_group.h`](../api/ui/components/radio_group.md): Radio group components and options. [Header](../../src/ui/components/radio_group.h)
- [`ui/components/range_slider.h`](../api/ui/components/range_slider.md): Range slider components and options. [Header](../../src/ui/components/range_slider.h)
- [`ui/components/resizable.h`](../api/ui/components/resizable.md): Resizable panel groups with draggable dividers. [Header](../../src/ui/components/resizable.h)
- [`ui/components/roving_focus.h`](../api/ui/components/roving_focus.md): Orientation shared by separators, button groups and keyboard-navigable groups. [Header](../../src/ui/components/roving_focus.h)
- [`ui/components/select.h`](../api/ui/components/select.md): Select an option from a keyboard-navigable popup and submit its value by name. [Header](../../src/ui/components/select.h)
- [`ui/components/shimmer.h`](../api/ui/components/shimmer.md): Shimmer components and options. [Header](../../src/ui/components/shimmer.h)
- [`ui/components/sidebar.h`](../api/ui/components/sidebar.md): Sidebar components and options. [Header](../../src/ui/components/sidebar.h)
- [`ui/components/slider.h`](../api/ui/components/slider.md): Slider components and options. [Header](../../src/ui/components/slider.h)
- [`ui/components/table.h`](../api/ui/components/table.md): Build a captioned native table with header, body and footer groups. [Header](../../src/ui/components/table.h)
- [`ui/components/tabs.h`](../api/ui/components/tabs.md): Tabs components and options. [Header](../../src/ui/components/tabs.h)
- [`ui/components/textarea.h`](../api/ui/components/textarea.md): Textarea components and options. [Header](../../src/ui/components/textarea.h)
- [`ui/components/theme_picker.h`](../api/ui/components/theme_picker.md): Preview and choose a color theme and its light or dark mode. [Header](../../src/ui/components/theme_picker.h)
- [`ui/components/titlebar.h`](../api/ui/components/titlebar.md): Titlebar components and options. [Header](../../src/ui/components/titlebar.h)
- [`ui/components/toaster.h`](../api/ui/components/toaster.md): Show, update and dismiss notifications. [Header](../../src/ui/components/toaster.h)
- [`ui/components/toggle.h`](../api/ui/components/toggle.md): Toggle components and options. [Header](../../src/ui/components/toggle.h)
- [`ui/components/toggle_group.h`](../api/ui/components/toggle_group.md): Toggle group components and options. [Header](../../src/ui/components/toggle_group.h)
- [`ui/components/tooltip.h`](../api/ui/components/tooltip.md): Tooltip components and options. [Header](../../src/ui/components/tooltip.h)
- [`ui/components/trace.h`](../api/ui/components/trace.md): Trace components and options. [Header](../../src/ui/components/trace.h)
