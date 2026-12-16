# Documentation

inkwell is a C++20 library for the windows of desktop apps: buttons, check
boxes, lists, text boxes, menus and dialogs. You write each part of a window
as a C++ function, and the library draws it, handles the mouse and the
keyboard, and draws again only what changed. It builds on Windows, Linux and
macOS, and it has no code from other libraries.

These pages assume you know basic C++. Words with a special meaning here,
like [state](guide/glossary.md#state), link to the
[glossary](guide/glossary.md).

## A first look

Here is a small part of a settings page: a switch, and the words that name
it. It is a [component](guide/glossary.md#component), a C++ function that
returns a piece of UI, and it is called `EmailSwitch`.

`Switch({.id = "email"})` draws an on and off switch, with the ID
`email`. `Label({.for_id = "email"}, "Email me a weekly summary")` draws the words
and ties them to the control with that ID. `div(...)` is a plain box that
holds the two. Its [class names](guide/glossary.md#class-names) are
`flex items-center gap-2`: `flex` puts the two in a row, `items-center`
lines up their middles, and `gap-2` leaves 8 pixels between them.

```cpp preview=EmailSwitch alt="A switch in the off position, with the words Email me a weekly summary to its right"
Node* EmailSwitch() {
  return div("flex items-center gap-2",
             Switch({.id = "email"}),
             Label({.for_id = "email"}, "Email me a weekly summary"));
}
```

The picture is what `EmailSwitch` draws. The documentation build made it
from the code above, like every picture on this site. In an app, a click on
the switch or on its words turns it on, and a second click turns it off.

## Where to start

Read these four pages in order. The first one gets a window of your own on
the screen, and each of the others builds on the one before.

<!-- docsite: cards -->

- [Build and run](dev/building-apps.md): Install the tools, then build an app with a button that counts your clicks.
- [Your first app: a keyed list](guide/keyed-list.md): Build a to-do list in five steps, and meet components, props, state and keys.
- [Build a UI with the gallery](guide/gallery.md): See the components the library has, each with its code and a picture of it.
- [Glossary](guide/glossary.md): Look up a word such as state, render or layout when a page uses it.

## Every section

Each card opens the first page of a section. The tree on the left lists
every page.

<!-- docsite: sections -->

## More pages

<!-- docsite: cards -->

- [Recipes and common mistakes](guide/recipes.md): Copy a finished component into your app, then try the matching [gallery example](guide/gallery.md).
- [Theme](theme.md): Choose the colors, corner sizes, shadows and fonts of your app, in light and dark mode.
- [Find an API by task](guide/reference.md): Find the header for a task, then each of its declarations with a compiled example.
- [Combined consumer text](../llms-full.txt): The guide, the API index and every API page in one text file for offline reading.
- [The gallery app](../apps/gallery/README.md): Run the examples without a window, pick an interaction state and save a picture of it.
- [Developer index](internals/llms.txt): Follow a frame from input to pixels and find the tools for measuring its work.
- [Decision 0001: Bulk append](decisions/0001-bulk-append.md): Why known-size batches use `Array::push_uninit` instead of a new writer API.
- [Decision 0002: Release instruction baseline](decisions/0002-release-isa.md): Why x86-64 release builds target x86-64-v2 and profile-guided optimization was deferred.
- [Contributing](../CONTRIBUTING.md): What the project optimizes for, how to design a library call, and how to build, verify and hand off a change.
- [Reviewing a change](dev/reviewing.md): The checklist every review covers, the severity levels and the format of a finding.