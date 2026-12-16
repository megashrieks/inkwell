# `text/direction.h`

Minimal paragraph base-direction enum shared by text layout, bidirectional resolution, and UI text styling without pulling in heavier text or DOM headers.

`text/direction.h` depends only on `base/core.h` (for `u8`) and defines `Direction`, which `TextParams` (`text/text_layout.h`) and UI `dir` styling use to choose each paragraph's UAX #9 base embedding level.

```cpp
enum class Direction : u8 {
  Ltr, Rtl, Auto
};
```

Scoped `u8` enum specifying the paragraph base writing direction: `Direction::Ltr` forces base embedding level `0` (left-to-right), `Direction::Rtl` forces base embedding level `1` (right-to-left), and `Direction::Auto` infers the base level per paragraph from the first strong directional character outside isolates via UAX #9 rules P2 and P3 (`bidi_first_strong` / `kBidiAuto` in `text/bidi.h`), falling back to `Ltr` (`0`) when a paragraph contains no strong characters. In `TextLayout`, each paragraph's resolved base direction governs line-edge visual ordering, logical-to-visual alignment, and trailing whitespace reset.

Example (`paragraph.inc`):

```cpp
#include "text/direction.h"

using namespace iw;
using namespace iw::text;

constexpr Direction reading_order = Direction::Auto;
```

Defines a compile-time constant `reading_order` set to `Direction::Auto`, selecting automatic per-paragraph base direction detection for fields such as `TextParams::direction` (`text/text_layout.h`) so mixed-script or user-authored paragraphs adapt to their leading strong character while defaulting empty or neutral paragraphs to left-to-right.
