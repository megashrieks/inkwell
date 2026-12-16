// Code fences: their info strings, the C++ of each page for the build (docsite plan), the compiler's
// errors of the mistake fences, and code blocks as HTML: the highlighter's spans as
// <span class="..."> in pre > code, under a bar with the language and a copy button.
#include "docsite.h"

namespace iw::docsite {

syntax::Lang fence_lang(Str name) { return syntax::lang_from_name(name); }

Str fence_label(syntax::Lang lang) { return syntax::lang_name(lang); }

// ---------------------------------------------------------------------------------------------
// Info strings

// The words after "cpp". A word with an example takes a value; the others are flags.
struct FenceWord {
  Str name, example;
};
static constexpr FenceWord kFenceWords[] = {
  {"body", ""},
  {"continues", ""},
  {"file", "file=main.cpp"},
  {"mark", "mark=1,3-5"},
  {"mistake", "mistake=\"no member named\""},
  {"preview", "preview=Variants"},
  {"shots", "shots=\"Rest=SaveDraft, Hover=SaveDraft hover=save\""},
  {"alt", "alt=\"The six button variants in a row\""},
  {"size", "size=1200x800"},
  {"width", "width=480"},
  {"screen", ""},
};

// The screenshot states of apps/screenshot.h, each followed by a selector.
static constexpr Str kShotStates[] = {"hover=", "focus=", "open=", "right-click=", "select=", "drag="};

// A C++ name: Node* Fn().
static bool fn_name(Str s) {
  if (!s.len() || (s[0] >= '0' && s[0] <= '9')) return false;
  for (char ch : s)
    if (!word_char(ch)) return false;
  return true;
}

// One entry of shots=, "Keyboard focus=Frequency focus=#freq-day": its label, function and state.
static bool shot_entry(Str entry, Shot& out) {
  isize eq = find(entry, '=');
  if (eq < 0) return false;
  out.label = trim(sub(entry, 0, (usize)eq));
  Str rest = skip_spaces(sub(entry, (usize)eq + 1));
  out.fn = word_at(rest);
  Str after = sub(rest, out.fn.len());
  out.state = trim(after);
  return out.label.len() && fn_name(out.fn) && (!out.state.len() || space_char(after[0]));
}

static bool shot_state(Str state) {
  for (Str st : kShotStates)
    if (starts_with(state, st) && state.len() > st.len()) return true;
  return false;
}

// Calls fn on each entry of shots= (the text between its commas).
template<typename F> static void each_entry(Str shots, F fn) {
  for (usize at = 0;;) {
    isize comma = find(shots, ',', at);
    usize end = comma < 0 ? shots.len() : (usize)comma;
    fn(sub(shots, at, end - at));
    if (comma < 0) return;
    at = end + 1;
  }
}

static bool mark_number(Str s, u32& n) {
  if (!s.len() || s.len() > 6 || s[0] == '0') return false;
  n = 0;
  for (char ch : s) {
    if (ch < '0' || ch > '9') return false;
    n = n * 10 + (u32)(ch - '0');
  }
  return true;
}

// size=WxH, the screen the images render on. At scale 2 it fits the capture's canvas of 16M pixels.
static bool size_value(Str s, u32& w, u32& h) {
  isize x = find(s, 'x');
  if (x <= 0) return false;
  u32 sw = 0, sh = 0;
  if (!mark_number(sub(s, 0, (usize)x), sw) || !mark_number(sub(s, (usize)x + 1), sh)) return false;
  if (sw > 8192 || sh > 8192 || (u64)sw * sh > 4u * 1024 * 1024) return false;
  w = sw;
  h = sh;
  return true;
}

// One item of a mark: a line ("12") or a range of lines ("3-5").
static bool mark_item(Str item, u32& from, u32& to) {
  isize dash = find(item, '-');
  if (dash < 0) {
    if (!mark_number(item, from)) return false;
    to = from;
    return true;
  }
  return mark_number(sub(item, 0, (usize)dash), from) && mark_number(sub(item, (usize)dash + 1), to) && from <= to;
}

// The last line a mark names ("1,3-5" gives 5); 0 when the mark is malformed.
static u32 mark_last(Str mark) {
  u32 last = 0;
  for (usize at = 0;;) {
    isize comma = find(mark, ',', at);
    usize end = comma < 0 ? mark.len() : (usize)comma;
    u32 from = 0, to = 0;
    if (!mark_item(sub(mark, at, end - at), from, to)) return 0;
    last = max(last, to);
    if (comma < 0) return last;
    at = end + 1;
  }
}

bool mark_has(Str mark, u32 line) {
  for (usize at = 0;;) {
    isize comma = find(mark, ',', at);
    usize end = comma < 0 ? mark.len() : (usize)comma;
    u32 from = 0, to = 0;
    if (mark_item(sub(mark, at, end - at), from, to) && line >= from && line <= to) return true;
    if (comma < 0) return false;
    at = end + 1;
  }
}

// A word of an info string or of a picture's words: a name, then '=' and a value or a "quoted value" when valued.
struct Word {
  Str name, value;
  Str token;  // as written: "mistake=\"no member named\""
  bool valued = false;
};

// Reads the word at rest[at] and the spaces after it: false, with the error reported, when its quote is not closed, a
// character follows the closing quote or a value without quotes holds one. A value of only spaces is no value: alt="   "
// describes nothing, so it fails as alt="" does.
static bool next_word(Log& log, Str src, u32 line, Str rest, usize& at, Word& out) {
  out = {};
  usize start = at;
  while (at < rest.len() && !space_char(rest[at]) && rest[at] != '=') at++;
  out.name = sub(rest, start, at - start);
  out.valued = at < rest.len() && rest[at] == '=';
  if (out.valued) {
    at++;
    if (at < rest.len() && rest[at] == '"') {
      // A quoted value runs to the next quote: mistake="no member named 'Primary'".
      isize close = find(rest, '"', at + 1);
      if (close < 0) {
        Str token = sub(rest, start);
        report(log, src, line, "%.*s: the quote is not closed", (int)token.len(), token.ptr);
        return false;
      }
      out.value = sub(rest, at + 1, (usize)close - at - 1);
      if (!trim(out.value).len()) out.value = {};
      at = (usize)close + 1;
      if (at < rest.len() && !space_char(rest[at])) {
        while (at < rest.len() && !space_char(rest[at])) at++;
        Str token = sub(rest, start, at - start);
        report(log, src, line, "%.*s: a space follows the closing quote", (int)token.len(), token.ptr);
        return false;
      }
    } else {
      usize from = at;
      while (at < rest.len() && !space_char(rest[at])) at++;
      out.value = sub(rest, from, at - from);
      if (find(out.value, '"') >= 0) {
        Str token = sub(rest, start, at - start);
        report(log, src, line, "%.*s: a quote goes around a whole value, never inside one: alt=\"A badge labeled New\"",
               (int)token.len(), token.ptr);
        return false;
      }
    }
  }
  out.token = sub(rest, start, at - start);
  while (at < rest.len() && space_char(rest[at])) at++;
  return true;
}

// size= and width= of out, which a fence and a picture both take.
static void check_size(Log& log, Str src, u32 line, FenceInfo& out) {
  if (out.size.len() && !size_value(out.size, out.width, out.height))
    report(log, src, line,
           "size=%.*s: a size is the width x the height, at most 8192 each and 4194304 pixels in all: size=1200x800",
           (int)out.size.len(), out.size.ptr);
  // width=: docshot's frame keeps a margin of 12 pixels (p-3) around the box, on the screen.
  u32 widest = out.width > 24 ? out.width - 24 : 0;
  if (out.box.len() && (!mark_number(out.box, out.box_width) || out.box_width > widest)) {
    report(log, src, line,
           "width=%.*s: the box is a number of pixels that fits the screen with a margin of 12 on each side, at most %u"
           " here: width=480",
           (int)out.box.len(), out.box.ptr, widest);
    out.box_width = 0;
  }
}

bool parse_fence_info(Log& log, Str src, u32 line, Str info, FenceInfo& out) {
  out = {};
  u32 errors = log.errors;
  info = trim(info);
  usize n = 0;
  while (n < info.len() && !space_char(info[n])) n++;
  out.lang = fence_lang(sub(info, 0, n));
  Str rest = trim(sub(info, n));
  if (!rest.len()) return true;
  if (out.lang != syntax::Lang::Cpp) {
    report(log, src, line, "only C++ fences take words after the language: %.*s", (int)rest.len(), rest.ptr);
    return false;
  }
  bool seen[IW_COUNT(kFenceWords)] = {};
  Str* values[IW_COUNT(kFenceWords)] = {nullptr,    nullptr,  &out.file, &out.mark, &out.mistake, &out.preview,
                                        &out.shots, &out.alt, &out.size, &out.box,  nullptr};
  for (usize at = 0; at < rest.len();) {
    Word word;
    if (!next_word(log, src, line, rest, at, word)) return false;
    Str name = word.name, value = word.value, token = word.token;
    bool valued = word.valued;
    u32 k = 0;
    while (k < IW_COUNT(kFenceWords) && kFenceWords[k].name != name) k++;
    if (k == IW_COUNT(kFenceWords)) {
      String words;
      for (u32 i = 0; i < IW_COUNT(kFenceWords); i++) {
        if (i) words.append(i + 1 == IW_COUNT(kFenceWords) ? Str(" and ") : Str(", "));
        words.append(kFenceWords[i].name);
        if (kFenceWords[i].example.len()) words.append('=');
      }
      report(log, src, line, "'%.*s' is not a fence word: the words are %s", (int)token.len(), token.ptr, words.c_str());
      continue;
    }
    const FenceWord& known = kFenceWords[k];
    if (seen[k]) {
      report(log, src, line, "%.*s is given twice", (int)name.len(), name.ptr);
      continue;
    }
    seen[k] = true;
    if (!known.example.len()) {
      if (valued) report(log, src, line, "%.*s takes no value", (int)name.len(), name.ptr);
      else if (name == "body") out.body = true;
      else if (name == "continues") out.continues = true;
      else out.screen = true;
    } else if (!value.len()) {
      report(log, src, line, "%.*s= takes a value: %.*s", (int)name.len(), name.ptr, (int)known.example.len(), known.example.ptr);
    } else {
      *values[k] = value;
    }
  }
  if (out.file.len()) {
    if (out.continues) report(log, src, line, "a file= fence is a whole program: it does not continue another fence");
    if (out.body) report(log, src, line, "a file= fence is a whole program, not the statements of a function: drop body");
    if (out.mistake.len()) report(log, src, line, "a file= fence is a program that compiles: it is not a mistake= fence");
    bool name_ok = out.file.len() > 4 && ends_with(out.file, ".cpp");
    for (char ch : out.file) name_ok = name_ok && (word_char(ch) || ch == '-' || ch == '.');
    if (!name_ok)
      report(log, src, line, "file=%.*s: a program's file is a name that ends in .cpp: file=main.cpp", (int)out.file.len(),
             out.file.ptr);
  }
  if (out.mistake.len() && out.continues)
    report(log, src, line, "a mistake= fence stands alone: it does not continue another fence");
  if (out.mark.len() && !mark_last(out.mark))
    report(log, src, line, "mark=%.*s: a mark lists lines and ranges of lines: mark=1,3-5", (int)out.mark.len(), out.mark.ptr);
  // The images: preview= or shots=, described by alt=, on the screen of size=.
  bool images = out.preview.len() || out.shots.len();
  const char* image_word = out.preview.len() ? "preview=" : "shots=";
  if (out.preview.len() && out.shots.len())
    report(log, src, line, "a fence has preview= or shots=, not both: a preview is one image, shots are several");
  if (images && out.mistake.len())
    report(log, src, line, "a mistake= fence does not compile, so nothing renders it: drop %s", image_word);
  if (images && !out.alt.len())
    report(log, src, line, "%s needs alt=, the text that describes its images: alt=\"The six button variants in a row\"",
           image_word);
  if (!images && out.alt.len())
    report(log, src, line, "alt= describes the images of preview= or shots=, and the fence has neither");
  if (!images && out.size.len())
    report(log, src, line, "size= is the screen of the images of preview= or shots=, and the fence has neither");
  if (!images && out.box.len())
    report(log, src, line, "width= is the box the function of preview= or shots= renders in, and the fence has neither");
  if (!images && out.screen)
    report(log, src, line, "screen shows the images of preview= or shots= whole, and the fence has neither");
  if (out.preview.len() && !fn_name(out.preview))
    report(log, src, line, "preview=%.*s: a preview names a function, Node* Fn(), without a state: preview=Variants",
           (int)out.preview.len(), out.preview.ptr);
  if (out.shots.len()) {
    each_entry(out.shots, [&](Str entry) {
      Shot shot;
      Str e = trim(entry);
      if (!shot_entry(entry, shot))
        report(log, src, line,
               "shots=: '%.*s' is not a shot: a shot is a label, '=' and a function, Node* Fn(), then a state if"
               " any: Hover=SaveDraft hover=save",
               (int)e.len(), e.ptr);
      else if (shot.state.len() && !shot_state(shot.state))
        report(log, src, line,
               "shots=: '%.*s': the state is hover=, focus=, open=, right-click=, select= or drag=, and a selector", (int)e.len(),
               e.ptr);
    });
  }
  check_size(log, src, line, out);
  return log.errors == errors;
}

bool parse_picture_words(Log& log, Str src, u32 line, Str words, FenceInfo& out, String& state) {
  static constexpr FenceWord kPictureWords[] = {
    {"alt", "alt=\"An outline button labeled Notes\""},
    {"size", "size=1200x800"},
    {"width", "width=480"},
    {"screen", ""},
  };
  out = {};
  state.clear();
  u32 errors = log.errors;
  Str rest = trim(words);
  bool seen[IW_COUNT(kPictureWords)] = {};
  Str* values[IW_COUNT(kPictureWords)] = {&out.alt, &out.size, &out.box, nullptr};
  Str given_state;  // the state's word as written
  for (usize at = 0; at < rest.len();) {
    Word word;
    if (!next_word(log, src, line, rest, at, word)) return false;
    bool is_state = false;
    for (Str st : kShotStates) is_state = is_state || (word.valued && word.name == sub(st, 0, st.len() - 1));
    if (is_state) {
      if (given_state.len()) {
        report(log, src, line, "%.*s: a picture has one state, and it has %.*s", (int)word.token.len(), word.token.ptr,
               (int)given_state.len(), given_state.ptr);
      } else if (!word.value.len()) {
        report(log, src, line, "%.*s= takes a selector: hover=save", (int)word.name.len(), word.name.ptr);
      } else {
        given_state = word.token;
        state.append(word.name);
        state.append('=');
        state.append(word.value);
      }
      continue;
    }
    u32 k = 0;
    while (k < IW_COUNT(kPictureWords) && kPictureWords[k].name != word.name) k++;
    if (k == IW_COUNT(kPictureWords)) {
      report(log, src, line,
             "'%.*s' is not a word of a picture: the words are alt=, size=, width=, screen and a state, hover=, focus=,"
             " open=, right-click=, select= or drag=",
             (int)word.token.len(), word.token.ptr);
      continue;
    }
    if (seen[k]) {
      report(log, src, line, "%.*s is given twice", (int)word.name.len(), word.name.ptr);
      continue;
    }
    seen[k] = true;
    const FenceWord& known = kPictureWords[k];
    if (!known.example.len()) {
      if (word.valued) report(log, src, line, "%.*s takes no value", (int)word.name.len(), word.name.ptr);
      else out.screen = true;
    } else if (!word.value.len()) {
      report(log, src, line, "%.*s= takes a value: %.*s", (int)word.name.len(), word.name.ptr, (int)known.example.len(),
             known.example.ptr);
    } else {
      *values[k] = word.value;
    }
  }
  check_size(log, src, line, out);
  return log.errors == errors;
}

void kebab(String& out, Str s) {
  out.clear();
  auto lower = [](char c) { return c >= 'a' && c <= 'z'; };
  auto upper = [](char c) { return c >= 'A' && c <= 'Z'; };
  auto digit = [](char c) { return c >= '0' && c <= '9'; };
  bool dash = false;  // before the next letter or digit
  for (usize i = 0; i < s.len(); i++) {
    char c = s[i];
    if (!lower(c) && !upper(c) && !digit(c)) {
      dash = true;
      continue;
    }
    // A word starts at a capital after a lowercase letter or digit ("SaveDraft"), or at the last
    // capital of a run before a lowercase letter ("HTMLParser").
    if (upper(c) && i > 0 && (lower(s[i - 1]) || digit(s[i - 1]) || (upper(s[i - 1]) && i + 1 < s.len() && lower(s[i + 1]))))
      dash = true;
    if (dash && out.len()) out.append('-');
    dash = false;
    out.append(upper(c) ? (char)(c - 'A' + 'a') : c);
  }
  if (!out.len()) out.append("image");
}

// The images of a fence with preview= or shots=, named after the function or the heading above
// the fence (heading, empty when none) and the shot's label. A name is used once on a page.
static void fence_shots(Site& s, const Page& p, Fence& f, Str heading) {
  String part;
  if (f.info.preview.len()) {
    Shot& shot = f.shots.push({});
    shot.fn = f.info.preview;
    // A body fence's function is Example: the heading tells its previews apart.
    if (shot.fn == "Example" && heading.len()) {
      kebab(shot.name, heading);
      shot.name.append("-example");
    } else {
      kebab(shot.name, shot.fn);
    }
  } else if (f.info.shots.len()) {
    each_entry(f.info.shots, [&](Str entry) {
      Shot& shot = f.shots.push({});
      shot_entry(entry, shot);
      if (heading.len()) {
        kebab(shot.name, heading);
        shot.name.append('-');
      }
      kebab(part, shot.label);
      shot.name.append(part.str());
    });
  }
  // A name is a file, so it is used once on the page.
  for (u32 i = 0; i < f.shots.len; i++) {
    const String& name = f.shots[i].name;
    u32 first = 0;  // the line of the fence that has the name already
    for (const Fence& g : p.fences)
      for (const Shot& other : g.shots)
        if (!first && other.name.str() == name.str()) first = g.line;
    for (u32 j = 0; j < i && !first; j++)
      if (f.shots[j].name.str() == name.str()) first = f.line;
    if (first)
      report(s.log, p.src.str(), f.line,
             "two images are named %s, this fence's and the one at line %u: rename a function or a label", name.c_str(), first);
  }
}

void scan_fences(Site& s, Page& p) {
  Str src = p.src.str();
  u32 headings = 0;  // entered so far; scan_page gave them p.ids in the same order
  for (md::Walk walk{p.doc->root}; walk.next();) {
    const md::Node* b = walk.node;
    if (walk.entering && b->kind == md::Kind::Heading) headings++;
    if (!walk.entering || b->kind != md::Kind::CodeBlock || !b->has(md::kFenced)) continue;
    Fence f;
    f.node = b;
    f.src = src;
    f.line = line_of(p.text.str(), b->start);
    bool ok = parse_fence_info(s.log, src, f.line, b->extra, f.info);
    if (f.info.lang != syntax::Lang::Cpp) continue;
    f.code = b->text;
    if (ends_with(f.code, "\n")) f.code = sub(f.code, 0, f.code.len() - 1);
    if (f.code.len()) {
      f.lines = 1;
      for (char ch : f.code) f.lines += ch == '\n';
    }
    f.chain = p.fences.len + 1;
    if (f.info.continues && !p.fences.len) {
      report(s.log, src, f.line, "continues joins the C++ fence above it, and there is none");
    } else if (f.info.continues) {
      const Fence& above = p.fences.last();
      if (above.info.file.len() || above.info.mistake.len())
        report(s.log, src, f.line, "continues joins the C++ fence above it, and that one stands alone: it has %s",
               above.info.file.len() ? "file=" : "mistake=");
      else f.chain = above.chain;
    }
    if (ok && f.info.mark.len() && mark_last(f.info.mark) > f.lines)
      report(s.log, src, f.line, "mark=%.*s: the fence has %u line%s", (int)f.info.mark.len(), f.info.mark.ptr, f.lines,
             f.lines == 1 ? "" : "s");
    if (ok) fence_shots(s, p, f, headings && headings <= p.ids.len ? p.ids[headings - 1].str() : Str());
    p.fences.push(move(f));
  }
}

// ---------------------------------------------------------------------------------------------
// The HTML of code blocks

// The start of a code block: div.<cls>, with the id when given, and its bar: the icon, the label, the file name in
// span.file and a copy button (no bar when both label and file are empty). The caller closes the div.
static void code_head(Ctx& c, DomWriter& w, Str cls, Icon i, Str label, Str file = Str(), Str id = Str()) {
  w.open("div");
  w.attr("class", cls);
  if (id.len()) w.attr("id", id);
  if (!label.len() && !file.len()) return;
  w.open("div");
  w.attr("class", "code-bar");
  icon(c, w, i);
  if (label.len()) w.text(label);
  if (file.len()) {
    if (label.len()) w.text(" ");
    w.open("span");
    w.attr("class", "file");
    w.text(file);
    w.close();
  }
  w.open("button");
  w.attr("class", "copy");
  w.attr("type", "button");
  w.attr("aria-label", "Copy code");
  icon(c, w, Icon::Copy, "i idle");
  icon(c, w, Icon::Check, "i done");
  w.close();
  w.close();
}

static void code_run(DomWriter& w, Str text, syntax::Tok tok) {
  if (!text.len()) return;
  Str cls = kTokClass[(u32)tok];
  if (cls.len()) {
    w.open("span");
    w.attr("class", cls);
  }
  w.text(text);
  if (cls.len()) w.close();
}

void write_code_text(DomWriter& w, Str code, syntax::Lang lang, Str mark) {
  usize trimmed = code.len();
  if (trimmed && code[trimmed - 1] == '\n') trimmed--;
  u32 lines = 1;
  for (usize i = 0; i < trimmed; i++)
    if (code[i] == '\n') lines++;
  String nums;
  for (u32 i = 1; i <= lines; i++)
    nums.appendf(i > 1 ? "\n%u" : "%u", i);
  w.open("div");
  w.attr("class", "code-body");
  w.open("div");
  w.attr("class", "code-gutter");
  w.attr("aria-hidden", "true");
  w.text(nums.str());
  w.close();
  w.open("pre");
  w.open("code");
  Array<syntax::Span> spans;
  syntax::highlight(lang, code, &spans);
  // The runs cover the code: the spans in order, with Text between them.
  Array<syntax::Span> runs;
  u32 at = 0;
  for (const syntax::Span& sp : spans) {
    if (sp.from < at || sp.to <= sp.from || sp.to > code.len()) continue;
    if (sp.from > at) runs.push({at, sp.from, syntax::Tok::Text});
    runs.push(sp);
    at = sp.to;
  }
  if (at < code.len()) runs.push({at, (u32)code.len(), syntax::Tok::Text});
  if (!mark.len()) {
    for (const syntax::Span& r : runs) code_run(w, sub(code, r.from, r.to - r.from), r.tok);
  } else {
    // Line by line: a marked line is a span.mark, and its line feed follows the span.
    u32 r = 0, line = 1;
    for (usize start = 0;;) {
      isize nl = find(code, '\n', start);
      usize end = nl < 0 ? code.len() : (usize)nl;
      bool marked = mark_has(mark, line);
      if (marked) {
        w.open("span");
        w.attr("class", "mark");
      }
      for (; r < runs.len && runs[r].from < end; r++) {
        u32 from = max(runs[r].from, (u32)start), to = min(runs[r].to, (u32)end);
        if (to > from) code_run(w, sub(code, from, to - from), runs[r].tok);
        if (runs[r].to > end) break;  // the run goes on in the next line
      }
      if (marked) w.close();
      if (nl < 0) break;
      w.text("\n");
      start = end + 1;
      line++;
    }
  }
  w.close();
  w.close();
  w.close();
}

void write_code(Ctx& c, DomWriter& w, Str code, syntax::Lang lang, Str cls, Str label, Str file, Str id) {
  code_head(c, w, cls, Icon::Code, label, file, id);
  write_code_text(w, code, lang);
  w.close();
}

// The pixel size of a PNG, from its IHDR chunk: false when data is not a PNG.
static bool png_size(Str data, u32& w, u32& h) {
  static constexpr u8 kSignature[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  if (data.len() < 24 || sub(data, 12, 4) != "IHDR") return false;
  for (u32 i = 0; i < 8; i++)
    if ((u8)data[i] != kSignature[i]) return false;
  auto be32 = [&](usize at) {
    return (u32)(u8)data[at] << 24 | (u32)(u8)data[at + 1] << 16 | (u32)(u8)data[at + 2] << 8 | (u32)(u8)data[at + 3];
  };
  w = be32(16);
  h = be32(20);
  return w && h;
}

// One render of a shot. docshot renders at scale 2, so the page shows it at half its pixels; with
// no image yet (build.bat docs noimages) it has no size.
static void shot_img(Ctx& c, DomWriter& w, const Fence& f, const Shot& shot, bool dark) {
  Site& s = *c.site;
  String file, src, path, data;
  shot_file(*c.page, shot, dark, file);
  src.append(c.root.str());
  src.append(file.str());
  w.open("img");
  w.attr("class", dark ? Str("shot-dark") : Str("shot-light"));
  w.attr("src", src.str());
  path.appendf("%.*s/%s", (int)s.dir.len(), s.dir.ptr, file.c_str());
  u32 pw = 0, ph = 0;
  if (s.dir.len() && fs_read(path.str(), &data)) {
    if (png_size(data.str(), pw, ph)) {
      w.attr("width", (i32)((pw + 1) / 2));
      w.attr("height", (i32)((ph + 1) / 2));
    } else {
      report(s.log, path.str(), 0, "the image of %.*s(%u) is not a PNG: build.bat docs renders it again", (int)f.src.len(),
             f.src.ptr, max(f.line, 1u));
    }
  }
  w.attr("alt", f.info.alt);
  w.close();
}

void write_fence(Ctx& c, DomWriter& w, const Fence& f, Str file, Str id) {
  if (f.shots.len) {
    w.open("div");
    w.attr("class", "example");
    if (id.len()) w.attr("id", id);
    if (f.info.preview.len()) {
      w.open("div");
      w.attr("class", "stage");
      w.open("span");
      w.attr("class", "stage-tag");
      icon(c, w, Icon::Image);
      w.text("Rendered by inkwell");
      w.close();
      shot_img(c, w, f, f.shots[0], false);
      shot_img(c, w, f, f.shots[0], true);
      w.close();
    } else {
      w.open("div");
      w.attr("class", "shots");
      for (const Shot& shot : f.shots) {
        w.open("figure");
        shot_img(c, w, f, shot, false);
        shot_img(c, w, f, shot, true);
        w.open("figcaption");
        w.text(shot.label);
        w.close();
        w.close();
      }
      w.close();
    }
  }
  if (f.info.mistake.len()) code_head(c, w, "code bad", Icon::OctagonX, "Does not compile");
  else if (f.info.file.len()) code_head(c, w, "code", Icon::FileCode, Str(), f.info.file);
  else if (file.len()) code_head(c, w, "code", Icon::Code, "Example", file, f.shots.len ? Str() : id);
  else code_head(c, w, "code", Icon::Code, fence_label(f.info.lang));
  write_code_text(w, f.code, f.info.lang, f.info.mark);
  for (const String& d : f.diags) {
    // "docs/guide/x.md(12,5): error: message", with "error:" in bold.
    Str t = d.str();
    isize loc = find(t, "): ");
    isize sev = loc < 0 ? -1 : find(t, ": ", (usize)loc + 3);
    w.open("p");
    w.attr("class", "diag");
    if (sev < 0) {
      w.text(t);
    } else {
      w.text(sub(t, 0, (usize)loc + 3));
      w.open("b");
      w.text(sub(t, (usize)loc + 3, (usize)(sev - loc - 2)));
      w.close();
      w.text(sub(t, (usize)sev + 1));
    }
    w.close();
  }
  w.close();
  if (f.shots.len) w.close();
}

// ---------------------------------------------------------------------------------------------
// docsite plan

void unit_name(const Page& p, String& out) {
  out.clear();
  Str url = p.url.str();
  if (ends_with(url, ".html")) url = sub(url, 0, url.len() - 5);
  for (char ch : url) out.append(ch == '/' ? '.' : ch);
}

void deps_file(Str out, Str obj, String& path) {
  path.clear();
  path.append(out);
  path.append("/jobs/");
  for (char ch : obj) path.append(ch == '/' || ch == '\\' || ch == ':' ? '_' : ch);
  path.append(".deps");
}

// An #include line, trimmed, that a unit can put above its namespaces: '#', spaces, include, spaces,
// a "file" or a <file>, then nothing or a // comment ("#  include <stdio.h>"). Empty for other lines.
static Str include_line(Str line) {
  Str t = trim(line);
  Str rest = skip_spaces(sub(t, 1));
  if (!starts_with(t, "#") || !starts_with(rest, "include")) return Str();
  rest = skip_spaces(sub(rest, 7));
  if (rest.len() < 3 || (rest[0] != '"' && rest[0] != '<')) return Str();
  isize close = find(rest, rest[0] == '"' ? '"' : '>', 1);
  if (close < 0) return Str();
  Str after = trim(sub(rest, (usize)close + 1));
  return !after.len() || starts_with(after, "//") ? t : Str();
}

template<typename F> static void each_line(Str code, F fn) {
  for (usize at = 0;;) {
    isize nl = find(code, '\n', at);
    usize end = nl < 0 ? code.len() : (usize)nl;
    fn(sub(code, at, end - at));
    if (nl < 0) return;
    at = end + 1;
  }
}

// A preprocessor line of a fence's code, with the lines a '\' at its end joins to it.
struct Directive {
  u32 line = 0;          // its first line in the code, from 0
  Str text;              // its lines; an #include's line trimmed
  bool include = false;  // an #include line a unit puts above its namespaces, leaving the line empty
};

// The preprocessor lines of a fence's code, read the way the page shows the code: a line whose first
// character past its spaces is a '#' the highlighter takes for a directive, so not one in a /* comment */
// or a string. The unit hoists the #include lines it finds (add_includes) and append_fence leaves the
// same lines empty, but for one inside an #if, #ifdef or #ifndef of the fence: above the namespaces, the
// unit would compile it whatever the condition says (#392 review 2, L4).
static void scan_directives(Str code, Array<Directive>& out) {
  out.clear();
  syntax::LineState state;
  Array<syntax::Span> spans;
  u32 n = 0;
  bool joined = false;  // the line above is a directive's and ends in '\'
  each_line(code, [&](Str line) {
    spans.clear();
    state = syntax::highlight_line(syntax::Lang::Cpp, state, line, 0, &spans);
    Str t = trim(line);
    bool directive = joined;
    if (joined) {
      Directive& d = out[out.len - 1];
      d.text = sub(code, (usize)(d.text.ptr - code.ptr), (usize)(line.ptr + line.len() - d.text.ptr));
    } else if (t.len() && t[0] == '#') {
      for (const syntax::Span& sp : spans) directive |= sp.from == (u32)(t.ptr - line.ptr) && sp.tok == syntax::Tok::Keyword;
      if (directive) out.push({n, line});
    }
    joined = directive && t.len() && t[t.len() - 1] == '\\';
    n++;
  });
  u32 depth = 0;  // the #if, #ifdef and #ifndef lines above with no #endif yet
  for (Directive& d : out) {
    Str inc = !depth && find(d.text, '\n') < 0 ? include_line(d.text) : Str();
    if (inc.len()) {
      d.include = true;
      d.text = inc;
    }
    Str name = word_at(skip_spaces(sub(trim(d.text), 1)));
    if (name == "if" || name == "ifdef" || name == "ifndef") depth++;
    else if (name == "endif" && depth) depth--;
  }
}

// An #include line a unit puts above its namespaces, under the #line of the page line that has it first.
struct Hoisted {
  Str text, page;
  u32 line = 0;
};

static void add_includes(Array<Hoisted>& out, const Fence& f) {
  Array<Directive> dirs;
  scan_directives(f.code, dirs);
  for (const Directive& d : dirs) {
    bool have = !d.include;
    for (const Hoisted& h : out) have |= h.text == d.text;
    if (!have) out.push({d.text, f.src, f.line + 1 + d.line});
  }
}

// An image's path under img/ without the mode: "recipes/recipes/address".
static void shot_stem(const Page& p, const Shot& shot, String& out) {
  out.clear();
  Str url = p.url.str();
  if (ends_with(url, ".html")) url = sub(url, 0, url.len() - 5);
  out.append(url);
  out.append('/');
  out.append(shot.name.str());
}

void shot_file(const Page& p, const Shot& shot, bool dark, String& out) {
  String stem;
  shot_stem(p, shot, stem);
  out.clear();
  out.append("img/");
  out.append(stem.str());
  out.append(dark ? Str("-dark.png") : Str("-light.png"));
}

u64 page_code_key(const Page& p) {
  // What the key covers; a new version renders every image again.
  u64 h = hash_of(Str("docshot key 1"));
  // The unit puts the page's #include lines above the fences, but for one inside a conditional, which
  // stays in its fence and joins the key with the other directives below. A macro ignores namespaces:
  // a #define in any chain of the unit can change an image's code. One scan of each fence gives both,
  // which join the key in that order: the #include lines first, each once.
  Array<Str> includes, others;
  Array<Directive> dirs;
  for (const Fence& g : p.fences) {
    if (g.info.mistake.len()) continue;
    scan_directives(g.code, dirs);
    for (const Directive& d : dirs) {
      if (!d.include) {
        others.push(d.text);
        continue;
      }
      bool have = false;
      for (Str inc : includes) have |= inc == d.text;
      if (!have) includes.push(d.text);
    }
  }
  for (Str inc : includes) h = hash_combine(h, hash_of(inc));
  for (Str d : others) h = hash_combine(h, hash_of(d));
  return h;
}

u64 shot_code_key(u64 page_key, const Page& p, const Fence& f, const Shot& shot) {
  u64 h = page_key;
  for (const Fence& g : p.fences)
    if (!g.info.mistake.len() && g.chain == f.chain) h = hash_combine(hash_combine(h, g.info.body), hash_of(g.code));
  h = hash_combine(h, hash_of(shot.fn));
  h = hash_combine(h, hash_of(shot.state));
  // Only a given width= or screen joins the key: the keys of the other images stay as they were.
  if (f.info.box_width) h = hash_combine(h, f.info.box_width);
  if (f.info.screen) h = hash_combine(h, hash_of(Str("screen")));
  return hash_combine(h, (u64)f.info.width << 32 | f.info.height);
}

// A C++ string literal's text: s with its backslashes and quotes escaped.
static void c_string(String& out, Str s) {
  for (char ch : s) {
    if (ch == '\\' || ch == '"') out.append('\\');
    out.append(ch);
  }
}

// The top of the unit self (its path): what it is, the consumer headers and the fences' #include
// lines, each under the #line of its page, so the compiler names the page's line. A #line back to
// the unit's own lines follows them.
static void unit_head(const Site& s, String& out, Str what, const Array<Hoisted>& includes, Str self) {
  out.append("// Generated by tools/docsite (docsite plan): ");
  out.append(what);
  out.append(". Do not edit.\n");
  for (const ApiHeader& h : s.api) out.appendf("#include \"%.*s\"\n", (int)h.path.len(), h.path.ptr);
  if (!includes.len) return;
  for (const Hoisted& inc : includes)
    out.appendf("#line %u \"%.*s\"\n%.*s\n", inc.line, (int)inc.page.len(), inc.page.ptr, (int)inc.text.len(), inc.text.ptr);
  u32 lines = 0;
  for (char ch : out.str()) lines += ch == '\n';
  out.appendf("#line %u \"", lines + 2);
  c_string(out, self);
  out.append("\"\n");
}

static void open_namespace(String& out, Str prefix, Str ident, u32 n) {
  out.appendf("namespace %.*s_%.*s_%u {\n", (int)prefix.len(), prefix.ptr, (int)ident.len(), ident.ptr, n);
  out.append("using namespace iw;\nusing namespace iw::ui;\nusing namespace iw::ui::components;\n");
}

// A fence's code under #line, so the compiler names the page, or the example file, and its lines. A body fence becomes
// Node* Example(), from the opening fence's line to the closing one's. The lines of the #include lines the unit
// hoists stay empty.
static void append_fence(String& out, const Fence& f) {
  out.appendf("#line %u \"%.*s\"\n", f.info.body ? f.line : f.line + 1, (int)f.src.len(), f.src.ptr);
  if (f.info.body) out.append("Node* Example() {\n");
  Array<Directive> dirs;
  scan_directives(f.code, dirs);
  u32 n = 0;
  each_line(f.code, [&](Str line) {
    bool hoisted = false;
    for (const Directive& d : dirs) hoisted |= d.include && d.line == n;
    if (!hoisted) out.append(line);
    out.append('\n');
    n++;
  });
  if (f.info.body) out.append("}\n");
}

static void write_if_changed(Site& s, Str path, Str text, u32& written) {
  String old;
  if (fs_read(path, &old) && old.str() == text) return;
  if (!fs_write(path, text)) report(s.log, path, 0, "cannot write the file");
  else written++;
}

bool plan_site(Site& s, Str out, const BuildFlags& flags, Str images, PlanCounts& n) {
  n = {};
  u32 errors = s.log.errors;
  String win(out), cc(flags.cc), debug(flags.debug), release(flags.release), link(flags.link), lflags(flags.lflags);
  for (u32 i = 0; i < win.len(); i++)
    if (win.buf.data[i] == '/') win.buf.data[i] = '\\';
  String jobs, programs, mistakes, text, path, unit, ident, what, self;
  // The images: gen/shots.inc's declarations of the pages' tables and its rows, and the units docshot links.
  String externs, rows, shot_objs, stem, obj, deps;
  Array<Hoisted> mistake_includes;
  Array<String> idents;
  Array<u32> ident_pages;
  for (u32 pi = 0; pi < s.pages.len; pi++) {
    const Page& p = s.pages[pi];
    if (!p.fences.len) continue;
    unit_name(p, unit);
    ident.clear();
    for (char ch : unit.str()) ident.append(word_char(ch) ? ch : '_');
    for (u32 k = 0; k < idents.len; k++)
      if (idents[k].str() == ident.str())
        report(s.log, "docs/nav.md", p.line, "%s and %s make one C++ name, %s: rename a page",
               s.pages[ident_pages[k]].src.c_str(), p.src.c_str(), ident.c_str());
    idents.push(ident.clone());
    ident_pages.push(pi);
    // The page's unit: one namespace per chain of fences, the mistakes aside.
    Array<Hoisted> includes;
    String body;
    u32 chain = 0;
    for (u32 fi = 0; fi < p.fences.len; fi++) {
      const Fence& f = p.fences[fi];
      if (f.info.mistake.len()) {
        n.mistakes++;
        add_includes(mistake_includes, f);
        open_namespace(mistakes, "m", ident.str(), fi + 1);
        append_fence(mistakes, f);
        mistakes.append("}\n");
        continue;
      }
      add_includes(includes, f);
      if (f.chain != chain) {
        if (chain) body.append("}\n");
        open_namespace(body, "f", ident.str(), f.chain);
        chain = f.chain;
      }
      append_fence(body, f);
      if (!f.info.file.len()) continue;
      // A whole program also compiles and links alone.
      n.programs++;
      text.clear();
      text.appendf("// Generated by tools/docsite (docsite plan): the program %.*s of %s. Do not edit.\n", (int)f.info.file.len(),
                   f.info.file.ptr, p.src.c_str());
      text.appendf("#line %u \"%s\"\n", f.line + 1, p.src.c_str());
      text.append(f.code);
      text.append('\n');
      path.clear();
      path.appendf("%.*s/gen/programs/%s.%u.cpp", (int)out.len(), out.ptr, unit.c_str(), fi + 1);
      write_if_changed(s, path.str(), text.str(), n.written);
      programs.appendf("program.%s.%u||\"%s\" %s /c %s\\gen\\programs\\%s.%u.cpp /Fo%s\\obj\\programs\\%s.%u.obj\n", unit.c_str(),
                       fi + 1, cc.c_str(), debug.c_str(), win.c_str(), unit.c_str(), fi + 1, win.c_str(), unit.c_str(), fi + 1);
      programs.appendf("link.%s.%u||\"%s\" %s %s\\obj\\programs\\%s.%u.obj %s\\inkwell.obj /Fe%s\\programs\\%s.%u.exe %s\n",
                       unit.c_str(), fi + 1, cc.c_str(), link.c_str(), win.c_str(), unit.c_str(), fi + 1, win.c_str(),
                       win.c_str(), unit.c_str(), fi + 1, lflags.c_str());
    }
    if (!chain) continue;
    body.append("}\n");
    // The functions of the page's images, a table docshot reads through gen/shots.inc's rows: it
    // names them without the fences' namespaces. A function that is not there fails the compile at
    // its fence's line. Each row calls its function, so a function may return Node* or const Node*:
    // the API examples return what their component returns, and Checkbox returns const Node*.
    // A function that returns anything else fails its static_assert first, which names its file:
    // api.cpp's rule for which examples have pictures reads text, and
    // auto example() { txt("", "x"); return 3; } passes it, as its return 3 is a value.
    for (const Fence& f : p.fences)
      for (const Shot& shot : f.shots) {
        body.appendf("#line %u \"%.*s\"\n"
                     "static_assert(__is_convertible(decltype(f_%s_%u::%.*s()), const iw::ui::Node*), \"",
                     max(f.line, 1u), (int)f.src.len(), f.src.ptr, ident.c_str(), f.chain, (int)shot.fn.len(), shot.fn.ptr);
        c_string(body, f.src);
        body.appendf(": %.*s() is pictured, so it must return Node* or const Node*\");\n", (int)shot.fn.len(), shot.fn.ptr);
      }
    u32 fns = 0;
    u64 page_key = 0;  // page_code_key(p), at the page's first image
    for (const Fence& f : p.fences) {
      for (const Shot& shot : f.shots) {
        if (!fns) {
          page_key = page_code_key(p);
          body.appendf("extern const iw::ui::Node* (*const docshot_%s[])();\n"
                       "const iw::ui::Node* (*const docshot_%s[])() = {\n",
                       ident.c_str(), ident.c_str());
        }
        body.appendf("#line %u \"%.*s\"\n"
                     "  []() -> const iw::ui::Node* { return f_%s_%u::%.*s(); },\n",
                     max(f.line, 1u), (int)f.src.len(), f.src.ptr, ident.c_str(), f.chain, (int)shot.fn.len(), shot.fn.ptr);
        shot_stem(p, shot, stem);
        rows.append("  {\"");
        c_string(rows, stem.str());
        rows.appendf("\", docshot_%s, %u, \"", ident.c_str(), fns);
        c_string(rows, shot.state);
        rows.appendf("\", %u, %u, %u, %s, 0x%016llxull, \"", f.info.width, f.info.height, f.info.box_width,
                     f.info.screen ? "true" : "false", (unsigned long long)shot_code_key(page_key, p, f, shot));
        obj.clear();
        obj.appendf("obj/debug/%s.obj", unit.c_str());
        deps_file(out, obj.str(), deps);
        c_string(rows, deps.str());
        rows.append("\", \"");
        c_string(rows, f.src);
        rows.appendf("\", %u},\n", max(f.line, 1u));
        fns++;
      }
    }
    if (fns) {
      body.append("};\n");
      externs.appendf("extern const iw::ui::Node* (*const docshot_%s[])();\n", ident.c_str());
      shot_objs.appendf(" %s\\obj\\debug\\%s.obj", win.c_str(), unit.c_str());
      n.shots += fns;
    }
    n.units++;
    what.clear();
    what.appendf("the C++ fences of %s", p.src.c_str());
    text.clear();
    self.clear();
    self.appendf("%s\\gen\\pages\\%s.cpp", win.c_str(), unit.c_str());
    unit_head(s, text, what.str(), includes, self.str());
    text.append(body.str());
    path.clear();
    path.appendf("%.*s/gen/pages/%s.cpp", (int)out.len(), out.ptr, unit.c_str());
    write_if_changed(s, path.str(), text.str(), n.written);
    // An API page's unit holds the examples with pictures, which tests/test_consumer_reference.py compiles with /O2
    // already: it compiles for docshot only.
    for (u32 release_config = 0; release_config < (p.kind == PageKind::Api ? 1u : 2u); release_config++) {
      const char* config = release_config ? "release" : "debug";
      jobs.appendf("%s.%s||\"%s\" %s /c %s\\gen\\pages\\%s.cpp /Fo%s\\obj\\%s\\%s.obj\n", config, unit.c_str(), cc.c_str(),
                   release_config ? release.c_str() : debug.c_str(), win.c_str(), unit.c_str(), win.c_str(), config,
                   unit.c_str());
    }
  }
  if (programs.len() || n.shots) {
    jobs.appendf("inkwell||\"%s\" %s /c src\\inkwell.cpp /Fo%s\\inkwell.obj\n", cc.c_str(), debug.c_str(), win.c_str());
    jobs.append(programs.str());
  }
  if (n.shots) {
    // docshot links the units of the pages with images and renders them. The env part of an
    // image's key reads the dependency files tools/build_jobs.ps1 writes for its objects.
    text.clear();
    text.append("// Generated by tools/docsite (docsite plan): the images of the pages' fences, which\n"
                "// tools/docsite/docshot.cpp renders. Do not edit.\n");
    text.append(externs.str());
    text.append("static constexpr const char* kLibraryDeps = \"");
    deps_file(out, "inkwell.obj", deps);
    c_string(text, deps.str());
    text.append("\";\nstatic constexpr const char* kDocshotDeps = \"");
    deps_file(out, "obj/docshot.obj", deps);
    c_string(text, deps.str());
    text.append("\";\nstatic const ShotRow kRows[] = {\n");
    text.append(rows.str());
    text.append("};\n");
    path.clear();
    path.appendf("%.*s/gen/shots.inc", (int)out.len(), out.ptr);
    write_if_changed(s, path.str(), text.str(), n.written);
    jobs.appendf("docshot||\"%s\" %s /c tools\\docsite\\docshot.cpp /Fo%s\\obj\\docshot.obj\n", cc.c_str(), debug.c_str(),
                 win.c_str());
    jobs.appendf("link.docshot||\"%s\" %s %s\\obj\\docshot.obj%s %s\\inkwell.obj /Fe%s\\docshot.exe %s\n", cc.c_str(),
                 link.c_str(), win.c_str(), shot_objs.c_str(), win.c_str(), win.c_str(), lflags.c_str());
    if (images.len()) {
      String dir(images);
      for (u32 i = 0; i < dir.len(); i++)
        if (dir.buf.data[i] == '/') dir.buf.data[i] = '\\';
      jobs.appendf("images|link.docshot|%s\\docshot.exe %s\n", win.c_str(), dir.c_str());
    }
  }
  if (n.mistakes) {
    // The mistakes compile in one unit, syntax only; the compiler's output, kept whatever its exit
    // code, goes to docsite pages --errors.
    text.clear();
    self.clear();
    self.appendf("%s\\gen\\mistakes.cpp", win.c_str());
    unit_head(s, text, "the mistake= fences of the pages, which must not compile", mistake_includes, self.str());
    text.append(mistakes.str());
    path.clear();
    path.appendf("%.*s/gen/mistakes.cpp", (int)out.len(), out.ptr);
    write_if_changed(s, path.str(), text.str(), n.written);
    jobs.appendf("mistakes||cmd /c \"\"%s\" %s /Zs /clang:-ferror-limit=0 /clang:-fno-caret-diagnostics"
                 " %s\\gen\\mistakes.cpp > %s\\mistakes.txt 2>&1 & exit /b 0\"\n",
                 cc.c_str(), debug.c_str(), win.c_str(), win.c_str());
  }
  static constexpr Str kDirs[] = {"obj/debug", "obj/release", "obj/programs", "programs"};
  for (Str d : kDirs) {
    path.clear();
    path.appendf("%.*s/%.*s", (int)out.len(), out.ptr, (int)d.len(), d.ptr);
    if (!fs_make_dir(path.str())) report(s.log, path.str(), 0, "cannot make the folder");
  }
  for (char ch : jobs.str()) n.jobs += ch == '\n';
  path.clear();
  path.appendf("%.*s/jobs.txt", (int)out.len(), out.ptr);
  write_if_changed(s, path.str(), jobs.str(), n.written);
  return s.log.errors == errors;
}

// ---------------------------------------------------------------------------------------------
// The compiler's errors of the mistake fences

// A line of the compiler's output with a location: "path(line[,col]): severity: message".
struct Diag {
  Str path, severity, message;
  u32 line = 0;
};

static bool parse_diag(Str text, Diag& d) {
  static constexpr Str kSeverities[] = {"error", "fatal error", "warning", "note"};
  // The path can hold parentheses ("C:\Program Files (x86)\..."): try each from the left.
  for (usize i = 1; i < text.len(); i++) {
    if (text[i] != '(') continue;
    usize at = i + 1, digits = 0;
    u32 line = 0;
    for (; at < text.len() && text[at] >= '0' && text[at] <= '9' && digits < 9; at++, digits++)
      line = line * 10 + (u32)(text[at] - '0');
    if (!digits) continue;
    if (at < text.len() && text[at] == ',') {
      usize col = ++at;
      while (at < text.len() && text[at] >= '0' && text[at] <= '9') at++;
      if (at == col) continue;
    }
    if (!starts_with(sub(text, at), "): ")) continue;
    Str rest = sub(text, at + 3);
    for (Str sev : kSeverities) {
      if (!starts_with(rest, sev) || !starts_with(sub(rest, sev.len()), ": ")) continue;
      d.path = sub(text, 0, i);
      d.line = line;
      d.severity = sev;
      d.message = sub(rest, sev.len() + 2);
      return true;
    }
  }
  return false;
}

// The mistake fence whose lines hold path(line), from its opening fence to its closing one.
static Fence* mistake_at(Site& s, Str path, u32 line) {
  String norm(path);
  for (u32 i = 0; i < norm.len(); i++)
    if (norm.buf.data[i] == '\\') norm.buf.data[i] = '/';
  for (Page& p : s.pages) {
    if (!ascii_ieq(p.src.str(), norm.str())) continue;
    for (Fence& f : p.fences)
      if (f.info.mistake.len() && line >= f.line && line <= f.line + f.lines + 1) return &f;
  }
  return nullptr;
}

bool match_mistakes(Site& s, Str path, Str output) {
  u32 errors = s.log.errors;
  // A group is an error and the notes after it. It belongs to the mistake fence that holds its
  // error, or else one of its notes (the fence that instantiated a template, for example).
  String error;  // the group's error line, its path with '/'
  Diag first;    // and its parts, to report it
  Fence* owner = nullptr;
  bool open = false;
  auto close_group = [&] {
    if (open && owner) owner->diags.push(move(error));
    else if (open)
      report(s.log, sub(error.str(), 0, first.path.len()), first.line, "an error outside the mistake fences: %.*s",
             (int)first.message.len(), first.message.ptr);
    open = false;
    owner = nullptr;
    error = String();
  };
  u32 number = 0;
  each_line(output, [&](Str line) {
    number++;
    while (line.len() && space_char(line[line.len() - 1])) line = sub(line, 0, line.len() - 1);
    if (!line.len()) return;
    Diag d;
    if (parse_diag(line, d)) {
      if (d.severity == "note") {
        if (open && !owner) owner = mistake_at(s, d.path, d.line);
        return;
      }
      close_group();
      open = true;
      first = d;
      for (char ch : d.path) error.append(ch == '\\' ? '/' : ch);
      error.append(sub(line, d.path.len()));
      owner = mistake_at(s, d.path, d.line);
      return;
    }
    if (starts_with(line, "In file included from ") || ends_with(line, " generated.")) return;
    // Without a location: "clang-cl: error: ..." stops the compiler before the fences.
    isize colon = find(line, ": ");
    Str forms[] = {line, colon > 0 ? sub(line, (usize)colon + 2) : Str()};
    for (Str t : forms) {
      if (starts_with(t, "note: ")) return;
      if (starts_with(t, "error: ") || starts_with(t, "fatal error: ")) {
        report(s.log, path, number, "%.*s", (int)line.len(), line.ptr);
        return;
      }
    }
    report(s.log, path, number, "the compiler wrote what docsite does not read: %.*s", (int)line.len(), line.ptr);
  });
  close_group();
  for (Page& p : s.pages) {
    for (Fence& f : p.fences) {
      if (!f.info.mistake.len()) continue;
      Diag d;
      bool found = false;
      for (const String& e : f.diags) found = found || (parse_diag(e.str(), d) && find(d.message, f.info.mistake) >= 0);
      if (found) continue;
      if (!f.diags.len) {
        report(s.log, p.src.str(), f.line, "mistake=\"%.*s\": the fence compiles without errors", (int)f.info.mistake.len(),
               f.info.mistake.ptr);
      } else {
        parse_diag(f.diags[0].str(), d);
        report(s.log, p.src.str(), f.line, "mistake=\"%.*s\": no error contains the text; the compiler says: %.*s",
               (int)f.info.mistake.len(), f.info.mistake.ptr, (int)d.message.len(), d.message.ptr);
      }
    }
  }
  return s.log.errors == errors;
}

}  // namespace iw::docsite
