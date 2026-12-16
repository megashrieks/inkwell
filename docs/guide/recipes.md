# Recipes and common mistakes

Each recipe on this page is a small [component](glossary.md#component) for a
real app: two address cards, a ticket counter, a question before a delete, a
list of 100,000 files and more. Each one shows its code and a picture of what
it draws, explains each new function, and ends with the mistakes people often
make with it.

The recipes build on [your first app](keyed-list.md). To try one:

1. Open `my-app\main.cpp` from the tutorial and paste the recipe's code above
   `run_list`.
2. Move the recipe's `#include` lines up to the top of the file, next to the
   others.
3. In `run_list`, change `app.rt.mount(TodoList)` to the recipe's component,
   for example `app.rt.mount(Addresses)`.
4. Build and run the app as in [Build and run](keyed-list.md#build-and-run).

The `using namespace` lines at the top of `main.cpp` let you write `Button`
instead of `iw::ui::components::Button`, so the recipes leave them out. The
[glossary](glossary.md) explains the words this page uses.

## Two cards side by side

A checkout page often shows the billing address and the shipping address next
to each other. A card is a box with a border and rounded corners that groups
one topic, and two cards in a grid give that layout.

`Card({...}, ...)` draws the box. Its parts go inside it: `CardHeader`
holds the top, `CardTitle` the title in bold, `CardDescription` a gray line
under it, and `CardContent` the body. Each part takes a props struct
(`{}` for none, or `{.classes = "..."}` for extra
[class names](glossary.md#class-names)) and then what it holds, so
`CardTitle({}, "Billing address")` draws Billing address in bold.

`txt(classes, text)` draws a piece of text, and `div(classes, ...)` a
plain box that holds other parts. `address_card` is a function of our own
that fills one card. Its `Str` parameters are pieces of text, and it returns
the card as a `Node*`: a [node](glossary.md#node), one part of the UI that
another part can hold. `Addresses` is the component: it calls `address_card`
twice and puts the two cards in a grid.

The class names of the grid set its [layout](glossary.md#layout): `grid`
makes a grid, `gap-4` leaves 16 pixels between its cells, and
`md:grid-cols-2` splits it into two columns when the window is at least 768
pixels wide. In a narrower window, the cards stack in one column.

The numbers in class names like these count steps of 4 pixels, so `gap-1` is
4 pixels and `gap-4` is 16. In each card, `CardContent` gets
`flex flex-col gap-1 text-sm`. `flex` lays out the parts of a box in a row,
and `flex-col` turns that row into a column, so the street sits above the
city, 4 pixels apart. `text-sm` makes the text a little smaller than normal:
14 pixels instead of 16.

```cpp preview=Addresses width=640 alt="Two cards side by side: Billing address, On your invoices, 12 Harbor Road, Porto 4000-123, and Shipping address, Where we deliver, 4 Mill Lane, Braga 4700-321"
#include "ui/components/card.h"

Node* address_card(Str title, Str note, Str street, Str city) {
  return Card({},
              CardHeader({}, CardTitle({}, title),
                         CardDescription({}, note)),
              CardContent({.classes = "flex flex-col gap-1 text-sm"},
                          txt("", street), txt("", city)));
}

Node* Addresses() {
  return div("grid gap-4 md:grid-cols-2",
                address_card("Billing address", "On your invoices.",
                             "12 Harbor Road", "Porto 4000-123"),
                address_card("Shipping address", "Where we deliver.",
                             "4 Mill Lane", "Braga 4700-321"));
}
```

The picture shows the two cards side by side. Each has a bold title, a gray
line under it and an address on two lines. The grid gives both cards the same
width and leaves 16 pixels between them.

**Common mistakes**

- **`grid-cols-2` without `md:`.** The grid then has two columns in every
  window, also in a narrow one: in a window 360 pixels wide, each card gets
  about 170 pixels. Keep `md:` so that a narrow window gets one column.
- **A margin on each card instead of a gap.** `Card({.classes = "mb-4"}, ...)` adds
  space under each card, also under the last one, while the two columns
  touch. Set `gap-4` on the grid instead.
- **The title as plain text.** `CardHeader({}, "Billing address")` shows
  the title in the normal weight. Put it in a `CardTitle` to make it bold.

## Keyboard shortcuts in help text

Help text often lists the keys that do things, like Ctrl+S to save.
`Kbd({...}, text)` draws one key as a small key cap.
`KbdGroup({...}, ...)` holds the keys of one shortcut and keeps them
together in a row.

`shortcut` is a function of our own that draws one line of the list: what the
shortcut does on the left and its keys on the right. All three shortcuts here
start with Ctrl, so it takes only the second key. `el(tag, classes, ...)`
draws an element with a tag that says what it is: `el(Tag::Span, "", "+")`
is the plus sign between the keys, and `Tag::H3` marks the title of the list
as a heading. `font-semibold` makes the title bold.

`flex` makes each line a row, and `items-center` lines up the middles of the
action and its keys. `justify-between` pushes the action to the left edge and
the keys to the right edge, so the keys of all three lines end in one column.
The list itself is a column, `flex flex-col`, and `gap-2` leaves 8 pixels
between its lines. `w-64` makes it 256 pixels wide, and `text-sm` makes its
text small.
`Shortcuts` is the component.

```cpp preview=Shortcuts alt="A list titled Keyboard shortcuts: Save the report, Find a word and Undo a change, each with its keys at the right, Ctrl + S, Ctrl + F and Ctrl + Z, drawn as key caps"
#include "ui/components/kbd.h"

Node* shortcut(Str action, Str key) {
  Node* keys = KbdGroup({}, Kbd({}, "Ctrl"), el(Tag::Span, "", "+"),
                        Kbd({}, key));
  return div("flex items-center justify-between", txt("", action), keys);
}

Node* Shortcuts() {
  return div("flex w-64 flex-col gap-2 text-sm",
                el(Tag::H3, "font-semibold", "Keyboard shortcuts"),
                shortcut("Save the report", "S"),
                shortcut("Find a word", "F"),
                shortcut("Undo a change", "Z"));
}
```

The picture shows the list under its bold title. Each action is at the left,
and its keys are at the right: Ctrl and a letter, drawn as two key caps with a
plus sign between them.

**Common mistakes**

- **One key cap for the whole shortcut.** `Kbd({}, "Ctrl+S")` draws one
  wide cap, which looks like a single key named Ctrl+S. Give each key its own
  `Kbd`, inside a `KbdGroup`.
- **Keys in the middle of a long sentence.** In
  `el(Tag::P, "", "Press ", keys, " to save the report and close it.")`,
  the library places each piece of text as a whole. When the text after the
  keys does not fit on the rest of the line, all of it moves to the next line,
  and the line with the keys ends early. The space after Press disappears too,
  so Press touches the first key. Put the keys at the end of a short line, or
  in a list like this one.

## A person's picture or initials

Lists of people often show a small picture next to each name.
`Avatar({...})` draws the picture in a square with rounded corners, 32
pixels wide. Its `.image` prop takes the picture's file and a short
description for screen readers, here the person's name. Its `.fallback` prop
is what it shows when there is no picture: `AvatarFallback({}, initials)`
draws the initials on a tinted square.

`->aria("label", name)` gives the initials a name for screen readers, so they
say Ravi Lal instead of the letters R L. `person` puts an avatar and a name in
a row: `items-center` lines up their middles, and `gap-3` leaves 12 pixels
between them. `font-medium` makes the name a little bolder than normal text.
`People` is the component, a column of two people.

A file path is relative to the folder the app starts in. When you start
`.\build\debug\consumer.exe` from the `inkwell` folder, as the tutorial does,
`tests/data/images/prog_big.jpg` is a test picture in bright colors that
comes with the library's tests. `photos/ravi.jpg` does not exist, on purpose,
so Ravi Lal shows his initials.

```cpp preview=People alt="Two rows: Ana Lima beside a small test picture in bright colors, and Ravi Lal beside the letters RL on a tinted square"
#include "ui/components/avatar.h"

Node* person(Str photo, Str name, Str initials) {
  Node* letters = AvatarFallback({}, initials)->aria("label", name);
  return div("flex items-center gap-3",
                Avatar({.image = {photo, name}, .fallback = letters}),
                txt("text-sm font-medium", name));
}

Node* People() {
  return div("flex flex-col gap-3",
                person("tests/data/images/prog_big.jpg", "Ana Lima", "AL"),
                person("photos/ravi.jpg", "Ravi Lal", "RL"));
}
```

The picture shows Ana Lima with the test picture and Ravi Lal with his
initials, RL. While a picture loads, and when its file cannot be read, the
avatar shows the initials instead, so the row never has a hole in it.

**Common mistakes**

- **Starting the app from another folder.** Started from `build\debug` as
  `.\consumer.exe`, the app looks for the picture in
  `build\debug\tests\data\images`, which does not exist, so Ana Lima shows AL
  too. Start the app from the folder that the paths are relative to.
- **No fallback.** Without `.fallback`, Ravi Lal's avatar is an empty space
  32 pixels wide. Pass the initials, so that every person has a face.

## A number with minus and plus buttons

A booking form may ask how many tickets you want: a minus button, the number
and a plus button. The number is [state](glossary.md#state): data that the
component keeps from one [render](glossary.md#render) to the next.

`use_state(0u)` is a [hook](glossary.md#hook): it creates a number that
starts at 0 and returns a `StateHandle<u32>`, here named `count`. A `u32` is
a whole number that cannot be negative. `count.get()` reads the number, and
`count.set(v)` stores a new one and renders `Tickets` again.

`Button({...}, ...)` draws a button. In its [props](glossary.md#props),
`.variant = ButtonVariant::Outline` gives it a thin outline,
`.size = ButtonSize::IconSm` makes it a small square, and
`.disabled = n == 0` turns the minus button off when the number is 0.
`.on_click` is its [event handler](glossary.md#event-handler): the code that
runs when you click it. `[count] { ... }` copies the state handle into that
code, so it can still use it after `Tickets` returns.

`icon(classes, icon)` draws an icon, here `icons::Minus` and `icons::Plus`.
A button with only an icon has no words for a screen reader, so
`->aria("label", "Add a ticket")` gives it a name. `fmt("%u", n)` turns
the number into text: `%u` stands for `n`. On that text, `w-6` makes a box 24
pixels wide, `text-center` centers the number in it, and `tabular-nums` gives
every digit the same width. `Tickets` is the component: the word Tickets, the
minus button, the number and the plus button, in a row.

```cpp preview=Tickets alt="The word Tickets, a gray minus button that is turned off, the number 0 and a square plus button with an outline"
#include "ui/components/button.h"
#include "ui/icons.h"

Node* Tickets() {
  StateHandle<u32> count = use_state(0u);
  u32 n = count.get();
  auto less = [count] { count.set(count.get() - 1); };
  auto more = [count] { count.set(count.get() + 1); };
  ButtonVariant outline = ButtonVariant::Outline;
  ButtonSize square = ButtonSize::IconSm;
  Node* minus = Button({.variant = outline,
                        .size = square,
                        .disabled = n == 0,
                        .on_click = less},
                       icon("", icons::Minus));
  Node* plus =
      Button({.variant = outline, .size = square, .on_click = more},
             icon("", icons::Plus));
  return div("flex items-center gap-2",
                txt("text-sm font-medium", "Tickets"),
                minus->aria("label", "Remove a ticket"),
                txt("w-6 text-center tabular-nums", fmt("%u", n)),
                plus->aria("label", "Add a ticket"));
}
```

The picture shows the count at 0, with the minus button grayed out: you
cannot buy fewer than no tickets. Click plus and the number goes up to 1, and
the minus button turns on.

**Common mistakes**

- **No `.disabled`.** A click on minus at 0 then stores 0 - 1, and a `u32`
  cannot be negative: the number jumps to 4294967295.
- **No fixed width.** Without `w-6`, the number's box grows when the count
  goes from 9 to 10, and the plus button moves away from under your pointer.
- **No label on an icon button.** Without `->aria("label", ...)`, a screen
  reader says only "button" for both. Name each one after what it does.

## A text field with a Clear button

`Input({...})` draws a box that you can type in. Here it holds the name
of a report, and a Clear button empties it.

The text lives in state, as a `String`: a piece of text that the component
owns. `String("Weekly report")` makes one, and `String()` an empty one.
`use_state_with(...)` is like `use_state`, but it takes a function that
makes the first value, and runs it on the first render only.
`name.get().str()` gives the text to the input, and `name.get().len()` is its
length in bytes.

In the input's props, setting `.value` hands control of the text to state:
the input shows `.value` and keeps edits only when `.on_input` stores them.
`.on_input` runs on each change. Its `Event& e` holds the details of the
change: `e.text` is the new text, and `name.set(String(e.text))` keeps a
copy of it. `.classes = "w-56"` makes the field 224 pixels wide.

`.id = "report-name"` names the input, and
`Label({.for_id = "report-name"}, "Report name")` draws the words above
it and ties them to it: a click on the words puts the cursor in the field.
The Clear button stores an empty `String()`. `.variant = ButtonVariant::Ghost`
gives it no border and no fill until the pointer is over it, and
`.disabled = name.get().len() == 0` turns it off when there is nothing to
clear. `ReportName` is the component: a column with the label above a row
that holds the field and the button.

```cpp preview=ReportName alt="The label Report name above a text field that holds Weekly report, with a Clear button to its right"
#include "ui/components/button.h"
#include "ui/components/input.h"
#include "ui/components/label.h"

Node* ReportName() {
  StateHandle<String> name =
      use_state_with([] { return String("Weekly report"); });
  auto typed = [name](Event& e) { name.set(String(e.text)); };
  auto clear = [name] { name.set(String()); };
  Node* field = Input({.classes = "w-56",
                           .id = "report-name",
                           .value = name.get().str(),
                           .on_input = typed});
  Node* button = Button({.variant = ButtonVariant::Ghost,
                         .size = ButtonSize::Sm,
                         .disabled = name.get().len() == 0,
                         .on_click = clear},
                        "Clear");
  return div("flex flex-col gap-2",
                Label({.for_id = "report-name"}, "Report name"),
                div("flex items-center gap-2", field, button));
}
```

The picture shows the label Report name above the field, which holds Weekly
report, and the Clear button beside it. Click Clear and the field empties,
and the button turns gray until you type again.

**Common mistakes**

- **`.value` without `.on_input`.** Each letter you type disappears at once:
  the field shows `.value`, and nothing changed it. A debug build also logs
  a warning once per call site.
- **Keeping `e.text` itself.** `e.text` is a `Str` that points into the
  event, and it is valid only while `typed` runs. With a `StateHandle<Str>`
  and `name.set(e.text)`, the next render reads text that is gone. Copy it
  into a `String`, as above.
- **`.default_value` with a Clear button.** `.default_value = "Weekly report"`
  sets only the first text, and then the field keeps what you type by itself.
  The state never changes, so Clear cannot empty the field. Use `.value` with
  `.on_input` when other code changes the text.

## A choice between options

A radio group is a set of round buttons where exactly one is chosen. Here it
asks how often to send a reminder, and a line under it repeats the choice.

`RadioGroup` holds the group and `RadioGroupItem` draws one round button.
`RadioGroupProps` sets up the group, and `RadioGroupItemProps` one button:
`.value` is the name of its choice, and `.id` names it for its `Label`. Both
are called directly with their props and any children.

In the group's props, `.default_value = "week"` is the choice at the start,
and `.orientation = Orientation::Horizontal` makes the Left and Right arrow
keys move the choice. `.classes = "flex gap-6"` puts the choices in a row, 24
pixels apart, and `.label` names the group for screen readers.
`.on_value_change` runs when the choice changes. Its `Str v` is the value of
the new choice: `picked` compares it with `"day"` and keeps the answer in
`daily`, a `bool` in state.

`reminder_option` draws one choice, a round button and its label, in a row.
`Reminder` is the component. Its `note` starts as the weekly line, and an
`if` swaps in the daily line while `daily` is true. `text-muted-foreground`
draws the line in gray.

```cpp preview=Reminder alt="Two round buttons in a row, Every week, which is chosen, and Every day, above the line We remind you every Monday at 9:00"
#include "ui/components/label.h"
#include "ui/components/radio_group.h"

Node* reminder_option(Str value, Str label) {
  RadioGroupItemProps item{.value = value, .id = value};
  return div("flex items-center gap-2", RadioGroupItem(item),
                Label({.for_id = value}, label));
}

Node* Reminder() {
  StateHandle<bool> daily = use_state(false);
  auto picked = [daily](Str v) { daily.set(v == "day"); };
  Str note = "We remind you every Monday at 9:00.";
  if (daily.get()) note = "We remind you every day at 9:00.";
  RadioGroupProps group{.default_value = "week",
                        .orientation = Orientation::Horizontal,
                        .classes = "flex gap-6",
                        .label = "Reminder",
                        .on_value_change = picked};
  return div("flex flex-col gap-3",
                RadioGroup(group,
                           reminder_option("week", "Every week"),
                           reminder_option("day", "Every day")),
                txt("text-sm text-muted-foreground", note));
}
```

The picture shows Every week chosen and the line We remind you every Monday at
9:00 under the buttons. Click Every day, or its button, and the line changes
to every day at 9:00.

**Common mistakes**

- **Keeping `v` itself.** Like `e.text` in
  [the text field](#a-text-field-with-a-clear-button), `v` is valid only while
  `picked` runs. Keep what you need from it, like the `bool` here, or a copy
  made with `String(v)`.
- **The same value twice.** With `.value = "day"` on both buttons, a click on
  either one shows both as chosen. Give each button a value of its own.
- **A label for the wrong ID.** `Label({.for_id = "daily"}, "Every day")`
  points at an ID that no button has, so a click on the words does nothing.
  Use the button's `.id`.

## Ask before deleting

Some actions cannot be undone, like deleting a list. An alert dialog asks
first: it opens over the window, the rest of the window stops responding, and
a click outside the dialog does not close it. You have to answer.

`AlertDialog` holds whether the dialog is open. `AlertDialogTrigger` holds
the button that opens it, and `AlertDialogContent` is the box that opens. In
the box, `AlertDialogHeader({...}, ...)` holds `AlertDialogTitle`, the
question, and `AlertDialogDescription`, a sentence under it.
`AlertDialogFooter({...}, ...)` holds the two answers:
`AlertDialogCancel` closes the dialog and does nothing else, and
`AlertDialogAction` runs its `.on_click` and then closes the dialog.

Every part is called directly with its props (`{}` keeps the defaults)
and its children.

The action's `.on_click` gets an `Event&` with the details of the click:
`remove` ignores it and sets `deleted`. Once `deleted` is true, `DeleteList`
draws only a line of text. `ButtonVariant::Destructive` is the style for an
action that destroys something, and `danger` keeps it in a short name for
both buttons that delete. `DeleteList` puts a line of text above the Delete
list button, in a column. A column stretches each part to its full width,
and `items-start` keeps the button only as wide as its words.

```cpp shots="Dialog open=DeleteList open=role=button:Delete list" screen size=640x360 alt="The window, darkened, behind a dialog box with the question Delete Groceries?, the sentence The list and its 12 tasks are gone for good, and the buttons Cancel and Delete"
#include "ui/components/button.h"
#include "ui/components/dialog.h"

Node* DeleteList() {
  StateHandle<bool> deleted = use_state(false);
  if (deleted.get()) return txt("text-sm", "Groceries is deleted.");
  auto remove = [deleted](Event&) { deleted.set(true); };
  ButtonVariant danger = ButtonVariant::Destructive;
  Node* trigger = AlertDialogTrigger({}, Button({.variant = danger}, "Delete list"));
  Node* header = AlertDialogHeader({}, AlertDialogTitle({}, "Delete Groceries?"),
      AlertDialogDescription({},
                             "The list and its 12 tasks are gone for good."));
  Node* footer = AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
      AlertDialogAction({.variant = danger, .on_click = remove}, "Delete"));
  Node* content = AlertDialogContent({}, header, footer);
  return div("flex flex-col items-start gap-3",
                txt("text-sm", "Groceries: 12 tasks"),
                AlertDialog({}, trigger, content));
}
```

The picture shows the whole window after a click on Delete list. The page
behind the dialog is darker, and the box in the middle asks Delete
Groceries? When the dialog opens, the keyboard focus is on Cancel, so a stray
press of Space cancels instead of deleting. Escape cancels too.

**Common mistakes**

- **A `Dialog` instead of an `AlertDialog`.** A `Dialog` also closes when you
  click outside it, so a click meant for the page dismisses the question.
  For a question that needs an answer, use `AlertDialog`.
- **The trigger outside the dialog.** With `AlertDialogTrigger(...)`
  next to `AlertDialog(...)` instead of inside it, the trigger finds no
  dialog, and Delete list does nothing. Pass the trigger to `AlertDialog`,
  with the content.

## A notice that fades out

A notice looks better if it fades out when you dismiss it, instead of
vanishing. To fade out, it has to stay on the screen while it fades, after
the app has already decided to hide it.

`Presence` does that. `Presence({.present = ...}, box)`
shows `box` while `.present` is true. When `.present` turns false, it keeps
`box` until its fade ends, and then removes it. It sets the `data-state`
attribute of `box` to `open` while it shows, and to `closed` while it fades
out.

The class names of `box` pick an animation from that attribute.
`data-[state=open]:animate-in` with `data-[state=open]:fade-in-0` fades the
box in from invisible, and `data-[state=closed]:animate-out` with
`data-[state=closed]:fade-out-0` fades it out to invisible. `duration-300`
makes each fade last 300 milliseconds. Long class lists can be split into
several strings in a row: C++ joins them into one.

The other class names of `box` draw the notice: `flex` and `items-center`
make it a row, `w-80` makes it 320 pixels wide, `border` draws a thin line
around it, `rounded-lg` rounds its corners, and `p-3` leaves 12 pixels of
space inside it. `icon("size-4", icons::Check)` draws a check mark 16
pixels wide. On the text, `flex-1` takes all the room that the icon and the
button leave, so Dismiss sits at the right end. `ButtonVariant::Ghost` and
`ButtonSize::Xs` make Dismiss a small button with no border.

`SavedNotice` is the component: a column with the Save button above the
notice. Its `items-start` keeps the Save button as wide as its word, as in
[Ask before deleting](#ask-before-deleting).

```cpp preview=SavedNotice alt="A Save button, and under it a box with a thin border that holds a check mark, the words Your changes are saved and a Dismiss button"
#include "ui/anim.h"
#include "ui/components/button.h"
#include "ui/icons.h"

Node* SavedNotice() {
  StateHandle<bool> shown = use_state(true);
  auto show = [shown] { shown.set(true); };
  auto hide = [shown] { shown.set(false); };
  Node* box = div(
      "flex w-80 items-center gap-3 rounded-lg border p-3 text-sm "
      "duration-300 data-[state=open]:animate-in data-[state=open]:fade-in-0 "
      "data-[state=closed]:animate-out data-[state=closed]:fade-out-0",
      icon("size-4", icons::Check),
      txt("flex-1", "Your changes are saved."),
      Button({.variant = ButtonVariant::Ghost,
              .size = ButtonSize::Xs,
              .on_click = hide},
             "Dismiss"));
  return div("flex flex-col items-start gap-3",
                Button({.size = ButtonSize::Sm, .on_click = show}, "Save"),
                Presence({.present = shown.get()}, box));
}
```

The picture shows the Save button and, under it, the notice in a box with a
thin border. Click Dismiss and the box fades out. Click Save and it fades
back in.

**Common mistakes**

- **`shown.get() ? box : nullptr`.** Choosing the box yourself removes it at
  once when `shown` turns false: nothing is left on the screen to fade. Let
  `Presence` decide.
- **The animation on a part inside the box.** `Presence` waits only for the
  animations of the element that it holds. With the `animate-out` classes on
  the text instead of `box`, it finds nothing to wait for and removes the box
  at once, text and all.

## Two pages and links between them

Most apps have more than one page: here, an inbox and a settings page. A
router shows one page at a time and changes it when you click a link, in the
same window.

A `Route` maps a path to a page: `kInbox` shows `Inbox` at `/`, and
`kSettings` shows `Settings` at `/settings`. `kRoutes` lists them, and
`Router router(kRoutes)` makes the router from that list.

`Link({.to = "/settings"}, "Settings")` draws a link: click it and the
router shows the page at `/settings`. `.classes = "underline"` underlines the
link. `el(Tag::Nav, ...)` holds the links, in a row 16 pixels apart, and
`Tag::H2` makes the title a heading. `text-lg` makes the title a little larger
than normal, 18 pixels, and `font-semibold` makes it bold.

`mail_page` draws what both pages share: the links, a title and a line of
text. In a bigger app, draw the shared parts once in a layout route, with an
`Outlet` where the page goes, as the [gallery](gallery.md#router) does.

`MailApp` is the component that the window shows.
`RouterProvider(p.router)` draws the page of the current path, and the
app starts at `/`. The router has to outlive the window's UI, so `run_mail`
creates it before the window and passes it to `MailApp` in its props, a
`MailAppProps`. Then `run_mail` opens the window the way `run_list` does in
the tutorial. To try this recipe, call `run_mail()` instead of `run_list()`
in `main`.

```cpp shots="Inbox=Inbox, Settings=Settings" alt="Two pages side by side, each with the links Inbox and Settings at the top: Inbox with You have 3 new messages, and Settings with Email notifications are on"
#include "ui/app_window.h"
#include "ui/router.h"

Node* mail_page(Str title, Str text) {
  Node* links =
      el(Tag::Nav, "flex gap-4 text-sm",
            Link({.to = "/", .classes = "underline"}, "Inbox"),
            Link({.to = "/settings", .classes = "underline"}, "Settings"));
  return div("flex flex-col gap-3", links,
                el(Tag::H2, "text-lg font-semibold", title),
                txt("text-sm text-muted-foreground", text));
}

Node* Inbox() {
  return mail_page("Inbox", "You have 3 new messages.");
}

Node* Settings() {
  return mail_page("Settings", "Email notifications are on.");
}

constexpr Route kInbox{.path = "/", .component = Inbox};
constexpr Route kSettings{.path = "/settings", .component = Settings};
constexpr const Route* kRoutes[] = {&kInbox, &kSettings};

struct MailAppProps {
  Router* router;
};

Node* MailApp(const MailAppProps& p) {
  return RouterProvider(p.router);
}

int run_mail() {
  Router router(kRoutes);
  AppWindow app;
  if (!app.open({.title = "Mail", .width = 480, .height = 320})) return 1;
  app.rt.mount(MailApp, MailAppProps{&router});
  app.show();
  return platform::run();
}
```

The pictures show the two pages, each with the links at the top. In the app,
click Settings to open the second page, then press Alt+Left to go back to the
inbox and Alt+Right to go forward again. The back and forward buttons of a
mouse work too.

**Common mistakes**

- **A router made inside a component.** `Router router(kRoutes);` in
  `MailApp` is destroyed when `MailApp` returns, while the window still uses
  it. Make it in `run_mail`, before the window.
- **A link to a path with no route.** `Link({.to = "/sent"}, "Sent")`
  with no route for `/sent` shows a page that says Not found, with the path.
  Add a `Route` for each path that you link to.

## A button that maximizes the window

A window can be maximized to fill the screen, and restored to its size
before. `use_window_frame()` is a hook that reads the window's state: its
`.maximized` is true while the window is maximized. The component renders
again when that changes, also when you maximize the window another way, for
example with a double-click on its title bar.

`document()` returns the `Document*` of the window that the component is
in. `window_command(doc, WindowCommand::Maximize)` asks that window to
maximize, and `WindowCommand::Restore` to go back to its size before.
`icons::Maximize2` and `icons::Minimize2` are two arrows that point apart and
together. `MaximizeButton` is the component.

```cpp preview=MaximizeButton alt="An outlined Maximize button with an icon of two arrows that point apart"
#include "ui/components/button.h"
#include "ui/icons.h"
#include "ui/window.h"

Node* MaximizeButton() {
  Document* doc = document();
  auto maximize = [doc] { window_command(doc, WindowCommand::Maximize); };
  auto restore = [doc] { window_command(doc, WindowCommand::Restore); };
  ButtonVariant outline = ButtonVariant::Outline;
  ButtonSize sm = ButtonSize::Sm;
  if (use_window_frame().maximized)
    return Button({.variant = outline, .size = sm, .on_click = restore},
                  icon("", icons::Minimize2), "Restore");
  return Button({.variant = outline, .size = sm, .on_click = maximize},
                icon("", icons::Maximize2), "Maximize");
}
```

The picture shows the button in a window of normal size. Click it and the
window fills the screen, and the button changes to Restore, with arrows that
point together. Click Restore and the window goes back to its size before.

**Common mistakes**

- **A `bool` of your own.** A `StateHandle<bool>` that the button flips goes
  wrong as soon as the window changes some other way: double-click the title
  bar and the window is maximized while the button still says Maximize. Read
  `use_window_frame().maximized` instead.

## A list of 100,000 files

A list of 100,000 rows would make 100,000 [nodes](glossary.md#node) on each
render. `VirtualList({...})` makes only the rows that you can see, and a
few more around them, and makes the others as you scroll to them.

In its props, `.count` is the number of rows, and `.row` is a function that
draws one row from its index, 0 for the first. `FileRow` is that function.
`.row_height = 36` tells the list that every row is 36 pixels tall, the
`h-9` of `FileRow`, so it can work out which rows are in view without
measuring them. `.classes = "h-64 rounded-md border"` gives the list a height
of 256 pixels, a border and rounded corners, and `.aria_label` names it for
screen readers.

`icons::File` is a page icon, and `text-muted-foreground` draws it in gray.
In `FileRow`, `px-3` leaves 12 pixels of space inside the row at the left and
the right, so the icon does not touch the border. `Files` is the component.

```cpp preview=Files width=480 alt="A list in a box with a border: report-1.pdf to report-7.pdf, one per row, each after a gray page icon"
#include "ui/icons.h"
#include "ui/virtual_list.h"

Node* FileRow(u32 i) {
  return div("flex h-9 items-center gap-2 px-3 text-sm",
                icon("size-4 text-muted-foreground", icons::File),
                txt("", fmt("report-%u.pdf", i + 1)));
}

Node* Files() {
  return VirtualList({.count = 100000,
                          .row = FileRow,
                          .row_height = 36,
                          .classes = "h-64 rounded-md border",
                          .aria_label = "Files"});
}
```

The picture shows the top of the list. Scroll it, or click it and press End
to jump to report-100000.pdf. Wherever you are in the list, it holds only the
rows in view and a few around them.

**Common mistakes**

- **No height.** Without `h-64`, the list is as tall as all of its rows, so
  every row is in view and the list makes all 100,000 of them. Give it a
  fixed height. In a column of fixed height, `min-h-0 flex-1` works too:
  `flex-1` gives the list the room that the column has left, and `min-h-0`
  lets the column make it shorter than all of its rows.
- **Every row in a plain box.** A `div` with `overflow-y-auto` scrolls
  what it holds, so it can hold 100,000 rows from `map`, as in the
  tutorial. But it makes all 100,000 rows on every render, even though about
  seven are in view. Use `VirtualList`.
