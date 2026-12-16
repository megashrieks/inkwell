# Glossary

The tutorials use a few words for the parts of a UI. Each entry says what
the word means in this library, and shows it in a small to-do list or a
settings page.

## Component

A component is a C++ function that returns a piece of UI as a `Node*`. While a
component renders, free builders and hooks in `iw::ui` (`div`, `txt`,
`use_state`, and so on) target the active render automatically.

A to-do list can have a `Task` component that draws one task, and a
`TodoList` component that draws the buttons and every task. The parts the
library gives you are components too: `Checkbox`, `Button` and `Switch`.

You use a component inside another one. `TodoList` uses `Task` once per
task, and each `Task` uses `Checkbox` once.

## Props

Props are the inputs of a component: a struct you fill in when you use it.

`Task` can take a `TaskProps` with the task's ID, so each row knows which
task it shows. `Checkbox` takes a `CheckboxProps`. You set only the fields
you need: `Checkbox({.id = "milk"})` sets the ID and leaves the rest at
their defaults.

A component reads its props and never changes them. To show something else,
the parent passes other props the next time it renders.

## Render

To render is to run a component function and update the window from the
nodes it returns.

The library renders every component once when it first appears. After that
it renders a component again when its state changes, or when its parent
renders and passes it different props. Ticking one task renders that one
`Task` again, not the whole list.

## Node

A node describes one part of the screen for one render: a box, a line of
text, an icon or a component. `div(...)` returns a node, and so does
`Button(...)`.

Nodes are thrown away after the render that made them. Keep the data in
state instead, and build the nodes from it again on every render: keep the
task titles, not the `Node*` of each row.

## State

State is data a component keeps from one render to the next: the tick on a
task, the text in a search box, the list of tasks itself.

`use_state(false)` creates a piece of state that starts as `false`, and
returns a `StateHandle` to it. Its `get()` reads the value. Its `set(true)`
stores a new value and renders the component again, so the screen shows it.

Each use of a component has its own state. Three tasks on the screen means
three separate ticks.

## Hook

A hook is a call that gives a component something to keep between renders.
Hooks start with `use_`: `use_state` keeps a value, and
`use_timeout` calls a function once, after a delay.

The library tells hooks apart by where you wrote them: the file, line and
column of the call. So a hook inside an `if` gets its own value back each
time the `if` runs, and the hooks after it are not affected.

Inside a loop, the calls from the same line are told apart by their order.
Skip the first one and its value goes to the next. For a list of rows that
keep state, make each row a component with a key instead.

## Key

A key is an ID you give each row of a list, with `->key(id)`. When the list
changes, the library matches the rows by key, so each row keeps its state.

In a to-do list, tick "Buy milk" and then reverse the list. With keys, the
tick moves to the bottom with "Buy milk". Without keys, the rows match by
position, so the tick stays on the top row and lands on another task.

Use an ID that stays with the task for its whole life. The row number is not
one: it changes when a task above it is removed.

## Layout

Layout is how the parts of a window get their size and place: side by side
or stacked, how far apart, and what changes when the window gets narrower.

You set the layout with class names on the box that holds the parts.
`flex flex-col gap-2` stacks the tasks of a to-do list with 8 pixels between
them. On a settings page, `grid md:grid-cols-2` shows two columns in a
window at least 768 pixels wide, and one column in a narrower one.

## Class names

Class names are the short words in the first string you pass to `div`.
Each one sets one thing about the box: `flex` puts its children in a row,
`gap-2` leaves 8 pixels between them, and `text-sm` makes the text small.

Sizes go in steps of 4 pixels: `gap-1` is 4 pixels, `gap-2` is 8 and `gap-4`
is 16. Colors come from the theme: `text-muted-foreground` is the theme's
gray text, so it reads well in both light and dark mode. The
[theme page](../theme.md) explains the color classes.

## Event handler

An event handler is a function the UI calls when something happens: a
click, a key press, a typed letter.

You pass it as a prop. A button's `.on_click` runs on a click, and a check
box's `.on_checked_change` gets the new tick as a `bool`. On a settings page, the
handler of an email switch can store the new value with `email.set(on)`.

A handler runs later, after your component has returned. So copy what it
needs into it, `[email]` and not `[&email]`: by the time you click, the
component's local variables are gone.
