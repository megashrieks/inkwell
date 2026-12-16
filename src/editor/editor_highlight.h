#pragma once
// Code block colors: code_highlight_plugin colors the text of each code block in its language, the
// fence's info ("cpp" for ```cpp), in the code palette of the CodeBlock component
// (syntax::code_runs), through the view's decoration hook (editor_hooks.h). A code block without a
// language, or in one the lexers do not know ("cobol"), stays plain, as other textblocks do.
//
//   model::PluginRef plugins[] = {model::blocks_plugin(), model::code_block_plugin(),
//                                 editor::code_highlight_plugin()};
//   // "int x = 1; // one" in a ```cpp block: 5 runs, "int" in the keyword color, "=" and ";" in
//   // the punctuation color, "1" in the constant color and "// one" slanted in the comment color.
//
// Each code block the view has mounted keeps a cache (EditorDecorate::cache): the state each line
// starts in (syntax::LineStates), where each line starts, and the block's runs. That is 36 B per
// line and 20 B per run, about 23 KB for a block of 200 lines like "int v0 = 0;" (7,200 B for the
// lines and 16,000 B for their 800 runs). A document of 50 code blocks with 3 of them mounted holds
// 3 caches: a block that scrolls out drops its cache, and it is highlighted whole when it comes
// back.
//
// A block is highlighted whole at its first render: line_states_update tokenizes every line but the
// last, handing each line's spans to code_runs, and the last line is scanned alone. After an edit,
// the text before and after it gives the lines that changed (their common prefix and suffix, as
// FileCache in code_block.h finds them). line_states_edit drops the states of those lines, the
// update tokenizes them and the lines after them while the state a line starts in changes, and
// only those lines get new runs, with the last line when the state it starts in changed. A render
// with the same text (the caret moved) does no work. In a block of 200 lines numbered from 0, as
// lines tokenized / highlighted / scanned (CodeHighlightStats):
//   - its first render: 199 / 200 / 200;
//   - "x" typed in line 99: 1 / 1 / 1, as the line still ends in the state it ended in;
//   - "/" then "*" typed at the start of line 99: 1 / 1 / 1, then 100 / 101 / 101, as every line
//     after it is now in a comment, or 51 / 51 / 51 when line 149 ends with "// */", which ends it;
//   - Enter in line 99: 2 / 2 / 2, its two halves.
// Once warm, an edit that adds no line and no run allocates nothing: typing "cdef" in line 99 makes
// no heap allocation in the view.
//
// Limits. A block's text is one element, so its first render highlights every line: 10,000 line
// scans for a block of 10,000 lines. An edit also moves the line starts and the runs after it, as
// FileCache does: typing in line 0 of a block of 10,000 lines shifts 9,999 starts and their runs,
// with no scan.
#include "editor/editor_hooks.h"
#include "text/syntax.h"

