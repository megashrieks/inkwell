# Build and run your app

This page takes you from an empty folder to a window of your own. You
install the tools, download the library, write a small app in one C++ file,
and build it two ways: a debug build while you work on it, and a release
build to give to other people.

You need to know basic C++, nothing more. Words with a special meaning in
this library, like [component](../guide/glossary.md#component), link to the
[glossary](../guide/glossary.md), which explains each one in a few lines.

## What you need

On Windows, install the C++ tools in the
[build prerequisites](../../CONTRIBUTING.md#build-and-verify-from-the-repository-root):
the Visual Studio 2022 C++ Build Tools with the Windows SDK, and clang-cl 23
or newer, the compiler. You also need Git to download the code. The same
table lists what to install on Linux and macOS.

Then open PowerShell in an empty folder and run:

```powershell
git clone https://github.com/megashrieks/inkwell.git
Set-Location inkwell
mkdir my-app
```

The first line downloads the library into a folder named `inkwell`, the
second moves into it, and the third makes an empty `my-app` folder for your
code. Run every other command on this page in the `inkwell` folder, the one
that holds `build.bat`.

## A first app

A [component](../guide/glossary.md#component) is a C++ function that returns
a piece of UI as a `Node*`: a [node](../guide/glossary.md#node), the
description of what to draw. Our component is `Hello`: a title, and a button
that counts your clicks.

To count, `Hello` needs [state](../guide/glossary.md#state): data a
component keeps from one [render](../guide/glossary.md#render) to the next.
To render is to run the component function and update the window from what
it returns. `use_state(0)` gives `Hello` a number that starts at 0. It
returns a `StateHandle<i32>` (`i32` is the library's 32-bit `int`):
`clicks.get()` reads the number, and `clicks.set(n)` stores a new one and
renders `Hello` again.

`add_one` is an [event handler](../guide/glossary.md#event-handler): a
function the library calls when something happens, here a click. It adds
one to the count. It copies `clicks` into itself with `[clicks]`, because it
runs after `Hello` has returned.

`div(classes, children...)` makes a plain box and puts the children in
it. Its [class names](../guide/glossary.md#class-names) set its
[layout](../guide/glossary.md#layout): `flex flex-col` stacks the children
in a column, `items-start` lines them up on the left, `gap-2` leaves 8
pixels between them and `p-4` leaves 16 pixels of space around them.

`txt(classes, text)` draws a line of text, here large (`text-lg`) and
semibold (`font-semibold`).

`Button(props, label)` draws a button. Its
[props](../guide/glossary.md#props), the settings in braces, set
`.on_click`: the event handler to call on a click. Its label comes from
`fmt`, which builds a string the way `printf` does, with the count in
place of `%d`.

```cpp preview=Hello alt="The words Hello from inkwell in large type, above a button labeled Clicks: 0"
Node* Hello() {
  StateHandle<i32> clicks = use_state(0);
  auto add_one = [clicks] { clicks.set(clicks.get() + 1); };
  return div("flex flex-col items-start gap-2 p-4",
             txt("text-lg font-semibold", "Hello from inkwell"),
             Button({.on_click = add_one},
                    fmt("Clicks: %d", clicks.get())));
}
```

The picture shows what `Hello` draws before any click: the title, and under
it a button labeled "Clicks: 0". Each click calls `add_one`, the count goes
up by one, and `Hello` renders again with the new label: "Clicks: 1", then
"Clicks: 2", and so on.

## The whole file

An app also needs a `main` function that opens a window and shows `Hello`
in it.

`platform::init()` connects the app to the operating system, and
`platform::shutdown()` disconnects it at the end. `AppWindow` is a window
with a UI inside. `app.open(...)` creates it with a title and a size in
pixels, `app.rt.mount(Hello)` makes `Hello` its content, and `app.show()`
puts it on the screen with its first frame already drawn. `platform::run()`
then handles your clicks and key presses until you close the window.

`run_hello` is a function of its own so that the window is closed and freed
when it returns, before `platform::shutdown()` runs.

The `#include` lines at the top bring in the two parts the file uses:
`ui/app_window.h` for the window and `ui/components/button.h` for the
button. The `using namespace` lines let you write `Button` instead of
`iw::ui::components::Button`.

```cpp file=main.cpp shots="Keyboard focus=Hello focus=role=button" alt="The same title and button, with a focus ring around the button"
#include "ui/app_window.h"
#include "ui/components/button.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* Hello() {
  StateHandle<i32> clicks = use_state(0);
  auto add_one = [clicks] { clicks.set(clicks.get() + 1); };
  return div("flex flex-col items-start gap-2 p-4",
             txt("text-lg font-semibold", "Hello from inkwell"),
             Button({.on_click = add_one},
                    fmt("Clicks: %d", clicks.get())));
}

int run_hello() {
  AppWindow app;
  if (!app.open({.title = "Hello", .width = 400, .height = 240})) return 1;
  app.rt.mount(Hello);
  app.show();
  return platform::run();
}

int main() {
  if (!platform::init()) return 1;
  int result = run_hello();
  platform::shutdown();
  return result;
}
```

This is the whole program. The picture shows the window's content with the
keyboard focus on the button: press Tab to move the focus there, and Space
to click it without the mouse.

## Build and run it

Save the whole file above as `my-app\main.cpp`. Then, in PowerShell in the
`inkwell` folder, run:

```powershell
.\build.bat debug my-app\main.cpp
.\build\debug\consumer.exe
```

The first line compiles the library and your file, and links them into
`build\debug\consumer.exe`. It builds only your app and does not run it. The
second line starts the app: a window titled Hello opens. Click the button
and its label counts up. Close the window to end the app.

This is a debug build, the one to use while you work. The app runs slower,
but it checks your code as it runs. It stops with a report when the app
reads or writes memory it should not, such as past the end of an array, and
when a check inside the library fails. The report prints in the PowerShell
window.

## A release build

When the app works, build it for other people:

```powershell
.\build.bat release my-app\main.cpp
.\build\release\consumer.exe
```

The release build is optimized and leaves out the debug checks, so the app
runs faster. It opens no console window, and the C++ runtime is built into
the `.exe`. It needs a processor with SSE4.2, the level called x86-64-v2
(see [decision 0002](../decisions/0002-release-isa.md)). On an older one it
shows "This build needs a CPU with SSE4.2 (x86-64-v2)" and closes.

## Change it and build again

Change "Hello from inkwell" in `my-app\main.cpp` to your name, save the
file, and run the two lines of the debug build again. The window shows your
name.

On Windows the build compiles the library and your app again only when a
file they include changed. You changed only your file, so this time the
build compiles just your app and links it, and it finishes sooner than the
first time.

## On Linux and macOS

Install what the
[build prerequisites](../../CONTRIBUTING.md#build-and-verify-from-the-repository-root)
list for your system and download the code with the same `git clone` line.
Then, in a terminal in the `inkwell` folder, use `build.sh` instead of
`build.bat`:

```sh
./build.sh debug my-app/main.cpp
./build/debug/consumer
```

The first line builds `build/debug/consumer` from the library and your
file, and the second starts it. For the release build, run
`./build.sh release my-app/main.cpp` and start `./build/release/consumer`.
Nothing in `main.cpp` changes: it uses only the library's public headers.

## What your file can include

Include the library's public headers: the ones the
[API reference](../guide/reference.md) lists. Each API page is named after
its header, such as `ui/components/button.h` for `Button`, or `ui/router.h`
for the pages an app can switch between. Do not include the library's
implementation files, such as `src/inkwell.cpp`: the build compiles the
library for you.

The library uses the operating system's SDK headers, such as `windows.h`,
only inside its own files. The public headers do not include them, so their
names are not visible in your file.

The build compiles your file with the library's settings: C++20, with the
compiler's warnings on and each one an error, and without C++ exceptions or
run-time type information. So a warning stops the build until you fix it,
and `throw`, `try` and `dynamic_cast` do not compile.

For another small app, see `tests/consumer.cpp`. It has no window: it
declares a route, the page an app shows at the address `/`, reads the same
address from a JSON setting and checks that the two match. The full build
compiles it as `consumer_check` and runs it, so it never replaces your
`consumer.exe`.

## What the build does

You do not need this part to build an app, but it helps when a build fails.

The scripts first prepare the library's shaders, the small programs the
graphics card runs to draw. On Windows they become C++ headers, so no shader
compiler runs when your app starts. Then the scripts compile the whole
library as one translation unit, `src/inkwell.cpp`, a file that includes all
the others, and link it with your app.

`.\build.bat` with no file is the library's full build, for working on the
library itself. It links the same library object into the gallery, the
files app, the playground and `consumer_check`, then builds the tests and
runs them. It also needs Python 3.9 or newer for one of its checks.

The tests are built another way. Their files, `tests/tests_*.cpp`, include
the library's implementation files directly, split by module, so the tests
can look inside the library and count its internal work.

## Where to go next

[Your first app: a keyed list](../guide/keyed-list.md) builds a to-do list
one step at a time, with check boxes, state and keys.
[Build a UI with the gallery](../guide/gallery.md) shows the components you
can use, each with a picture and its code.