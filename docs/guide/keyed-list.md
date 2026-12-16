# Your first app: a keyed list

You will build a small to-do list: three tasks with check boxes, and three
buttons that add a task, remove the first one and reverse the order. On the
way you meet the four ideas every app here is made of:
[components](glossary.md#component), [props](glossary.md#props),
[state](glossary.md#state) and [keys](glossary.md#key).

You need to know basic C++, nothing more. Each step adds a few lines, shows
the code and shows what it draws. Step 5 puts everything in one file, and
then you build it and run it.

## Get the code

The library builds on Windows with the tools listed in the
[build prerequisites](../../CONTRIBUTING.md#build-and-verify-from-the-repository-root).
Once they are installed, open PowerShell in an empty folder and run:

```powershell
git clone https://github.com/megashrieks/inkwell.git
Set-Location inkwell
mkdir my-app
```

The first line downloads the library into a folder named `inkwell`, the
second moves into that folder, and the third makes an empty `my-app` folder
for your code. If you already have the library, run only `mkdir my-app`, in
the folder that holds `build.bat`.

## Step 1: one task

A [component](glossary.md#component) is a C++ function that returns a piece
of UI as a `Node*`: a [node](glossary.md#node), the description of what to
draw.

Our first component is `BuyMilk`. It draws one task: a check box with the
title "Buy milk" beside it. It needs three calls.

`div(classes, children...)` makes a plain box and puts the children in
it. The first argument holds its [class names](glossary.md#class-names).
In `flex items-center gap-2`, `flex` puts the children in a row,
`items-center` lines up their middles, and `gap-2` leaves 8 pixels between
them: the number counts steps of 4 pixels. That is the box's
[layout](glossary.md#layout).

`Checkbox({.id = "milk"})` draws a check box. The part in braces is its
[props](glossary.md#props), the settings you pass to a component. Here we
set only an ID, so that the title can point at the box.

`Label({.for_id = "milk"}, "Buy milk")` draws the words "Buy milk" as the name of
the control whose ID is `milk`. Clicking the words then works like clicking
the box.

```cpp preview=BuyMilk alt="An empty check box with the words Buy milk to its right"
Node* BuyMilk() {
  return div("flex items-center gap-2",
             Checkbox({.id = "milk"}),
             Label({.for_id = "milk"}, "Buy milk"));
}
```

The picture shows what `BuyMilk` draws: an empty box and its title. Click
the box or the words and a tick appears. The check box keeps that tick on
its own, so your code cannot read it yet. Step 2 changes that.

## Step 2: remember the tick

[State](glossary.md#state) is data a component keeps from one
[render](glossary.md#render) to the next. To render is to run the component
function and update the window from what it returns. The library renders a
component when it first appears, and again each time its state changes.

`use_state(false)` creates a piece of state that starts as `false`. It
is a [hook](glossary.md#hook): a call starting with `use_` that keeps
something for the component between renders. It returns a
`StateHandle<bool>`. Its `get()` reads the value, and `set(true)` stores a
new value and renders the component again.

The new component, `Task`, keeps the tick in a state named `done`. Two more
props connect the check box to it. `.checked = done.get()` makes the box
show our value. `.on_checked_change` is an [event handler](glossary.md#event-handler):
a function the check box calls, with the new value, when you click it.

The handler copies `done` into itself with `[done]`. Always copy it, never
write `[&done]`: the handler runs on a click, long after `Task` has returned
and its local variables are gone.

When the task is done, `look` holds the class names
`line-through text-muted-foreground`, which cross the title out and make it
gray. `Label({.for_id = "milk", .classes = look}, "Buy milk")` passes
those class names in `.classes`.

```cpp shots="Keyboard focus=Task focus=#milk" alt="The Buy milk task with a focus ring around its empty check box"
Node* Task() {
  StateHandle<bool> done = use_state(false);
  Str look = "";
  if (done.get()) look = "line-through text-muted-foreground";
  return div("flex items-center gap-2",
             Checkbox({.checked = done.get(),
                       .id = "milk",
                       .on_checked_change = [done](bool on) { done.set(on); }}),
             Label({.for_id = "milk", .classes = look}, "Buy milk"));
}
```

The picture shows the task with the keyboard focus on its check box: the
ring marks where the Space key acts. Press Space and the box ticks, `done`
becomes `true`, and `Task` renders again with its title crossed out.

## Step 3: many tasks

A to-do list has more than one task, so `Task` needs to know which one to
show. That is the job of props. `TaskProps` holds one field, the task's
`id`, and `Task` now takes `const TaskProps& p`.

`kTitles` is a plain array of six titles. `kTitles[(p.id - 1) % 6]` picks
one of them: task 1 gets "Buy milk", task 2 gets "Call the bank", and task 7
starts over at "Buy milk".

`fmt("task-%u", p.id)` makes text the way `printf` does, so the check box
of task 1 gets the ID `task-1`. Each box needs its own ID: with one shared
ID, every title would tick the first box.

To use a component that takes props, write `component(Task, TaskProps{1})`.
`component` gives each use its own state, so ticking task 1 leaves task 2 alone.
`Checkbox` and the other library components make this `component` call for you,
inside their own function.

`ThreeTasks` stacks three tasks in a column. In `flex flex-col gap-2`,
`flex-col` turns the row that `flex` makes into a column, and `gap-2` leaves
8 pixels between the tasks.

```cpp preview=ThreeTasks alt="Three empty check boxes stacked, titled Buy milk, Call the bank and Water the plants"
constexpr Str kTitles[] = {"Buy milk",     "Call the bank",  "Water the plants",
                           "Pay the rent", "Book a haircut", "Return the books"};

struct TaskProps {
  u32 id;
};

Node* Task(const TaskProps& p) {
  StateHandle<bool> done = use_state(false);
  Str box = fmt("task-%u", p.id);
  Str look = "";
  if (done.get()) look = "line-through text-muted-foreground";
  return div("flex items-center gap-2",
             Checkbox({.checked = done.get(),
                       .id = box,
                       .on_checked_change = [done](bool on) { done.set(on); }}),
             Label({.for_id = box, .classes = look},
                   kTitles[(p.id - 1) % 6]));
}

Node* ThreeTasks() {
  return div("flex flex-col gap-2",
             component(Task, TaskProps{1}),
             component(Task, TaskProps{2}),
             component(Task, TaskProps{3}));
}
```

The picture shows three tasks drawn by one `Task` function. Each `component`
call made its own `Task`, with its own `done`. In the running app you can
tick Call the bank, and the two other boxes stay empty.

## Step 4: a list that changes

The list of tasks changes while the app runs, so it is state too. `List`
holds the task IDs in an `Array<u32>`, the library's growable array, and
`next_id`, the ID of the next new task. `first_tasks()` returns the
starting list: tasks 1, 2 and 3.

`use_state_with(first_tasks)` creates that state. It calls
`first_tasks` only once, when `TodoList` first appears. Writing
`use_state(first_tasks())` works too, but it builds a new list on every
render and throws it away.

`list.update(f)` changes the state in place: it calls `f` with the list,
then renders `TodoList` again. Each button uses it. `add` pushes a new ID,
`remove_first` removes the first ID, and `reverse` swaps the IDs end for
end.

`Button({...}, "Add task")` draws a button, and its `.on_click` prop is
the handler for a click. `ButtonSize::Sm` makes the buttons a little
smaller, and `ButtonVariant::Outline` gives the two other buttons a quieter,
outlined look.

`map(ids, f)` calls `f` once for each ID and returns all the rows.
`->key(id)` gives each row a [key](glossary.md#key): a name that stays with
the task wherever it moves.

`TodoList` returns a column, `flex flex-col gap-3`. It holds the row of
buttons, `flex gap-2`, and 12 pixels below it, `gap-3`, a column of the
tasks, `flex flex-col gap-2`.

```cpp continues preview=TodoList alt="The buttons Add task, Remove first and Reverse in a row, above three tasks"
struct List {
  Array<u32> ids;
  u32 next_id = 1;
};

List first_tasks() {
  List l;
  for (u32 i = 0; i < 3; i++) l.ids.push(l.next_id++);
  return l;
}

Node* TodoList() {
  StateHandle<List> list = use_state_with(first_tasks);
  auto add = [list] { list.update([](List& l) { l.ids.push(l.next_id++); }); };
  auto remove_first = [list] {
    list.update([](List& l) { if (!l.ids.empty()) l.ids.remove(0); });
  };
  auto reverse = [list] {
    list.update([](List& l) {
      u32 n = l.ids.len;
      for (u32 i = 0; i < n / 2; i++) swap(l.ids[i], l.ids[n - 1 - i]);
    });
  };
  ButtonSize sm = ButtonSize::Sm;
  ButtonVariant outline = ButtonVariant::Outline;
  Node* buttons = div(
      "flex gap-2",
      Button({.size = sm, .on_click = add}, "Add task"),
      Button({.variant = outline, .size = sm, .on_click = remove_first},
             "Remove first"),
      Button({.variant = outline, .size = sm, .on_click = reverse},
             "Reverse"));
  Node* tasks = map(list.get().ids, [&](u32 id) {
    return component(Task, TaskProps{id})->key(id);
  });
  return div("flex flex-col gap-3", buttons,
             div("flex flex-col gap-2", tasks));
}
```

The picture shows the list as it starts: the three buttons, and tasks 1 to 3
below them. Click **Add task** and Pay the rent appears at the bottom. Click
**Remove first** and Buy milk goes away.

The function you give `map` may use `[&]`, unlike the button handlers:
`map` calls it right away, while `TodoList` is still running, so the
variables it refers to still exist.

Each tick lives in its own `Task`, and `TodoList` only knows the IDs. The
key is what joins the two: it tells the library which `Task`, with which
tick, belongs to which ID after the list changes.

## Step 5: open a window

An app also needs a `main` function that opens a window and shows
`TodoList` in it.

`platform::init()` connects the app to the operating system, and
`platform::shutdown()` disconnects it at the end. `AppWindow` is a window
with a UI inside. `app.open(...)` creates it with a title and a size in
pixels, `app.rt.mount(TodoList)` makes `TodoList` its content, and
`app.show()` puts it on the screen. `platform::run()` then handles your
clicks and key presses until you close the window.

`run_list` is a function of its own so that the window is closed and freed
when it returns, before `platform::shutdown()` runs.

Save the whole file below as `my-app\main.cpp`. It holds the code of steps 3
and 4, the `#include` lines for the parts it uses, and `main`.

```cpp file=main.cpp shots="Keyboard focus=TodoList focus=role=button:Add task" alt="The to-do list with a focus ring around the Add task button"
#include "ui/app_window.h"
#include "ui/components/button.h"
#include "ui/components/form.h"
#include "ui/components/label.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr Str kTitles[] = {"Buy milk",     "Call the bank",  "Water the plants",
                           "Pay the rent", "Book a haircut", "Return the books"};

struct TaskProps {
  u32 id;
};

Node* Task(const TaskProps& p) {
  StateHandle<bool> done = use_state(false);
  Str box = fmt("task-%u", p.id);
  Str look = "";
  if (done.get()) look = "line-through text-muted-foreground";
  return div("flex items-center gap-2",
             Checkbox({.checked = done.get(),
                       .id = box,
                       .on_checked_change = [done](bool on) { done.set(on); }}),
             Label({.for_id = box, .classes = look},
                   kTitles[(p.id - 1) % 6]));
}

struct List {
  Array<u32> ids;
  u32 next_id = 1;
};

List first_tasks() {
  List l;
  for (u32 i = 0; i < 3; i++) l.ids.push(l.next_id++);
  return l;
}

Node* TodoList() {
  StateHandle<List> list = use_state_with(first_tasks);
  auto add = [list] { list.update([](List& l) { l.ids.push(l.next_id++); }); };
  auto remove_first = [list] {
    list.update([](List& l) { if (!l.ids.empty()) l.ids.remove(0); });
  };
  auto reverse = [list] {
    list.update([](List& l) {
      u32 n = l.ids.len;
      for (u32 i = 0; i < n / 2; i++) swap(l.ids[i], l.ids[n - 1 - i]);
    });
  };
  ButtonSize sm = ButtonSize::Sm;
  ButtonVariant outline = ButtonVariant::Outline;
  Node* buttons = div(
      "flex gap-2",
      Button({.size = sm, .on_click = add}, "Add task"),
      Button({.variant = outline, .size = sm, .on_click = remove_first},
             "Remove first"),
      Button({.variant = outline, .size = sm, .on_click = reverse},
             "Reverse"));
  Node* tasks = map(list.get().ids, [&](u32 id) {
    return component(Task, TaskProps{id})->key(id);
  });
  return div("flex flex-col gap-3", buttons,
             div("flex flex-col gap-2", tasks));
}

int run_list() {
  AppWindow app;
  if (!app.open({.title = "To-do", .width = 480, .height = 360})) return 1;
  app.rt.mount(TodoList);
  app.show();
  return platform::run();
}

int main() {
  if (!platform::init()) return 1;
  int result = run_list();
  platform::shutdown();
  return result;
}
```

The picture shows the window's content with the keyboard focus on **Add
task**. Press Tab to move on to the other buttons and then the check boxes,
and Space to press the focused button or tick the focused box.

## Build and run

In the same PowerShell window, from the `inkwell` folder, run:

```powershell
.\build.bat debug my-app\main.cpp
.\build\debug\consumer.exe
```

The first line compiles your file and the library into
`build\debug\consumer.exe`, and the second starts it: a window titled To-do
opens. The debug app runs extra checks and prints any warning in the
PowerShell window. For a faster app without them, run
`.\build.bat release my-app\main.cpp` and start `.\build\release\consumer.exe`.

## Try it: why keys matter

Tick **Buy milk**, then click **Reverse**. Buy milk moves to the bottom, and
its tick moves with it. The library matched each `Task` by its key, so the
tick stayed with its task.

Now delete `->key(id)` in `TodoList`, build and run again, and do the same.
This time the tick stays on the top row, next to Water the plants. Without
keys, rows match by position: the first `Task` keeps its tick and now shows
another task.

## Common mistakes

- **The row number as the key.** Writing `->key(i)` with `i` the position
  looks right until you click **Remove first**: Buy milk goes, and its tick
  lands on Call the bank, which is now in the first place. Use an ID that
  stays with the task, like `next_id` gives here.
- **`[&]` in a button handler.** `[&] { list.update(...); }` compiles, but
  the click comes after `TodoList` has returned, when `list` no longer
  exists. Write `[list]` to copy the handle.
- **No `main`.** If you save only the components, the build stops with a
  link error about a missing `main`. Save the whole file from step 5.
