#pragma once
// The editor model's benchmark documents: a port of inkwell-ts tools/fixture.ts (same block mix,
// words and PRNG, so numbers compare with tools/bench.ts), positions in them, and tables. Shared by
// the model benchmark tests (test_model_bench.cpp) and the benchmark executables (bench/bench_model_*).
#include "model_plugins.h"

namespace iw::test_model {

// Mulberry32, as in fixture.ts.
struct Mulberry {
  u32 a;
  f64 next() {
    a += 0x6D2B79F5u;
    u32 t = a;
    t = (t ^ (t >> 15)) * (t | 1);
    t ^= t + (t ^ (t >> 7)) * (t | 61);
    return (f64)(t ^ (t >> 14)) / 4294967296.0;
  }
  u32 below(u32 n) { return (u32)(next() * n); }
};

struct FixtureWriter {
  Mulberry rand{1};
  json::Writer w;

  void inline_content(u32 words) {
    static const Str kWords[] = {"the",    "quick",  "brown",  "fox",    "jumps",          "over",  "lazy",  "dog",
                                 "inkwell", "editor", "plugin", "schema", "caret",          "d\u00E9j\u00E0", "vu",
                                 "\u65E5\u672C\u8A9E", "emoji", "\U0001F30D", "\U0001F469\u200D\U0001F4BB", "na\u00EFve",
                                 "chunk",  "column", "delta"};
    static const Str kMarks[] = {"strong", "em", "underline", "strike", "code", "highlight", "subscript", "superscript"};
    w.key("content");
    w.begin_array();
    for (u32 i = 0; i < words;) {
      u32 n = 1 + rand.below(6);
      String text;
      for (u32 j = 0; j < n && i < words; j++, i++) {
        if (text.len()) text.append(' ');
        text.append(kWords[rand.below(IW_COUNT(kWords))]);
      }
      text.append(' ');
      f64 r = rand.next();
      w.begin_object();
      w.key("type");
      w.string("text");
      w.key("text");
      w.string(text.str());
      if (r < 0.2) {
        w.key("marks");
        w.begin_array();
        w.begin_object();
        w.key("type");
        w.string(kMarks[rand.below(IW_COUNT(kMarks))]);
        w.end_object();
        w.end_array();
      } else if (r < 0.25) {
        w.key("marks");
        w.raw("[{\"type\":\"strong\"},{\"type\":\"em\"}]");
      } else if (r < 0.28) {
        String href;
        href.appendf("https://example.com/%u", rand.below(50));
        w.key("marks");
        w.begin_array();
        w.begin_object();
        w.key("type");
        w.string("link");
        w.key("attrs");
        w.begin_object();
        w.key("href");
        w.string(href.str());
        w.key("title");
        w.null();
        w.key("target");
        w.null();
        w.end_object();
        w.end_object();
        w.end_array();
      }
      w.end_object();
      f64 s = rand.next();
      if (s < 0.04) w.raw("{\"type\":\"mention\",\"attrs\":{\"id\":\"ada\",\"label\":\"Ada Lovelace\",\"char\":\"@\",\"kind\":\"user\"}}");
      else if (s < 0.05) w.raw("{\"type\":\"hard_break\"}");
    }
    w.end_array();
  }

  void para(u32 words) {
    w.begin_object();
    w.key("type");
    w.string("paragraph");
    inline_content(words);
    w.end_object();
  }
  void para() { para(8 + rand.below(30)); }

