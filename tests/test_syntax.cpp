#include "test.h"
#include "text/syntax.h"
#include <stdio.h>

namespace iw::syntax::test_scanner {
static u64 generic_scan_steps;
#define IW_TEST_SYNTAX_GENERIC_SCAN(n) (::iw::syntax::test_scanner::generic_scan_steps += (n))
#if IW_DEBUG
TEST(syntax_diagnoses_multiline_input_and_uninitialized_edit) {
  Array<Span> spans;
  auto before=highlight_line(Lang::Cpp,{},"/*",0,nullptr);
  EXPECT(highlight_line(Lang::Cpp,before,"*/\nint n;",9,&spans)==before);
  EXPECT_EQ(spans.len,0u);
  LineStates ls;
  line_states_edit(&ls,2,0,0);
  EXPECT_EQ(ls.starts.len,0u);
  EXPECT_EQ(ls.dirty.len,0u);
}
#endif
TEST(syntax_language_constructs) {
  struct Example {
    Lang lang;
    Str code, needle;
    Tok tok;
  };
  const Example cases[] = {{Lang::C, "#include <stdio.h>", "<stdio.h>", Tok::String},
                           {Lang::Cpp, "auto v = R\"box(a \"\nb)box\"; int y;", "b)box\"", Tok::String},
                           {Lang::Go, "x := `raw\ntext`", "text", Tok::String},
                           {Lang::Rust, "/* a /* b */\n c */ fn f() {}", " c */", Tok::Comment},
                           {Lang::Rust, "let s = r##\"a\"#\nb\"##;", "b\"##", Tok::String},
                           {Lang::Python, "def f():\n  return '''a\nb'''", "b'''", Tok::String},
                           {Lang::Shell, "cat <<'TAG'\na # b\nTAG\necho ok", "a # b", Tok::String},
                           {Lang::Css, ".x { /* x\ny */ color: #297872 }", "#297872", Tok::Constant},
                           {Lang::Html, "<SCRIPT>\nconst x = true;\n</SCRIPT>", "true", Tok::Constant},
                           {Lang::Markdown, "~~~py\nprint('x')\n~~~", "'x'", Tok::String},
                           {Lang::Json, "{\"ab\":true}", "\"ab\"", Tok::Property},
                           {Lang::Diff, "+next\n-previous", "-previous", Tok::Deleted},
                           {Lang::Tsx, "const v = <b>{1}</b>", "1", Tok::Constant},
                           {Lang::Jsx, "const v = <div/>", "div", Tok::Tag},
                           {Lang::JavaScript, "let x = /ab+/", "let", Tok::Keyword},
                           {Lang::TypeScript, "function call(value: number) {}", "call", Tok::Entity}};
  Array<Span> spans;
  for (auto& ex : cases) {
    spans.clear();
    highlight(ex.lang, ex.code, &spans);
    u32 pos = (u32)find(ex.code, ex.needle), prev = 0;
    bool found = false;
    for (auto& s : spans) {
      EXPECT(s.from >= prev && s.to > s.from && s.to <= ex.code.len());
      prev = s.to;
      found |= s.tok == ex.tok && s.from <= pos && s.to >= pos + ex.needle.len();
    }
    EXPECTF(found, "missing classification: %.*s", (int)ex.needle.len(), ex.needle.ptr);
  }
}
static bool classified(Lang lang, Str input, Str needle, Tok want) {
  Array<Span> out;
  highlight(lang,input,&out);
  isize at = find(input,needle);
  if (at < 0) return false;
  for (usize i = (usize)at; i < (usize)at+needle.len(); i++) {
    Tok actual = Tok::Text;
    for (auto s : out) if (i >= s.from && i < s.to) actual = s.tok;
    if (actual != want) return false;
  }
  return true;
}

TEST(syntax_js_context_regressions) {
  EXPECT(classified(Lang::JavaScript,"const s = \"abc\\\ndef\"; const ok = true;","def\"",Tok::String));
  EXPECT(classified(Lang::JavaScript,"const s = \"abc\\\ndef\"; const ok = true;","true",Tok::Constant));
  EXPECT(classified(Lang::Jsx,"<a title=\"foo\nbar\" />;","bar\"",Tok::String));
  String deep;
  for (u32 i=0;i<22;i++) deep.append("<b>");
  deep.append("\n{true}\n");
  for (u32 i=0;i<22;i++) deep.append("</b>");
  deep.append(";\nconst ok = true;");
  EXPECT(classified(Lang::Jsx,deep.str(),"true",Tok::Constant));
  EXPECT(classified(Lang::Jsx,deep.str(),"const",Tok::Keyword));
  Str tsx = "const id = <T = string>(x: T) => x;\nconst e = <b title=\"ok\" />;";
  EXPECT(classified(Lang::Tsx,tsx,"title",Tok::Attribute));
  EXPECT(!classified(Lang::Tsx,tsx,"T =",Tok::Tag) && !classified(Lang::Tsx,tsx,"T",Tok::Tag));
  EXPECT(classified(Lang::JavaScript,"if (ok) /ab/.test(s);","ab",Tok::Regexp));
  EXPECT(classified(Lang::JavaScript,"if /* condition */\n(ok) /ab/.test(s);","ab",Tok::Regexp));
  EXPECT(classified(Lang::JavaScript,"f(ok) / divisor","/",Tok::Keyword));
  EXPECT(classified(Lang::JavaScript,"const\xc2\xa0x=1;","const",Tok::Keyword));
  EXPECT(classified(Lang::JavaScript,"// comment\xe2\x80\xa8" "const ok = true;","const",Tok::Keyword));
}

TEST(syntax_guest_and_delimiter_regressions) {
  Str shell = "cat <<-EOF\nbody\n\tEOF\nif true; then";
  Str cpp = "auto s = R\"abcdefghijklmnop(first \"\nsecond)abcdefghijklmnop\";\nint n;";
  constexpr Lang languages[] = {Lang::Shell,Lang::Cpp};
  for (auto l : languages) {
    Str code = l == Lang::Shell ? shell : cpp;
    String fenced;
    fenced.append(l == Lang::Shell ? Str("~~~sh\n") : Str("~~~cpp\n"));
    u32 base = (u32)fenced.len();
    fenced.append(code);
    Array<Span> bare, embedded;
    highlight(l,code,&bare);
    highlight(Lang::Markdown,fenced.str(),&embedded);
    REQUIRE_EQ(embedded.len,bare.len+1);
    for (u32 i=0;i<bare.len;i++) {
      EXPECT(embedded[i+1].from == base+bare[i].from && embedded[i+1].to == base+bare[i].to &&
             embedded[i+1].tok == bare[i].tok);
    }
  }
  EXPECT(classified(Lang::Shell,"cat <<< word\nif true; then","if",Tok::Keyword));
  EXPECT(classified(Lang::Shell,"cat <<END-TAG\nEND\nEND-TAG\nif true; then","if",Tok::Keyword));
  EXPECT(classified(Lang::Shell,"cat <<END-TAG\nEND\nif inside\nEND-TAG\nif true; then","if inside",Tok::String));
  EXPECT(classified(Lang::Shell,"cat <<'é'\nbody\né\nif true; then","if",Tok::Keyword));
  EXPECT(classified(Lang::Shell,"cat <<'long-'unquoted\\-delimiter\nlong-unquoted-delimiter\nif true; then","if",Tok::Keyword));
  EXPECT(classified(Lang::Html,"<script>\n</script.js>\nconst ok = true;\n</SCRIPT>","true",Tok::Constant));
  EXPECT(classified(Lang::Html,"<style>\n</style.js>\na { color: red }\n</STYLE>","color",Tok::Constant));
  constexpr Str prefixes[] = {"u8","u","U","L"};
  for (Str prefix : prefixes) {
    String src("auto s = ");
    src.append(prefix); src.append("R\"box(first \"\nsecond)box\"; int n;");
    EXPECT(classified(Lang::Cpp,src.str(),"second)box\"",Tok::String));
    EXPECT(!classified(Lang::Cpp,src.str(),"int",Tok::String));
  }
}
TEST(syntax_shell_commands_flags_urls_and_powershell) {
  EXPECT_EQ(lang_from_name("powershell"), Lang::Shell);
  EXPECT_EQ(lang_from_name("pwsh"), Lang::Shell);
  EXPECT_EQ(lang_from_name("ps1"), Lang::Shell);
  EXPECT_EQ(lang_from_name("bat"), Lang::Shell);
  EXPECT_EQ(lang_from_name("batch"), Lang::Shell);
  EXPECT_EQ(lang_from_name("cmd"), Lang::Shell);

  Str ps =
      "git clone https://example.com/inkwell.git\n"
      "Set-Location inkwell\n"
      ".\\build.bat debug my-app\\main.cpp --out=build/app\n"
      "function Require-File($path) {\n"
      "  if ($env:CI -eq 1) { return $path }\n"
      "}\n"
      "FOO=\"bar\" ./build.sh -j 4 my-app/in/main.cpp\n";
  EXPECT(classified(Lang::Shell, ps, "git", Tok::Entity));
  EXPECT(classified(Lang::Shell, ps, "https://example.com/inkwell.git", Tok::Url));
  EXPECT(classified(Lang::Shell, ps, "Set-Location", Tok::Entity));
  EXPECT(classified(Lang::Shell, ps, ".\\build.bat", Tok::Entity));
  EXPECT(classified(Lang::Shell, ps, "--out", Tok::Attribute));
  EXPECT(classified(Lang::Shell, ps, "Require-File", Tok::Entity));
  EXPECT(classified(Lang::Shell, ps, "$env:CI", Tok::Variable));
  EXPECT(classified(Lang::Shell, ps, "-eq", Tok::Keyword));
  EXPECT(classified(Lang::Shell, ps, "FOO", Tok::Variable));
  EXPECT(classified(Lang::Shell, ps, "./build.sh", Tok::Entity));
  EXPECT(classified(Lang::Shell, ps, "-j", Tok::Attribute));
  // Path hyphens, slashes, and path segments named like shell keywords stay plain text.
  Array<Span> path_spans;
  highlight(Lang::Shell, "./build.sh debug my-app/in/main.cpp", &path_spans);
  EXPECT_EQ(path_spans.len, 1u);
  EXPECT_EQ(path_spans[0].tok, Tok::Entity);

  // Absolute command paths scan as one entity; keyword-named filenames/folders stay plain.
  Array<Span> abs_spans;
  highlight(Lang::Shell, "/usr/bin/python main.py", &abs_spans);
  EXPECT_EQ(abs_spans.len, 1u);
  EXPECT_EQ(abs_spans[0].from, 0u);
  EXPECT_EQ(abs_spans[0].to, 15u);
  EXPECT_EQ(abs_spans[0].tok, Tok::Entity);

  Array<Span> time_file;
  highlight(Lang::Shell, "ls time.cpp", &time_file);
  EXPECT_EQ(time_file.len, 1u);
  EXPECT_EQ(time_file[0].tok, Tok::Entity);

  Array<Span> time_dir;
  highlight(Lang::Shell, "rm time/a.txt", &time_dir);
  EXPECT_EQ(time_dir.len, 1u);
  EXPECT_EQ(time_dir[0].tok, Tok::Entity);

  EXPECT(classified(Lang::Shell, "time ./build.sh", "time", Tok::Keyword));
  EXPECT(classified(Lang::Shell, "time ./build.sh", "./build.sh", Tok::Entity));
  EXPECT(!classified(Lang::Shell, "ls time foo", "foo", Tok::Entity));

  // $HOST:8080 keeps $HOST as a variable and 8080 as a numeric constant.
  EXPECT(classified(Lang::Shell, "echo $HOST:8080", "$HOST", Tok::Variable));
  EXPECT(classified(Lang::Shell, "echo $HOST:8080", "8080", Tok::Constant));
  EXPECT(!classified(Lang::Shell, "echo $HOST:8080", "$HOST:8080", Tok::Variable));

  // PowerShell variable assignment enters command position, while POSIX [ ... = ... ] does not.
  EXPECT(classified(Lang::Shell, "$x = Get-Item path", "$x", Tok::Variable));
  EXPECT(classified(Lang::Shell, "$x = Get-Item path", "Get-Item", Tok::Entity));
  EXPECT(!classified(Lang::Shell, "$x = Get-Item path", "path", Tok::Entity));
  EXPECT(!classified(Lang::Shell, "[ \"$a\" = foo ]", "foo", Tok::Entity));
  EXPECT(!classified(Lang::Shell, "[ \"$a\" == bar ]", "bar", Tok::Entity));
  EXPECT(!classified(Lang::Shell, "[ $a = baz ]", "baz", Tok::Entity));

  // Negative numbers stay constant, not flags.
  EXPECT(!classified(Lang::Shell, "exit -1", "-1", Tok::Attribute));
  EXPECT(classified(Lang::Shell, "exit -1", "1", Tok::Constant));
}

TEST(syntax_crlf_full_and_incremental) {
  Str source = "cat <<EOF\r\nbody\r\nEOF\r\nif true; then echo ok; fi";
  Array<Span> all, parts;
  auto end = highlight(Lang::Shell,source,&all);
  LineState state;
  for (u32 i=0;i<source.len();) {
    u32 e=i; while(e<source.len() && source[e]!='\n') e++;
    state = highlight_line(Lang::Shell,state,sub(source,i,e-i),i,&parts);
    i=e+1;
  }
  EXPECT(state==end);
  REQUIRE_EQ(parts.len,all.len);
  for (u32 i=0;i<all.len;i++)
    EXPECT(parts[i].from==all[i].from && parts[i].to==all[i].to && parts[i].tok==all[i].tok);
}
TEST(syntax_incremental_edits_and_convergence) {
  Array<Str> lines;
  lines.resize(10000);
  for (Str& line : lines) line = "int n = 0;";
  auto get = [&](u32 i) { return lines[i]; };
  LineStates cache;
  line_states_reset(&cache, Lang::Cpp, lines.len);
  EXPECT_EQ(line_states_update(&cache, 50, get), 49u);
  line_states_edit(&cache, 20, 0, 0);
  EXPECT_EQ(line_states_update(&cache, lines.len, get), 9951u);  // converge, then extend beyond the known prefix
  line_states_edit(&cache,10,0,0);
  line_states_edit(&cache,9998,0,0);
  EXPECT_EQ(line_states_update(&cache,lines.len,get),2u);
  lines[5000] = "/*";
  lines[5003] = "*/";
  line_states_edit(&cache, 5003, 0, 0);
  line_states_edit(&cache, 5000, 0, 0);
  EXPECT_EQ(line_states_update(&cache, lines.len, get), 4u);
  EXPECT(cache.starts[5002] != LineState{} && cache.starts[5004] == LineState{});
  lines.insert(5001, "inside");
  line_states_edit(&cache, 5000, 0, 1);
  EXPECT_EQ(line_states_update(&cache, lines.len, get), 2u);
  lines.remove(5001);
  line_states_edit(&cache, 5000, 1, 0);
  EXPECT_EQ(line_states_update(&cache, lines.len, get), 1u);
  // A second edit above a partially updated multiline comment must not revive stale states below it.
  lines[8000] = "/*";
  line_states_edit(&cache, 8000, 0, 0);
  line_states_update(&cache, 8010, get);
  line_states_edit(&cache, 10, 0, 0);
  line_states_update(&cache, lines.len, get);
  EXPECT(cache.starts[9999] != LineState{});
  u32 work = 0;
  Array<Span> output;
  output.reserve(8);
  u64 h = heap_alloc_count(), start = time_ns();
  for (u32 i = 0; i < 10000; i++) {
    lines[3000] = (i & 1) ? Str("int n = 1;") : Str("int n = 2;");
    line_states_edit(&cache, 3000, 0, 0);
    work += line_states_update(&cache, lines.len, get);
    output.clear();
    highlight_line(cache.lang, cache.starts[3000], lines[3000], 0, &output);
  }
  f64 ns = (time_ns() - start) / 10000.;
  EXPECT_EQ(heap_alloc_count(), h);
  EXPECT_EQ(work, 10000u);
  if (test::verbose()) printf("  10000 lines: %.1f ns/edit including regenerated runs, one changed line, 0 allocations\n", ns);
  output.reserve(16);
  u64 h_types = heap_alloc_count();
  Str all_rules = "struct box { u32 id; size_t len; Arena* arena; };";
  for (u32 i = 0; i < 64; i++) {
    output.clear();
    highlight_line(Lang::Cpp, {}, all_rules, 0, &output);
  }
  EXPECT_EQ(heap_alloc_count(), h_types);
  EXPECT(output.len >= 5u);
}

TEST(syntax_type_classification) {
  auto check = [](Lang lang, Str code, Str needle, Tok want) {
    EXPECTF(classified(lang, code, needle, want), "expected %.*s in `%.*s` to be tok %u",
            (int)needle.len(), needle.ptr, (int)code.len(), code.ptr, (u32)want);
  };
  // C++: rules 1, 2, 3 and non-type exclusions.
  check(Lang::Cpp, "Node* make(Arena& arena);", "Node", Tok::Type);
  check(Lang::Cpp, "Node* make(Arena& arena);", "make", Tok::Entity);
  check(Lang::Cpp, "Node* make(Arena& arena);", "Arena", Tok::Type);
  check(Lang::Cpp, "Node* make(Arena& arena);", "arena", Tok::Text);
  check(Lang::Cpp, "struct Node {", "Node", Tok::Type);
  check(Lang::Cpp, "enum class Mode : u8 {", "enum", Tok::Keyword);
  check(Lang::Cpp, "enum class Mode : u8 {", "class", Tok::Keyword);
  check(Lang::Cpp, "enum class Mode : u8 {", "Mode", Tok::Type);
  check(Lang::Cpp, "enum class Mode : u8 {", "u8", Tok::Type);
  Str tmpl = "template <typename T> T* first(Array<T>& xs);";
  check(Lang::Cpp, tmpl, "T", Tok::Type);
  check(Lang::Cpp, tmpl, "Array", Tok::Type);
  check(Lang::Cpp, tmpl, "first", Tok::Entity);
  check(Lang::Cpp, "T* first(Array<T>& xs);", "T", Tok::Text);
  check(Lang::Cpp, "size_t len; uint32_t mask;", "size_t", Tok::Type);
  check(Lang::Cpp, "size_t len; uint32_t mask;", "uint32_t", Tok::Type);
  check(Lang::Cpp, "int _t = 0;", "_t", Tok::Text);
  check(Lang::Cpp, "a * b;", "a", Tok::Text);
  check(Lang::Cpp, "int n = MAX_SIZE + kMaxRows;", "int", Tok::Type);
  check(Lang::Cpp, "int n = MAX_SIZE + kMaxRows;", "MAX_SIZE", Tok::Text);
  check(Lang::Cpp, "int n = MAX_SIZE + kMaxRows;", "kMaxRows", Tok::Text);
  check(Lang::Cpp, "const char* s = size.Width;", "const", Tok::Keyword);
  check(Lang::Cpp, "const char* s = size.Width;", "char", Tok::Type);
  check(Lang::Cpp, "const char* s = size.Width;", "Width", Tok::Text);
  check(Lang::Cpp, "Node(x);", "Node", Tok::Entity);
  check(Lang::Cpp, "auto f() -> Node;", "Node", Tok::Type);
  check(Lang::Cpp, "union box { f64 value; };", "box", Tok::Type);
  check(Lang::Cpp, "union box { f64 value; };", "f64", Tok::Type);
  check(Lang::Cpp, "concept hashable = true;", "hashable", Tok::Type);
  check(Lang::Cpp, "u8\"a\"", "u8", Tok::Text);
  check(Lang::Cpp, "u8\"a\"", "\"a\"", Tok::String);
  check(Lang::Cpp, "u8'a'", "u8", Tok::Text);
  check(Lang::Cpp, "u8'a'", "'a'", Tok::String);
  check(Lang::Cpp, "u8 x = 1;", "u8", Tok::Type);
  check(Lang::Cpp, "int\"x\"", "int", Tok::Type);
  check(Lang::Cpp, "i8\"x\"", "i8", Tok::Type);
  check(Lang::Cpp, "u8R\"(a)\"", "u8R\"(a)\"", Tok::String);
  {
    Array<Span> raw;
    highlight(Lang::Cpp, "u8R\"(a)\"", &raw);
    for (auto s : raw) EXPECT(s.tok != Tok::Type);
  }

  // C: rules 1, 2, 3.
  check(Lang::C, "struct node* next; size_t n;", "node", Tok::Type);
  check(Lang::C, "struct node* next; size_t n;", "size_t", Tok::Type);
  check(Lang::C, "union box { _Bool ok; };", "box", Tok::Type);
  check(Lang::C, "union box { _Bool ok; };", "_Bool", Tok::Type);
  check(Lang::C, "int x = size.Width;", "Width", Tok::Text);

  // Rust: rules 1, 2, 3 and Self vs self.
  Str rs = "fn area(r: &Rect) -> f32 { Self::new() }";
  check(Lang::Rust, rs, "area", Tok::Entity);
  check(Lang::Rust, rs, "Rect", Tok::Type);
  check(Lang::Rust, rs, "f32", Tok::Type);
  check(Lang::Rust, rs, "Self", Tok::Type);
  check(Lang::Rust, rs, "new", Tok::Entity);
  check(Lang::Rust, "self.len", "self", Tok::Keyword);
  check(Lang::Rust, "let w = size.Width;", "Width", Tok::Text);
  check(Lang::Rust, "trait named {}", "named", Tok::Type);

  // Python: rule 2 beats `(`, rule 3 applies after `.` too, table beats rule 3.
  check(Lang::Python, "class Task(Base):", "Task", Tok::Type);
  check(Lang::Python, "class Task(Base):", "Base", Tok::Type);
  check(Lang::Python, "def run(self):", "run", Tok::Entity);
  check(Lang::Python, "x: Node = make()", "Node", Tok::Type);
  check(Lang::Python, "x: Node = make()", "make", Tok::Entity);
  check(Lang::Python, "x: models.Model = None", "Model", Tok::Type);
  check(Lang::Python, "x: models.Model = None", "None", Tok::Constant);

  // Go: rules 1 and 2 only; rule 3 stays off.
  check(Lang::Go, "type Server struct {", "Server", Tok::Type);
  check(Lang::Go, "var n int", "int", Tok::Type);
  check(Lang::Go, "os.Args", "Args", Tok::Text);
  check(Lang::Go, "x := Point{}", "Point", Tok::Text);
}

TEST(syntax_uninitialized_line_states_edit_and_update) {
  auto get = [](u32) -> Str { return "int n = 0;"; };
  LineStates ls;
  line_states_edit(&ls, 2, 0, 0);
  EXPECT_EQ(ls.starts.len, 0u);
  EXPECT_EQ(ls.dirty.len, 0u);
  EXPECT_EQ(ls.clean, 0u);
  EXPECT_EQ(ls.known, 0u);
  line_states_edit(&ls, 0, 1, 0);
  EXPECT_EQ(ls.starts.len, 0u);
  EXPECT_EQ(ls.dirty.len, 0u);
  line_states_edit(&ls, 0, 0, 1);
  EXPECT_EQ(ls.starts.len, 0u);
  EXPECT_EQ(ls.dirty.len, 0u);
  line_states_edit(&ls, 0, 0, 0);
  EXPECT_EQ(ls.starts.len, 0u);
  EXPECT_EQ(ls.dirty.len, 0u);
  EXPECT_EQ(line_states_update(&ls, 10, get), 0u);
}

// Each line line_states_update tokenizes reaches the sink once, in order, with the spans of a
// direct highlight_line with base 0. 200 lines of `int x = 1; // one`; line 100 is index 99.
TEST(syntax_line_states_update_sink) {
  Array<Str> lines;
  lines.resize(200);
  for (Str& line : lines) line = "int x = 1; // one";
  auto get = [&](u32 i) { return lines[i]; };
  LineStates ls;
  struct Seen {
    LineStates* ls;
    Array<Str>* lines;
    Array<Span> direct;
    u32 calls = 0, first = 0;
    bool same = true;
  } seen{&ls, &lines};
  auto sink = [p = &seen](u32 i, Slice<const Span> spans) {
    if (!p->calls) p->first = i;
    p->same = p->same && i == p->first + p->calls;
    p->calls++;
    p->direct.clear();
    highlight_line(p->ls->lang, p->ls->starts[i], (*p->lines)[i], 0, &p->direct);
    p->same = p->same && spans.len == p->direct.len;
    for (u32 k = 0; p->same && k < spans.len; k++)
      p->same = spans[k].from == p->direct[k].from && spans[k].to == p->direct[k].to && spans[k].tok == p->direct[k].tok;
  };
  Array<Span> scratch;
  auto update = [&] {
    seen.calls = seen.first = 0;
    seen.same = true;
    return line_states_update(&ls, lines.len, get, &scratch, sink);
  };
  line_states_reset(&ls, Lang::Cpp, lines.len);
  EXPECT_EQ(update(), 199u);  // cold: lines 0 to 198, the last line is never tokenized
  EXPECT(seen.same && seen.first == 0 && seen.calls == 199);
  REQUIRE(scratch.len >= 2);  // line 198: "int" first and the comment last, at base 0
  EXPECT(scratch[0].from == 0 && scratch[0].to == 3);
  EXPECT(scratch[scratch.len - 1].from == 11 && scratch[scratch.len - 1].to == 17);
  EXPECT(scratch[scratch.len - 1].tok == Tok::Comment);
  lines[99] = "int xx = 1; // one";  // x typed in line 100
  line_states_edit(&ls, 99, 0, 0);
  EXPECT_EQ(update(), 1u);
  EXPECT(seen.same && seen.first == 99 && seen.calls == 1);
  lines[99] = "int xxx = 1; // one";  // warm: the scratch and the dirty list have their capacity
  u64 heap = heap_alloc_count();
  line_states_edit(&ls, 99, 0, 0);
  EXPECT_EQ(update(), 1u);
  EXPECT(seen.same && seen.first == 99 && seen.calls == 1);
  lines[99] = "/* int xxx = 1; // one";  // `/*` typed in line 100: the comment runs to the end
  line_states_edit(&ls, 99, 0, 0);
  EXPECT_EQ(update(), 100u);
  EXPECT(seen.same && seen.first == 99 && seen.calls == 100);
  EXPECT_EQ(heap_alloc_count(), heap);
  lines[99] = "int xxx = 1; // one";  // `/*` deleted: the same 100 lines go back to code
  line_states_edit(&ls, 99, 0, 0);
  const u32 back = update();
  EXPECT(back == 100 && seen.calls == 100);
  EXPECT(seen.same && seen.first == 99 && ls.starts[199] == LineState{});
  lines[99] = "int x";  // Enter in line 100 after "int x"
  lines.insert(100, " = 1; // one");
  line_states_edit(&ls, 99, 0, 1);
  EXPECT_EQ(update(), 2u);
  EXPECT(seen.same && seen.first == 99 && seen.calls == 2);
  // A sink without a scratch is skipped; the update still runs.
  lines[99] = "int y";
  line_states_edit(&ls, 99, 0, 0);
  seen.calls = 0;
  EXPECT_EQ(line_states_update(&ls, lines.len, get, nullptr, sink), 1u);
  EXPECT_EQ(seen.calls, 0u);
}

TEST(syntax_js_generic_params_lookahead_bounded) {
  Str ok = "const f = <T = string>(x: T) => x;";
  EXPECT(classified(Lang::TypeScript, ok, "T", Tok::Type));

  String long_default("const f = <T = ");
  for (u32 i = 0; i < 600; i++) long_default.append('a');
  long_default.append(">(x: T) => x;");
  EXPECT(!classified(Lang::TypeScript, long_default.str(), "T", Tok::Type));

  String s1, s2;
  for (u32 i = 0; i < 2000; i++) s1.append("<a=");
  for (u32 i = 0; i < 8000; i++) s2.append("<a=");
  Array<Span> out;
  generic_scan_steps = 0;
  u64 t0 = time_ns();
  highlight(Lang::TypeScript, s1.str(), &out);
  u64 dt1 = time_ns() - t0;
  u64 steps1 = generic_scan_steps;
  out.clear();
  generic_scan_steps = 0;
  u64 t1 = time_ns();
  highlight(Lang::TypeScript, s2.str(), &out);
  u64 dt2 = time_ns() - t1;
  u64 steps2 = generic_scan_steps;
  if (test::verbose())
    printf("  js_generic_params <a= x2000: %llu steps (%.2f ms), x8000: %llu steps (%.2f ms, ratio %.2fx)\n",
           (unsigned long long)steps1, dt1 * 1e-6, (unsigned long long)steps2, dt2 * 1e-6,
           steps1 ? (f64)steps2 / (f64)steps1 : 0.0);
  EXPECT(steps1 > 0 && steps1 <= 2000ull * 512ull);
  EXPECT(steps2 > 0 && steps2 <= 8000ull * 512ull);
  EXPECT(steps2 <= steps1 * 5);
}
}  // namespace iw::syntax::test_scanner
