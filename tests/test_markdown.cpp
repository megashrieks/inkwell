// format/markdown: blocks, inlines, the GitHub extensions, mentions and ticket references, source
// ranges, nesting caps, linear time on hostile input, and an optional CommonMark conformance run.
#include "test.h"
#include "markdown_work.h"
#include "format/json.h"
#include "format/markdown.h"

namespace iw::test_markdown {

using namespace iw::test;

// Extensions off unless asked for, so the HTML matches the reference renderer.
static constexpr md::Options kPlain = {.mentions = false, .ticket_refs = false};

static String html(Str src, const md::Options& o = kPlain) {
  Arena& a = scratch();
  ArenaScope scope(a);
  String out;
  EXPECT(md::to_html(md::parse(src, a, o), &out));
  return out;
}

static String dump(Str src, const md::Options& o = {}, bool ranges = false) {
  Arena& a = scratch();
  ArenaScope scope(a);
  String out;
  md::dump(md::parse(src, a, o), &out, {.ranges = ranges});
  return out;
}

static const md::Node* find_kind(const md::Doc* doc, md::Kind k, u32 nth = 0) {
  for (md::Walk w{doc->root}; w.next();)
    if (w.entering && w.node->kind == k && nth-- == 0) return w.node;
  return nullptr;
}

// Deepest chain of nodes of the given kinds.
static u32 max_depth(const md::Doc* doc, bool inlines) {
  u32 depth = 0, best = 0;
  for (md::Walk w{doc->root}; w.next();) {
    md::Kind k = w.node->kind;
    bool counted = inlines ? (k == md::Kind::Emph || k == md::Kind::Strong || k == md::Kind::Link || k == md::Kind::Image)
                           : (k == md::Kind::BlockQuote || k == md::Kind::List);
    if (!counted) continue;
    if (w.entering) best = max(best, ++depth);
    else depth--;
  }
  return best;
}

TEST(md_paragraphs_and_breaks) {
  EXPECT_EQ(html("a\nb").str(), "<p>a\nb</p>\n");
  EXPECT_EQ(html("  a\n   b  ").str(), "<p>a\nb</p>\n");
  EXPECT_EQ(html("a  \nb").str(), "<p>a<br />\nb</p>\n");
  EXPECT_EQ(html("a\\\nb").str(), "<p>a<br />\nb</p>\n");
  EXPECT_EQ(html("a \nb\\").str(), "<p>a\nb\\</p>\n");
  EXPECT_EQ(html("a\r\n\r\n\r\nb\r\nc").str(), "<p>a</p>\n<p>b\nc</p>\n");
  EXPECT_EQ(html("").str(), "");
  EXPECT_EQ(html(" \n\t\n").str(), "");
}

TEST(md_headings) {
  EXPECT_EQ(html("# A\n## B ##\n###### C\n####### D\n#5\n#").str(),
            "<h1>A</h1>\n<h2>B</h2>\n<h6>C</h6>\n<p>####### D\n#5</p>\n<h1></h1>\n");
  EXPECT_EQ(html("A\n===\nB\n---").str(), "<h1>A</h1>\n<h2>B</h2>\n");
  EXPECT_EQ(html("Foo\nbar\n---\n\n---\nx").str(), "<h2>Foo\nbar</h2>\n<hr />\n<p>x</p>\n");
  EXPECT_EQ(html("a\n\n---").str(), "<p>a</p>\n<hr />\n");
  EXPECT_EQ(html("- a\n---").str(), "<ul>\n<li>a</li>\n</ul>\n<hr />\n");
  EXPECT_EQ(html("# *a* `b` #").str(), "<h1><em>a</em> <code>b</code></h1>\n");
  EXPECT_EQ(dump("Title\n=====").str(), "(document\n  (heading 1\n    (text \"Title\")))");
}

TEST(md_thematic_breaks) {
  EXPECT_EQ(html("***\n- - -\n_ _ _ _\n--\n   ***").str(), "<hr />\n<hr />\n<hr />\n<p>--</p>\n<hr />\n");
  EXPECT_EQ(html("    ***").str(), "<pre><code>***\n</code></pre>\n");
}

TEST(md_code_blocks) {
  EXPECT_EQ(html("    a\n      b\n\n    c\nd").str(), "<pre><code>a\n  b\n\nc\n</code></pre>\n<p>d</p>\n");
  EXPECT_EQ(html("```rust title=x\nfn main() {}\n```\nafter").str(),
            "<pre><code class=\"language-rust\">fn main() {}\n</code></pre>\n<p>after</p>\n");
  EXPECT_EQ(html("~~~\na\n").str(), "<pre><code>a\n</code></pre>\n");
  EXPECT_EQ(html("  ```\n  a\n   b\nc\n  ```").str(), "<pre><code>a\n b\nc\n</code></pre>\n");
  EXPECT_EQ(html("````\n```\n````").str(), "<pre><code>```\n</code></pre>\n");
  EXPECT_EQ(html("``` a`b").str(), "<p>``` a`b</p>\n");
  EXPECT_EQ(html("```\n```").str(), "<pre><code></code></pre>\n");
  EXPECT_EQ(html("a\n    b").str(), "<p>a\nb</p>\n");

  Arena& a = scratch();
  ArenaScope scope(a);
  md::Doc* doc = md::parse("```c++ {x}\n<p>\n```", a);
  const md::Node* code = find_kind(doc, md::Kind::CodeBlock);
  REQUIRE(code);
  EXPECT(code->has(md::kFenced));
  EXPECT_EQ(code->extra, "c++ {x}");
  EXPECT_EQ(md::code_language(code), "c++");
  EXPECT_EQ(code->text, "<p>");
  EXPECT_EQ(code->number, 1u);
}

TEST(md_block_quotes) {
  EXPECT_EQ(html("> a\nb\n> c").str(), "<blockquote>\n<p>a\nb\nc</p>\n</blockquote>\n");
  EXPECT_EQ(html("> a\n\nb").str(), "<blockquote>\n<p>a</p>\n</blockquote>\n<p>b</p>\n");
  EXPECT_EQ(html("> # H\n> > x").str(), "<blockquote>\n<h1>H</h1>\n<blockquote>\n<p>x</p>\n</blockquote>\n</blockquote>\n");
  EXPECT_EQ(html("> a\n---").str(), "<blockquote>\n<p>a</p>\n</blockquote>\n<hr />\n");
  EXPECT_EQ(html(">     code\n> x").str(), "<blockquote>\n<pre><code>code\n</code></pre>\n<p>x</p>\n</blockquote>\n");
  EXPECT_EQ(html("> - a\nb").str(), "<blockquote>\n<ul>\n<li>a\nb</li>\n</ul>\n</blockquote>\n");
}

TEST(md_lists) {
  EXPECT_EQ(html("- a\n- b").str(), "<ul>\n<li>a</li>\n<li>b</li>\n</ul>\n");
  EXPECT_EQ(html("- a\n\n- b").str(), "<ul>\n<li>\n<p>a</p>\n</li>\n<li>\n<p>b</p>\n</li>\n</ul>\n");
  EXPECT_EQ(html("3. a\n4) b").str(), "<ol start=\"3\">\n<li>a</li>\n</ol>\n<ol start=\"4\">\n<li>b</li>\n</ol>\n");
  EXPECT_EQ(html("- a\n  - b\n\n    c\n- d").str(),
            "<ul>\n<li>a\n<ul>\n<li>\n<p>b</p>\n<p>c</p>\n</li>\n</ul>\n</li>\n<li>d</li>\n</ul>\n");
  EXPECT_EQ(html("- a\n+ b").str(), "<ul>\n<li>a</li>\n</ul>\n<ul>\n<li>b</li>\n</ul>\n");
  EXPECT_EQ(html("a\n2. b").str(), "<p>a\n2. b</p>\n");
  EXPECT_EQ(html("a\n1. b").str(), "<p>a</p>\n<ol>\n<li>b</li>\n</ol>\n");
  EXPECT_EQ(html("a\n-\nb").str(), "<h2>a</h2>\n<p>b</p>\n");
  EXPECT_EQ(html("- a\n  ```\n  x\n\n  ```\n- b").str(),
            "<ul>\n<li>a\n<pre><code>x\n\n</code></pre>\n</li>\n<li>b</li>\n</ul>\n");
  EXPECT_EQ(html("-\n  a\n- b").str(), "<ul>\n<li>a</li>\n<li>b</li>\n</ul>\n");
  EXPECT_EQ(html("1.  a\n\n    b").str(), "<ol>\n<li>\n<p>a</p>\n<p>b</p>\n</li>\n</ol>\n");
  EXPECT_EQ(html("-    a\n-     code\n").str(), "<ul>\n<li>a</li>\n<li>\n<pre><code>code\n</code></pre>\n</li>\n</ul>\n");
  EXPECT_EQ(html("* a\n\n\n* b").str(), "<ul>\n<li>\n<p>a</p>\n</li>\n<li>\n<p>b</p>\n</li>\n</ul>\n");
  EXPECT_EQ(html("- a\n- b\n\n  c\n- d").str(),
            "<ul>\n<li>\n<p>a</p>\n</li>\n<li>\n<p>b</p>\n<p>c</p>\n</li>\n<li>\n<p>d</p>\n</li>\n</ul>\n");
  EXPECT_EQ(dump("7) x").str(), "(document\n  (list 7) tight\n    (item\n      (paragraph\n        (text \"x\")))))");
}

TEST(md_task_lists) {
  EXPECT_EQ(html("- [ ] a\n- [x] b\n- [X] c\n- [ ]\n- [y] d").str(),
            "<ul>\n<li><input disabled=\"\" type=\"checkbox\"> a</li>\n"
            "<li><input checked=\"\" disabled=\"\" type=\"checkbox\"> b</li>\n"
            "<li><input checked=\"\" disabled=\"\" type=\"checkbox\"> c</li>\n"
            "<li>[ ]</li>\n<li>[y] d</li>\n</ul>\n");
  EXPECT_EQ(dump("1. [x] done").str(),
            "(document\n  (list 1. tight\n    (item [x]\n      (paragraph\n        (text \"done\")))))");
  md::Options no_gfm = kPlain;
  no_gfm.gfm = false;
  EXPECT_EQ(html("- [x] a", no_gfm).str(), "<ul>\n<li>[x] a</li>\n</ul>\n");
}

TEST(md_html_blocks) {
  EXPECT_EQ(html("<div>\n*a*\n</div>\n\nb").str(), "<div>\n*a*\n</div>\n<p>b</p>\n");
  EXPECT_EQ(html("<!-- c\n\nd -->\nx").str(), "<!-- c\n\nd -->\n<p>x</p>\n");
  md::Options no_gfm = kPlain;
  no_gfm.gfm = false;
  EXPECT_EQ(html("<script>\nif (a < b) {}\n</script>x\ny", no_gfm).str(), "<script>\nif (a < b) {}\n</script>x\n<p>y</p>\n");
  EXPECT_EQ(html("a\n<span>b</span>").str(), "<p>a\n<span>b</span></p>\n");
  EXPECT_EQ(html("<span a=\"1\">\nb").str(), "<span a=\"1\">\nb\n");
  EXPECT_EQ(dump("<hr>").str(), "(document\n  (html_block \"<hr>\"))");
}

// GFM documents render the disallowed raw HTML tags with "&lt;" (opening and closing, any case);
// the tree keeps them, and plain CommonMark passes them through.
TEST(md_disallowed_raw_html) {
  EXPECT_EQ(html("<script>\nif (a < b) {}\n</script>x\ny").str(), "&lt;script>\nif (a < b) {}\n&lt;/script>x\n<p>y</p>\n");
  EXPECT_EQ(html("a <TITLE> <xmp/> <iframe\nsrc=x> <scripts> <styles> <b>").str(),
            "<p>a &lt;TITLE> &lt;xmp/> &lt;iframe\nsrc=x> <scripts> <styles> <b></p>\n");
  EXPECT_EQ(html("<iframe>\n\n*a*").str(), "&lt;iframe>\n<p><em>a</em></p>\n");
  EXPECT_EQ(html("<style").str(), "&lt;style\n");
  EXPECT_EQ(html("<textarea>\n\n*a*").str(), "&lt;textarea>\n\n*a*\n");
  EXPECT_EQ(dump("<noembed>").str(), "(document\n  (html_block \"<noembed>\"))");
  md::Options no_gfm = kPlain;
  no_gfm.gfm = false;
  EXPECT_EQ(html("a <title> <plaintext>", no_gfm).str(), "<p>a <title> <plaintext></p>\n");
  // The filtered HTML is measured with the same budget as the rest.
  Arena& a = scratch();
  ArenaScope scope(a);
  md::Doc* doc = md::parse("<xmp>", a, kPlain);
  String out;
  EXPECT(!md::to_html(doc, &out, {.max_bytes = 8}));
  EXPECT(md::to_html(doc, &out, {.max_bytes = 9}));
  EXPECT_EQ(out.str(), "&lt;xmp>\n");
}

TEST(md_link_reference_definitions) {
  EXPECT_EQ(html("[foo]: /url \"title\"\n\n[foo]").str(), "<p><a href=\"/url\" title=\"title\">foo</a></p>\n");
  EXPECT_EQ(html("[x] and [y][Foo  bar] [Foo Bar][]\n\n[foo bar]: <a b> 'T'\n[x]:\n  /x").str(),
            "<p><a href=\"/x\">x</a> and <a href=\"a%20b\" title=\"T\">y</a> <a href=\"a%20b\" title=\"T\">Foo Bar</a></p>\n");
  EXPECT_EQ(html("[a]: /1\n[A]: /2\n\n[a]").str(), "<p><a href=\"/1\">a</a></p>\n");
  EXPECT_EQ(html("[a]: /u\nb\n\n[a]").str(), "<p>b</p>\n<p><a href=\"/u\">a</a></p>\n");
  EXPECT_EQ(html("[a]: /u 'bad' x\n\n[a]").str(), "<p>[a]: /u 'bad' x</p>\n<p>[a]</p>\n");
  EXPECT_EQ(html("[a][missing]\n\n[a]: /u").str(), "<p>[a][missing]</p>\n");
  EXPECT_EQ(html("> [q]: /q\n\n[q]").str(), "<blockquote>\n</blockquote>\n<p><a href=\"/q\">q</a></p>\n");
  EXPECT_EQ(html("[\xc3\x84\xc3\x9f]: /u\n\n[\xc3\xa4SS]").str(), "<p><a href=\"/u\">\xc3\xa4SS</a></p>\n");
}

// Labels match after full Unicode case folding, with whitespace runs collapsed.
TEST(md_link_label_case_folding) {
  // U+1E9E (capital sharp s) folds to "ss" like "SS".
  EXPECT_EQ(html("[\xe1\xba\x9e]\n\n[SS]: /u").str(), "<p><a href=\"/u\">\xe1\xba\x9e</a></p>\n");
  // Greek capitals alpha, gamma, omega and their small letters.
  EXPECT_EQ(html("[\xce\x91\xce\x93\xce\xa9]\n\n[\xce\xb1\xce\xb3\xcf\x89]: /u").str(),
            "<p><a href=\"/u\">\xce\x91\xce\x93\xce\xa9</a></p>\n");
  // Final sigma, small and capital sigma; and the Unicode 18 capital to small mapping of U+A7DD.
  EXPECT_EQ(html("[\xcf\x82]: /s\n\n[\xce\xa3] [\xcf\x83]").str(),
            "<p><a href=\"/s\">\xce\xa3</a> <a href=\"/s\">\xcf\x83</a></p>\n");
  // Small Cherokee letters fold to the capitals (U+AB70 to U+13A0), not the other way round.
  EXPECT_EQ(html("[\xea\xad\xb0]: /c\n\n[\xe1\x8e\xa0]").str(), "<p><a href=\"/c\">\xe1\x8e\xa0</a></p>\n");
  // Expansions in the middle of a label, across collapsed whitespace: U+FB00 (ff ligature).
  EXPECT_EQ(html("[\xef\xac\x80 \t\n  X]: /f\n\n[FF x]").str(), "<p><a href=\"/f\">FF x</a></p>\n");
  // Turkic-only folds are not applied: dotless i and capital I with dot above stay apart from i.
  EXPECT_EQ(html("[i]: /i\n\n[\xc4\xb1] [\xc4\xb0] [I]").str(), "<p>[\xc4\xb1] [\xc4\xb0] <a href=\"/i\">I</a></p>\n");
}

TEST(md_links) {
  EXPECT_EQ(html("[a](/u 'T')").str(), "<p><a href=\"/u\" title=\"T\">a</a></p>\n");
  EXPECT_EQ(html("[a [b] c](/u)").str(), "<p><a href=\"/u\">a [b] c</a></p>\n");
  EXPECT_EQ(html("[a [b](/i) c](/o)").str(), "<p>[a <a href=\"/i\">b</a> c](/o)</p>\n");
  EXPECT_EQ(html("[a](/u(1)) [b](<c d>) [e](\\(f)").str(),
            "<p><a href=\"/u(1)\">a</a> <a href=\"c%20d\">b</a> <a href=\"(f\">e</a></p>\n");
  EXPECT_EQ(html("![alt *e* `c`](/i.png \"t\")").str(), "<p><img src=\"/i.png\" alt=\"alt e c\" title=\"t\" /></p>\n");
  EXPECT_EQ(html("[*a*](u) [](v) [a] (u) [a](u \"t)").str(),
            "<p><a href=\"u\"><em>a</em></a> <a href=\"v\"></a> [a] (u) [a](u &quot;t)</p>\n");
  EXPECT_EQ(html("[![i](s)](l)").str(), "<p><a href=\"l\"><img src=\"s\" alt=\"i\" /></a></p>\n");
  EXPECT_EQ(html("*[a*](u)").str(), "<p>*<a href=\"u\">a*</a></p>\n");
  EXPECT_EQ(html("[a](u\n'multi\nline')").str(), "<p><a href=\"u\" title=\"multi\nline\">a</a></p>\n");
  EXPECT_EQ(html("[a](&lt;&amp;) [b](%20\xc3\xa4)").str(), "<p><a href=\"%3C&amp;\">a</a> <a href=\"%20%C3%A4\">b</a></p>\n");
  EXPECT_EQ(html("[a](<b)c>) [d](<e)f)").str(), "<p><a href=\"b)c\">a</a> [d](&lt;e)f)</p>\n");
  EXPECT_EQ(html("`[a](`b)").str(), "<p><code>[a](</code>b)</p>\n");
}

TEST(md_emphasis) {
  EXPECT_EQ(html("*a **b** c*").str(), "<p><em>a <strong>b</strong> c</em></p>\n");
  EXPECT_EQ(html("**a*").str(), "<p>*<em>a</em></p>\n");
  EXPECT_EQ(html("_a_b_").str(), "<p><em>a_b</em></p>\n");
  EXPECT_EQ(html("snake_case_name and a*b*c").str(), "<p>snake_case_name and a<em>b</em>c</p>\n");
  EXPECT_EQ(html("***a***").str(), "<p><em><strong>a</strong></em></p>\n");
  EXPECT_EQ(html("*a**b*").str(), "<p><em>a**b</em></p>\n");
  EXPECT_EQ(html("**a** * _ __").str(), "<p><strong>a</strong> * _ __</p>\n");
  EXPECT_EQ(html("*(*a*)*").str(), "<p><em>(<em>a</em>)</em></p>\n");
  EXPECT_EQ(html("__a__b").str(), "<p>__a__b</p>\n");
  EXPECT_EQ(html("**a\nb**").str(), "<p><strong>a\nb</strong></p>\n");
  EXPECT_EQ(html("*\xc2\xa1"
                 "a*\xc2\xa1")
                .str(),
            "<p><em>\xc2\xa1"
            "a</em>\xc2\xa1</p>\n");
  EXPECT_EQ(html("~~s~~ ~t~ ~~~u~~~ ~~v~").str(), "<p><del>s</del> <del>t</del> ~~~u~~~ ~~v~</p>\n");
  md::Options no_gfm = kPlain;
  no_gfm.gfm = false;
  EXPECT_EQ(html("~~s~~", no_gfm).str(), "<p>~~s~~</p>\n");
}

TEST(md_code_spans) {
  EXPECT_EQ(html("`a` `` a`b `` ` `` ` `a\nb` ``unclosed` `*a*`").str(),
            "<p><code>a</code> <code>a`b</code> <code>``</code> <code>a b</code> ``unclosed<code> </code><em>a</em>`</p>\n");
  EXPECT_EQ(html("`  `").str(), "<p><code>  </code></p>\n");
  EXPECT_EQ(html("`a\\`b").str(), "<p><code>a\\</code>b</p>\n");
}

TEST(md_escapes_and_entities) {
  EXPECT_EQ(html("\\*a\\* \\q \\\\").str(), "<p>*a* \\q \\</p>\n");
  EXPECT_EQ(html("&amp; &copy; &#65; &#x41; &nbsp;x &bogus; &#0; &auml;&mdash;&hellip;").str(),
            "<p>&amp; \xc2\xa9 A A \xc2\xa0x &amp;bogus; \xef\xbf\xbd \xc3\xa4\xe2\x80\x94\xe2\x80\xa6</p>\n");
  EXPECT_EQ(dump("a&lt;b").str(), "(document\n  (paragraph\n    (text \"a<b\")))");
  EXPECT_EQ(html("`&amp;` \\&amp;").str(), "<p><code>&amp;amp;</code> &amp;amp;</p>\n");
}

// The full set of HTML named references, multi-code point ones included; unknown names stay text.
TEST(md_named_entities) {
  EXPECT_EQ(dump("&ngE; &amp; &notanentity; &amp &Amp; &AMP;").str(),
            "(document\n  (paragraph\n    (text \"\xe2\x89\xa7\xcc\xb8 & &notanentity; &amp &Amp; &\")))");
  // Longest name, a non-BMP result, a two-letter result and a variation selector.
  EXPECT_EQ(html("&CounterClockwiseContourIntegral; &Afr; &fjlig; &lvertneqq;").str(),
            "<p>\xe2\x88\xb3 \xf0\x9d\x94\x84 fj \xe2\x89\xa8\xef\xb8\x80</p>\n");
  EXPECT_EQ(html("&CounterClockwiseContourIntegrals; &ngE &x;").str(), "<p>&amp;CounterClockwiseContourIntegrals; &amp;ngE &amp;x;</p>\n");
  // &nGt; and &nLt; decode one byte longer than they are, in titles, destinations and info strings.
  EXPECT_EQ(html("[a](&nGt; \"&nLt;&nGt;&nLt;&nGt;&nLt;\")").str(),
            "<p><a href=\"%E2%89%AB%E2%83%92\" title=\"\xe2\x89\xaa\xe2\x83\x92\xe2\x89\xab\xe2\x83\x92\xe2\x89\xaa\xe2\x83\x92"
            "\xe2\x89\xab\xe2\x83\x92\xe2\x89\xaa\xe2\x83\x92\">a</a></p>\n");
  EXPECT_EQ(html("``` &nGt;&nGt;\nx\n```").str(), "<pre><code class=\"language-\xe2\x89\xab\xe2\x83\x92\xe2\x89\xab\xe2\x83\x92\">x\n</code></pre>\n");
}

// Unicode punctuation and symbols (categories P and S) are spot-checked through emphasis flanking:
// in "a*Xb*" the opener is left-flanking, so it emphasizes, only when X is not punctuation.
TEST(md_unicode_punctuation) {
  struct Case {
    const char* utf8;
    u32 cp;
    bool punct;
  };
  const Case cases[] = {
      {"\xc2\xa7", 0xA7, true},            // section sign, Po
      {"\xe2\xb8\xba", 0x2E3A, true},       // two-em dash, Pd
      {"\xe1\xad\xbf", 0x1B7F, true},       // Balinese panti bawak, Po (Unicode 16)
      {"\xf0\x91\x8f\x94", 0x113D4, true},  // Tulu-Tigalari danda, Po (Unicode 16)
      {"\xe2\xb9\xa0", 0x2E60, true},       // wiggly exclamation mark, Po (Unicode 18)
      {"\xe2\x82\xac", 0x20AC, true},       // euro sign, Sc
      {"\xc3\xa9", 0xE9, false},             // small e with acute, Ll
      {"\xe1\xad\x8c", 0x1B4C, false},       // Balinese letter archaic jnya, Lo
  };
  for (const Case& c : cases) {
    String src;
    src.appendf("a*%sb*", c.utf8);
    bool emph = find(html(src.str()).str(), Str("<em>")) >= 0;
    EXPECTF(emph != c.punct, "U+%04X %s", c.cp, c.punct ? "should be punctuation" : "should not be punctuation");
  }
}

TEST(md_autolinks) {
  EXPECT_EQ(html("<https://a.b/c?d=1> <mail@x.org> <a+b:c> <not/a link> <x@y>").str(),
            "<p><a href=\"https://a.b/c?d=1\">https://a.b/c?d=1</a> <a href=\"mailto:mail@x.org\">mail@x.org</a> "
            "<a href=\"a+b:c\">a+b:c</a> &lt;not/a link&gt; <a href=\"mailto:x@y\">x@y</a></p>\n");
  EXPECT_EQ(html("see www.x.org/a. and (https://y.io/p(1)) or me@z.com.").str(),
            "<p>see <a href=\"http://www.x.org/a\">www.x.org/a</a>. and (<a href=\"https://y.io/p(1)\">https://y.io/p(1)</a>) "
            "or <a href=\"mailto:me@z.com\">me@z.com</a>.</p>\n");
  EXPECT_EQ(html("www.a_b.c_d is not, nor is wwwx.y, nor `www.c.d`").str(),
            "<p>www.a_b.c_d is not, nor is wwwx.y, nor <code>www.c.d</code></p>\n");
  EXPECT_EQ(html("ftp://a.b/c. ftpx://a.b").str(), "<p><a href=\"ftp://a.b/c\">ftp://a.b/c</a>. ftpx://a.b</p>\n");
  EXPECT_EQ(html("[www.a.b](u) http://a.b&amp;").str(),
            "<p><a href=\"u\">www.a.b</a> <a href=\"http://a.b\">http://a.b</a>&amp;</p>\n");
  EXPECT_EQ(dump("<a@b.c>").str(), "(document\n  (paragraph\n    (link \"mailto:a@b.c\" autolink\n      (text \"a@b.c\"))))");
}

TEST(md_raw_html_inline) {
  EXPECT_EQ(html("a <b class=\"x\">c</b> <!-- d --> <?p?> <!X y> <![CDATA[z]]> <3 <a b='>'>").str(),
            "<p>a <b class=\"x\">c</b> <!-- d --> <?p?> <!X y> <![CDATA[z]]> &lt;3 <a b='>'></p>\n");
  EXPECT_EQ(html("<a href=\"x\n y\">z</a> <!-- unclosed").str(), "<p><a href=\"x\ny\">z</a> &lt;!-- unclosed</p>\n");
  EXPECT_EQ(dump("a<br/>").str(), "(document\n  (paragraph\n    (text \"a\")\n    (html_inline \"<br/>\")))");
}

// The helpers give their arena back: the count of live arenas does not grow.
TEST(md_helpers_release_arenas) {
  html("*a*");
  dump("*a*");
  const void* bases[1024];
  u32 before = arena_bases(bases, 1024);
  for (u32 i = 0; i < 3; i++) {
    html("*a*");
    dump("*a*");
  }
  EXPECT_EQ(arena_bases(bases, 1024), before);
}

TEST(md_tables) {
  EXPECT_EQ(html("| a | b |\n|:-|-:|\n| 1 \\| 2 | *x* |\n| y |\n| p | q | r |\n\nafter").str(),
            "<table>\n<thead>\n<tr>\n<th align=\"left\">a</th>\n<th align=\"right\">b</th>\n</tr>\n</thead>\n"
            "<tbody>\n<tr>\n<td align=\"left\">1 | 2</td>\n<td align=\"right\"><em>x</em></td>\n</tr>\n"
            "<tr>\n<td align=\"left\">y</td>\n<td align=\"right\"></td>\n</tr>\n"
            "<tr>\n<td align=\"left\">p</td>\n<td align=\"right\">q</td>\n</tr>\n</tbody>\n</table>\n<p>after</p>\n");
  EXPECT_EQ(html("intro\nh1 | h2\n:-: | ---").str(),
            "<p>intro</p>\n<table>\n<thead>\n<tr>\n<th align=\"center\">h1</th>\n<th>h2</th>\n</tr>\n</thead>\n</table>\n");
  EXPECT_EQ(html("a | b\n-|-|-").str(), "<p>a | b\n-|-|-</p>\n");
  EXPECT_EQ(html("| a |\n| - |\n> q").str(),
            "<table>\n<thead>\n<tr>\n<th>a</th>\n</tr>\n</thead>\n</table>\n<blockquote>\n<p>q</p>\n</blockquote>\n");
  EXPECT_EQ(html("| `a\\|b` |\n|---|").str(), "<table>\n<thead>\n<tr>\n<th><code>a|b</code></th>\n</tr>\n</thead>\n</table>\n");

  Arena& a = scratch();
  ArenaScope scope(a);
  Str src = "| x | y |\n| - | :-: |\n| 1 |";
  md::Doc* doc = md::parse(src, a);
  const md::Node* table = find_kind(doc, md::Kind::Table);
  REQUIRE(table);
  EXPECT_EQ(table->number, 2u);
  const md::Node* cell = find_kind(doc, md::Kind::TableCell, 1);
  REQUIRE(cell);
  EXPECT_EQ((u32)cell->level, (u32)md::Align::Center);
  EXPECT_EQ(Str(src.ptr + cell->start, cell->end - cell->start), "y");
}

// A short row holds only its own cells (to_html pads them), so wide tables with many short rows
// stay linear: k columns and k one-cell rows are about 5k nodes, not k * k.
TEST(md_table_short_rows) {
  EXPECT_EQ(dump("a | b | c\n-|-|-\nx").str(),
            "(document\n  (table\n    (table_row header\n      (table_cell\n        (text \"a\"))\n      (table_cell\n"
            "        (text \"b\"))\n      (table_cell\n        (text \"c\")))\n    (table_row\n      (table_cell\n"
            "        (text \"x\")))))");
  u32 k = 2000;
  String src;
  for (u32 i = 0; i < k; i++) src.append("a|");
  src.append('\n');
  for (u32 i = 0; i < k; i++) src.append("-|");
  src.append('\n');
  for (u32 i = 0; i < k; i++) src.append("x\n");
  Arena& a = scratch();
  ArenaScope scope(a);
  md::Doc* doc = md::parse(src.str(), a);
  EXPECT_EQ(find_kind(doc, md::Kind::Table)->number, k);
  EXPECT(doc->nodes <= 5 * k + 3);
}

static String sparse_table(u32 cols, u32 rows) {
  String src;
  for (u32 i = 0; i < cols; i++) src.append("a|");
  src.append('\n');
  for (u32 i = 0; i < cols; i++) src.append("-|");
  src.append('\n');
  for (u32 i = 0; i < rows; i++) src.append("x\n");
  return src;
}

// Padding short rows can turn kilobytes of Markdown into megabytes of HTML: to_html measures
// first and refuses what does not fit its budget, leaving out as it was and allocating nothing.
TEST(md_html_budget) {
  Arena& a = scratch();
  ArenaScope scope(a);
  String big_src = sparse_table(2000, 2000);  // the tree points into its source
  md::Doc* big = md::parse(big_src.str(), a, kPlain);
  String out;
  out.append("keep");
  u64 heap = heap_alloc_count();
  EXPECT(!md::to_html(big, &out, {.max_bytes = 1 << 20}));
  EXPECT_EQ(heap_alloc_count(), heap);
  EXPECT_EQ(out.str(), "keep");

  // The measure is exact, padding included: the budget fits to the byte.
  String mid_src = sparse_table(200, 200);
  md::Doc* mid = md::parse(mid_src.str(), a, kPlain);
  String full;
  EXPECT(md::to_html(mid, &full));
  EXPECT(full.len() > 200 * 199 * 10);
  String cut;
  EXPECT(!md::to_html(mid, &cut, {.max_bytes = (u32)full.len() - 1}));
  EXPECT_EQ(cut.len(), 0u);
  EXPECT(md::to_html(mid, &cut, {.max_bytes = (u32)full.len()}));
  EXPECT_EQ(cut.str(), full.str());

  // Appending measures against what out already holds.
  md::Doc* para = md::parse("# 7\n\n3. x", a, kPlain);
  String tail;
  tail.append("head");
  EXPECT(!md::to_html(para, &tail, {.max_bytes = 43}));
  EXPECT(md::to_html(para, &tail, {.max_bytes = 44}));
  EXPECT_EQ(tail.str(), "head\n<h1>7</h1>\n<ol start=\"3\">\n<li>x</li>\n</ol>\n");
}

// Neither pass of to_html takes scratch memory, so a wide table renders, or fails its budget,
// whatever the state of the scratch arena.
TEST(md_html_wide_table_no_scratch) {
  Arena& a = scratch();
  ArenaScope scope(a);
  String src = sparse_table(8192, 1);
  md::Doc* doc = md::parse(src.str(), a, kPlain);
  a.peak = a.pos;
  u64 heap = heap_alloc_count();
  String out;
  EXPECT(!md::to_html(doc, &out, {.max_bytes = 0}));
  EXPECT_EQ(heap_alloc_count(), heap);
  EXPECT_EQ(a.peak, a.pos);
  EXPECT(md::to_html(doc, &out));
  EXPECT_EQ(a.peak, a.pos);
  EXPECT(out.len() > 2 * 8192 * 10);
  EXPECT(out.str().len() > 30 && Str(out.str().ptr + out.len() - 30, 30) == "</td>\n</tr>\n</tbody>\n</table>\n");
}

// Measuring stops once the output passes the budget: a long destination shared by many reference
// links is not escaped once per link before the budget is checked.
TEST(md_html_budget_stops_early) {
  String src;
  src.append("[a]: /");
  for (u32 i = 0; i < 4096; i++) src.append("xxxxxxxxxxxxxxxx");
  src.append("\n\n");
  for (u32 i = 0; i < 16384; i++) src.append("[a] ");
  Arena& a = scratch();
  ArenaScope scope(a);
  md::Doc* doc = md::parse(src.str(), a, kPlain);
  String out;
  u64 work = 0;
  EXPECT(!md::to_html(doc, &out, {.max_bytes = 1024, .work = &work}));
  EXPECTF(work <= 1024, "measured %llu bytes", (unsigned long long)work);
  EXPECT_EQ(out.len(), 0u);
}

TEST(md_mentions) {
  EXPECT_EQ(dump("ping @remote-tooltip. and @a_b-c- x@y.com @9z (@paren) a@b").str(),
            "(document\n  (paragraph\n    (text \"ping \")\n    (mention \"remote-tooltip\")\n    (text \". and \")\n"
            "    (mention \"a_b-c\")\n    (text \"- \")\n    (link \"mailto:x@y.com\" autolink\n      (text \"x@y.com\"))\n"
            "    (text \" \")\n    (mention \"9z\")\n    (text \" (\")\n    (mention \"paren\")\n    (text \") a@b\")))");
  EXPECT_EQ(dump("`@a` [@b](u) **@c**").str(),
            "(document\n  (paragraph\n    (code \"@a\")\n    (text \" \")\n    (link \"u\"\n      (text \"@b\"))\n"
            "    (text \" \")\n    (strong\n      (mention \"c\"))))");
  md::Options off;
  off.mentions = false;
  EXPECT_EQ(dump("@a", off).str(), "(document\n  (paragraph\n    (text \"@a\")))");
  EXPECT_EQ(html("hi @x").str(), "<p>hi @x</p>\n");
  EXPECT_EQ(html("hi @x", {}).str(), "<p>hi <span class=\"mention\">@x</span></p>\n");
}

TEST(md_ticket_refs) {
  static constexpr Str kPrefixes[] = {"gh", "orchestrator", "remote-tooltip"};
  md::Options pm;
  pm.ticket_prefixes = {kPrefixes, 3};
  Arena& a = scratch();
  ArenaScope scope(a);
  Str src = "fixed in gh-291, see #55 and remote-tooltip-3; not a-1b, x_gh-2, `gh-3`, [gh-4](u), v1.gh-5, a#1, #9x, gh-1.5";
  md::Doc* doc = md::parse(src, a, pm);
  String out;
  md::dump(doc, &out);
  EXPECT_EQ(
      out.str(),
      "(document\n  (paragraph\n    (text \"fixed in \")\n    (ticket_ref \"gh-291\")\n    (text \", see \")\n"
      "    (ticket_ref \"#55\")\n    (text \" and \")\n    (ticket_ref \"remote-tooltip-3\")\n"
      "    (text \"; not a-1b, x_gh-2, \")\n    (code \"gh-3\")\n    (text \", \")\n    (link \"u\"\n      (text \"gh-4\"))\n"
      "    (text \", v1.gh-5, a#1, #9x, gh-1.5\")))");
  const md::Node* gh = find_kind(doc, md::Kind::TicketRef, 0);
  const md::Node* hash = find_kind(doc, md::Kind::TicketRef, 1);
  const md::Node* rt = find_kind(doc, md::Kind::TicketRef, 2);
  REQUIRE(gh && hash && rt);
  EXPECT_EQ(gh->extra, "gh");
  EXPECT_EQ(gh->number, 291u);
  EXPECT(!gh->has(md::kHashRef));
  EXPECT_EQ(hash->extra, "");
  EXPECT_EQ(hash->number, 55u);
  EXPECT(hash->has(md::kHashRef));
  EXPECT_EQ(rt->extra, "remote-tooltip");
  EXPECT_EQ(rt->number, 3u);
  EXPECT_EQ(Str(src.ptr + rt->start, rt->end - rt->start), "remote-tooltip-3");
  EXPECT(rt->text.ptr == src.ptr + rt->start);

  EXPECT_EQ(dump("orchestrator-1 @remote-tooltip-3 *gh-7*", pm).str(),
            "(document\n  (paragraph\n    (ticket_ref \"orchestrator-1\")\n    (text \" \")\n    (mention \"remote-tooltip-3\")\n"
            "    (text \" \")\n    (emph\n      (ticket_ref \"gh-7\"))))");
  EXPECT_EQ(dump("# gh-1\n\n| a |\n|-|\n| #2 |").str(),
            "(document\n  (heading 1\n    (ticket_ref \"gh-1\"))\n  (table\n    (table_row header\n      (table_cell\n"
            "        (text \"a\")))\n    (table_row\n      (table_cell\n        (ticket_ref \"#2\")))))");
  md::Options off;
  off.ticket_refs = false;
  EXPECT_EQ(dump("gh-1 #2", off).str(), "(document\n  (paragraph\n    (text \"gh-1 #2\")))");
}

// Only listed prefixes, exactly and in lowercase; no leading zero, no u32 overflow, and not when
// the reference goes on as a version or a longer name ("gh-1.2", "gh-1-a").
TEST(md_ticket_ref_prefixes) {
  EXPECT_EQ(dump("utf-8 x86-64 sha-256 covid-19 orchestrator-2 gh-291").str(),
            "(document\n  (paragraph\n    (text \"utf-8 x86-64 sha-256 covid-19 orchestrator-2 \")\n"
            "    (ticket_ref \"gh-291\")))");
  static constexpr Str kPrefixes[] = {"orchestrator", "remote"};
  md::Options pm;
  pm.ticket_prefixes = {kPrefixes, 2};
  EXPECT_EQ(dump("gh-1 orchestrator-2 Orchestrator-3 remote-tooltip-4 remote-5", pm).str(),
            "(document\n  (paragraph\n    (text \"gh-1 \")\n    (ticket_ref \"orchestrator-2\")\n"
            "    (text \" Orchestrator-3 remote-tooltip-4 \")\n    (ticket_ref \"remote-5\")))");
  EXPECT_EQ(dump("gh-099 #012 gh-99999999999 #4294967296 gh-1.2 gh-1-a #3.x gh-4294967295 gh-1. #2-").str(),
            "(document\n  (paragraph\n    (text \"gh-099 #012 gh-99999999999 #4294967296 gh-1.2 gh-1-a #3.x \")\n"
            "    (ticket_ref \"gh-4294967295\")\n    (text \" \")\n    (ticket_ref \"gh-1\")\n    (text \". \")\n"
            "    (ticket_ref \"#2\")\n    (text \"-\")))");
  Arena& a = scratch();
  ArenaScope scope(a);
  EXPECT_EQ(find_kind(md::parse("gh-4294967295", a), md::Kind::TicketRef)->number, 0xFFFFFFFFu);
}

// A listed prefix may hold digits and hyphens; the longest listed one that fits wins.
TEST(md_ticket_ref_prefix_hyphens) {
  static constexpr Str kTeam2[] = {"team-2"};
  md::Options one;
  one.ticket_prefixes = {kTeam2, 1};
  EXPECT_EQ(dump("team-2-17 team-2 team-17", one).str(),
            "(document\n  (paragraph\n    (ticket_ref \"team-2-17\")\n    (text \" team-2 team-17\")))");
  static constexpr Str kBoth[] = {"team", "team-2"};
  md::Options both;
  both.ticket_prefixes = {kBoth, 2};
  Arena& a = scratch();
  ArenaScope scope(a);
  md::Doc* doc = md::parse("team-2-17 team-2", a, both);
  const md::Node* long_ref = find_kind(doc, md::Kind::TicketRef, 0);
  const md::Node* short_ref = find_kind(doc, md::Kind::TicketRef, 1);
  REQUIRE(long_ref && short_ref);
  EXPECT_EQ(long_ref->text, "team-2-17");
  EXPECT_EQ(long_ref->extra, "team-2");
  EXPECT_EQ(long_ref->number, 17u);
  EXPECT_EQ(short_ref->text, "team-2");
  EXPECT_EQ(short_ref->extra, "team");
  EXPECT_EQ(short_ref->number, 2u);
}

// n ticket prefixes a0000, a0001, ... in one buffer.
struct NumberedPrefixes {
  Array<char> names;
  Array<Str> list;
  explicit NumberedPrefixes(u32 n) {
    names.resize(n * 5);
    for (u32 i = 0; i < n; i++) {
      char* p = names.data + i * 5;
      p[0] = 'a';
      for (u32 d = 4, v = i; d > 0; d--, v /= 10) p[d] = (char)('0' + v % 10);
      list.push(Str(p, 5));
    }
  }
};

// Prefix matching stops where the input leaves every listed prefix, however many prefixes share
// a first letter: 10,000 prefixes and 100,000 words take a few steps per byte.
TEST(md_ticket_ref_prefix_work) {
  NumberedPrefixes prefixes(10000);
  md::Options o;
  o.ticket_prefixes = {prefixes.list.data, prefixes.list.len};
  String src;
  for (u32 i = 0; i < 100000; i++) src.append("a ");
  src.append("a0042-7 a0042 a00420-1");
  Arena& a = scratch();
  ArenaScope scope(a);
  md::Doc* doc = md::parse(src.str(), a, o);
  EXPECTF(doc->prefix_steps <= 8 * src.len(), "%llu steps", (unsigned long long)doc->prefix_steps);
  const md::Node* ref = find_kind(doc, md::Kind::TicketRef);
  REQUIRE(ref);
  EXPECT_EQ(ref->extra, "a0042");
  EXPECT_EQ(ref->number, 7u);
  EXPECT(!find_kind(doc, md::Kind::TicketRef, 1));
}

// The prefix index lives only while parse runs: documents parsed into one arena keep no copy.
TEST(md_ticket_ref_prefix_index_freed) {
  NumberedPrefixes prefixes(4096);
  md::Options o;
  o.ticket_prefixes = {prefixes.list.data, prefixes.list.len};
  Arena& a = scratch();
  ArenaScope scope(a);
  usize before = a.pos;
  md::parse("", a, o);
  EXPECTF(a.pos - before < 1024, "%llu bytes", (unsigned long long)(a.pos - before));
}

// Emphasis that consumed the character before a reference leaves a word boundary, and so does
// Unicode punctuation or space before it.
TEST(md_ticket_ref_boundaries) {
  EXPECT_EQ(dump("_gh-12_ _#12_ *@a*").str(),
            "(document\n  (paragraph\n    (emph\n      (ticket_ref \"gh-12\"))\n    (text \" \")\n"
            "    (emph\n      (ticket_ref \"#12\"))\n    (text \" \")\n    (emph\n      (mention \"a\"))))");
  EXPECT_EQ(dump("\xe2\x80\x9c#12\xe2\x80\x9d \xe2\x80\x9cgh-12\xe2\x80\x9d \xe2\x80\x9c@alice\xe2\x80\x9d x\xc2\xa0#12").str(),
            "(document\n  (paragraph\n    (text \"\xe2\x80\x9c\")\n    (ticket_ref \"#12\")\n"
            "    (text \"\xe2\x80\x9d \xe2\x80\x9c\")\n    (ticket_ref \"gh-12\")\n    (text \"\xe2\x80\x9d \xe2\x80\x9c\")\n"
            "    (mention \"alice\")\n    (text \"\xe2\x80\x9d x\xc2\xa0\")\n    (ticket_ref \"#12\")))");
  EXPECT_EQ(dump("\xc3\xa9#3 \xc3\xa9gh-1 \xc3\xa9@a #4\xc3\xa9").str(),
            "(document\n  (paragraph\n    (text \"\xc3\xa9#3 \xc3\xa9gh-1 \xc3\xa9@a #4\xc3\xa9\")))");
  // An escaped character is still the character before: "file\\_gh-12" reads as "file_gh-12".
  EXPECT_EQ(dump("file\\_gh-12 file\\_#12 #12\\_x gh-3\\_x").str(),
            "(document\n  (paragraph\n    (text \"file_gh-12 file_#12 #12_x gh-3_x\")))");
  // Unicode punctuation (P and S categories) separates; a digit like U+2460 does not.
  EXPECT_EQ(dump("\xd8\x8c#12 \xd8\x8cgh-1 #2\xd8\x8c").str(),
            "(document\n  (paragraph\n    (text \"\xd8\x8c\")\n    (ticket_ref \"#12\")\n    (text \" \xd8\x8c\")\n"
            "    (ticket_ref \"gh-1\")\n    (text \" \")\n    (ticket_ref \"#2\")\n    (text \"\xd8\x8c\")))");
  EXPECT_EQ(dump("\xe2\x91\xa0#12 \xe2\x91\xa0gh-1 #2\xe2\x91\xa0 \xe2\x91\xa0@a").str(),
            "(document\n  (paragraph\n    (text \"\xe2\x91\xa0#12 \xe2\x91\xa0gh-1 #2\xe2\x91\xa0 \xe2\x91\xa0@a\")))");
}

TEST(md_source_ranges) {
  EXPECT_EQ(dump("# Hi *x*\n\n- a\n", {}, true).str(),
            "(document @0-14\n  (heading 1 @0-8\n    (text \"Hi \" @2-5)\n    (emph @5-8\n      (text \"x\" @6-7)))\n"
            "  (list - tight @10-13\n    (item @10-13\n      (paragraph @12-13\n        (text \"a\" @12-13)))))");
  // An empty item still widens its list.
  EXPECT_EQ(dump("- <hr>\n-\n", {}, true).str(),
            "(document @0-9\n  (list - tight @0-8\n    (item @0-6\n      (html_block \"<hr>\" @2-6))\n    (item @7-8)))");

  // Block quote markers make the paragraph content a copy; ranges and payloads still map back.
  Arena& a = scratch();
  ArenaScope scope(a);
  Str src = "> a *b*\n> c [d](e)";
  md::Doc* doc = md::parse(src, a);
  const md::Node* em = find_kind(doc, md::Kind::Emph);
  const md::Node* br = find_kind(doc, md::Kind::SoftBreak);
  const md::Node* link = find_kind(doc, md::Kind::Link);
  const md::Node* c = find_kind(doc, md::Kind::Text, 2);
  const md::Node* para = find_kind(doc, md::Kind::Paragraph);
  REQUIRE(em && br && link && c && para);
  EXPECT_EQ(em->start, 4u);
  EXPECT_EQ(em->end, 7u);
  EXPECT_EQ(br->start, 7u);
  EXPECT_EQ(br->end, 8u);
  EXPECT_EQ(c->text, "c ");
  EXPECT(c->text.ptr == src.ptr + 10);
  EXPECT_EQ(link->start, 12u);
  EXPECT_EQ(link->end, (u32)src.len());
  EXPECT_EQ(para->start, 2u);
  EXPECT_EQ(para->end, (u32)src.len());

  // Every node lies inside its parent and inside the input.
  for (md::Walk w{doc->root}; w.next();) {
    const md::Node* x = w.node;
    EXPECT(x->start <= x->end && x->end <= src.len());
    if (x->parent) EXPECT(x->parent->start <= x->start && x->end <= x->parent->end);
  }
}

// A line break ending in "\r\n" covers both bytes.
TEST(md_crlf_break_ranges) {
  EXPECT_EQ(dump("a\r\nb", {}, true).str(),
            "(document @0-4\n  (paragraph @0-4\n    (text \"a\" @0-1)\n    (soft_break @1-3)\n    (text \"b\" @3-4)))");
  EXPECT_EQ(dump("foo  \r\nbar", {}, true).str(),
            "(document @0-10\n  (paragraph @0-10\n    (text \"foo\" @0-3)\n    (hard_break @3-7)\n    (text \"bar\" @7-10)))");
  EXPECT_EQ(dump("foo\\\r\nbar\nbaz", {}, true).str(),
            "(document @0-13\n  (paragraph @0-13\n    (text \"foo\" @0-3)\n    (hard_break @3-6)\n    (text \"bar\" @6-9)\n"
            "    (soft_break @9-10)\n    (text \"baz\" @10-13)))");
}

TEST(md_nesting_caps) {
  Arena& a = scratch();
  ArenaScope scope(a);
  String deep;
  for (u32 i = 0; i < 100; i++) deep.append("> ");
  deep.append("x\n\n");
  for (u32 i = 0; i < 100; i++) deep.append("- ");
  deep.append("y\n\n");
  for (u32 i = 0; i < 100; i++) deep.append("*a ");
  deep.append("b");
  for (u32 i = 0; i < 100; i++) deep.append(" a*");
  deep.append("\n\n");
  for (u32 i = 0; i < 100; i++) deep.append("![");
  deep.append("z");
  for (u32 i = 0; i < 100; i++) deep.append("](u)");
  md::Doc* doc = md::parse(deep.str(), a);
  EXPECT_EQ(max_depth(doc, false), 32u);
  EXPECT_EQ(max_depth(doc, true), 32u);

  md::Options shallow;
  shallow.max_nesting = 1;
  EXPECT_EQ(
      dump("> > a\n\n*b **c***", shallow).str(),
      "(document\n  (block_quote\n    (paragraph\n      (text \"> a\")))\n  (paragraph\n    (emph\n      (text \"b **c**\"))))");
}

static constexpr f64 kGrowthLimit = 10.0;  // 4x the repeated input: linear costs 4x, quadratic costs 16x.

// Only tests_markdown_parser.cpp has edge instrumentation. Keep its callback outside that unit.
static thread_local u64 parser_edges;
extern "C" void __sanitizer_cov_trace_pc() { ++parser_edges; }

const void* counted_memchr(const void* src, int byte, usize n) {
  const void* hit = memchr(src, byte, n);
  bulk_bytes += hit ? (usize)((const u8*)hit - (const u8*)src) + 1 : n;
  return hit;
}

void* counted_memcpy(void* dst, const void* src, usize n) {
  bulk_bytes += n;
  return memcpy(dst, src, n);
}

int counted_memcmp(const void* a, const void* b, usize n) {
  const u8* lhs = (const u8*)a;
  const u8* rhs = (const u8*)b;
  for (usize i = 0; i < n; i++) {
    if (lhs[i] != rhs[i]) {
      bulk_bytes += i + 1;
      return (int)lhs[i] - (int)rhs[i];
    }
  }
  bulk_bytes += n;
  return 0;
}

u32 counted_utf8_encode(u32 cp, char* out) {
  u32 n = utf8_encode(cp, out);
  bulk_bytes += n;
  return n;
}

struct ParseWork { u64 steps, bytes; };

static ParseWork parse_work(Str src) {
  Arena& a = scratch();
  ArenaScope scope(a);
  ParseWork before{parser_edges, bulk_bytes};
  md::parse(src, a);
  return {parser_edges - before.steps, bulk_bytes - before.bytes};
}

struct WorkGrowth {
  u64 small, large;
  f64 ratio() const { return small ? (f64)large / (f64)small : 0.0; }
};

static bool linearish_growth(WorkGrowth w) { return w.ratio() > 0.0 && w.ratio() < kGrowthLimit; }

struct ParseGrowth { WorkGrowth steps, bytes; };

static ParseGrowth measure_growth(const char* name, Str unit, Str tail, usize min_bytes, auto measure) {
  String small, large;
  while (small.len() < min_bytes) small.append(unit);
  for (u32 i = 0; i < 4; i++) large.append(small.str());
  small.append(tail);
  large.append(tail);

  ParseWork a = measure(small.str()), b = measure(large.str());
  ParseGrowth g{{a.steps, b.steps}, {a.bytes, b.bytes}};
  if (verbose())
    printf("    %-24s %zu -> %zu input bytes, %llu -> %llu steps (%.2fx), %llu -> %llu bulk bytes (%.2fx)\n",
           name, small.len(), large.len(), (unsigned long long)a.steps, (unsigned long long)b.steps, g.steps.ratio(),
           (unsigned long long)a.bytes, (unsigned long long)b.bytes, g.bytes.ratio());
  return g;
}

TEST(md_pathological_growth_control) {
  // A naive unmatched-bracket scan retries the entire remaining suffix for every opener.
  // Count inspections instead of timing it: the negative control stays deterministic under load.
  auto inspections = [](Str src) {
    u64 steps = 0;
    for (usize i = 0; i < src.len(); i++) {
      if (src[i] != '[') continue;
      for (usize j = i + 1; j < src.len(); j++) {
        steps++;
        if (src[j] == ']') break;
      }
    }
    return ParseWork{steps, 0};  // Scalar inspections only.
  };
  ParseGrowth g = measure_growth("quadratic control", "[", "", 64, inspections);
  EXPECT(!linearish_growth(g.steps));
  EXPECTF(g.steps.ratio() > 1.5 * kGrowthLimit, "quadratic control grew %.2fx", g.steps.ratio());
}

TEST(md_pathological_parser_growth_control) {
  // Reparse every unmatched-bracket suffix. This visits quadratically many bytes through the
  // actual parser, without telling the counter how much work to report.
  auto reparse_suffixes = [](Str src) {
    ParseWork total{};
    for (usize i = 0; i < src.len(); i++) {
      ParseWork w = parse_work(sub(src, i));
      total.steps += w.steps;
      total.bytes += w.bytes;
    }
    return total;
  };
  ParseGrowth g = measure_growth("reparse bracket suffixes", "[", "", 128, reparse_suffixes);
  EXPECTF(!linearish_growth(g.steps) && g.steps.ratio() >= kGrowthLimit,
          "reparsing all suffixes grew %.2fx in steps", g.steps.ratio());
  EXPECTF(!linearish_growth(g.bytes) && g.bytes.ratio() >= kGrowthLimit,
          "reparsing all suffixes grew %.2fx in bulk bytes", g.bytes.ratio());
}

TEST(md_pathological_bulk_byte_accounting) {
  const u8 a[] = {0, 0x80, 2, 3}, b[] = {0, 0x7F, 2, 3};
  u64 before = bulk_bytes;
  const void* hit = counted_memchr(a, 0x80, sizeof(a));
  const void* miss = counted_memchr(a, 0xFF, sizeof(a));
  int mismatch = counted_memcmp(a, b, sizeof(a));
  int equal = counted_memcmp(a, a, sizeof(a));
  EXPECT_EQ(bulk_bytes - before, 2u + 4u + 2u + 4u);
  EXPECT(hit == a + 1 && !miss && mismatch > 0 && equal == 0);

  // A bad third byte is inspected even though the decoder consumes only the lead byte.
  before = bulk_bytes;
  u32 cp;
  u32 used = utf8_decode("\xE2\x82!", 3, &cp);
  EXPECT_EQ(bulk_bytes - before, 3u);
  EXPECT(used == 1 && cp == 0xFFFD);

  // The parser hashes labels via a container, not a direct call in markdown.cpp.
  before = bulk_bytes;
  (void)HashMap<Str, u32>::hash32("label");
  EXPECT_EQ(bulk_bytes - before, 5u);
}

// Keep the large inputs at about 100 KiB and compare against the same patterns at 25 KiB.
TEST(md_pathological_inputs) {
  struct Case {
    const char* name;
    Str unit;
    Str tail;
  };
  const Case cases[] = {
      {"nested brackets", "[", "a"},
      {"closing brackets", "[a]", ""},
      {"bracket links", "[](a", ""},
      {"bracket parens", "[](a()", ""},
      {"image openers", "![", "](u)"},
      {"star runs", "*a ", ""},
      {"alternating delimiters", "*_", ""},
      {"underscore words", "_a", ""},
      {"tildes", "~a ", ""},
      {"unclosed backticks", "`a``", ""},
      {"backtick runs", "``` ", ""},
      {"unclosed comments", "<!--", ""},
      {"unclosed tags", "<a b=", ""},
      {"angle destinations", "[a](<b", ""},
      {"link titles", "[a](b '", ""},
      {"reference definitions", "[a]: /u\n", "[a]"},
      {"nested quotes", "> ", "x"},
      {"nested lists", "- ", "x"},
      {"thematic lookalikes", "- - - - - - - - x\n", ""},
      {"table rows", "| a | b |\n", ""},
      {"extended autolinks", "_www._", ""},
      {"emails", "a@a", ""},
      {"mentions and refs", "@a-1 gh-1 #1 ", ""},
      {"entities", "&amp", ""},
  };
  for (const Case& c : cases) {
    ParseGrowth g = measure_growth(c.name, c.unit, c.tail, 25 * 1024, parse_work);
    EXPECTF(linearish_growth(g.steps), "%s grew %.2fx in steps (limit %.0fx)", c.name, g.steps.ratio(), kGrowthLimit);
    EXPECTF(linearish_growth(g.bytes),
            "%s grew from %llu to %llu bulk bytes (%.2fx, limit %.0fx)", c.name,
            (unsigned long long)g.bytes.small, (unsigned long long)g.bytes.large, g.bytes.ratio(), kGrowthLimit);
  }
}

// Random markdown-ish bytes: the tree stays well formed and the renderers terminate.
TEST(md_random_inputs) {
  const char alphabet[] = "*_~`[]()<>!&#@-+:|\\\n \t>1.aZ\"'x/w";
  u64 seed = 0x9E3779B97F4A7C15ull;
  for (u32 round = 0; round < 2000; round++) {
    char buf[96];
    u32 len = 0;
    seed = seed * 6364136223846793005ull + 1442695040888963407ull;
    u32 n = (u32)(seed >> 58) + 1;
    for (; len < n && len < sizeof(buf); len++) {
      seed = seed * 6364136223846793005ull + 1442695040888963407ull;
      buf[len] = alphabet[(seed >> 33) % (sizeof(alphabet) - 1)];
    }
    Arena& a = scratch();
    ArenaScope scope(a);
    md::Doc* doc = md::parse(Str(buf, len), a);
    u32 count = 0;
    for (md::Walk w{doc->root}; w.next();) {
      if (!w.entering) continue;
      const md::Node* x = w.node;
      count++;
      bool ok = x->start <= x->end && x->end <= len && (!x->parent || (x->parent->start <= x->start && x->end <= x->parent->end));
      EXPECTF(ok, "round %u: %s @%u-%u in %.*s", round, md::kind_name(x->kind), x->start, x->end, (int)len, buf);
      if (!ok) return;
    }
    EXPECT_EQ(count, doc->nodes);
    String out;
    EXPECT(md::to_html(doc, &out));
    md::dump(doc, &out);
  }
}

// CommonMark conformance against a spec.json in build\ (tools/fetch_markdown_specs.py; not in the repo):
// reports the pass rate, fails only if it drops below what this parser is known to reach.
TEST(md_conformance) {
  Array<u8> bytes;
  if (!file_read("build/commonmark_spec.json", &bytes)) {
    printf("    build/commonmark_spec.json not found, skipped\n");
    return;
  }
  Arena& a = scratch();
  ArenaScope scope(a);
  json::Value spec;
  REQUIRE(json::parse(Str((const char*)bytes.data, bytes.len), a, &spec));
  md::Options o = kPlain;
  o.gfm = false;
  u32 pass = 0;
  for (u32 i = 0; i < spec.len; i++) {
    const json::Value& ex = spec[i];
    String out = html(ex.find("markdown").string(), o);
    if (out.str() == ex.find("html").string()) pass++;
    else if (getenv("MD_CONFORMANCE_VERBOSE"))
      printf("    fail %u (%.*s)\n", (unsigned)ex.find("example").number_or(0), (int)ex.find("section").string().len(),
             ex.find("section").string().ptr);
  }
  printf("    CommonMark: %u / %u examples pass (%.1f%%)\n", pass, spec.len, 100.0 * pass / max(spec.len, 1u));
  EXPECT(pass * 10 >= spec.len * 9);
}

// The GFM extension examples (the sections of the GFM spec marked "(extension)": tables, task list
// items, strikethrough, extended autolinks, disallowed raw HTML) from a spec.txt placed in build\
// by hand (tools/fetch_markdown_specs.py), separately from the CommonMark corpus. Reports the
// pass count per extension; every example must pass.
TEST(md_gfm_conformance) {
  Array<u8> bytes;
  if (!file_read("build/gfm_spec.txt", &bytes)) {
    printf("    build/gfm_spec.txt not found, skipped\n");
    return;
  }
  Str spec((const char*)bytes.data, bytes.len);
  const Str fence = "````````````````````````````````";
  struct Section {
    Str name;
    u32 pass, total;
  };
  Section sections[8] = {};
  u32 section_count = 0, total = 0, pass = 0, example = 0;
  bool in_extension = false;
  String md_text, want;
  u32 state = 0;  // 0 prose, 1 markdown, 2 html
  for (usize at = 0; at < spec.len();) {
    isize nl = find(spec, '\n', at);
    usize end = nl < 0 ? spec.len() : (usize)nl;
    Str line = sub(spec, at, end - at);
    at = end + 1;
    if (ends_with(line, "\r")) line = sub(line, 0, line.len() - 1);
    if (state == 0) {
      if (starts_with(line, "## ")) {
        in_extension = ends_with(line, " (extension)");
        if (in_extension && section_count < IW_COUNT(sections))
          sections[section_count++] = {sub(line, 3, line.len() - 3 - Str(" (extension)").len()), 0, 0};
      } else if (starts_with(line, fence) && starts_with(sub(line, fence.len()), " example")) {
        example++;
        state = 1;
        md_text.clear();
        want.clear();
      }
      continue;
    }
    if (state == 1 && line == ".") {
      state = 2;
      continue;
    }
    if (state == 2 && line == fence) {
      state = 0;
      if (!in_extension) continue;
      Section& s = sections[section_count - 1];
      s.total++;
      total++;
      String got = html(md_text.str(), {.mentions = false, .ticket_refs = false});
      if (got.str() == want.str()) {
        s.pass++;
        pass++;
      } else {
        printf("    fail %u (%.*s)\n%s---\n%s", example, (int)s.name.len(), s.name.ptr, md_text.c_str(), got.c_str());
      }
      continue;
    }
    // The spec writes tabs as U+2192.
    String& dst = state == 1 ? md_text : want;
    for (usize i = 0; i < line.len(); i++) {
      if (i + 2 < line.len() && (u8)line[i] == 0xE2 && (u8)line[i + 1] == 0x86 && (u8)line[i + 2] == 0x92) {
        dst.append('\t');
        i += 2;
      } else {
        dst.append(line[i]);
      }
    }
    dst.append('\n');
  }
  for (u32 i = 0; i < section_count; i++)
    printf("    GFM %-22.*s %u / %u\n", (int)sections[i].name.len(), sections[i].name.ptr, sections[i].pass, sections[i].total);
  printf("    GFM extensions: %u / %u examples pass\n", pass, total);
  EXPECT(total >= 24);
  EXPECT_EQ(pass, total);
}

}  // namespace iw::test_markdown
