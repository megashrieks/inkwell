#pragma once
// A small backtracking regular expression engine over UTF-8 text, for input rules (markdown
// shortcuts) that plugins declare as JavaScript-style patterns. Supported: literals and escapes
// (\d \w \s and their negations, \uXXXX, \t \n \r), classes with ranges and negation, '.',
// capturing and non-capturing groups, alternation, greedy and lazy quantifiers (* + ? {n} {n,}
// {n,m}), anchors ^ $ and word boundaries \b \B, lookahead (?= ?!) and lookbehind (?<= ?<!) of bounded width, and the 'i'
// flag (ASCII case folding). \w, \d and \s follow JavaScript without the u flag. Offsets in matches
// are byte offsets. Matching is bounded (a step budget), so a pathological pattern fails instead of
// hanging.
#include "base/base.h"

namespace iw::model {

constexpr u32 kRegexMaxGroups = 10;

struct RegexMatch {
  i32 start[kRegexMaxGroups];  // group 0 is the whole match; -1 when a group did not participate
  i32 end[kRegexMaxGroups];
  u32 groups = 0;  // capturing groups + 1
  bool has(u32 g) const { return g < groups && start[g] >= 0; }
  Str group(Str text, u32 g) const { return has(g) ? sub(text, (usize)start[g], (usize)(end[g] - start[g])) : Str(); }
};

struct Regex;
// Compiles pattern (flags: "i", "d" and "u" are accepted; "d" and "u" change nothing here).
// Returns null and sets err on syntax errors or unsupported constructs.
Regex* regex_compile(Str pattern, Str flags = Str(), String* err = nullptr);
void regex_free(Regex* re);
// The leftmost match in text.
bool regex_search(const Regex* re, Str text, RegexMatch* m);
u32 regex_groups(const Regex* re);

// JavaScript's whitespace (\s, String.prototype.trim): ASCII whitespace, NBSP, the Unicode space
// separators, line and paragraph separators and the BOM.
bool js_space(u32 codepoint);
Str js_trim_start(Str s);
Str js_trim_end(Str s);
inline Str js_trim(Str s) { return js_trim_end(js_trim_start(s)); }

}  // namespace iw::model
