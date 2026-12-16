# inkwell

A C++20 desktop UI library for Windows, Linux, and macOS with zero third-party runtime dependencies.

Write each part of a window as a C++ function using declarative components and utility classes. inkwell handles layout, styling, theming, input, text shaping, and GPU rendering (Direct3D 11 on Windows, OpenGL/EGL on Linux, Metal on macOS), redrawing only the dirty region when state changes.

**[Documentation](https://megashrieks.github.io/inkwell/)** - Getting started, tutorials, component gallery, theme guide, and full API reference. Every code sample and screenshot on the site is compiled and rendered from this repository.

## A quick look

```cpp
#include "ui/components/label.h"
#include "ui/components/switch.h"
#include "ui/tree.h"

using namespace iw::ui;

Node* EmailSwitch() {
  return div("flex items-center gap-2",
             Switch({.id = "email"}),
             Label({.for_id = "email"}, "Email me a weekly summary"));
}
```

## Highlights

- **Zero external runtime dependencies**: Built directly on native platform APIs with no C++ standard library runtime, exceptions, or RTTI.
- **Reactive C++20 components**: Function components, state hooks, keyed reconciliation, and virtualized lists and tables.
- **60+ built-in components**: Buttons, inputs, menus, dialogs, trees, tables, callouts, syntax-highlighted code blocks, charts, theme picker, and rich-text editor views.
- **200+ light and dark themes**: Contrast-checked color palettes, semantic tokens, and runtime theme switching.
- **Rich-document and filesystem layers**: Structured document model, Markdown and HTML codecs, and cross-platform filesystem watchers and file operations.
- **Built-in verification**: Headless UI testing harness, screenshot renderer, and micro-benchmark suite.

## Apps built with inkwell

- [inkwell-editor](https://github.com/megashrieks/inkwell-editor) - Native rich-text and Markdown editor
- [inkwell-files](https://github.com/megashrieks/inkwell-files) - Native desktop file manager

## Building

inkwell requires Clang 23 (C++20). See [Build and run](https://megashrieks.github.io/inkwell/start/build-and-run.html) for full prerequisites.

### Windows

Requires Visual Studio C++ build tools and Clang 23 (`clang-cl` + `lld-link`):

```bat
build.bat                # debug build and test suite
build.bat release        # release build and test suite
build.bat docs           # build the documentation site into build\site
build\release\gallery.exe
```

### Linux and macOS

Requires Clang 23 (`clang++`) and platform development headers (X11/EGL/GL/xkbcommon on Linux; Xcode Command Line Tools on macOS):

```sh
./build.sh               # debug build (ASan + UBSan) and test suite
./build.sh release       # release build and test suite
./build/release/gallery
```

## License

MIT. See [LICENSE](LICENSE).

Documentation fonts (Inter and JetBrains Mono) under `tools/docsite/` are licensed under the SIL Open Font License 1.1; see [tools/docsite/FONTS-LICENSE.txt](tools/docsite/FONTS-LICENSE.txt).
