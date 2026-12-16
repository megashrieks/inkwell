#pragma once
// Test document builder (port of inkwell-ts packages/core/test/builder.ts):
//   Tagged d = doc(p("hel<a>lo"), ul(li(p("x<b>"))));
//   d.tag("a")  // position of the <a> marker
// Nodes are built with create_checked, so invalid content fails loudly.
#include "model_test_util.h"
#include "model/model.h"

#include <ctype.h>

namespace iw::test_model {

using namespace iw::model;

struct Tags {
  struct Entry {
    char name[16];
    i32 pos;
  };
  Entry items[32];
  u32 count = 0;

  void set(Str name, i32 pos) {
    for (u32 i = 0; i < count; i++) {
      if (cstr(items[i].name) == name) {
        items[i].pos = pos;
        return;
      }
    }
    IW_CHECK(count < IW_COUNT(items) && name.len() < sizeof items[0].name);
    memcpy(items[count].name, name.ptr, name.len());
    items[count].name[name.len()] = 0;
    items[count].pos = pos;
    count++;
  }
  // -1 when absent.
  i32 get(Str name) const {
    for (u32 i = 0; i < count; i++)
      if (cstr(items[i].name) == name) return items[i].pos;
    return -1;
  }
};

// A built node with the positions of its markers (relative to the start of its content).
struct Tagged {
  NodeRef node;
  Tags tags;
  const Node* get() const { return node.get(); }
  const Node* operator->() const { return node.get(); }
  i32 tag(const char* name) const {
    i32 p = tags.get(cstr(name));
    if (p < 0) IW_PANIC("no tag <%s>", name);
    return p;
  }
  bool has(const char* name) const { return tags.get(cstr(name)) >= 0; }
};

// Marked children: strong("bo", "ld") flattens into text nodes carrying the mark.
struct Flat {
  Array<NodeRef> nodes;
  Tags tags;
};

struct Collect {
  Array<NodeRef> nodes;
  Tags tags;
  i32 pos = 0;
  const Mark* mark = nullptr;  // added to every collected node

