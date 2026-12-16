#pragma once
// Lexical scanners with inline common states. Spans use UTF-8 byte offsets.
//   Array<syntax::Span> spans;
//   syntax::highlight(syntax::Lang::Tsx, source, &spans);
#include "base/base.h"
#include "text/color_run.h"

namespace iw::syntax {

enum class Lang : u8 {
  Plain, TypeScript, Tsx, JavaScript, Jsx, Json, Css, Html, Xml, Markdown, Python, Shell, C, Cpp, Rust, Go, Diff,
  Count,
};

// The language of a name, an alias or a file extension, ASCII case-insensitive ("typescript", "ts",
// "mts", "js", "c++", "h", "sh", "zsh", "md", "py", "rs", "golang"...). Plain when unknown.
Lang lang_from_name(Str name);
// The canonical name ("typescript", "plaintext" for Plain).
Str lang_name(Lang lang);
Str lang_label(Lang lang);

// Lexical categories independent of theme.
enum class Tok : u8 {
  Text,          // the default foreground (never emitted)
  Comment,
  Keyword,       // keywords, storage, operators
  String,
  Constant,      // literals, numbers, built-ins, CSS properties, JSON keys
  Entity,        // functions, called names, attribute names
  Variable,      // parameters, custom properties, list markers
  Tag,           // tag names, quotes, inserted lines
  Regexp,
  RegexpEscape,  // bold
  Invalid,       // italic
  Deleted,       // deleted lines
  Heading,       // bold: headings, separators
  Bold,
  Italic,
  Strike,
  Link,          // underlined: link texts
  Url,           // underlined
  Range,         // bold: diff hunk ranges
  Type,          // type names: built-in types, declared types, capitalized names
  Property, Punctuation, Attribute,
  Count,
};

// Optional font treatments.
enum FontStyle : u8 { FontItalic = 1, FontBold = 2, FontUnderline = 4, FontStrike = 8 };

// The inks of one mode. Code blocks paint on the card surface ("bg-card").
struct Theme {
  Color foreground;
  Color color[(u32)Tok::Count];
  u8 font[(u32)Tok::Count];
  // Terminal colors (ansi_parse): black, red, green, yellow, blue, magenta, cyan, white, then the
  // bright ones.
  Color ansi[16];
};
extern const Theme kCodeThemes[2];  // light, dark

// Bytes [from, to) colored as tok.
struct Span {
  u32 from = 0, to = 0;
  Tok tok = Tok::Text;
};

// What a line ends in: the next line's start state. The zero state is the start of a text. States
// compare by value. Guests keep their entire bit budget; wrappers have separate metadata.
struct StateBytes;
struct LineState {
  u64 lo = 0, hi = 0;
  u32 wrapper = 0;
  StateBytes* spill = nullptr;  // immutable rare deep stack or long delimiter
  LineState() = default;
  LineState(const LineState&);
  LineState& operator=(const LineState&);
  LineState(LineState&&);
  LineState& operator=(LineState&&);
  ~LineState();
  bool operator==(const LineState&) const;
  bool operator!=(const LineState& o) const { return !(*this == o); }
};

// Tokenizes one line (its bytes without the line feed) that starts in `state`: appends the spans of
// its tokens (offsets in the line plus base) to out (null: only the state is wanted) and returns
// the state the line ends in. Text is left out (gaps are the default foreground), and adjacent
// spans of one kind merge only if contiguous. Ordinary states need no heap allocation.
//   state = highlight_line(Lang::Cpp, state, "/* continued", 0, &spans);
LineState highlight_line(Lang lang, LineState state, Str line, u32 base, Array<Span>* out);
// A whole text, line by line (offsets into text). Returns the state its last line ends in.
LineState highlight(Lang lang, Str text, Array<Span>* out);

// The color runs of a line in the code palette, as the CodeBlock component and the editor's code
// blocks draw it: spans are the line's tokens with offsets in the line (highlight_line with base
// 0), and each run is appended to out at base plus its offset. A run's light color comes from
// kCodeThemes[0] and its dark one from kCodeThemes[1] (kCodeThemes[0] with light_surface, for a
// light block in a dark page). The token's font bits set the rest: an italic token slants
// (oblique), a bold one draws a step bolder (weight kRunBolder) and an underlined or struck one
// draws its line, so "**bold**" in Markdown is one run of weight kRunBolder. Punctuation between
// the spans ({}()[]:;,.=+-*/<>!?&|%) and a keyword span starting with an operator
// (=+-*/<>!?&|%^~:) take the Punctuation color.
//   Array<Span> spans;
//   highlight_line(Lang::Cpp, {}, "int x = 1; // one", 0, &spans);
//   code_runs("int x = 1; // one", spans.slice(), 0, false, &runs);
//   // 5 runs: "int" [0, 3), "=" [6, 7), "1" [8, 9), ";" [9, 10), "// one" [11, 17)
void code_runs(Str line, Slice<const Span> spans, u32 base, bool light_surface, Array<text::ColorRun>* out);

// The start states of the lines of a text that changes (an editor's code block). An edit drops the
// states it invalidates; update() processes each dirty range until its state converges and skips
// the clean gap to the next edit. Updates stop at the requested line, resuming on demand.
//
//   LineStates ls;
//   line_states_reset(&ls, Lang::TypeScript, line_count);
//   line_states_update(&ls, last_visible + 1, line_of);   // Fn<Str(u32 line)>
//   highlight_line(ls.lang, ls.starts[i], line_of(i), 0, &spans);  // a line on screen
//   // Typing in line 12 (no line feed typed or deleted): one line, then the states converge.
//   line_states_edit(&ls, 12, 0, 0);
struct LineStates {
  Lang lang = Lang::Plain;
  Array<LineState> starts;  // the state each line starts in: up to date below `clean`
  u32 clean = 0;    // starts[0, clean) are up to date
  u32 known = 0;    // starts[clean, known) are from before the last edits: correct once a line ends in one
  struct Dirty { u32 first, stop; };
  Array<Dirty> dirty;  // sorted disjoint ranges of edited lines
  u64 tokenized = 0;  // lines tokenized by line_states_update so far (tests, benchmarks)
};
void line_states_reset(LineStates* ls, Lang lang, u32 line_count);
// A text edit in line `line` that removed `removed` line feeds and inserted `inserted` ones: lines
// [line, line + inserted] are new or changed, the ones after them moved.
void line_states_edit(LineStates* ls, u32 line, u32 removed, u32 inserted);
// Brings starts[0, min(until, line count)) up to date; line(i) is the text of line i (no line
// feed). Returns the lines tokenized. With a scratch and a sink, each line it tokenizes reaches
// sink(i, spans) once, in order, after starts[i + 1] is set, with the line's spans (offsets in
// the line, base 0) in the caller's scratch: a caller that draws those lines scans each one once,
// and a scratch with capacity makes no allocation. The last line is never tokenized (no line
// starts after it). The sink must not change ls.
//   Array<Span> scratch;  // keep it across updates
//   line_states_update(&ls, line_count, line_of, &scratch, [&](u32 i, Slice<const Span> spans) {
//     code_runs(line_of(i), spans, line_start[i], false, &runs);
//   });
u32 line_states_update(LineStates* ls, u32 until, const Fn<Str(u32)>& line, Array<Span>* scratch = nullptr,
                       const Fn<void(u32, Slice<const Span>)>& sink = nullptr);

// ---------------------------------------------------------------------------------------------
// Terminal output

// A run of terminal output in the colors of each theme (alpha 0: the default foreground).
struct AnsiSpan {
  u32 from = 0, to = 0;
  Color light, dark;
  u8 font = 0;  // FontStyle bits
};
// Text with SGR escape sequences (ESC [ ... m: the 16 theme colors, 256 colors, 24-bit colors,
// bold, dim, italic, underline, strikethrough): appends the text without escape sequences (others,
// such as cursor movement, are dropped too) to out_text, and the styled runs (offsets into what
// was appended) to out. Colors do not carry from one line to the next.
//   String clean; Array<AnsiSpan> colors; ansi_parse(input, &clean, &colors);
void ansi_parse(Str text, String* out_text, Array<AnsiSpan>* out);

}  // namespace iw::syntax
