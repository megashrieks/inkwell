# From input to a frame

This page follows one click through the library, from the moment you press
the mouse button to the moment the window shows the result. You can build
apps without reading it. Come back to it when a change does not show up,
when a component renders more often than you expect, or before you change
the library's event loops or its frame code.

The page uses the words of the [glossary](../guide/glossary.md). Each
section names the source file to read, and a test that shows the rule with
exact numbers. [From changed properties to pixels](rendering.md) goes on
where this page stops, with styles, layout, text and paint.

## A button that counts its clicks

The example is a [component](../guide/glossary.md#component) named
`ClickCounter`. It draws one button that counts how often you click it.

`use_state(0)` keeps a number from one
[render](../guide/glossary.md#render) to the next, starting at 0, and
returns a `StateHandle` to it: that number is the component's
[state](../guide/glossary.md#state). `Button(props, label)` draws a
button. Its `.on_click` is an
[event handler](../guide/glossary.md#event-handler) that adds one to the
count with `count.set(...)`. `fmt("Clicked %d", ...)` writes the label
the way `printf` would.

```cpp preview=ClickCounter alt="A button labeled Clicked 0"
Node* ClickCounter() {
  StateHandle<i32> count = use_state(0);
  return Button({.on_click = [count] { count.set(count.get() + 1); }},
                fmt("Clicked %d", count.get()));
}
```

The picture shows the button before any click. Click it, and it reads
Clicked 1. A few things happen between the press and the new label. The
sections below follow them in order:

1. [The app wakes up](#the-app-wakes-up): the operating system hands the
   click to the app.
2. [The click finds its element](#the-click-finds-its-element): the library
   finds the button under the pointer and runs your handler, which stores 1
   and asks for a frame.
3. [The frame runs](#the-frame-runs): `ClickCounter` renders again, and the
   library updates the label, measures it and paints the change.
4. [Only the changed path is redone](#only-the-changed-path-is-redone): the
   rest of the window costs nothing.

The last section, [See which components rendered](#see-which-components-rendered),
shows how a test can check which components a frame rendered, and why.

## The app wakes up

An app with nothing to do sleeps and uses no CPU. It runs only when
something asks it to: input that a handler, hover, focus or scrolling turns
into work, a state change, a timer, an animation, a resize, or a part of the
window that must be drawn again.

The [platform layer](../../src/platform/platform.h) owns the event loop. It
has one for each operating system, built on Win32 on Windows, X11 on Linux
and Cocoa on macOS. Each loop sleeps until the system has news for the app,
such as our click, and then hands it to the window.

A wake is not always a frame. A frame draws, but some wakes only do upkeep
and draw nothing. For example, two seconds after its last frame, an idle
window wakes once more to give memory back to the system. So the loops count
wakes and frames apart, in [shared code](../../src/platform/platform_util.h)
that all three use. Read it before you change any one loop.

The test
[`platform_maintenance_wakes_do_not_count_as_frames`](../../tests/test_platform.cpp)
checks the two counts. It sends a wake that gives back the memory of a
covered window, and then a timer that needs new content. After both, the
counts are two wakes, one frame and one call to the app's frame function.

## The click finds its element

When the click arrives, the library finds the element under the pointer,
the one drawn on top. That element is the click's target. In `ClickCounter`
it is the button. A click on the button's label targets the button too,
because text is never a target: the test
[`ui_runtime_text_nodes_are_not_targets`](../../tests/test_ui_runtime.cpp)
clicks the text of a button and gets the button.

The [dispatch code](../../src/ui/events.cpp) then walks the click along the
path from the window's root element down to the target, and back up. On the
way down, the capture pass, the elements above the target can handle the
click before the target does. On the way up, the bubble pass, they can
handle it after. The element handling the click at a given moment is the
current target. The target stays the same for the whole walk. Your
`.on_click` runs when the walk reaches the button.

A handler can change the walk in two separate ways:

- `e.stop_propagation()` lets the current element's other handlers finish,
  then skips the rest of the path.
- `e.prevent_default()` cancels what the library itself would do next, such
  as inserting a typed character, running a keyboard shortcut or starting a
  text selection. The walk goes on.

Some events have no bubble pass. Pointer enter and leave, focus, blur and
scroll reach the capture pass and the target only.

Your handler may change state, which asks for a frame. It may even close
the window, and the runtime with it, while the walk is still going. So the
library holds the frame requests made during the click in a
[request batch](../../src/ui/runtime_frame_batch.h). Once the outermost call
has returned, it passes them on to the window as one request. A handler that
sets three pieces of state makes one request, not three.

The test
[`ui_events_dispatch_capture_then_bubble`](../../tests/test_ui_events.cpp)
nests three elements, gives each a capture handler and a bubble handler, and
clicks the innermost. The handlers run six times. The current targets, in
order, are the root, the parent, the target, the target again, the parent
and the root. The target comes twice because it runs its capture handler
and then its bubble handler: it is still one click.

## The frame runs

[`Runtime::frame`](../../src/ui/runtime.cpp) does the work of one frame, in
this order:

1. It picks up images that finished loading, runs the timers that are due,
   and moves animations to the frame's time.
2. It renders the components that need it. Here that is only
   `ClickCounter`, whose state changed. Its render returns new
   [nodes](../guide/glossary.md#node).
3. It reconciles. The window keeps one element for each box and each text,
   from frame to frame. [Reconciliation](../../src/ui/tree.h) compares the
   new nodes with those elements and changes only what differs: here, the
   text of the button's label.
4. It resolves styles and [lays out](../guide/glossary.md#layout). Each
   changed element gets its style (colors, sizes, font), and then its size
   and place.
5. It runs layout effects: functions a component registers with
   `use_layout_effect`. They run after layout and before paint, so they
   can measure what layout placed. If one sets state, or changes a style or
   a size directly, the frame goes back to step 2.
6. It paints. Paint turns what changed into a draw list, and the backend
   draws the changed part of the window. Then the effects registered with
   `use_effect` run.

The return to step 2 is bounded, so a frame always ends: it makes at most
eight passes.

The test
[`ui_runtime_click_renders_the_change`](../../tests/test_ui_runtime.cpp)
clicks a counter button like `ClickCounter`, and checks each step on the
way, not only the result. The click asks for exactly one frame, and leaves
the button hovered and focused. That frame renders one component, measures
and lays out the new label, and paints only the damaged part of the window,
not all of it. Afterwards, the button reads `Clicked 1`. Then the test sets
the count to 5 from outside any input, as a timer would, and checks that
this asks for a frame too.

### Styles that depend on a box's width

Step 4 has a loop of its own.
[Class names](../guide/glossary.md#class-names) can depend on the width of
a box marked `@container`: the library's form fields switch from a column
to a row when their group is at least 28rem wide. When layout changes such
a width, the frame resolves those styles and lays out again.

A box can feed its own width back. Take a box that wraps its content
tightly, with content 100 px wide, or 40 px wide once the box is at least
80 px wide: it goes 100, 40, 100, and so on forever. So the loop stops when
a box comes back to a width it already had while nothing else changed, and
after eight widths for any one box.

The test
[`ui_runtime_query_feedback_remains_bounded`](../../tests/test_ui_runtime.cpp)
builds that box. Its frame resolves styles three times, once as usual and
twice for the loop, and ends with no frame pending.

## Only the changed path is redone

A window can hold thousands of elements, and a click usually changes a few
of them. The cost of a frame should follow what changed, not the size of
the window.

Each element carries dirty bits: notes of the work it needs.
[`mark_dirty`](../../src/ui/dom.h) sets a bit on the element that changed,
such as `DirtyStyle` for "resolve my style again". On each of its ancestors
it sets the matching "below" bit, such as `DirtyStyleBelow`, which means "an
element inside me needs work". The below bits are a trail. They tell the
style resolver which way to go to reach the changed element, and it skips
every subtree without them. They do not ask it to resolve the style of
every sibling on the way.

What changed then decides the next step. A new size, font or text needs
layout. A new color needs only paint, so a hover that changes a background
lays nothing out.

The test
[`ui_perf_budget_list_work_is_independent_of_rows`](../../tests/test_ui_perf.cpp)
builds a list of 500 rows and one of 2,000, and lets each settle. Then it
hovers a row, changes a text and scrolls, and compares each of the three on
its own. It counts work, such as styles resolved and layout visits, rather
than taking a fast total frame time as proof: a fast total could hide work
that grows with the list. The longer list does no more style or layout work
than the shorter one, and hovering a row or scrolling lays nothing out.

## See which components rendered

In a debug build, the library can record each component it renders, and
why. `ui.set_render_logging(true)` turns the record on. After each frame,
`ui.render_log()` returns it, and `ui.format_render_log()` returns it as
text. Tests use it to check that a change renders only the components it
should.

The example has three components and a test:

- `ChipProps` holds the [props](../guide/glossary.md#props) of `Chip`: one
  `label`. `Chip` shows the label with `Badge`, the library's small rounded
  tag.
- `Counter` keeps a count with `use_state` and draws a `Button` named
  Increment that adds one to it.
- `Page` puts a chip and a counter in a row with `div`: `flex` makes the
  row, and `gap-2` leaves 8 px between them. It writes them as
  `component<Chip>({"Draft"})` and `component<Counter>()`. As in the
  [tutorial](../guide/keyed-list.md), `component` makes each one a component of
  its own, which keeps its own state and can render without `Page`. Putting
  the function in angle brackets also gives the record its name, even when
  you turn the record on later. With the other form, `component(Chip, props)`,
  the record shows the place of the call in your file instead, and only if
  you turned the record on before you mounted.
- `trace_renders` is the test. A `testing::Screen` runs the real frame
  pipeline without a window, on a fake clock. The test turns the record on,
  mounts `Page` with `screen.mount<Page>()`, finds the button with
  `screen.get_by_role` and clicks it with `screen.click`. Then
  `screen.expect_rendered({"Counter"})` checks that the click rendered
  `Counter` and nothing else, and `log_info` prints the record.

```cpp preview=Page alt="A small Draft tag next to a button labeled Increment"
struct ChipProps {
  Str label;
};

Node* Chip(const ChipProps& p) { return Badge({}, p.label); }

Node* Counter() {
  StateHandle<i32> count = use_state(0);
  return Button({.on_click = [count] { count.set(count.get() + 1); }}, "Increment");
}

Node* Page() { return div("flex gap-2", component<Chip>({"Draft"}), component<Counter>()); }

#if IW_DEBUG
void trace_renders(testing::Screen& screen) {
  screen.ui.set_render_logging(true, {.highlight_updates = true});
  screen.mount<Page>();
  screen.click(screen.get_by_role(Role::Button, "Increment"));
  screen.expect_rendered({"Counter"});
  log_info("%s", screen.ui.format_render_log().c_str());
}
#endif
```

The picture shows `Page` before the click: the Draft chip and the Increment
button. The click renders `Counter` again, and only `Counter`, because
neither `Page` nor `Chip` changed. The printed record has one line, which
names `Counter` and ends with `state (hook 0)`: its first hook, the
`use_state` call, changed. `{.highlight_updates = true}` also outlines
each box that rendered, for 180 ms, when an app is on screen. `#if IW_DEBUG`
keeps the test out of release builds, which have no record.

### Read the record

Each entry of `ui.render_log()` is one render, in the order they ran. It
holds the component's name, the reason it rendered and the pass of the
frame it ran in. `ui.format_render_log()` prints one line for each. It joins
the renders of one component with the same reason into one line with a
count, such as `Chip x10: props changed (prop 1)`. The reasons are:

| Reason | Why the component rendered |
| --- | --- |
| `forced` | It mounted, or the library refreshed it (see below) |
| `state (hook 0)` | Its own state changed. The number counts its [hooks](../guide/glossary.md#hook) from 0 |
| `props changed (prop 1)` | Its parent passed different props. The number counts the fields from 0 |
| `parent not memoized` | Its parent passed new children, or props that cannot be compared |
| `context changed` | A provider above it changed the value it reads |

A props line also gives the first byte that differs, as `(first byte 8)`,
or a range such as `(first bytes 8..16)` for a joined line. It leaves out
the field number when the props are not a struct whose fields the library
can look into.

A refresh happens when a component's new props compare equal to its old
ones, but the old ones live in the memory of an older render of its parent.
The library keeps that memory for up to eight of the parent's renders. Then
it renders the component anyway, so that the old memory can go.

The record shows render attempts only. It leaves out the components the
library skipped because their props did not change. It also leaves out the
purity check: a debug option that renders each component again to check
that it gives the same result. A few more rules:

- It covers the last finished frame. A frame that renders nothing publishes
  an empty record. A call to `Ui::render()` outside a frame publishes that
  call alone.
- Layout effects can start more passes in the same frame. The entries stay
  in the order they ran, each with its pass number, counting from 1. In the
  text, the lines of a later pass start with `pass 2:` and so on.
- Names are spelled the way clang prints the function, with its namespaces
  and any template arguments it shows. `expect_rendered` accepts that full
  name or the short one, and counts a component that rendered twice as two
  entries.
- `ui.render_log()` lends you a view of the library's memory. The next
  record, turning the record off or unmounting makes the view invalid. Keep
  the text from `ui.format_render_log()` if you need it later.

The gallery app shows the same record. Run the debug gallery with
`--trace-renders` to see the previous frame's record in its stats panel, or
with `--highlight-updates` to also outline each component box that
rendered, for 180 ms. Both are off by default. Turning the record off frees
its memory. Release builds leave out the record, the names, the outlines and
their checks in each frame, and component and element instances carry no
fields for them.
