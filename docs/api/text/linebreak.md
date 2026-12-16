# `text/linebreak.h`

Streaming Unicode UAX #14 line-breaking state machine with CSS `word-break` modes and optional web-compatible ASCII punctuation rules.

`text/linebreak.h` computes soft (`BreakKind::Allowed`) and hard (`BreakKind::Mandatory`) break opportunities one Unicode code point at a time in O(1) time and constant stack memory without allocating. It implements UAX #14 rules `LB2..LB31` (omitting `LB28a`, `LB15a`/`LB15b`, and `LB19a`, and using pair-form `LB25`), applies CSS `line-break: normal` by mapping UAX #14 class `CJ` (small kana and the prolonged sound mark, folded into `LineBreak::NS`) to `ID` while leaving other CJK `NS` code points such as `U+3005` and `U+30FB` as `NS`, and supports CSS `word-break` modes via `WordBreakMode`.

Public signatures share `u8` and `u32` (`base/core.h`).

```cpp
enum class BreakKind : u8 {
  None, Allowed, Mandatory
};
```

Scoped `u8` enum returned by `linebreak_step` describing the break opportunity immediately before the supplied code point: `BreakKind::None` (do not break), `BreakKind::Allowed` (soft wrap opportunity when the line overflows), and `BreakKind::Mandatory` (unconditional break after `BK`, `CR`, `LF`, or `NL`, except between `CR` and `LF` per `LB4`/`LB5`).

Example (`type_BreakKind.inc`):

```cpp
#include "text/linebreak.h"

using namespace iw;
using namespace iw::text;

constexpr auto example = BreakKind::Allowed;
```

Binds compile-time constant `example` to `BreakKind::Allowed`, representing a valid soft line-wrap point returned by `linebreak_step`. Line-wrapping loops compare each step result against `BreakKind::None`, `BreakKind::Allowed`, and `BreakKind::Mandatory` to decide where lines may or must end.

```cpp
enum class WordBreakMode : u8 {
  Normal, BreakAll, KeepAll
};
```

Scoped `u8` enum mirroring CSS `word-break`: `WordBreakMode::Normal` uses standard UAX #14 classes (with UAX #14 class `CJ`, small kana and the prolonged sound mark folded into `LineBreak::NS`, mapped to `ID` for CSS `line-break: normal` while other CJK `NS` characters remain `NS`), `WordBreakMode::BreakAll` maps `AL`, `HL`, and `NU` to `ID` to allow breaks between letters and digits, and `WordBreakMode::KeepAll` maps `ID`, `H2`, `H3`, `JL`, `JV`, and `JT` to `AL` to keep CJK and Hangul sequences unbroken across non-space boundaries.

Example (`type_WordBreakMode.inc`):

```cpp
#include "text/linebreak.h"

using namespace iw;
using namespace iw::text;

auto example(LineBreaker* lb) {
  return linebreak_init(lb, WordBreakMode::Normal);
}
```

Initializes a `LineBreaker` instance with `WordBreakMode::Normal` via `linebreak_init(lb, WordBreakMode::Normal)`, leaving the third boolean parameter at its default `true` so web-compatible ASCII space and punctuation rules are enabled before calling `linebreak_step`.

```cpp
struct LineBreaker {
  WordBreakMode mode = WordBreakMode::Normal;
};
```

Streaming line-breaking state machine carrying `WordBreakMode mode = WordBreakMode::Normal` along with internal state fields covering the previous line-break classes (`base`, `base_prev`, and `prev`, initialized to `LineBreak::BK` from `text/unicode.h`), stream-start flag (`started`), space and zero-width-space run flags (`spaces`, `zw`), East Asian wide flag (`base_wide`), regional-indicator parity (`ri_odd`), the web-compatibility toggle (default `true`), and the previous two code points (`last_cp`, `last_last_cp`). Always initialize with `linebreak_init` before calling `linebreak_step` on a new paragraph.

Example (`type_LineBreaker.inc`):

```cpp
#include "text/linebreak.h"

using namespace iw;
using namespace iw::text;

auto example(LineBreaker* lb) {
  return linebreak_step(lb, 1);
}
```

Feeds code point `1` (`U+0001`) into an initialized `LineBreaker` via `linebreak_step(lb, 1)`, returning the `BreakKind` immediately before that code point (`BreakKind::None` on the first character of a stream per `LB2`). Repeat in a UTF-8 decoding loop across the entire paragraph.

```cpp
inline void linebreak_init(LineBreaker* lb, WordBreakMode mode, bool chromium = true);
```

Resets `*lb` via `*lb = {}` to its default member initializers (`base`, `base_prev`, and `prev` set to `LineBreak::BK`, boolean flags `false` except the web-compatibility toggle `true`, and previous code points `0`), configures `lb->mode = mode`, and sets the third boolean parameter (`true` by default). When `true`, allows breaks after every ASCII space `' '` run (including before punctuation) and applies a compact printable-ASCII pair table where `'-'` and `'?'` break except before closing or terminating punctuation, `'$'`, `'/'`, `0x7F` (and quotes `'"'` or `'\''` after `'?'`), `'-'` before a digit breaks only after an ASCII letter or digit (breaking `"ABCD-1234"` but not `"-5"`), opening brackets `(<[{` break after selected punctuation, and `'/'` stays unbroken (keeping `"and/or"` together). When `false`, evaluates the pure UAX #14 subset without those ASCII overrides.

Example: `type_WordBreakMode.inc`, above.

```cpp
BreakKind linebreak_step(LineBreaker* lb, u32 cp);
```

Advances `lb` by one Unicode scalar value `cp` and returns the `BreakKind` (`None`, `Allowed`, or `Mandatory`) immediately before `cp`. Always returns `BreakKind::None` for the first code point after `linebreak_init` (`LB2`); callers handle end-of-text termination (`LB3`) once the input stream finishes.

Example: `type_LineBreaker.inc`, above.