namespace iw::editor {

// The work of a code_highlight_plugin, summed over the blocks it highlights (the header's table).
struct CodeHighlightStats {
  u64 lines_tokenized = 0;     // lines line_states_update tokenized
  u64 lines_highlighted = 0;   // lines given new runs
  u64 lines_scanned = 0;       // highlight_line calls: the lines tokenized and the last lines scanned alone
  u64 blocks_highlighted = 0;  // first renders of a block, and edits of its text
};

namespace detail {

// The highlight of one mounted code block, for its text of len bytes in states.lang: 36 B per line
// (a LineState and a start) and 20 B per run, with the scratches.
struct CodeHighlightCache {
  syntax::LineStates states;
  Array<u32> line_start;        // where each line starts in the block's content
  Array<text::ColorRun> runs;   // the block's runs, line by line, in its content offsets
  Array<syntax::Span> spans;    // scratch: one line's spans
  Array<text::ColorRun> fresh;  // scratch: the runs of the lines an edit redoes
  String joined[2];             // scratch: the text of a block of several text nodes, now and before
  u32 len = 0;
  bool filled = false;
};

struct CodeHighlight {
  EditorDecorations hooks;
  CodeHighlightStats* stats = nullptr;
};

// The text of a code block: its text node's, several text nodes' (a block with marks) joined in
// scratch, empty without children. False for a block holding another node.
inline bool code_highlight_text(const model::Node* block, String* scratch, Str* text) {
  const i32 n = block->child_count();
  if (n == 1 && block->child(0)->is_text()) {
    *text = block->child(0)->text();
    return true;
  }
  scratch->clear();
  for (i32 i = 0; i < n; ++i) {
    const model::Node* child = block->child(i);
    if (!child->is_text()) return false;
    scratch->append(child->text());
  }
  *text = scratch->str();
  return true;
}

// Line i of text, without its line feed and a carriage return before it.
inline Str code_highlight_line(const CodeHighlightCache* k, Str text, u32 i) {
  const u32 from = k->line_start[i];
  u32 to = i + 1 < k->line_start.len ? k->line_start[i + 1] - 1 : (u32)text.len();
  if (to > from && text.ptr[to - 1] == '\r') --to;
  return Str(text.ptr + from, to - from);
}

// The line holding byte at.
inline u32 code_highlight_containing(const CodeHighlightCache* k, u32 at) {
  u32 lo = 0, hi = k->line_start.len;
  while (lo + 1 < hi) {
    const u32 mid = lo + (hi - lo) / 2;
    if (k->line_start[mid] <= at) lo = mid;
    else hi = mid;
  }
  return lo;
}

// The first run from index lo on that starts at or after at (runs never cross a line feed).
inline u32 code_highlight_run_at(const CodeHighlightCache* k, u32 lo, u32 at) {
  u32 hi = k->runs.len;
  while (lo < hi) {
    const u32 mid = lo + (hi - lo) / 2;
    if (k->runs[mid].from < at) lo = mid + 1;
    else hi = mid;
  }
  return lo;
}

// The lines a pass gives runs to out: next is the line expected next, and ordered turns false when
// a line comes out of order.
struct CodeHighlightPass {
  CodeHighlightCache* k;
  Str text;
  Array<text::ColorRun>* out;
  u32 next;
  bool ordered;
};

// Tokenizes the lines whose start states are out of date, each line's runs going to p->out once.
// Returns the lines tokenized.
inline u32 code_highlight_update(CodeHighlightPass* p) {
  CodeHighlightCache* k = p->k;
  return syntax::line_states_update(
      &k->states, k->line_start.len, [p](u32 i) { return code_highlight_line(p->k, p->text, i); }, &k->spans,
      [p](u32 i, Slice<const syntax::Span> spans) {
        if (i != p->next) {
          p->ordered = false;
          return;
        }
        syntax::code_runs(code_highlight_line(p->k, p->text, i), spans, p->k->line_start[i], false, p->out);
        ++p->next;
      });
}

// Scans line i alone (the last line, which line_states_update never tokenizes) into p->out.
inline void code_highlight_scan(CodeHighlightPass* p, u32 i) {
  CodeHighlightCache* k = p->k;
  const Str line = code_highlight_line(k, p->text, i);
  k->spans.clear();
  syntax::highlight_line(k->states.lang, k->states.starts[i], line, 0, &k->spans);
  syntax::code_runs(line, k->spans.slice(), k->line_start[i], false, p->out);
}

// Highlights text whole.
inline void code_highlight_cold(CodeHighlightCache* k, syntax::Lang lang, Str text, CodeHighlightStats* stats) {
  const u32 len = (u32)text.len();
  k->line_start.clear();
  k->line_start.push(0);
  for (u32 j = 0; j < len; ++j)
    if (text.ptr[j] == '\n') k->line_start.push(j + 1);
  const u32 n = k->line_start.len;
  syntax::line_states_reset(&k->states, lang, n);
  k->runs.clear();
  CodeHighlightPass p = {k, text, &k->runs, 0, true};
  const u32 tokenized = code_highlight_update(&p);
  IW_ASSERT(p.ordered && p.next == n - 1);
  code_highlight_scan(&p, n - 1);
  k->len = len;
  k->filled = true;
  if (stats) {
    stats->lines_tokenized += tokenized;
    stats->lines_highlighted += n;
    stats->lines_scanned += tokenized + 1;
    ++stats->blocks_highlighted;
  }
}

// Follows the edit from old, the text k holds the highlight of, to text: the lines from the first
// changed one get new start states and runs while their start states change, and the starts and
// runs after them move. False when it cannot (the caller highlights text whole).
inline bool code_highlight_warm(CodeHighlightCache* k, Str old, Str text, CodeHighlightStats* stats) {
  const u32 ol = (u32)old.len(), nl = (u32)text.len(), common = min(ol, nl);
  u32 pre = 0, suf = 0;
  while (common - pre >= 64 && !memcmp(old.ptr + pre, text.ptr + pre, 64)) pre += 64;
  while (pre < common && old.ptr[pre] == text.ptr[pre]) ++pre;
  if (pre == ol && pre == nl) return true;
  while (common - pre - suf >= 64 && !memcmp(old.ptr + ol - suf - 64, text.ptr + nl - suf - 64, 64)) suf += 64;
  while (suf < common - pre && old.ptr[ol - 1 - suf] == text.ptr[nl - 1 - suf]) ++suf;
  const u32 first = code_highlight_containing(k, pre), last = code_highlight_containing(k, ol - suf);
  const u32 removed = last - first;
  u32 inserted = 0;
  for (u32 j = pre; j < nl - suf; ++j) inserted += text.ptr[j] == '\n';
  const u32 delta = nl - ol;  // modular: a deletion of 2 bytes adds 2^32 - 2
  const u32 ra = code_highlight_run_at(k, 0, k->line_start[first]);
  syntax::line_states_edit(&k->states, first, removed, inserted);
  Array<u32>& ls = k->line_start;
  if (inserted < removed) ls.remove_range(first + 1 + inserted, last + 1);
  if (inserted > removed) {
    const u32 grow = inserted - removed, len = ls.len;
    ls.resize(len + grow);
    memmove(ls.data + last + 1 + grow, ls.data + last + 1, (usize)(len - last - 1) * sizeof(u32));
  }
  u32 i = first;
  for (u32 j = pre; j < nl - suf; ++j)
    if (text.ptr[j] == '\n') ls[++i] = j + 1;
  if (delta)
    for (u32 j = i + 1; j < ls.len; ++j) ls[j] += delta;
  const u32 n = ls.len;
  if (k->states.starts.len != n) return false;
  const syntax::LineState saved = k->states.starts[n - 1];
  k->fresh.clear();
  CodeHighlightPass p = {k, text, &k->fresh, first, true};
  const u32 tokenized = code_highlight_update(&p);
  if (!p.ordered) return false;
  u32 hi = p.next, scanned = tokenized;
  if (first + inserted >= n - 1 || k->states.starts[n - 1] != saved) {
    if (hi != n - 1) return false;
    code_highlight_scan(&p, n - 1);
    hi = n;
    ++scanned;
  }
  if (hi <= first + inserted) return false;
  // Runs [ra, rb) are the old ones of the lines redone, [first, hi).
  Array<text::ColorRun>& runs = k->runs;
  const u32 rb = hi < n ? code_highlight_run_at(k, ra, ls[hi] - delta) : runs.len;
  const u32 f = k->fresh.len, gone = rb - ra;
  if (f < gone) runs.remove_range(ra + f, rb);
  if (f > gone) {
    const u32 grow = f - gone, len = runs.len;
    runs.resize(len + grow);
    memmove(runs.data + rb + grow, runs.data + rb, (usize)(len - rb) * sizeof(text::ColorRun));
  }
  if (f) memcpy(runs.data + ra, k->fresh.data, (usize)f * sizeof(text::ColorRun));
  if (delta)
    for (u32 j = ra + f; j < runs.len; ++j) {
      runs[j].from += delta;
      runs[j].to += delta;
    }
  k->len = nl;
  if (stats) {
    stats->lines_tokenized += tokenized;
    stats->lines_highlighted += hi - first;
    stats->lines_scanned += scanned;
    ++stats->blocks_highlighted;
  }
  return true;
}

// The runs hook: a code block in a language the lexers know gets its runs, from its cache when its
// text did not change, else after following the edit from before, else highlighted whole.
inline Slice<const text::ColorRun> code_highlight_runs(const EditorDecorate& d) {
  const CodeHighlight* h = (const CodeHighlight*)d.data;
  CodeHighlightCache* k = (CodeHighlightCache*)*d.cache;
  const syntax::Lang lang =
      d.block->type->code ? syntax::lang_from_name(d.block->attr("language").str()) : syntax::Lang::Plain;
  if (lang != syntax::Lang::Plain && !k) *d.cache = k = heap_new<CodeHighlightCache>();
  Str text;
  if (lang == syntax::Lang::Plain || !code_highlight_text(d.block, &k->joined[0], &text)) {
    if (k) heap_delete(k);
    *d.cache = nullptr;
    return {};
  }
  if (k->filled && k->states.lang == lang) {
    if (d.before == d.block) return k->runs.slice();
    Str old;
    if (d.before && d.before->type->code && code_highlight_text(d.before, &k->joined[1], &old) &&
        (u32)old.len() == k->len && code_highlight_warm(k, old, text, h->stats))
      return k->runs.slice();
  }
  code_highlight_cold(k, lang, text, h->stats);
  return k->runs.slice();
}

inline void code_highlight_drop(void* cache) { heap_delete((CodeHighlightCache*)cache); }

}  // namespace detail

// The plugin; stats, when given, counts its work and must outlive it.
inline model::PluginRef code_highlight_plugin(CodeHighlightStats* stats = nullptr) {
  detail::CodeHighlight* h = heap_new<detail::CodeHighlight>();
  h->stats = stats;
  h->hooks = {.runs = detail::code_highlight_runs, .drop = detail::code_highlight_drop, .data = h};
  const model::PluginExtension extensions[] = {{&kEditorDecorationsKey, &h->hooks}};
  return model::plugin_create({.name = "code-highlight",
                               .extensions = {extensions, 1},
                               .data = h,
                               .destroy_data = [](void* data) { heap_delete((detail::CodeHighlight*)data); }});
}

}  // namespace iw::editor
