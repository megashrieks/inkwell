#pragma once
// What every playground file uses: the UI library, components, the gallery's routes and
// demos (the component's own examples: the components section shows them under each story) and its frame
// counters (stats_panel.h: the perf HUD reads the same snapshot), and small shared helpers.
#include "ui/app_window.h"
#include "ui/classes.h"
#include "ui/components/components.h"
#include "ui/icons.h"
#include "ui/overlay.h"
#include "ui/router.h"

#include "../gallery/routes.h"
#include "../gallery/stats_panel.h"

#include <stdio.h>
#include <stdlib.h>

namespace playground {

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// Elements of the playground's own tools (the inspector, the event log, the perf HUD, the box
// model overlay) carry this attribute on their root: the inspector neither picks nor lists inside
// them, the event log does not log their events and the damage flashes skip them (they change
// because of the frames they observe).
constexpr Str kToolAttr = "data-playground-tool";

// Whether el is inside a tool panel (or is one).
inline bool in_tool(const Element* el) {
  for (; el; el = el->parent)
    if (find_attr(el, kToolAttr)) return true;
  return false;
}

// App data that components display: a version that changes with it, and the state handles of the
// components showing it (use_signal), which render again when notify() bumps the version. Data
// changed by input, timers or frame hooks reaches the UI this way without a component owning it.
struct Signal {
  static constexpr u32 kMax = 8;
  u32 version = 0;
  StateHandle<u32> subs[kMax];
  u32 count = 0;
  void notify() {
    version++;
    for (u32 i = 0; i < count; i++) subs[i].set(version);
  }
  void add(StateHandle<u32> h) {
    IW_ASSERT(count < kMax);
    if (count < kMax) subs[count++] = h;
  }
  void remove(StateHandle<u32> h) {
    for (u32 i = 0; i < count; i++)
      if (subs[i].index == h.index && subs[i].gen == h.gen) {
        subs[i] = subs[--count];
        return;
      }
  }
};

// Renders the calling component again whenever s notifies. Returns the version it renders.
inline u32 use_signal(Signal* s, Site site = Site()) {
  HookScope scope(site);
  StateHandle<u32> v = use_state(s->version);
  use_effect([s, v] {
    s->add(v);
    v.set(s->version);  // a notify between the render and this effect
    return [s, v] { s->remove(v); };
  });
  return v.get();
}

// The content column of a page.
template<typename... C> Node* page(C&&... content) {
  return div("mx-auto flex w-full max-w-5xl flex-col gap-10 px-6 py-8", forward<C>(content)...);
}

// A page's title and lead paragraph.
inline Node* page_header(Str title, Str lead) {
  return div("flex flex-col gap-2", el(Tag::H1, "text-3xl font-bold tracking-tight", title),
                el(Tag::P, "text-base text-muted-foreground", lead));
}

// A titled block of a page.
template<typename... C> Node* block(Str title, Str description, C&&... content) {
  return el(Tag::Section, "flex flex-col gap-4",
               div("flex flex-col gap-1", el(Tag::H2, "text-lg font-semibold tracking-tight", title),
                      description.len() ? el(Tag::P, "text-sm text-muted-foreground", description) : nullptr),
               forward<C>(content)...);
}

// Code shown as text (a class string, the call that renders a story).
inline Node* code_line(Str text) {
  return el(Tag::Code,
               "block w-full overflow-x-auto rounded-md border bg-muted/50 px-3 py-2 font-mono text-xs whitespace-pre-wrap "
               "break-all text-muted-foreground",
               text);
}

// An example: a box showing what classes do, the classes under it.
constexpr Str kExampleCell = "flex min-w-0 flex-col gap-2";
constexpr Str kExampleStage = "flex h-28 items-center justify-center rounded-lg border border-dashed bg-muted/30 p-4";
constexpr Str kExampleLabel = "truncate font-mono text-xs text-muted-foreground";

// HTML names of the tags (the inspector, the event log).
constexpr const char* kTagLabels[] = {
    "div",   "span",    "#text",  "svg",   "img",    "button",  "input",  "textarea", "label",   "a",          "p",
    "h1",    "h2",      "h3",     "h4",    "h5",     "h6",      "ul",     "ol",       "li",      "nav",        "header",
    "footer", "main",   "section", "aside", "article", "form",  "fieldset", "legend", "table",   "caption",    "thead",
    "tbody", "tfoot",   "tr",     "th",    "td",     "code",    "pre",    "kbd",      "hr",      "strong",     "em",
    "small", "blockquote", "dialog",
};
static_assert(IW_COUNT(kTagLabels) == (usize)Tag::Count, "a name per tag");
inline Str tag_label(Tag t) { return cstr(kTagLabels[(u32)t]); }

// Text written into a fixed buffer (no heap): what does not fit is cut at a UTF-8 boundary.
struct TextBuf {
  char* p;
  usize cap;  // bytes, the terminating 0 included
  usize len = 0;
  TextBuf(char* buf, usize n) : p(buf), cap(n) { p[0] = 0; }
  void put(Str s) {
    usize n = min(s.len(), cap - 1 - len);
    while (n > 0 && n < s.len() && ((u8)s.ptr[n] & 0xC0) == 0x80) n--;
    if (n) memcpy(p + len, s.ptr, n);
    len += n;
    p[len] = 0;
  }
  void put(char c) { put(Str(&c, 1)); }
  // At most max bytes of s, with an ellipsis when cut.
  void put_clipped(Str s, usize max) {
    if (s.len() <= max) return put(s);
    usize n = max;
    while (n > 0 && ((u8)s.ptr[n] & 0xC0) == 0x80) n--;
    put(Str(s.ptr, n));
    put("...");
  }
  Str str() const { return Str(p, len); }
};

// A short description of an element: its tag, then #id, a data-testid, a data-slot or its first
// class ("button[data-slot=button]", "div.flex").
inline Str describe_element(const Element* el, TextBuf& out) {
  out.put(tag_label(el->tag));
  if (const Attr* a = find_attr(el, "id"); a && a->value.len()) {
    out.put('#');
    out.put_clipped(a->value, 24);
  } else if (const Attr* t = find_attr(el, "data-testid")) {
    out.put("[data-testid=");
    out.put_clipped(t->value, 24);
    out.put(']');
  } else if (const Attr* s = find_attr(el, "data-slot")) {
    out.put("[data-slot=");
    out.put_clipped(s->value, 24);
    out.put(']');
  } else if (el->classes.len()) {
    usize end = 0;
    while (end < el->classes.len() && el->classes[end] != ' ') end++;
    out.put('.');
    out.put_clipped(Str(el->classes.ptr, end), 24);
  }
  return out.str();
}

}  // namespace playground
