// model: text boundaries (graphemes, words) and the input rule regex engine.
#include "model_builder.h"
#include "model/regex.h"
#include "model/text.h"

namespace iw::test_model {

using namespace iw::test;

// Expected integer lists: expect_list(file, line, got, 0, 1, 2).
template<typename T, typename... I> void expect_list(const char* file, int line, Slice<T> got, I... want) {
  i64 expected[] = {(i64)want...};
  bool ok = got.len == sizeof...(I);
  for (usize i = 0; ok && i < got.len; i++) ok = (i64)got[i] == expected[i];
  if (ok) return;
  String g, w;
  for (usize i = 0; i < got.len; i++) g.appendf("%s%lld", i ? ", " : "", (long long)got[i]);
  for (usize i = 0; i < sizeof...(I); i++) w.appendf("%s%lld", i ? ", " : "", (long long)expected[i]);
  ::iw::test::fail(file, line, "lists differ\n    got:  [%s]\n    want: [%s]", g.c_str(), w.c_str());
}
#define EXPECT_LIST(got, ...) ::iw::test_model::expect_list(__FILE__, __LINE__, (got).slice(), __VA_ARGS__)

static Array<u32> grapheme_stops(Str text) {
  Array<u32> out;
  out.push(0);
  for (u32 i = 0; i < text.len();) out.push(i = next_grapheme(text, i));
  return out;
}

static Array<u32> grapheme_back_stops(Str text) {
  Array<u32> rev;
  rev.push((u32)text.len());
  for (u32 i = (u32)text.len(); i > 0;) rev.push(i = prev_grapheme(text, i));
  Array<u32> out;
  for (u32 i = rev.len; i-- > 0;) out.push(rev[i]);
  return out;
}

TEST(model_text_graphemes) {
  EXPECT_LIST(grapheme_stops("abc"), 0, 1, 2, 3);
  EXPECT_LIST(grapheme_stops("a\r\nb"), 0, 1, 3, 4);
  EXPECT_LIST(grapheme_stops("e\u0301x"), 0, 3, 4);                       // combining mark
  EXPECT_LIST(grapheme_stops("a\U0001F44D\U0001F3FDb"), 0, 1, 9, 10);    // emoji + skin tone
  EXPECT_LIST(grapheme_stops("x\U0001F468\u200D\U0001F469\u200D\U0001F467y"), 0, 1, 19, 20);  // ZWJ family
  EXPECT_LIST(grapheme_stops("\U0001F1FA\U0001F1F8\U0001F1EC\U0001F1E7"), 0, 8, 16);           // flags pair up
  EXPECT_LIST(grapheme_stops("\u0915\u094D\u0937\u093F"), 0, 12);         // Devanagari conjunct
  EXPECT_LIST(grapheme_stops("\uAC01\u1100\u1161\u11A8!"), 0, 3, 12, 13);  // Hangul syllable, then L V T jamo
  EXPECT_LIST(grapheme_stops("a\x1A\xCC\x81"), 0, 1, 2, 4);               // the inline node stand-in is a control
  const Str samples[] = {"abc", "a\r\nb", "e\u0301x", "a\U0001F44D\U0001F3FDb", "\U0001F1FA\U0001F1F8\U0001F1EC\U0001F1E7",
                         "x\U0001F468\u200D\U0001F469y", "\u0915\u094D\u0937\u093Fz", "\U0001F1FA\U0001F1F8\U0001F1EC"};
  for (Str s : samples) {
    Array<u32> f = grapheme_stops(s), b = grapheme_back_stops(s);
    bool same = f.len == b.len;
    for (u32 i = 0; same && i < f.len; i++) same = f[i] == b[i];
    EXPECTF(same, "backward stops differ from forward for %.*s", (int)s.len(), s.ptr);
  }
  // Snapping out of a cluster or a UTF-8 sequence.
  Str s = "a\U0001F44D\U0001F3FDb";
  EXPECT_EQ(snap_grapheme(s, 3, 1), 9u);
  EXPECT_EQ(snap_grapheme(s, 3, -1), 1u);
  EXPECT_EQ(snap_grapheme(s, 6, -1), 1u);
  EXPECT(!is_grapheme_boundary(s, 5));
  EXPECT(is_grapheme_boundary(s, 9));
}

TEST(model_text_words) {
  Str s = "hello, world  foo";
  Array<u32> seq;
  seq.push(0);
  for (u32 i = 0; i < s.len();) seq.push(i = word_forward(s, i, WordStyle::End));
  EXPECT_LIST(seq, 0, 5, 6, 12, 17);
  seq.clear();
  seq.push(0);
  for (u32 i = 0; i < s.len();) seq.push(i = word_forward(s, i, WordStyle::Start));
  EXPECT_LIST(seq, 0, 5, 7, 14, 17);
  seq.clear();
  seq.push((u32)s.len());
  for (u32 i = (u32)s.len(); i > 0;) seq.push(i = word_backward(s, i));
  EXPECT_LIST(seq, 17, 14, 7, 5, 0);
  u32 a, b;
  word_at("say hello there", 6, &a, &b);
  EXPECT_EQ(a, 4u);
  EXPECT_EQ(b, 9u);
  Str cjk = "\u6211\u4EEC\u53BB\u5317\u4EAC\u5427";  // each ideograph is 3 bytes
  word_at(cjk, 9, &a, &b);
  EXPECTF(a <= 9 && b > 9 && b - a < cjk.len(), "cjk word %u-%u", a, b);
  // Words over multi-byte letters and marks stay on grapheme boundaries.
  Str accented = "caf\u00E9 na\u0131ve";
  EXPECT_EQ(word_forward(accented, 0), 5u);
  EXPECT_EQ(word_backward(accented, (u32)accented.len()), 6u);
  EXPECT_EQ(category_at("\x1A", 0), CatPunct);
}

// Boundaries are pluggable: an installed implementation is used by every caller.
static u32 every_byte_next(Str, u32 i) { return i + 1; }
static u32 every_byte_prev(Str, u32 i) { return i - 1; }
static bool every_byte_boundary(Str, u32) { return true; }

TEST(model_text_boundaries_are_pluggable) {
  TextBoundaries custom = builtin_text_boundaries();
  custom.next_grapheme = every_byte_next;
  custom.prev_grapheme = every_byte_prev;
  custom.is_grapheme_boundary = every_byte_boundary;
  set_text_boundaries(&custom);
  EXPECT_LIST(grapheme_stops("e\u0301"), 0, 1, 2, 3);
  set_text_boundaries(nullptr);
  EXPECT_LIST(grapheme_stops("e\u0301"), 0, 3);
}

struct RegexCase {
  Str pattern;
  Str flags;
  Str text;
  i32 start;  // -1: no match
  i32 end;
  i32 g1_start = -2;  // -2: not checked, -1: group 1 did not participate
  i32 g1_end = -2;
};

TEST(model_regex_matches) {
  const RegexCase cases[] = {
      {"^(#{1,6})\\s$", "", "## ", 0, 3, 0, 2},
      {"^(#{1,6})\\s$", "", "####### ", -1, 0},
      {R"re((?<![\*\w])\*\*([^\*\s](?:[^\*]*[^\*\s])?)\*\*$)re", "d", "a **bold**", 2, 10, 4, 8},
      {R"re((?<![\*\w])\*\*([^\*\s](?:[^\*]*[^\*\s])?)\*\*$)re", "d", "x**no**", -1, 0},
      {R"re((?<![\*\w])\*([^\*\s](?:[^\*]*[^\*\s])?)\*$)re", "d", "a *em*", 2, 6, 3, 5},
      {R"re((?<!`)`([^`]+)`$)re", "d", "x `code`", 2, 8, 3, 7},
      {R"re((?<!\d)1\/2$)re", "", "a 1/2", 2, 5},
      {R"re((?<!\d)1\/2$)re", "", "11/2", -1, 0},
      {R"re(\(c\)$)re", "i", "x (C)", 2, 5},
      {R"re(\.\.\.$)re", "", "wait...", 4, 7},
      {R"re((?:^|[\s{[(<'"\u2018\u201C])(")$)re", "", "say \"", 3, 5, 4, 5},
      {R"re((?:^|[\s{[(<'"\u2018\u201C])(")$)re", "", "\"", 0, 1, 0, 1},
      {R"re((?:^|[\s{[(<'"\u2018\u201C])(")$)re", "", "a\"", -1, 0},
      {R"re(^\s*>\s$)re", "", "  > ", 0, 4},
      {R"re(^\s*\[( |x|X)?\]\s$)re", "", "[x] ", 0, 4, 1, 2},
      {R"re(^\s*\[( |x|X)?\]\s$)re", "", "[] ", 0, 3, -1, -1},
      {R"re(^```([\w+#.-]*)\s$)re", "", "```c++ ", 0, 7, 3, 6},
      {R"re(^(?:---|\*\*\*\s|___\s)$)re", "", "---", 0, 3},
      {R"re(^\s*:::(\w+)\s$)re", "", ":::note ", 0, 8, 3, 7},
      {"a+?b", "", "xaaab", 1, 5},
      {"a{2,3}", "", "aaaa", 0, 3},
      {"a{2,}?", "", "aaaa", 0, 2},
      {"(a|ab)(c|bcd)(d*)", "", "abcd", 0, 4, 0, 1},
      {"[^]", "", "\n", 0, 1},
      {"[]", "", "a", -1, 0},
      {".", "", "\n", -1, 0},
      {"\\u00e9+$", "", "caf\u00E9\u00E9", 3, 7},
      {"[\u00E0-\u00FF]$", "", "caf\u00E9", 3, 5},
      {"(?=b)\\w", "", "ab", 1, 2},
      {"a(?!b)", "", "abac", 2, 3},
      {"(?<=\u00E9)x", "", "\u00E9x", 2, 3},
      {"\\bx", "", "x", 0, 1},
      {"\\bcat\\b", "", "concat cat", 7, 10},
      {"\\Bcat", "", "cat concat", 7, 10},
      {"\\b\\d+\\b", "", "a1 22 b", 3, 5},
      {"x\\b", "", "x\u00E9", 0, 1},  // \w is ASCII: x then a non-word char
      {"(?<=\\bh)i", "", "a hi", 3, 4},
      {"[\\b]", "", "\b", 0, 1},
      {"[\\B]", "", "B", 0, 1},
      {"\\1", "", "a", -2, 0},  // back references are not supported: compile error
  };
  for (const RegexCase& c : cases) {
    String err;
    Regex* re = regex_compile(c.pattern, c.flags, &err);
    if (c.start == -2) {
      EXPECTF(!re && err.len(), "/%.*s/ should not compile", (int)c.pattern.len(), c.pattern.ptr);
      regex_free(re);
      continue;
    }
    if (!re) {
      ::iw::test::fail(__FILE__, __LINE__, "/%.*s/: %s", (int)c.pattern.len(), c.pattern.ptr, err.c_str());
      continue;
    }
    RegexMatch m;
    bool found = regex_search(re, c.text, &m);
    if (c.start < 0) {
      EXPECTF(!found, "/%.*s/ matched %.*s at %d", (int)c.pattern.len(), c.pattern.ptr, (int)c.text.len(), c.text.ptr, m.start[0]);
    } else if (!found) {
      ::iw::test::fail(__FILE__, __LINE__, "/%.*s/ did not match %.*s", (int)c.pattern.len(), c.pattern.ptr, (int)c.text.len(), c.text.ptr);
    } else {
      EXPECTF(m.start[0] == c.start && m.end[0] == c.end, "/%.*s/ on %.*s: %d-%d, want %d-%d", (int)c.pattern.len(), c.pattern.ptr,
              (int)c.text.len(), c.text.ptr, m.start[0], m.end[0], c.start, c.end);
      if (c.g1_start != -2)
        EXPECTF(m.start[1] == c.g1_start && (c.g1_start < 0 || m.end[1] == c.g1_end), "/%.*s/ group 1: %d-%d, want %d-%d",
                (int)c.pattern.len(), c.pattern.ptr, m.start[1], m.end[1], c.g1_start, c.g1_end);
    }
    regex_free(re);
  }
}

