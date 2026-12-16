# Build a UI with the gallery

The gallery is an app that comes with the library. It has a page for each
[component](glossary.md#component): buttons, switches, forms, dialogs, lists
and more. Every page runs real code, and this guide shows you that code, one
idea at a time.

Each section names a gallery page, shows a small example, says what it draws
and links to the full source. You can read the sections in any order. If you
have not built an app yet, start with [your first app](keyed-list.md). The
[glossary](glossary.md) explains the words these pages use.

## Open the gallery

The gallery builds with the rest of the library. In PowerShell, in the folder
that holds `build.bat`, run:

```powershell
.\build.bat
$g = '.\build\debug\gallery.exe'
& $g --route /switch
```

The first line builds the library, the gallery and the other apps, then runs
the tests. The second line keeps the gallery's path in `$g`, so each section
below can say `& $g --route /form` to open another page. The third line opens
the gallery on its Switch page.

On Linux or macOS, run `./build.sh`, then `./build/debug/gallery --route /switch`.

The gallery's `main` is in [gallery.cpp](../../apps/gallery/gallery.cpp). It
opens its window the way [step 5 of the tutorial](keyed-list.md#step-5-open-a-window)
does. It mounts the root component before it shows the window, so the first
frame already has content. Do the same in your app.

## A switch and its label

The first example on the Switch page is `SwitchDemo`: a switch named Airplane
Mode. It is a [component](glossary.md#component) made of three calls.

`div(...)` makes a plain box that holds the other parts. Its
[class names](glossary.md#class-names) are `flex items-center space-x-2`.
`flex` puts the parts in a row, `items-center` lines up their middles, and
`space-x-2` leaves 8 pixels between them: the number counts steps of 4
pixels.

`Switch({.id = "airplane-mode"})` draws the switch and gives it an ID.
`Label({.for_id = "airplane-mode"}, "Airplane Mode")` draws the words and ties them to
the control with that ID. The word `inline` is there because the gallery
defines the function in a header file; your own `.cpp` file does not need it.

```cpp preview=SwitchDemo alt="A switch in the off position, with the words Airplane Mode to its right"
inline Node* SwitchDemo() {
  return div("flex items-center space-x-2", Switch({.id = "airplane-mode"}),
                Label({.for_id = "airplane-mode"}, "Airplane Mode"));
}
```

The picture shows the switch, off, with its label. Click the switch or the
words Airplane Mode: both flip the same switch, because the label points at
the ID `airplane-mode`.

Point a label at the control's ID, not at its text. A settings page may have
two switches that both say Enabled, but their IDs differ. The full page,
with a small switch and a disabled one, is in
[switch_demo.h](../../apps/gallery/switch_demo.h).

## Buttons

Run `& $g --route /button` to see every button the library draws. Here we
build one row of them, for the bottom of a settings page.

`SettingsActions` puts four buttons in a row with `div`. Its `gap-2`
leaves 8 pixels between them, as `space-x-2` does above.
`Button({...}, "Save changes")` draws a button with the text Save changes.
The [props](glossary.md#props) in braces choose how it looks: `.variant` picks
the style, `.size` the height, and `.disabled = true` turns the button off.
`ButtonSize sm = ButtonSize::Sm` keeps the small size in a short name, so each
button fits on one or two lines.

```cpp preview=SettingsActions alt="Four small buttons in a row: Save changes with a solid face, Cancel with an outline, Delete account with a colored line along its bottom edge, and a gray Export"
Node* SettingsActions() {
  ButtonSize sm = ButtonSize::Sm;
  return div("flex items-center gap-2",
                Button({.size = sm}, "Save changes"),
                Button({.variant = ButtonVariant::Outline, .size = sm},
                       "Cancel"),
                Button({.variant = ButtonVariant::Destructive, .size = sm},
                       "Delete account"),
                Button({.size = sm, .disabled = true}, "Export"));
}
```

Save changes has a solid face: it is the main action. Cancel has a thin
outline, for the other choice. Delete account has a colored line along its
bottom edge, to warn that it cannot be undone. Export is disabled: its face
and its text turn gray, and a click does nothing.

Each size has a fixed height. `ButtonSize::Xs` is 28 pixels tall, `Sm` 34,
`Default` 40 and `Lg` 48. Use Xs in a dense table row, Sm in a toolbar,
Default in a form, and Lg for one big action on its own, like Sign up on a
start screen.

The sizes `Icon`, `IconXs`, `IconSm` and `IconLg` make square buttons for an
icon alone. [Icons](#icons) shows how to give such a button a name.

Press Tab and a ring 2 pixels wide appears around the focused button, 1 pixel
away from its edge. The colors, corners and spacing all come from the
[theme](../theme.md).

## Remember a choice

Run `& $g --route /form` and tick the first check box. The page remembers the
tick in [state](glossary.md#state): data a component keeps from one
[render](glossary.md#render) to the next. Our example is a setting that turns
a weekly email on or off.

`use_state(true)` is a [hook](glossary.md#hook): it creates a value that
starts as `true` and keeps it between renders. It returns a
`StateHandle<bool>`, here named `on`. `on.get()` reads the value, and
`on.set(v)` stores a new one and renders `WeeklyEmail` again.

`Switch` shows `on.get()` through `.checked`. Its `.on_checked_change` prop is an
[event handler](glossary.md#event-handler): `Switch` calls it with the new
value when you flip it. `Label` names the switch. `txt(classes, text)`
draws one line of text: the note under the switch. `text-sm` makes the
note's text a little smaller, 14 pixels instead of 16, and
`text-muted-foreground` makes it gray.

The outer box is a column, `flex flex-col`: `flex-col` turns the row that
`flex` makes into a column. Its `gap-2` puts the note 8 pixels below the
inner box, which holds the switch and its label in a row.

```cpp preview=WeeklyEmail alt="A switch in the on position labeled Weekly summary email, above the gray note Every Monday at 9:00."
Node* WeeklyEmail() {
  StateHandle<bool> on = use_state(true);
  Str note = "We will not email you.";
  if (on.get()) note = "Every Monday at 9:00.";
  return div("flex flex-col gap-2",
                div("flex items-center gap-2",
                       Switch({.checked = on.get(),
                                   .id = "weekly",
                                   .on_checked_change = [on](bool v) { on.set(v); }}),
                       Label({.for_id = "weekly"}, "Weekly summary email")),
                txt("text-sm text-muted-foreground", note));
}
```

The switch starts on, so the note says Every Monday at 9:00. Flip it off and
`on.set(false)` runs: `WeeklyEmail` renders again, and the note says We will
not email you.

The handler copies the handle with `[on]`. The click comes long after
`WeeklyEmail` has returned, and a copy of the handle still works then.

The form page works the same way. In [FormDemo](../../apps/gallery/form_demo.h),
`StateHandle<bool> terms = use_state(false);` keeps the tick, the check box
reads `terms.get()`, and its handler calls `terms.set(on)`.

## Lists and keys

A list draws one row for each item. When the items move, each row's state must
move with its item. A [key](glossary.md#key) makes that happen.

Our list has two rows, for the records with the IDs 17 and 42. `RowProps`
holds a record's ID. `Row` draws the record as a button that counts its
clicks, kept with `use_state(0u)`. `fmt` makes the button's text the way
`printf` does: `Row 17, clicks: 0`.

`Rows` keeps one more state: whether the list is reversed. `order` holds both
orders, and `ids` points at one of them, a list of two IDs. `map(ids, f)`
calls `f` for each ID. In it, `component(Row, RowProps{id})` makes a `Row` with its
own state, and `->key(id)` gives that `Row` its key. `div` stacks the
Reverse button and the rows in a column, `flex flex-col`, 8 pixels apart. A
column stretches each button to its full width, and `items-start` keeps each
one as wide as its text.

This example is a complete file: the lines at the top include the two headers
it uses and open the library's namespaces.

```cpp preview=Rows alt="A Reverse button above two outlined buttons that read Row 17, clicks: 0 and Row 42, clicks: 0"
#include "ui/tree.h"
#include "ui/components/button.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

struct RowProps {
  u32 id;
};

Node* Row(const RowProps& p) {
  StateHandle<u32> clicks = use_state(0u);
  return Button({.variant = ButtonVariant::Outline,
                 .on_click = [clicks] { clicks.set(clicks.get() + 1); }},
                fmt("Row %u, clicks: %u", p.id, clicks.get()));
}

Node* Rows() {
  StateHandle<bool> reversed = use_state(false);
  const u32 order[][2] = {{17, 42}, {42, 17}};
  Slice<const u32> ids{order[reversed.get()], 2};
  Node* rows = map(ids, [&](u32 id) {
    return component(Row, RowProps{id})->key(id);
  });
  auto flip = [reversed] { reversed.set(!reversed.get()); };
  return div("flex flex-col items-start gap-2",
                Button({.on_click = flip}, "Reverse"), rows);
}
```

The picture shows the list before any click. In the running app, click
**Row 42, clicks: 0** once, then click **Reverse**. Row 42 moves to the top
and still reads **Row 42, clicks: 1**: its `Row`, with its count, moved with
its key.

Use a key that stays with the record, like a database ID. Do not use the
row's position: after a reverse, position 0 holds the other record, and the
count would stay at the top.

Put the key on what `component` returns, the `Row`, not on the button inside it.
Two rows in one list must not share a key.

A reorder that keeps the number of rows, like this reverse, may not warn you
even when unkeyed state moves. A debug build does print a message for the
mistakes below. These are complete messages from the
[state diagnostic fixtures](../../tests/test_ui_state_diagnostics.cpp). In
your app, the [renderer](../../src/ui/tree.cpp) fills in your component IDs,
props types, hook index and source lines.

| Misuse | Actual debug diagnostic | Fix |
|---|---|---|
| Remove the first of several rows that keep state and have no key. The rows come from `repeat(n, f)`, which calls `f` once for each index from 0 to n - 1. The rows left match by position. | `ui: component #1 [P = iw::test_ui_state_diagnostics::ListProps] (creator hook at tests\test_ui_state_diagnostics.cpp:72) changed an unkeyed list of component #4 [P = iw::test_ui_state_diagnostics::RowProps] (row hook at tests\test_ui_state_diagnostics.cpp:63); state may move to another row: add ->key(id)` | Return `component(Row, RowProps{id})->key(id)` for each record, as above. |
| Call two hooks in one order on the first render and in the other order later. | `ui: component #1 [P = iw::test_ui_state_diagnostics::SiteSwapProps] changed hook order or count at index 1; first hook at tests\test_ui_state_diagnostics.cpp:344; keep hooks in a consistent order` | Call the hooks in the same order on every render, and use an `if` on their values instead. The location points to the component's first hook. |

## Timers and callbacks

Run `& $g --route /progress`. The bar starts at 13 percent and moves to 66
half a second later. `ProgressDemo` does that with two hooks and one
component.

`use_state(13.0f)` keeps the bar's value. `use_timeout(f, 500)` calls
`f` once, 500 milliseconds after the component first appears.
`Progress({...})` draws the bar: `.value` sets how full it is, and
`.classes = "w-[60%]"` makes it 60 percent as wide as the box around it. In
the picture that box is 480 pixels wide, so the bar is 288.

```cpp preview=ProgressDemo width=480 alt="A progress bar, two thirds full"
inline Node* ProgressDemo() {
  StateHandle<f32> progress = use_state(13.0f);
  use_timeout([progress] { progress.set(66); }, 500);
  return Progress({.value = progress.get(), .classes = "w-[60%]"});
}
```

The picture shows the bar after the timer has run, at 66. The timer's
function runs half a second after `ProgressDemo` has returned, so it copies
the handle with `[progress]`. Here is what a stored function may keep.

Copy a state handle or an ID into it. A reference to a local variable, as in
`[&progress]`, compiles, but the variable is gone when the timer fires.
Copying a pointer does not keep what it points at alive either.

Keep related fields in state, and capture the state's handle. Do not copy a
string that owns its text into the function.

[Fn](../../src/base/fn.h), the type that holds these functions, stores what
they capture inside itself. It checks the size and kind of each capture when
you compile, but it cannot check whether what they point at still exists. It
holds 32 bytes of captures by default: that is the room for the captures, not
the size of the whole `Fn`.

| Misuse | What to look for | Fix |
|---|---|---|
| Capture more bytes than fit | Compile error: `Fn: captures too large, capture ids instead of objects` | Put the data in component state and capture its handle. |
| Capture an owning string by value | Compile error: `String does not copy implicitly: call .clone() for a copy; in a callback, capture a state handle or an id instead (Fn captures must be trivially copyable)` | Store the string in the state object, as [SignUpForm](../../apps/gallery/input_demo.h) does, and capture the state handle. |
| Keep the `Str` a callback receives (`on_value_change`, a filter query) after the call returns | No compile-time or debug check: the text is borrowed for the call and its bytes are reused, so a stored `Str` later shows other text. | Copy it during the call: `.on_value_change = [s](Str v) { s.set(String(v)); }` with `s` a `StateHandle<String>`. |
| Capture a render local by reference and read it after return | No compile-time lifetime check; a sanitized debug run can report `stack-use-after-return`. | Capture the handle by value, as in `[progress]` above. |

## Style with class names

Class names set how an element looks: its size, color, spacing and
[layout](glossary.md#layout). You pass them as the first string of `div`,
or of `el`, its general form. `el(Tag::P, classes, children...)` makes
an element of the tag you name: `Tag::P` for a paragraph, `Tag::H2` for a
heading. `div(...)` is short for `el(Tag::Div, ...)`.

Run `& $g --route /typography` and find the **Field notes** recipe. In it,
[FieldNotes](../../apps/gallery/recipes/typography_text.inc) writes
`el(Tag::P, "text-xl text-muted-foreground", "A pocket guide to identifying tracks.")`.
The tag says what the text is: a paragraph. The class names say how it looks:
`text-xl` makes it large, and `text-muted-foreground` gives it the theme's
gray. The Recipes panel shows the same source that draws the page.

Write each set of class names out in full, and choose between them with an
`if`, as step 2 of the tutorial does with `look`. Do not build a class name
from pieces while the app runs.

For a block of text with headings, paragraphs and code, like a help page, put
`typeset` on the box around it. Its elements then need no class names of
their own.

```cpp body preview=Example alt="The heading Open a page above the sentence Start the gallery with --route /form to open the form, with --route /form on a shaded background"
return el(Tag::Article, "typeset",
             el(Tag::H2, "", "Open a page"),
             el(Tag::P, "", "Start the gallery with ",
                   el(Tag::Code, "", "--route /form"), " to open the form."));
```

The picture shows the heading larger and bolder than the sentence, and
`--route /form` on a shaded surface. Nothing in the code sets those looks:
`typeset` gives them to the heading and the code inside the article.

Here is what `typeset` gives the elements inside it:

- Headings from H1 to H4 get sizes relative to the text around them.
- Every block after the first gets space above it.
- Lists and quotes are indented, links are underlined, inline code gets a
  shaded surface, and table cells get padding.
- Inline code wraps as one box, so its surface never covers the words before
  it. Code inside a `Tag::Pre` keeps its plain preformatted look.

Here is what it leaves to you:

- The article's own text size and width. Write `"typeset text-lg"` for
  larger body text.
- List markers and table columns. Lists and tables use the layout the
  platform gives them; `typeset` does not draw markers or line up columns.
- Lead, large or muted text. Give those elements their own classes, such as
  `text-xl`. A `Tag::Small` element keeps its usual smaller size.

Your own classes win over the preset:

- A class on a child beats it. An H2 with `text-sm` gets the small size, and
  the line height of `text-sm` too.
- Spacing you write, such as `space-y-0` on the article, beats the preset's
  space on the children it matches.
- Lists and quotes indent from the side where the text starts, so from the
  right in a right-to-left language. On such a quote, `border-s-4 ps-2`
  replaces the preset's right border and padding; `border-l-4 pl-2` adds a
  left edge and keeps the right one.

When the window is resized, an article with `typeset w-[50vw]` changes width,
but the heading styles are not worked out again. Add `[&_h2]:w-[25vw]` to the
article and the H2 widths follow the window too. Without `typeset`, every
element keeps its plain default style.

The **Styled runs** recipe,
[StyledRuns](../../apps/gallery/recipes/typography_runs.inc), styles words
inside one paragraph. `txt("", note, {runs, IW_COUNT(runs)})` takes
[ColorRun](../api/text/color_run.md) byte ranges of its UTF-8 text, and a run
sets only what it changes: `.weight = text::kRunBolder` makes a word one
weight step bolder, `.family = text::RunFamily::Mono` sets it in the theme's
code font, `.position = text::RunPosition::Sub` lowers a digit, and
`.strike = 1` or `.underline = 1` draws a line in the run's color. Fields
left at zero keep the paragraph's color, weight and font. Colors, the
oblique slant and lines only repaint; weight, family, italic and position
lay the text out again.

To show that a box holds more than fits, put `scroll-fade-y` on the box that
scrolls: `div("h-32 overflow-y-auto bg-card scroll-fade-y", rows)`. At the
top, the bottom edge fades. In the middle both edges fade, and at the end only
the top one. When everything fits, nothing fades.

Each fade is at most 16 pixels tall, and at most half the height inside the
box's border: a box 20 pixels tall gets fades of 10 pixels at most. Near the
end of the scroll, a fade shrinks to what is left to scroll: with 5 pixels
left, it is 5 pixels tall. A fade that would round to 0 pixels, lie outside
the window or hide behind a rounded corner is not drawn.

The fade blends into the scrolling box's background, so give the box a solid
one, like `bg-card`. A box without one blends into the nearest solid parent,
or into the window's background. The fade does not change which element is on
top or which one gets a click, and you need no extra element or scroll
handler for it. If raised children should draw under the box's own border
and shadow, add `isolate` to the box.

To center a label's capitals in a row, trim the label's box to its glyphs.
In an `items-center` row,
`txt("min-w-0 overflow-x-clip text-ellipsis whitespace-nowrap text-box-trim-both text-box-edge-cap", name)`
leaves as much space above the capitals as below the baseline. The
`text-box-trim-*` classes pick the ends: `start` removes the space above the
first line, `end` the space below the last shown line (with `line-clamp-2`,
the second line), `both` both ends, and `none`, the default, neither. The
`text-box-edge-*` classes pick where a trim cuts: `text-box-edge-text`, the
default, keeps the font's ascent and descent and removes only the
half-leading; `text-box-edge-cap` cuts to the cap height above and the
baseline below. At 14 pixels with `leading-5`, the label's box is 20 logical
pixels tall; trimmed to the cap edge it is 10, the height of the capitals in
a face whose cap height is 0.7 em. The cap height comes from the font's
primary face, so a file name drawn in a fallback face, such as a Japanese
one, gets the same box as a Latin name. Descenders and accents still paint
outside the trimmed box. A text's own `truncate` or `overflow-hidden` does not
cut them; only an ancestor's clip does. The edge is inherited but the trim is
not, and only a text element's own lines are trimmed:
`div("text-box-trim-both", txt("", "Report"))` trims nothing. Text inputs
and text areas ignore both classes.

## Layout

[Layout](glossary.md#layout) is where each box goes and how big it is. You set
it with class names on the box that holds the children. Run
`& $g --route /form` and make the window narrower: its two columns become one.

`ProfileSettings` is a settings page with two groups. The outer `div` has
`grid gap-8 md:grid-cols-2`: a grid with 32 pixels between its cells, and two
columns when the window is at least 768 pixels wide. The first group stacks a
`Label` above an `Input`, a one-line text field, in a column 8 pixels apart.
The `Input` takes its own class names in `.classes`: `w-56` makes it 224
pixels wide. The second group puts a `Switch` and its label in a row.

```cpp preview=ProfileSettings alt="Two columns: on the left the label Name above a text field with the hint Alex, on the right a switch labeled Show my profile"
Node* ProfileSettings() {
  return div(
      "grid gap-8 md:grid-cols-2",
      div("flex flex-col gap-2", Label({.for_id = "name"}, "Name"),
             Input({.classes = "w-56", .placeholder = "Alex", .id = "name"})),
      div("flex items-center gap-2", Switch({.id = "public"}),
             Label({.for_id = "public"}, "Show my profile")));
}
```

The picture is 960 pixels wide, so the two groups sit side by side. In a
window narrower than 768 pixels, `md:grid-cols-2` stops applying and the
switch moves under the name field. Without `w-56`, the field would fill its
column.

Set the gap on the parent, not a margin on each child. A third group added to
the grid then gets the same 32 pixels. In
[FormDemo](../../apps/gallery/form_demo.h), each column uses
`flex flex-col gap-6` to stack its groups 24 pixels apart.

## Keyboard

Every control works from the keyboard. Tab moves the focus from control to
control, and a ring shows where it is. Some controls use more keys: in a group
of radio buttons, the arrow keys move the choice.

`Density` is a setting with three choices: how much room each row of a list
gets. `RadioGroupProps` sets up the group: `.default_value = "comfortable"` is
the choice at the start, and `.label` names the group for screen readers.
`RadioGroupItemProps` sets up one choice, with its `.value` and its `.id`.

`density_option` is a small helper that draws one choice: a radio button and
its `Label`. `RadioGroup(props, children...)` takes its choices directly as
children after its props, and `RadioGroupItem(item)` draws one radio
button. `div` puts each button and its label in a row, with 12 pixels
between them, `gap-3`.

```cpp shots="Keyboard focus=Density focus=#comfortable" alt="Three radio buttons, Default, Comfortable and Compact, with Comfortable chosen and a focus ring around it"
Node* density_option(Str value, Str label) {
  RadioGroupItemProps item{.value = value, .id = value};
  return div("flex items-center gap-3", RadioGroupItem(item),
                Label({.for_id = value}, label));
}

Node* Density() {
  return RadioGroup(RadioGroupProps{.default_value = "comfortable",
                                    .label = "Density"},
                    density_option("default", "Default"),
                    density_option("comfortable", "Comfortable"),
                    density_option("compact", "Compact"));
}
```

The picture shows the group after one press of Tab: the focus lands on the
current choice, Comfortable. Press the Down arrow and Compact becomes the
choice. Press the Up arrow twice and you reach Default.

Clicking a label also picks its choice, because each label points at its
radio button's ID. In the gallery's horizontal group,
`.orientation = Orientation::Horizontal` makes only the Left and Right arrows
move the choice; its `flex gap-6` classes only change where the choices sit.
See [RadioGroupHorizontal](../../apps/gallery/radio_group_demo.h), and run
`& $g --route /radio-group`.

## Text input

An `Input` is a one-line text field. Run `& $g --route /sign-up`, submit the
empty form, then type a username: the form checks it again as you type.

`NewTask` is the top of a to-do list: a field for the title and an Add button.
The title lives in a `StateHandle<String>`, made with
`use_state(String())`. `String` is the library's text that owns its bytes
and can grow; `String()` is an empty one.

`.on_input` is called each time the text changes, with an `Event&` whose
`e.text` holds the new text. The handler copies it with `String(e.text)`,
because `e.text` is only valid during the call. `Button` gets
`.disabled = title.get().len() == 0`, so it is off while the title is empty.

```cpp preview=NewTask alt="An empty text field with the hint New task, beside a gray Add button"
Node* NewTask() {
  StateHandle<String> title = use_state(String());
  auto typed = [title](Event& e) { title.set(String(e.text)); };
  return div("flex items-center gap-2",
                Input({.classes = "w-56", .placeholder = "New task",
                           .on_input = typed}),
                Button({.disabled = title.get().len() == 0}, "Add"));
}
```

The picture shows the empty field and the gray Add button. Type a letter and
the button turns on: `typed` stored the text, `NewTask` rendered again, and
`len()` was no longer 0. Delete the letter and the button turns off.

Keep the owned `String`, not a view into the event. To keep a second,
separate copy, write `String saved = title.get().clone();`. A `String` never
copies itself without `.clone()`.

`len()` counts bytes, for a `String` and for its `Str` view alike. The text
`"Milk"` has 4. Most letters with an accent take 2 bytes, so a four-letter
word with one accented letter has 5.

The sign-up form keeps all its fields this way. In
[SignUpForm](../../apps/gallery/input_demo.h),
`.on_input = set(s, &SignUp::name)` copies the text into one field of its
state. The form reads that state to choose the error style and message.

## Images

Run `& $g --route /images`, then press **Try invalid image** and
**Show image** to switch between a broken image and the picture.
[ImagesDemo and gallery_picture](../../apps/gallery/images_demo.h) show a
placeholder while the gallery's artwork worker is still making the JPEG.

When the JPEG is ready, the demo registers its bytes under a name and draws
them with `img(classes, src, alt)`. The `alt` text names the picture for
screen readers; leave it empty for a picture that only decorates.
`use_image_status(src)` tells you whether the image has loaded, so you
can show the placeholder until then.

The demo shares each registration between all the places that show the
image. It unregisters the image when the last of them goes away, so removing
one image does not break another.

## Icons

`icon(classes, icon)` draws one of the library's icons, such as
`icons::Mail` or `icons::Plus`. Put it inside a `Button`, before the text.

`TaskToolbar` has two buttons: one with an icon and text, and one with an
icon alone. A button with only an icon has no words for a screen reader, so
`->aria("label", "Add task")` gives it a name.

```cpp preview=TaskToolbar alt="An outlined button with an envelope icon and the text Email list, beside a square button with a plus sign"
Node* TaskToolbar() {
  return div("flex items-center gap-2",
                Button({.variant = ButtonVariant::Outline},
                       icon("", icons::Mail), "Email list"),
                Button({.size = ButtonSize::Icon}, icon("", icons::Plus))
                    ->aria("label", "Add task"));
}
```

The picture shows both buttons. Name an icon button after what it does, Add
task, not after its shape, plus. The
[Button page](../../apps/gallery/button_demo.h) has an icon button in every
size: run `& $g --route /button` to see them.

## Overlays

A dialog is a box that opens over the page. Run `& $g --route /dialog`,
click **Open Dialog**, then click **Cancel**.

[DialogEditProfile](../../apps/gallery/dialog_demo.h) puts a `DialogTrigger`
and a `DialogContent` inside one `Dialog`. The trigger holds the button that
opens the dialog. The content holds a title, a description, the fields and a
footer.

The Cancel button sits inside `DialogClose`, which closes the dialog for you.
Your form then needs no open or closed flag of its own.

## Animation

Run `& $g --route /motion`. Under **Enter and exit**, press
**Show notification**, then **Dismiss notification**: the notification fades
out instead of vanishing.

[Notification and MotionDemo](../../apps/gallery/anim_demo.h) keep two facts
apart. `p.open` says whether the notification should show. `pr.mounted` says
whether it should still be on the page, and it stays true until the exit
animation ends. `use_presence` works out the second fact from the first.

Call `use_presence` on every render, bind `pr.ref` to the element that
animates, and use `pr.open` for its state attribute. If you removed the
element the moment it was dismissed, it would skip its exit animation.

## Router

Run `& $g --route /input`, choose another link in the sidebar, then go back.
In [routes.h](../../apps/gallery/routes.h), the route table maps each path,
such as `/input`, to a page component.

`Sidebar` links to the routes. `PageArea` draws `Outlet()`, the current
page, inside the main area that scrolls. Wrap the whole app in
`RouterProvider`, as [Gallery](../../apps/gallery/gallery_app.h) does, so a
click on a link changes the page in the same window.

The gallery passes the router to its root component in the props. Keep the
router alive until the UI is destroyed: the gallery's `main` creates it
before it mounts the root.

## Title bar

Run `& $g --route /titlebar`. Look at the window state, then switch the title
bar, on a system that lets an app draw its own.

In [TitleBarDemo](../../apps/gallery/titlebar_demo.h), `use_window_frame()`
reads the window's real state. The switch sends `window_command` with
`WindowCommand::AppTitleBar` or `WindowCommand::SystemTitleBar` to the
document.

Show the setting from the frame, not from a `bool` of your own. A separate
`bool` could disagree with the window.

## Long lists and tables

Run `& $g --route /virtual-list` and press **Middle** in the files example.
[FilesDemo](../../apps/gallery/virtual_list_demo.h) gives `VirtualList` a
count of 100,000 files, a fixed row height of 36 pixels and a function that
draws one row.

`VirtualList` asks that function only for the rows you can see. Build the row
it asks for by its index, instead of a [node](glossary.md#node) for every
file. The Middle button calls `list.scroll_to_index(row, ScrollAlign::Center)`
and then `list.focus()`: the list jumps and takes the keyboard focus without
drawing all 100,000 rows.

Run `& $g --route /data-table` for tables. For a few rows whose columns fit
their content, use `Table` and its parts, as
[TableDemo](../../apps/gallery/table_demo.h) does.

For many rows, call `use_data_table({...})` with the column definitions, a
count, a `sort_key` (or `compare`) and a `filter` over item indices. Then draw
`DataTable`, `DataTableFilter` and `DataTableColumnsMenu` with the handle it
returns, as [DataTableDemo](../../apps/gallery/virtual_list_demo.h) does.

Here is what the table does for you:

- It draws only the rows in view.
- Its sorts are stable, and Shift+click on another column adds a sort level.
- The selection follows its items through sorts and filters.
- A render that changes neither the data nor the view allocates nothing.

Here is what you do:

- Bump `version` when the data change, and pass `key` so the selection
  follows its records. Without a key, the selection is cleared.
- Expect the filter to run on every rebuild, also when the search box is
  empty. Return `true` for an empty query to show the item, and `false` to
  drop a record the app removed, as in
  `.filter = [](u32 item, Str q) { return !removed(item) && starts_with(title(item), q); }`.

A filter that returns `false` for the empty query hides every row: the table
starts empty. `[](u32 i, Str q) { return q.len() && matches(i, q); }` makes
that mistake, so write `[](u32 i, Str q) { return !q.len() || matches(i, q); }`
instead. A debug build prints this message for it:
`ui: DataTable (use_data_table at file:line): the filter rejects every item for
the empty query; return true when the query is empty (the filter now also runs
with an empty query), e.g. [](u32 item, Str q) { return !q.len() || matches(item, q); }
(logged once per table)`.