  void push(NodeRef n) {
    if (mark && !mark->type->is_in_set(n->marks)) {
      MarkSetRef set = add_to_set(mark, n->marks);
      n = n->mark(set.get());
    }
    pos += n->node_size();
    nodes.push(move(n));
  }
};

const Schema* test_schema();

// Schemas the tests keep for the whole run. Their caches of derived data (table maps hold the
// tables they map) are cleared around leak checks.
inline Array<const Schema*>& static_schemas() {
  static Array<const Schema*> list;
  return list;
}
inline void clear_schema_caches() {
  for (const Schema* s : static_schemas()) s->clear_cached();
}

// The schema the builders use: test_schema() unless a BuilderSchema scope selects another one.
inline const Schema*& builder_schema_slot() {
  static const Schema* s = nullptr;
  return s;
}
inline const Schema* builder_schema() {
  const Schema* s = builder_schema_slot();
  return s ? s : test_schema();
}
struct BuilderSchema {
  const Schema* prev;
  explicit BuilderSchema(const Schema* s) : prev(builder_schema_slot()) { builder_schema_slot() = s; }
  ~BuilderSchema() { builder_schema_slot() = prev; }
};

inline void collect(Collect& c, Str s) {
  String out;
  for (usize i = 0; i < s.len();) {
    if (s[i] == '<') {
      usize j = i + 1;
      while (j < s.len() && (isalnum((u8)s[j]) || s[j] == '_')) j++;
      if (j < s.len() && s[j] == '>' && j > i + 1) {
        c.tags.set(sub(s, i + 1, j - i - 1), c.pos + (i32)out.len());
        i = j + 1;
        continue;
      }
    }
    out.append(s[i]);
    i++;
  }
  if (out.len()) c.push(text_node(builder_schema(), out.str()));
}
template<usize N> void collect(Collect& c, const char (&s)[N]) { collect(c, Str(s, N - 1)); }
inline void collect(Collect& c, const String& s) { collect(c, s.str()); }
inline void collect(Collect& c, const Tagged& t) {
  i32 base = c.pos + (t.node->is_text() ? 0 : 1);
  for (u32 i = 0; i < t.tags.count; i++) c.tags.set(cstr(t.tags.items[i].name), t.tags.items[i].pos + base);
  c.push(t.node);
}
inline void collect(Collect& c, const NodeRef& n) { c.push(n); }
inline void collect(Collect& c, const Flat& f) {
  for (u32 i = 0; i < f.tags.count; i++) c.tags.set(cstr(f.tags.items[i].name), f.tags.items[i].pos + c.pos);
  for (const NodeRef& n : f.nodes) c.push(n);
}

inline void collect_all(Collect&) {}
template<typename A, typename... R> void collect_all(Collect& c, A&& a, R&&... rest) {
  collect(c, a);
  collect_all(c, forward<R>(rest)...);
}

template<typename... A> Tagged build(const NodeType* type, const Attrs* attrs, A&&... args) {
  Collect c;
  collect_all(c, forward<A>(args)...);
  Array<const Node*> raw;
  for (const NodeRef& n : c.nodes) raw.push(n.get());
  Fragment content = Fragment::from_array(raw.slice());
  Tagged t;
  t.node = type->create_checked(attrs, content);
  if (!t.node) {
    String s;
    content.append_string(s);
    IW_PANIC("invalid content for %.*s: %s", (int)type->name.len(), type->name.ptr, s.c_str());
  }
  t.tags = c.tags;
  return t;
}

template<typename... A> Flat marked(const Mark* mark, A&&... args) {
  Collect c;
  c.mark = mark;
  collect_all(c, forward<A>(args)...);
  Flat f;
  f.nodes = move(c.nodes);
  f.tags = c.tags;
  return f;
}

inline const NodeType* nt(const char* name) {
  const NodeType* t = builder_schema()->node_type(cstr(name));
  IW_CHECK(t);
  return t;
}
inline const MarkType* mt(const char* name) {
  const MarkType* t = builder_schema()->mark_type(cstr(name));
  IW_CHECK(t);
  return t;
}

template<typename... A> Tagged doc(A&&... a) { return build(nt("doc"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged p(A&&... a) { return build(nt("paragraph"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged h1(A&&... a) { return build(nt("heading"), attrs(nt("heading"), "level", 1).get(), forward<A>(a)...); }
template<typename... A> Tagged h2(A&&... a) { return build(nt("heading"), attrs(nt("heading"), "level", 2).get(), forward<A>(a)...); }
template<typename... A> Tagged blockquote(A&&... a) { return build(nt("blockquote"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged pre(A&&... a) { return build(nt("code_block"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged ul(A&&... a) { return build(nt("bullet_list"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged ol(A&&... a) { return build(nt("ordered_list"), nullptr, forward<A>(a)...); }
template<typename... A> Tagged li(A&&... a) { return build(nt("list_item"), nullptr, forward<A>(a)...); }
inline Tagged hr() { return Tagged{nt("horizontal_rule")->create(), {}}; }
inline Tagged br() { return Tagged{nt("hard_break")->create(), {}}; }
inline Tagged img(const char* src = "img.png") {
  return Tagged{nt("image")->create(attrs(nt("image"), "src", Value::string(cstr(src))).get()), {}};
}
inline Tagged mention(const char* id) {
  String text;
  text.appendf("@%s", id);
  NodeRef t = text_node(test_schema(), text.str());
  return Tagged{nt("mention")->create_with(attrs(nt("mention"), "id", Value::string(cstr(id))).get(), t.get()), {}};
}
template<typename... A> Flat em(A&&... a) { return marked(mt("em")->instance, forward<A>(a)...); }
template<typename... A> Flat strong(A&&... a) { return marked(mt("strong")->instance, forward<A>(a)...); }
template<typename... A> Flat code(A&&... a) { return marked(mt("code")->instance, forward<A>(a)...); }
template<typename... A> Flat link(const char* href, A&&... a) {
  MarkRef m = mt("link")->create(attrs(mt("link"), "href", Value::string(cstr(href))).get());
  return marked(m.get(), forward<A>(a)...);
}

// Node equality with a readable failure message.
#define EXPECT_DOC(actual, expected) ::iw::test_model::expect_doc(__FILE__, __LINE__, (actual), (expected))
inline void expect_doc(const char* file, int line, const Node* actual, const Node* expected) {
  if (actual && expected && actual->eq(expected)) return;
  String a = actual ? actual->to_string() : String(Str("null"));
  String e = expected ? expected->to_string() : String(Str("null"));
  ::iw::test::fail(file, line, "documents differ\n    got:  %s\n    want: %s", a.c_str(), e.c_str());
}
inline void expect_doc(const char* file, int line, const NodeRef& actual, const Tagged& expected) {
  expect_doc(file, line, actual.get(), expected.get());
}
inline void expect_doc(const char* file, int line, const Tagged& actual, const Tagged& expected) {
  expect_doc(file, line, actual.get(), expected.get());
}
inline void expect_doc(const char* file, int line, const NodeRef& actual, const NodeRef& expected) {
  expect_doc(file, line, actual.get(), expected.get());
}
inline void expect_doc(const char* file, int line, const Node* actual, const Tagged& expected) {
  expect_doc(file, line, actual, expected.get());
}

// Fails the test when model objects leak (every reference released at the end of its scope).
struct LeakCheck {
  const char* file;
  int line;
  i64 objects;
  LeakCheck(const char* f, int l) : file(f), line(l) {
    test_schema();
    clear_schema_caches();
    objects = mem_stats().live_objects;
  }
  ~LeakCheck() {
    clear_schema_caches();
    i64 now = mem_stats().live_objects;
    if (now != objects) ::iw::test::fail(file, line, "model objects leaked: %lld", (long long)(now - objects));
  }
};
#define MODEL_LEAK_CHECK() ::iw::test_model::LeakCheck iw_leak_check_(__FILE__, __LINE__)

}  // namespace iw::test_model