TEST(model_regex_errors_and_budget) {
  const Str bad[] = {"(", "a)", "[a", "a{2,1}", "*a", "(?<=a+)b", "a\\", "(?P<x>a)"};
  for (Str p : bad) {
    String err;
    Regex* re = regex_compile(p, Str(), &err);
    EXPECTF(!re && err.len(), "/%.*s/ should be rejected", (int)p.len(), p.ptr);
    regex_free(re);
  }
  // Catastrophic backtracking stops at the step budget instead of hanging.
  Regex* re = regex_compile("(a*)*b$");
  REQUIRE(re);
  String text;
  for (u32 i = 0; i < 40; i++) text.append('a');
  RegexMatch m;
  EXPECT(!regex_search(re, text.str(), &m));
  regex_free(re);
  // A valid match requiring more than the million-instruction allowance is rejected.
  // Unlike the missing suffix above, the fast rejection path cannot answer this one.
  re = regex_compile("^a+c");
  REQUIRE(re);
  EXPECT(regex_search(re, "aaac", &m));
  while (text.len() < 600000) text.append('a');
  text.append('c');
  EXPECT(!regex_search(re, text.str(), &m));
  regex_free(re);
  // Random patterns built from regex syntax never crash the compiler or the matcher.
  const char atoms[] = "ab()[]^$*+?{}|\\.-,0123456789dws<=!:";
  u32 seed = 7;
  for (u32 iter = 0; iter < 3000; iter++) {
    char buf[24];
    seed = seed * 1103515245 + 12345;
    u32 n = 1 + (seed >> 16) % 20;
    for (u32 i = 0; i < n; i++) {
      seed = seed * 1103515245 + 12345;
      buf[i] = atoms[(seed >> 16) % (sizeof atoms - 1)];
    }
    Regex* r = regex_compile(Str(buf, n));
    if (r) {
      regex_search(r, "aab(b)[]{}-,09 dw", &m);
      regex_free(r);
    }
  }
}

// Backtracking across Vm's 64-frame inline stack into heap storage returns exact captures.
TEST(model_regex_backtrack_succeeds_across_heap_stack_spill) {
  Regex* re = regex_compile("^(a+)(a{5})b$");
  REQUIRE(re);
  String text;
  for (u32 i = 0; i < 100; i++) text.append('a');
  text.append('b');
  RegexMatch m;
  REQUIRE(regex_search(re, text.str(), &m));
  EXPECT_EQ(m.groups, 3u);
  EXPECT_EQ(m.start[0], 0);
  EXPECT_EQ(m.end[0], 101);
  EXPECT_EQ(m.start[1], 0);
  EXPECT_EQ(m.end[1], 95);
  EXPECT_EQ(m.start[2], 95);
  EXPECT_EQ(m.end[2], 100);
  regex_free(re);
}

}  // namespace iw::test_model