  void block() {
    f64 r = rand.next();
    if (r < 0.5) return para();
    w.begin_object();
    w.key("type");
    if (r < 0.58) {
      w.string("heading");
      w.key("attrs");
      w.begin_object();
      w.key("level");
      w.number(1 + rand.below(3));
      w.end_object();
      inline_content(3 + rand.below(6));
    } else if (r < 0.66) {
      bool ordered = rand.next() >= 0.5;
      w.string(ordered ? Str("ordered_list") : Str("bullet_list"));
      // fixture.ts draws the item count before the start attribute.
      u32 n = 1 + rand.below(4);
      String items;
      json::Writer saved = move(w);
      w = json::Writer{&items};
      w.begin_array();
      for (u32 i = 0; i < n; i++) {
        w.begin_object();
        w.key("type");
        w.string("list_item");
        w.key("content");
        w.begin_array();
        para();
        w.end_array();
        w.end_object();
      }
      w.end_array();
      w = move(saved);
      if (ordered) {
        w.key("attrs");
        w.begin_object();
        w.key("start");
        w.number(1 + rand.below(3));
        w.end_object();
      }
      w.key("content");
      w.raw(items.str());
    } else if (r < 0.7) {
      w.string("task_list");
      w.key("content");
      w.begin_array();
      for (u32 i = 0, n = 1 + rand.below(3); i < n; i++) {
        w.begin_object();
        w.key("type");
        w.string("task_item");
        w.key("attrs");
        w.begin_object();
        w.key("checked");
        w.boolean(rand.next() < 0.5);
        w.end_object();
        w.key("content");
        w.begin_array();
        para();
        w.end_array();
        w.end_object();
      }
      w.end_array();
    } else if (r < 0.75) {
      w.string("code_block");
      w.key("attrs");
      w.begin_object();
      w.key("language");
      if (rand.next() < 0.5) w.string("ts");
      else w.null();
      w.end_object();
      w.key("content");
      w.raw("[{\"type\":\"text\",\"text\":\"const x = 1;\\nfunction f(a) {\\n  return a * 2;\\n}\\n\"}]");
    } else if (r < 0.78) {
      w.string("blockquote");
      w.key("content");
      w.begin_array();
      para();
      w.end_array();
    } else if (r < 0.8) {
      w.string("horizontal_rule");
    } else if (r < 0.83) {
      String src;
      src.appendf("https://example.com/img/%u.png", rand.below(100));
      w.string("image");
      w.key("attrs");
      w.begin_object();
      w.key("src");
      w.string(src.str());
      w.key("alt");
      w.string("a picture");
      w.key("title");
      w.null();
      w.key("width");
      if (rand.next() < 0.5) w.number(320);
      else w.null();
      w.key("align");
      w.string("center");
      w.key("id");
      w.null();
      w.end_object();
    } else if (r < 0.85) {
      w.string("attachment");
      w.key("attrs");
      w.raw("{\"href\":\"https://example.com/report.pdf\",\"name\":\"report.pdf\",\"size\":123456,\"mime\":\"application/pdf\",\"id\":null}");
    } else if (r < 0.9) {
      w.string("callout");
      w.key("attrs");
      w.begin_object();
      w.key("variant");
      w.string(rand.next() < 0.5 ? Str("info") : Str("warning"));
      w.key("icon");
      w.null();
      w.end_object();
      w.key("content");
      w.begin_array();
      para();
      w.end_array();
    } else if (r < 0.94) {
      w.string("toggle");
      w.key("attrs");
      w.begin_object();
      w.key("open");
      w.boolean(rand.next() < 0.5);
      w.end_object();
      w.key("content");
      w.begin_array();
      w.begin_object();
      w.key("type");
      w.string("toggle_summary");
      inline_content(4);
      w.end_object();
      para();
      w.end_array();
    } else {
      u32 rows = 2 + rand.below(4), cols = 2 + rand.below(3);
      w.string("table");
      w.key("content");
      w.begin_array();
      for (u32 row = 0; row < rows; row++) {
        w.begin_object();
        w.key("type");
        w.string("table_row");
        w.key("content");
        w.begin_array();
        for (u32 c = 0; c < cols; c++) {
          w.begin_object();
          w.key("type");
          w.string(row == 0 ? Str("table_header") : Str("table_cell"));
          w.key("content");
          w.begin_array();
          para(2 + rand.below(5));
          w.end_array();
          w.end_object();
        }
        w.end_array();
        w.end_object();
      }
      w.end_array();
    }
    w.end_object();
  }
};

// The JSON text of a fixture document with count top-level blocks.
inline String fixture_json(u32 count) {
  String out;
  FixtureWriter f;
  f.w = json::Writer{&out};
  f.w.begin_object();
  f.w.key("type");
  f.w.string("doc");
  f.w.key("content");
  f.w.begin_array();
  for (u32 i = 0; i < count; i++) f.block();
  f.w.end_array();
  f.w.end_object();
  return out;
}

// A text position in the middle of the document (as tools/bench.ts).
inline i32 middle(const Node* doc) {
  i32 pos = doc->content_size() / 2;
  while (!resolve(doc, pos).parent()->is_textblock()) pos++;
  return pos;
}

// A caret position near pos (inline content, a character boundary).
inline i32 text_pos_near(const Node* doc, i32 pos) {
  for (;; pos = (pos + 7) % doc->content_size()) {
    ResolvedPos r = resolve(doc, pos);
    if (r.parent()->is_textblock() && !r.parent()->type->code && atom_depth(r) < 0 && !inside_char(r)) return pos;
  }
}


// A rows x cols table whose cells hold a short paragraph each ("r.c").
inline NodeRef bench_table(const Schema* s, i32 rows, i32 cols) {
  TableTypes types;
  IW_CHECK(table_types(s, &types));
  const NodeType* para = s->node_type("paragraph");
  Array<NodeRef> row_nodes, cells;
  Array<const Node*> raw;
  for (i32 r = 0; r < rows; r++) {
    cells.clear();
    raw.clear();
    for (i32 c = 0; c < cols; c++) {
      char buf[32];
      i32 len = snprintf(buf, sizeof buf, "%d.%d", r, c);
      NodeRef t = text_node(s, Str(buf, (usize)len));
      NodeRef p = para->create_with(nullptr, t.get());
      cells.push((r == 0 ? types.header_cell : types.cell)->create_with(nullptr, p.get()));
      raw.push(cells.last().get());
    }
    Fragment content = Fragment::from_array(raw.slice());
    row_nodes.push(types.row->create(nullptr, &content));
  }
  raw.clear();
  for (const NodeRef& r : row_nodes) raw.push(r.get());
  Fragment content = Fragment::from_array(raw.slice());
  return types.table->create(nullptr, &content);
}


}  // namespace iw::test_model
