#pragma once
// Static text selection: the range a user selects in select-text and select-all regions (ui/style.h
// UserSelect) outside text controls, its pointer and keyboard gestures, highlight and copy. The
// model lives with the window state (ui/window.cpp); the runtime glue in ui/static_selection.cpp.
#include "ui/dom.h"

namespace iw::platform { struct Event; }
namespace iw::text { struct TextSpan; }

namespace iw::ui {
struct Runtime;
struct ContentPaint;
struct EventResult;
}

namespace iw::ui::static_selection {

struct Point {
  Element* text = nullptr;
  usize offset = 0;  // UTF-8 byte boundary
};

// An element's index among its siblings (-1: not known yet).
struct Rank {
  const Element* el = nullptr;
  i64 rank = -1;
};

// Tree order of the leaves one paint pass draws against the selection's ends, so a long selection
// costs each painted leaf a step or two instead of a walk over the siblings between them.
struct Order {
  u64 pass = 0;  // the glyph atlas's paint frame (0: none)
  const Element* ends[2] = {};
  Array<Rank> chain[2];  // the ancestors of first.text and last.text, the outermost first
  static constexpr u32 kNear = 8;
  Rank near[kNear];      // siblings ranked this pass: the next painted leaf is a step from one
  u32 next = 0;
};

// The document's selection and the pointer gesture extending it (WindowState holds one).
struct State {
  Point anchor, focus;
  Point first, last;        // anchor and focus in document order
  Element* root = nullptr;  // their region: the outermost select-text or select-all ancestor
  // A primary press arms a drag in its region: moves extend from the pressed unit [from, to),
  // a character (unit 0, or the anchor of a Shift press), a word (1) or a line (2).
  Element* drag = nullptr;
  Element* capture = nullptr;  // the press's capture target: moving it elsewhere ends the drag
  Point from, to;
  u8 unit = 0;
  V2 pos;                   // the drag's last pointer position, window logical px
  u64 scroll_at = 0;        // auto-scroll: the next step while the pointer is past the scroller's edge
  Element* scrolled[2] = {};  // the scrollers auto-scroll moved by axis: they settle on a snap stop
  Array<Rect> rects;        // line rects scratch (kept: a steady drag allocates nothing)
  Order order;
};

State* state(Document* doc);
State* existing(Document* doc);
const State* peek(const Document* doc);
u32* press_seen(Document* doc);

// Invalid input clears the range. Both points must belong to one opt-in region of doc.
bool set(Document* doc, Point anchor, Point focus);
String extract(const Document* doc);
void forget(Document* doc, const Element* destroyed);
// A subtree now shows other content (a recycled list row): a selection or drag in it ends.
void forget_subtree(Document* doc, const Element* sub);
// The opt-in region of a text leaf (null: not selectable), and tree order of two distinct leaves.
Element* root_of(const Document* doc, Point p);
bool before(const Element* a, const Element* b);
bool omitted(const Element* e);
bool block_boundary(const Element* e);  // a block-level box: lines and copied text break at its edges
usize boundary(Point p);

// Runtime glue (ui/static_selection.cpp).
// set() that damages only the lines whose highlight changed.
bool select(Runtime& rt, Point anchor, Point focus);
// Pointer, key and window focus default actions after dispatch. presses: the document's press
// counter before the event (a press handled meanwhile was a newer, nested one).
u32 press_count(const Document* doc);
bool input(Runtime& rt, const platform::Event& e, const EventResult& r, u32 presses);
void frame(Runtime& rt);  // auto-scroll and endpoint order
bool pending(const Runtime& rt);
u64 wake_at(const Runtime& rt);
// The selected bytes [from, to) of a text leaf.
bool range(const Document* doc, const Element* text, u32* from, u32* to);
// For draw_text: paints the highlight of the leaf's selected lines and returns their text color.
bool paint(Runtime& rt, const ContentPaint& cp, text::TextSpan* span);

}  // namespace iw::ui::static_selection

namespace iw::ui::detail {
// Regions without selectable text that a press or Select All reached (logged once in debug builds).
extern u32 g_static_selection_misuses;
}