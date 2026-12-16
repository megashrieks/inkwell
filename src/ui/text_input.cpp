// Text input: editing, showing and platform plumbing of Input and TextArea elements (see
// text_input.h).
#include "ui/text_input.h"
#include "ui/text_visible_internal.h"
#include "ui/file_input_internal.h"
#include "ui/input_dispatch_internal.h"
#include "platform/ime_result_internal.h"
#include "ui/tree.h"
#if IW_DEBUG
#include "ui/diagnostics_internal.h"
#endif

namespace iw::ui {

namespace detail {

u32 g_ime_misuses = 0;
u64 g_ime_seam_steps = 0;

// A use_ime hook's state, in its use_ref slot (which never moves). Linked on TextInput::ime_seams
// from its mount to its unmount (a layout effect).
struct ImeState {
  ImeState *prev = nullptr, *next = nullptr;
  TextInput* ti = nullptr;   // linked to it (null: not linked)
  Ref<ImeState> self;        // whether the hook outlived user code
  Ref<Element*> el;
  Element* bound = nullptr;  // the element the misuse checks last saw (compared, never read)
  ImeOptions o;              // the latest render's
  Site site;
  String preedit;            // the last update's text: ime.commit() commits it
  bool composing = false;
  bool empty = true;         // the callbacks last saw an empty preedit
  bool duplicate = false;    // reported as a second seam on its ref
  ImeState() = default;
  ImeState(ImeState&&) = default;
  ~ImeState();
};

}  // namespace detail

// The rule for user code. on_selection_change, the changed observer, the DOM events dispatched
// here (Input, Change, a click, Submit), the Scroll events a scroll dispatches and the input
// method's results may release the field, remove its element or destroy the runtime. Every call
// into user code goes through a call-out (tix::call_out and the ones built on it) or holds its own
// FieldWatch; it returns what is left (Kept), and the caller checks that before it touches ti, f or
// the document again, passing anything short of Field up. The entry points (text_input_event,
// text_input_frame, the focus hook, the text_field_* calls) watch the TextInput and return at once
// when it went. Example: a press moves the caret, on_selection_change releases the field,
// set_selection returns NoField and the press ends there: no caret blink, no drag of the freed
// field. (filter_insert and normalize_selection are pure: they change nothing.)

namespace {
namespace tix {

using platform::EventKind;
using platform::Key;
using platform::MouseButton;
using text::Caret;
using text::TextBlock;

// ---------------------------------------------------------------------------------------------
// Call-outs (the rule above): user code under a watch on f (null: on the TextInput alone).

template<typename F> Kept call_out(TextInput* ti, TextField* f, F&& fn) {
  FieldWatch watch(ti, f);
  fn();
  return watch.kept();
}

Kept selection_changed(TextInput* ti, TextField* f) {
  if (!f->on_selection_change) return Kept::Field;
  return call_out(ti, f, [f] { f->on_selection_change(); });
}

Kept notify(TextInput* ti, TextField* f) {
  if (!ti->changed) return Kept::Field;
  Element* el = f->el;
  return call_out(ti, f, [ti, el] { ti->changed(el); });
}

Kept dispatch_at(TextInput* ti, TextField* f, Event& e) {
  Document* doc = ti->doc;
  return call_out(ti, f, [doc, &e] { dispatch(doc, e); });
}

// Scrolls f's element (Scroll handlers run). moved: whether it moved.
Kept scroll_field(TextInput* ti, TextField* f, V2 to, bool* moved = nullptr) {
  Element* el = f->el;
  bool m = false;
  Kept k = call_out(ti, f, [el, to, &m] { m = scroll_to(el, to); });
  if (moved) *moved = m;
  return k;
}

// ---------------------------------------------------------------------------------------------
// Platform conventions

#if IW_OS_MACOS
constexpr bool kMac = true;
constexpr u8 kShortcut = platform::ModSuper;  // Cmd
constexpr u8 kWordMod = platform::ModAlt;     // Option
constexpr f64 kBlinkMs = 500, kBlinkStopMs = 10000;
#elif IW_OS_WINDOWS
constexpr bool kMac = false;
constexpr u8 kShortcut = platform::ModCtrl;
constexpr u8 kWordMod = platform::ModCtrl;
constexpr f64 kBlinkMs = 530, kBlinkStopMs = 5000;  // GetCaretBlinkTime's default; caret timeout
#else
constexpr bool kMac = false;
constexpr u8 kShortcut = platform::ModCtrl;
constexpr u8 kWordMod = platform::ModCtrl;
constexpr f64 kBlinkMs = 600, kBlinkStopMs = 10000;  // GTK's cursor blink time and timeout
#endif
#if IW_OS_LINUX
constexpr bool kPrimarySelection = true;  // X11 PRIMARY: selections copy, the middle button pastes
#else
constexpr bool kPrimarySelection = false;
#endif
#if IW_OS_WINDOWS
constexpr bool kWordTrailingSpaces = true;  // a double click selects the word and the spaces after it
#else
constexpr bool kWordTrailingSpaces = false;
#endif

constexpr u64 kAutoScrollNs = 16'000'000;
constexpr Str kBullet = "\xE2\x80\xA2";  // U+2022, one per cluster of a password
constexpr u32 kBulletBytes = 3;

IW_INLINE bool is_control(const Element* el) { return el && (el->tag == Tag::Input || el->tag == Tag::TextArea); }

IW_INLINE u64 clock(const TextInput* ti) { return ti->now ? ti->now() : time_ns(); }

bool in_disabled(const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p->state & StateDisabled) return true;
  return false;
}

IW_INLINE bool editable(const TextField* f) {
  return !f->read_only && !in_disabled(f->el) && !file_input_detail::matches(f->el);
}
IW_INLINE Str value_of(const TextField* f) { return f->edit.value.str(); }
IW_INLINE Rect grow_rect(Rect r, f32 d) { return {r.x0 - d, r.y0 - d, r.x1 + d, r.y1 + d}; }

InputType input_type(const Element* el) {
  const Attr* a = el->tag == Tag::Input ? find_attr(el, "type") : nullptr;
  if (!a) return InputType::Text;
  Str t = a->value;
  if (t == Str("password")) return InputType::Password;
  if (t == Str("email")) return InputType::Email;
  if (t == Str("number")) return InputType::Number;
  if (t == Str("search")) return InputType::Search;
  if (t == Str("tel")) return InputType::Tel;
  if (t == Str("url")) return InputType::Url;
  return InputType::Text;
}

// A non-negative integer attribute (maxlength), else fallback.
u32 attr_u32(const Element* el, Str name, u32 fallback) {
  const Attr* a = find_attr(el, name);
  if (!a || !a->value.len()) return fallback;
  u64 v = 0;
  for (char c : a->value) {
    if (c < '0' || c > '9') return fallback;
    v = v * 10 + (u64)(c - '0');
    if (v > 0xFFFFFFFFull) return fallback;
  }
  return (u32)v;
}

f64 attr_f64(const Element* el, Str name, f64 fallback) {
  const Attr* a = find_attr(el, name);
  if (!a || !a->value.len() || a->value.len() > 63) return fallback;
  char buf[64];
  memcpy(buf, a->value.ptr, a->value.len());
  buf[a->value.len()] = 0;
  char* end = nullptr;
  f64 v = strtod(buf, &end);
  return end && *end == 0 ? v : fallback;
}

Str placeholder_of(const Element* el) {
  const Attr* a = find_attr(el, "placeholder");
  return a ? a->value : file_input_detail::matches(el) ? Str("Choose file") : Str();
}

// Content box width of an element (logical px) from its layout rect, as layout measured it (inside
// the scrollbar gutters a text area reserves).
f32 content_width(const Element* el) {
  const LayoutStyle& l = el->style->layout;
  f32 ref = el->parent ? el->parent->rect.w() : el->rect.w();
  f32 in[4];
  scrollport_insets(el, l, in);
  f32 w = el->rect.w() - in[SideLeft] - in[SideRight] - resolve(l.padding[SideLeft], ref) -
          resolve(l.padding[SideRight], ref);
  return max(0.0f, w);
}

bool same_params(const text::TextParams& a, const text::TextParams& b) {
  return a.family == b.family && a.weight == b.weight && a.italic == b.italic && a.tabular_nums == b.tabular_nums &&
         a.size == b.size && a.line_height == b.line_height && a.letter_spacing == b.letter_spacing &&
         a.align == b.align && a.transform == b.transform && a.white_space == b.white_space &&
         a.word_break == b.word_break && a.overflow_wrap == b.overflow_wrap && a.overflow == b.overflow &&
         a.line_clamp == b.line_clamp && a.scale == b.scale && a.direction == b.direction &&
         a.box_trim == b.box_trim && a.box_edge == b.box_edge;
}

// ---------------------------------------------------------------------------------------------
// What a field shows

FieldShows wanted_shows(const TextField* f) {
  if (f->ime.active && f->type != InputType::Password) return FieldShows::Preedit;
  if (!f->edit.value.len() && placeholder_of(f->el).len()) return FieldShows::Placeholder;
  if (f->type == InputType::Password) return FieldShows::Masked;
  return FieldShows::Value;
}

text::TextParams field_params(const TextInput* ti, const TextField* f) {
  text::TextParams p = text::text_params(*f->el->style, ti->doc->scale);
  // Inputs show one line, text areas wrap and keep their line breaks; neither truncates nor trims
  // its line boxes (the field's padding and height place the text).
  p.white_space = f->multiline ? WhiteSpace::PreWrap : WhiteSpace::Pre;
  p.overflow = TextOverflow::Clip;
  p.line_clamp = 0;
  p.box_trim = TextBoxTrim::None;
  return p;
}

// Builds what the block shows from scratch (a mode or style change, a new value from outside).
void field_build(TextInput* ti, TextField* f) {
  if (!f->el->style) return;  // styled later: built on first use after the cascade
  FieldShows s = wanted_shows(f);
  Str v = value_of(f);
  Str shown = v;
  f->display.clear();
  f->mask.clear();
  switch (s) {
    case FieldShows::Placeholder: shown = placeholder_of(f->el); break;
    case FieldShows::Masked:
      f->mask.push(0);
      for (u32 i = 0; i < v.len();) {
        i = text::cluster_next(v, i);
        f->mask.push(i);
        f->display.append(kBullet);
      }
      shown = f->display.str();
      break;
    case FieldShows::Preedit: {
      u32 len = (u32)v.len();
      u32 orig_at = min(f->ime.at, len);
      u32 at = text::cluster_snap(v, orig_at, -1);
      u32 after =
          f->ime.replaced == 0 ? at : text::cluster_snap(v, f->ime.replaced > len - orig_at ? len : orig_at + f->ime.replaced, 1);
      f->ime.at = at;
      f->ime.replaced = after - at;
      f->display.append(sub(v, 0, at));
      f->display.append(f->ime.text.str());
      f->display.append(sub(v, after));
      shown = f->display.str();
      break;
    }
    case FieldShows::Value: break;
  }
  f->shows = s;
  text::text_block_set(&f->block, shown, field_params(ti, f));
  f->built = true;
}

// Value offset to an offset of what the block shows, and back.
u32 to_display(const TextField* f, u32 v) {
  switch (f->shows) {
    case FieldShows::Placeholder: return 0;
    case FieldShows::Masked: {
      u32 lo = 0, hi = f->mask.len;  // first boundary at or after v
      while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (f->mask[mid] < v) lo = mid + 1;
        else hi = mid;
      }
      return min(lo, f->mask.len ? f->mask.len - 1 : 0) * kBulletBytes;
    }
    case FieldShows::Preedit: {
      u32 at = f->ime.at, n = (u32)f->ime.text.len();
      if (v <= at) return v;
      u32 tail = v - at;
      return at + n + (tail > f->ime.replaced ? tail - f->ime.replaced : 0);
    }
    case FieldShows::Value: return v;
  }
  return v;
}

u32 to_value(const TextField* f, u32 d) {
  switch (f->shows) {
    case FieldShows::Placeholder: return 0;
    case FieldShows::Masked: return f->mask.len ? f->mask[min(d / kBulletBytes, f->mask.len - 1)] : 0;
    case FieldShows::Preedit: {
      u32 at = f->ime.at, n = (u32)f->ime.text.len();
      return d <= at ? d : d < at + n ? at : d - n + f->ime.replaced;
    }
    case FieldShows::Value: return d;
  }
  return d;
}

// The caret's position in what the block shows: the input method's caret while composing.
Caret display_caret(const TextField* f) {
  if (f->ime.active) return {f->ime.at + f->ime.caret, false};
  Caret c = f->edit.sel.focus;
  return {to_display(f, c.index), c.upstream && f->shows != FieldShows::Placeholder};
}

// ---------------------------------------------------------------------------------------------
// Field state and geometry

// t is the value from before the field's last edit (its removed bytes back in place of its inserted
// ones): what a render rejecting that edit puts back.
bool undoes_last_edit(const TextField* f, Str t) {
  Str v = value_of(f), removed = f->last_removed.str();
  TextChange c = f->last_edit;
  if (c.from > v.len() || c.inserted > v.len() - c.from || t.len() != v.len() - c.inserted + removed.len()) return false;
  return sub(t, 0, c.from) == sub(v, 0, c.from) && sub(t, c.from, removed.len()) == removed &&
         sub(t, c.from + (u32)removed.len()) == sub(v, c.from + c.inserted);
}

// The tree replaced the element's text. When it is the value from before the field's last edit (in
// the frame after it), a render rejected that edit (the owner of a controlled input kept its state):
// the edit rolls back, history and selection included. Anything else is a value from the app (an
// edit it transformed, a box it cleared, a new value): the history is cleared and the selection
// maps through the change (after the changed part it stays after it, inside it goes to its end).
// The block takes the difference only.
void field_resync(TextInput* ti, TextField* f) {
  f->stale = false;
  Str t = f->el->text, v = value_of(f);
  if (t == v) return;
  TextSelection old_selection = f->edit.sel;
  u32 pre = 0, suf = 0;
  u32 n = (u32)min(t.len(), v.len());
  while (pre < n && t[pre] == v[pre]) pre++;
  while (suf < n - pre && t[t.len() - 1 - suf] == v[v.len() - 1 - suf]) suf++;
  u32 from = pre, to = (u32)v.len() - suf, inserted = (u32)t.len() - suf - pre;
  if (f->ime.active) f->ime.active = false;  // the value moved under the composition: drop it
  if (f->marked && undoes_last_edit(f, t)) {
    edit_rollback(&f->edit, f->mark, t);
  } else {
    auto map = [&](Caret c) -> Caret {
      if (c.index <= from) return c;
      if (c.index >= to) return {c.index - to + from + inserted, c.upstream};
      return {from + inserted, false};
    };
    TextSelection s = {map(f->edit.sel.anchor), map(f->edit.sel.focus)};
    edit_reset(&f->edit, t);
    edit_select(&f->edit, s);
  }
  f->marked = false;
  if (ti->marked == f->el) ti->marked = nullptr;
  if (f->built && f->shows == FieldShows::Value && wanted_shows(f) == FieldShows::Value)
    text::text_block_replace(&f->block, from, to, value_of(f), inserted);
  else
    f->built = false;
  f->reveal = true;
  ti->pending = true;
  if (f->normalize_selection) edit_select(&f->edit, f->normalize_selection(f->edit, nullptr));
  if (!(old_selection == f->edit.sel)) selection_changed(ti, f);  // last: nothing of f is read after it
}

// Brings the field up to date with its element: attributes, the tree's text, the style.
void field_sync(TextInput* ti, TextField* f) {
  Element* el = f->el;
  InputType type = input_type(el);
  if (type != f->type) {
    f->type = type;
    f->built = false;
    if (type == InputType::Password) {
      f->ime.active = false;
      f->ime.text.clear();
      f->ime.clauses.clear();
    }
  }
  f->read_only = (el->state & StateReadOnly) != 0;
  f->maxlength = attr_u32(el, "maxlength", 0xFFFFFFFF);
  f->grows = el->style && el->style->field_sizing_content;
  if (f->stale) field_resync(ti, f);
  if (!el->style) return;
  if (f->built && wanted_shows(f) != f->shows) f->built = false;
  if (f->built && !same_params(f->block.params, field_params(ti, f))) f->built = false;
  if (f->built && f->shows == FieldShows::Placeholder) {
    // The placeholder attribute may have changed (a single paragraph unless it has line feeds).
    Str ph = placeholder_of(el);
    if (f->block.size != ph.len() || (f->block.paras.len == 1 && f->block.paras[0].layout->text.str() != ph)) f->built = false;
  }
  if (!f->built) field_build(ti, f);
  if (el->rect.w() > 0) text::text_block_width(&f->block, content_width(el));
}

TextField* field_of(TextInput* ti, Element* el) {
  if (!is_control(el)) return nullptr;
  TextField* f = el->text_field();
  if (!f) {
    f = heap_new<TextField>();
    f->el = el;
    f->multiline = el->tag == Tag::TextArea;
    f->edit.max_records = ti->options.undo_records;
    text::text_block_init(&f->block, ti->fonts);
    el->set_text_field(f);
    edit_reset(&f->edit, el->text);
    u32 end = (u32)el->text.len();
    f->edit.sel = text_caret(end);  // a new control's caret sits at the end of its value
    f->stale = false;
  }
  field_sync(ti, f);
  return f;
}

// Window geometry of a field (logical px): its boxes and where its block's origin is.
struct FieldBox {
  Rect padding;  // padding box
  Rect content;  // content box
  Rect view;     // where text shows: inputs' content box across their padding box, text areas' padding box
  V2 origin;     // the block's top-left
};

V2 text_origin(const TextField* f, Rect content) {
  if (f->multiline) return {content.x0 - f->el->scroll().x, content.y0 - f->el->scroll().y};
  // One line, centered in the content box like browsers do.
  return {content.x0 - f->scroll_x, content.y0 + max(0.0f, (content.h() - f->block.height) * 0.5f)};
}

bool field_box(TextInput* ti, TextField* f, FieldBox* out) {
  Element* el = f->el;
  if (!el->style || !f->built) return false;
  ElementBox eb = element_box(el, ti->doc);
  const LayoutStyle& l = el->style->layout;
  f32 ref = el->parent ? el->parent->rect.w() : el->rect.w();
  out->padding = eb.padding;
  out->content = {out->padding.x0 + resolve(l.padding[SideLeft], ref), out->padding.y0 + resolve(l.padding[SideTop], ref),
                  out->padding.x1 - resolve(l.padding[SideRight], ref), out->padding.y1 - resolve(l.padding[SideBottom], ref)};
  out->view = f->multiline ? out->padding : Rect{out->content.x0, out->padding.y0, out->content.x1, out->padding.y1};
  out->origin = text_origin(f, out->content);
  return true;
}

// The line box around a caret rect (block px): selections and damage cover whole lines.
Rect line_box(const TextField* f, Rect caret) {
  const TextBlock& b = f->block;
  f32 hl = b.paras.len ? b.paras[0].layout->half_leading : 0;
  f32 top = caret.y0 - hl;
  return {caret.x0, top, caret.x1, top + b.line_height};
}

f32 caret_width(const TextInput* ti) { return ti->options.caret_width > 0 ? ti->options.caret_width : 1; }

// A wrapped line may fit while the caret stroke after its last glyph does not.
// Use the line fitter's tolerance, but don't pull an offscreen insertion point into view.
Rect display_caret_at(TextInput* ti, TextField* f, V2 origin, Rect view) {
  Rect c = translate(text::text_block_caret(&f->block, display_caret(f)), origin);
  if (f->multiline && c.x0 >= view.x0 - text::detail::kFitEpsilon && c.x0 <= view.x1 + text::detail::kFitEpsilon)
    c.x1 = c.x0 = clamp(c.x0, view.x0, max(view.x0, view.x1 - caret_width(ti)));
  return c;
}

// The caret in window logical px (zero width): empty without a layout.
Rect caret_window(TextInput* ti, TextField* f) {
  FieldBox fb;
  if (!field_box(ti, f, &fb)) return {};
  return display_caret_at(ti, f, fb.origin, fb.view);
}

// The value offset nearest to a window point.
Caret hit_value(TextInput* ti, TextField* f, V2 p) {
  FieldBox fb;
  if (!field_box(ti, f, &fb) || f->shows == FieldShows::Placeholder) return {};
  V2 local = p - fb.origin;
  if (!f->multiline) local.y = f->block.line_height * 0.5f;  // one line: only x counts
  Caret c = text::text_block_hit(&f->block, local);
  return {to_value(f, c.index), c.upstream && f->shows == FieldShows::Value};
}

// ---------------------------------------------------------------------------------------------
// Damage

void queue_damage(TextInput* ti, Rect r) {
  if (r.empty()) return;
  paint_damage(ti->doc, r);
  ti->pending = true;
}

// Rows [y0, y1) of the block (block px) as damage, clipped to the view: inputs damage their whole
// view (small, and an edit shifts everything after it).
void damage_rows(TextInput* ti, TextField* f, f32 y0, f32 y1) {
  FieldBox fb;
  if (!field_box(ti, f, &fb)) return;
  if (!f->multiline) {
    queue_damage(ti, grow_rect(fb.padding, 1));
    return;
  }
  Rect r = intersect({fb.padding.x0, fb.origin.y + y0, fb.padding.x1, fb.origin.y + y1}, fb.padding);
  queue_damage(ti, grow_rect(r, 1));
}

void damage_field(TextInput* ti, TextField* f) { damage_rows(ti, f, -1e30f, 1e30f); }

// The caret where it was drawn and where it is now.
void publish_ime_rect(TextInput* ti, Rect c) {
  c.x1 = c.x0 + caret_width(ti);
  if (c == ti->ime_rect) return;
  ti->ime_rect = c;
  ti->host.ime_rect(c);
}

void damage_caret(TextInput* ti, TextField* f) {
  if (!f->caret_shown.empty()) queue_damage(ti, grow_rect(f->caret_shown, 2));
  Rect c = caret_window(ti, f);
  if (ti->ime_on && ti->host.ime_rect && f->el == ti->doc->focus) publish_ime_rect(ti, c);
  if (c.y1 > c.y0) queue_damage(ti, Rect{c.x0 - 2, c.y0 - 2, c.x0 + caret_width(ti) + 2, c.y1 + 2});
}

// The rows a selection covers (block px), for damage.
void damage_selection(TextInput* ti, TextField* f, TextSelection s) {
  if (s.collapsed() || f->shows == FieldShows::Placeholder) return;
  if (!f->multiline) {
    damage_field(ti, f);
    return;
  }
  Rect a = line_box(f, text::text_block_caret(&f->block, {to_display(f, s.start()), false}));
  Rect b = line_box(f, text::text_block_caret(&f->block, {to_display(f, s.end()), false}));
  damage_rows(ti, f, a.y0, b.y1);
}

// ---------------------------------------------------------------------------------------------
// Caret blinking

f32 opacity_at(const TextInput* ti, u64 t) {
  if (ti->options.caret_opacity) return ti->options.caret_opacity(t);
  return caret_opacity_default(ti->options, t);
}

u64 next_at(const TextInput* ti, u64 t) {
  if (ti->options.caret_next) return ti->options.caret_next(t);
  return caret_next_default(ti->options, t);
}

// The caret moved or the text changed: it shows at once and blinks from now; the platform hears
// about its rect at the next frame; it scrolls into view.
void caret_moved(TextInput* ti, TextField* f) {
  damage_caret(ti, f);
  f->reveal = true;
  ti->pending = true;
  if (f->el != ti->focus) return;
  u64 now = clock(ti);
  f->blink_from = now;
  u64 n = next_at(ti, 0);
  ti->blink_at = n ? now + n : 0;
}

bool caret_shows(const TextInput* ti, const TextField* f, u64 now) {
  if (f->el != ti->focus || !ti->window_active) return false;
  if (!f->ime.active && !f->edit.sel.collapsed()) return false;
  if (f->ime.active && f->ime.clauses.len > 1) return false;  // the target clause marks the conversion
  return opacity_at(ti, now >= f->blink_from ? now - f->blink_from : 0) > 0;
}

// ---------------------------------------------------------------------------------------------
// Edits

void write_value(TextInput* ti, TextField* f, u16 dirty) {
  bool w = ti->writing;
  ti->writing = true;
  ti->ui->set_element_text(f->el, value_of(f), dirty);
  ti->writing = w;
}

Kept dispatch_input(TextInput* ti, TextField* f) {
  Event e;
  e.type = EventType::Input;
  e.target = f->el;
  e.text = value_of(f);
  Kept k = dispatch_at(ti, f, e);
  if (k != Kept::Field) return k;
  return notify(ti, f);
}

// The value changed by c (an edit, undo, redo): what the block shows, the element's text (layout
// only when the text's size matters to it), damage, the caret, Input.
Kept value_changed(TextInput* ti, TextField* f, TextChange c) {
  if (f->normalize_selection && !f->ime.active) {
    edit_select(&f->edit, f->normalize_selection(f->edit, nullptr));
    Kept k = selection_changed(ti, f);
    if (k != Kept::Field) return k;
  }
  f32 old_h = f->block.height;
  if (f->built && f->shows == FieldShows::Value && wanted_shows(f) == FieldShows::Value) {
    text::BlockChange bc = text::text_block_replace(&f->block, c.from, c.from + c.removed, value_of(f), c.inserted);
    damage_rows(ti, f, bc.y0, bc.y1);
  } else {
    field_build(ti, f);
    damage_field(ti, f);
  }
  u16 dirty = 0;
  if (f->grows || (f->multiline && f->block.height != old_h)) dirty |= DirtyLayout;
  write_value(ti, f, dirty);
  f->goal_x = -1;
  caret_moved(ti, f);
  return dispatch_input(ti, f);
}

// Marks the state before a user edit replacing [from, to) with `inserted` bytes: a render that puts
// the value from before it back rejected it, and it rolls back to the mark (field_resync). Every
// edit marks again, so the mark is always the last edit's; one field is marked at a time, until the
// frame after the edit.
void begin_edit(TextInput* ti, TextField* f, u32 from, u32 to, u32 inserted) {
  if (ti->marked && ti->marked != f->el && ti->marked->text_field()) ti->marked->text_field()->marked = false;
  f->mark = edit_mark(&f->edit);
  f->last_edit = {from, to - from, inserted};
  f->last_removed.clear();
  f->last_removed.append(sub(value_of(f), from, to - from));
  f->marked = true;
  ti->marked = f->el;
}

// Replaces [from, to) of the value with text (filtered already) as the user's edit. True when the
// value changed (the callbacks may have taken f then: a caller that goes on holds a watch).
bool user_replace(TextInput* ti, TextField* f, u32 from, u32 to, Str text, EditKind kind) {
  if (from == to && !text.len()) return false;
  begin_edit(ti, f, from, to, (u32)text.len());
  TextChange c = edit_replace(&f->edit, from, to, text, kind, text_caret(from + (u32)text.len()));
  value_changed(ti, f, c);
  return true;
}

IW_INLINE bool number_char(u32 cp) {
  return (cp >= '0' && cp <= '9') || cp == '+' || cp == '-' || cp == '.' || cp == ',' || cp == 'e' || cp == 'E';
}

// Inserted text as the field takes it, in a: line breaks dropped (inputs) or normalized to LF
// (text areas), control characters dropped, bytes that are not UTF-8 replaced by U+FFFD (what they
// show as), number inputs' characters only, cut at a cluster boundary to fit maxlength (UTF-16
// code units) with [from, to) replaced.
Str filter_text(const TextField* f, Str in, u32 from, u32 to, Arena& a) {
  char* out = arena_array<char>(a, in.len() * 3 + 1);
  u32 n = 0;
  for (usize i = 0; i < in.len();) {
    u32 cp;
    u32 k = utf8_decode(in.ptr + i, in.len() - i, &cp);
    usize start = i;
    i += k;
    if (cp == '\r') {
      if (i < in.len() && in[i] == '\n') continue;  // CR LF: the LF follows
      cp = '\n';
    }
    if (cp == '\n') {
      if (f->multiline) out[n++] = '\n';
      continue;
    }
    if ((cp < 0x20 && cp != '\t') || cp == 0x7F) continue;
    if (f->type == InputType::Number && !number_char(cp)) continue;
    if (cp == 0xFFFD && k == 1) {
      memcpy(out + n, "\xEF\xBF\xBD", 3);
      n += 3;
      continue;
    }
    memcpy(out + n, in.ptr + start, k);
    n += k;
  }
  Str t(out, n);
  if (f->maxlength != 0xFFFFFFFF) {
    Str v = value_of(f);
    u32 kept = utf16_length(v) - utf16_length(sub(v, from, to - from));
    u32 room = f->maxlength > kept ? f->maxlength - kept : 0;
    u32 used = 0, cut = 0;
    while (cut < t.len()) {
      u32 next = text::cluster_next(t, cut);
      u32 units = utf16_length(sub(t, cut, next - cut));
      if (used + units > room) break;
      used += units;
      cut = next;
    }
    t = {t.ptr, cut};
  }
  return t;
}

bool owns_result(TextInput* ti, TextField* f, input_detail::Origin origin) {
  return !origin.generation || (input_detail::current(ti->doc, origin) && origin.owner->text_field() == f);
}

// Replaces the selection with text as typed or pasted.
bool insert_text(TextInput* ti, TextField* f, Str text, EditKind kind, input_detail::Origin origin = {}) {
  if (!owns_result(ti, f, origin) || !editable(f)) return false;
  ArenaScope scope(scratch());
  u32 from = f->edit.sel.start(), to = f->edit.sel.end();
  Str t = filter_text(f, text, from, to, scratch());
  if (f->filter_insert) {
    t = f->filter_insert(f->edit, t, scratch());
    if (!t.len()) return false;
  }
  if (!t.len() && from == to) return false;
  if (!owns_result(ti, f, origin)) return false;  // a filter may change the owner or its type
  return user_replace(ti, f, from, to, t, kind);
}

bool delete_range(TextInput* ti, TextField* f, u32 from, u32 to, EditKind kind) {
  if (!editable(f) || from >= to) return false;
  return user_replace(ti, f, from, to, Str(), kind);
}

bool delete_selection(TextInput* ti, TextField* f, EditKind kind) {
  return delete_range(ti, f, f->edit.sel.start(), f->edit.sel.end(), kind);
}

// ---------------------------------------------------------------------------------------------
// Selection and movement

// What is left after the callbacks: see Kept.
Kept set_selection(TextInput* ti, TextField* f, TextSelection s, bool keep_goal = false) {
  TextSelection old = f->edit.sel;
  edit_select(&f->edit, s);
  if (f->normalize_selection && !f->ime.active)
    edit_select(&f->edit, f->normalize_selection(f->edit, &old));
  if (!keep_goal) f->goal_x = -1;
  if (old == f->edit.sel) return Kept::Field;
  Kept k = selection_changed(ti, f);
  if (k != Kept::Field) return k;
  damage_selection(ti, f, old);
  damage_selection(ti, f, f->edit.sel);
  caret_moved(ti, f);
  return notify(ti, f);
}

Kept move_to(TextInput* ti, TextField* f, Caret c, bool extend, bool keep_goal = false) {
  return set_selection(ti, f, extend ? TextSelection{f->edit.sel.anchor, c} : TextSelection{c, c}, keep_goal);
}

IW_INLINE bool masked(const TextField* f) { return f->type == InputType::Password; }

u32 word_before(const TextField* f, u32 i) { return masked(f) ? 0 : text::word_prev(value_of(f), i); }
u32 word_after(const TextField* f, u32 i) { return masked(f) ? (u32)f->edit.value.len() : text::word_next(value_of(f), i); }

Caret line_start(TextField* f) {
  Caret c = text::text_block_line_start(&f->block, display_caret(f));
  return {to_value(f, c.index), false};
}

Caret line_end(TextField* f) {
  Caret c = text::text_block_line_end(&f->block, display_caret(f));
  return {to_value(f, c.index), c.upstream && f->shows == FieldShows::Value};
}

// True when the paragraph of the focus runs right to left. Password bullets are neutral, so they take
// the field direction and word and line moves follow it like any right to left field.
bool field_rtl(TextField* f) {
  if (!f->built) return false;
  return text::text_block_rtl(&f->block, display_caret(f).index);
}

// The horizontal scroll range of an input whose content box is w wide: [0, room] for left to right
// text, [-room, 0] for right to left text (it overflows on the left).
void scroll_range(TextInput* ti, TextField* f, f32 w, f32* lo, f32* hi) {
  f32 room = max(0.0f, text::text_block_max_content(&f->block) + caret_width(ti) - w);
  bool rtl = text::text_block_rtl(&f->block, 0);
  *lo = rtl ? -room : 0;
  *hi = rtl ? 0 : room;
}

u32 paragraph_start(const TextField* f, u32 i) {
  Str v = value_of(f);
  while (i > 0 && v[i - 1] != '\n') i--;
  return i;
}

u32 paragraph_end(const TextField* f, u32 i) {
  Str v = value_of(f);
  while (i < v.len() && v[i] != '\n') i++;
  return i;
}

// The caret dy px above (negative) or below the focus, at the goal column.
Caret vertical(TextField* f, f32 dy) {
  Caret d = display_caret(f);
  if (f->goal_x < 0) f->goal_x = text::text_block_caret(&f->block, d).x0;
  Caret c = text::text_block_vertical(&f->block, d, f->goal_x, dy);
  return {to_value(f, c.index), c.upstream && f->shows == FieldShows::Value};
}

Kept select_all(TextInput* ti, TextField* f) {
  return set_selection(ti, f, text_range(0, (u32)f->edit.value.len()));
}

// The group a double click selects: a word (on Windows with the spaces after it), a punctuation run
// or a space run; the whole value of a password.
void word_at(const TextField* f, u32 i, u32* from, u32* to) {
  Str v = value_of(f);
  if (masked(f)) {
    *from = 0;
    *to = (u32)v.len();
    return;
  }
  text::word_range(v, i, from, to);
  if (kWordTrailingSpaces && *to > *from && text::word_class((u8)v[*from]) != text::WordClass::Space) {
    u32 e = *to;
    while (e < v.len() && (v[e] == ' ' || v[e] == '\t')) e++;
    *to = e;
  }
}

void paragraph_at(const TextField* f, u32 i, u32* from, u32* to) {
  if (!f->multiline) {
    *from = 0;
    *to = (u32)f->edit.value.len();
    return;
  }
  *from = paragraph_start(f, i);
  *to = paragraph_end(f, i);
}

// ---------------------------------------------------------------------------------------------
// Clipboard

bool copy_selection(TextInput* ti, TextField* f, platform::Selection which = platform::Selection::Clipboard) {
  if (masked(f) || f->edit.sel.collapsed() || !ti->host.clipboard_write) return false;
  return ti->host.clipboard_write(edit_selected(&f->edit), which);
}

bool paste(TextInput* ti, TextField* f, platform::Selection which = platform::Selection::Clipboard) {
  if (!editable(f) || !ti->host.clipboard_read) return false;
  ArenaScope scope(scratch());
  Str t;
  if (!ti->host.clipboard_read(scratch(), &t, which) || !t.len()) return false;
  return insert_text(ti, f, t, EditKind::Paste);
}

// ---------------------------------------------------------------------------------------------
// Input methods

void ime_enable(TextInput* ti, bool on) {
  if (ti->ime_on == on) return;
  ti->ime_on = on;
  if (ti->host.ime_enabled) ti->host.ime_enabled(on);
}

// Do not edit a dying field. The service may respond to cancellation synchronously, while
// the tree is still removing the element and focus is being fixed up. Its results may run user
// code: Nothing when the TextInput went.
Kept cancel_native_preedit(TextInput* ti) {
  if (!ti->host.ime_finish) return Kept::Field;
  bool busy = ti->busy;
  FieldWatch alive(ti, nullptr);
  ti->busy = true;
  ti->host.ime_finish(false);
  if (!alive.ti) return Kept::Nothing;
  ti->busy = busy;
  if (!busy) input_detail::drain_results(ti);
  return alive.ti ? Kept::Field : Kept::Nothing;
}

// Removes the preedit from what the block shows (the composition ended: committed text follows as
// typed text, or nothing when it was cancelled). tell: the changed observer hears of it.
Kept ime_end(TextInput* ti, TextField* f, bool tell = true) {
  if (!f->ime.active) return Kept::Field;
  u32 at = f->ime.at, n = (u32)f->ime.text.len();
  f->type = input_type(f->el);  // the type can change before the next layout or edit event
  f->ime.active = false;
  f->ime.text.clear();
  f->ime.clauses.clear();
  if (f->built && f->shows == FieldShows::Preedit && wanted_shows(f) == FieldShows::Value) {
    f->shows = FieldShows::Value;
    f->display.clear();
    text::BlockChange bc = text::text_block_replace(&f->block, at, at + n, value_of(f), f->ime.replaced);
    damage_rows(ti, f, bc.y0, bc.y1);
  } else {
    field_build(ti, f);
    damage_field(ti, f);
  }
  caret_moved(ti, f);
  return tell ? notify(ti, f) : Kept::Field;
}

// The composition becomes typed text now (a press, the focus leaving): the input method drops its
// own. False when the field (or the runtime) went.
bool ime_commit(TextInput* ti, TextField* f) {
  if (!f->ime.active) return true;
  FieldWatch live(ti, f);
  ArenaScope scope(scratch());
  Str t = f->ime.text.str();
  char* copy = arena_array<char>(scratch(), t.len() + 1);
  if (t.len()) memcpy(copy, t.ptr, t.len());
  ime_end(ti, f, false);
  if (cancel_native_preedit(ti) == Kept::Nothing || !live.field) return false;
  // A successful insert notifies after updating the value. The observer may remove the field.
  if (!(t.len() && insert_text(ti, live.field, Str(copy, t.len()), EditKind::Composition)) && live.field)
    notify(ti, live.field);
  return live.field != nullptr;
}

bool composition(TextInput* ti, TextField* f, const platform::Event& e) {
  if (e.kind != EventKind::CompositionEnd &&
      (f->el != ti->ime_owner || f->el != ti->doc->focus || masked(f) || !editable(f))) return false;
  switch (e.kind) {
    case EventKind::CompositionStart: {
      if (f->ime.active) return false;
      f->ime.active = true;
      f->ime.at = f->edit.sel.start();
      f->ime.replaced = f->edit.sel.end() - f->ime.at;
      f->ime.text.clear();
      f->ime.caret = 0;
      f->ime.clauses.clear();
      if (!f->ime.replaced && f->built && f->shows == FieldShows::Value) {
        f->shows = FieldShows::Preedit;  // the empty preedit: what shows does not change yet
        f->display.clear();
        f->display.append(value_of(f));
      } else {
        field_build(ti, f);
        damage_field(ti, f);
      }
      caret_moved(ti, f);
      return true;
    }
    case EventKind::CompositionUpdate: {
      if (!f->ime.active) return false;
      u32 at = f->ime.at, old = (u32)f->ime.text.len();
      composition_update(&f->ime, e);
      if (f->built && f->shows == FieldShows::Preedit) {
        string_splice(&f->display, at, at + old, f->ime.text.str());
        text::BlockChange bc =
            text::text_block_replace(&f->block, at, at + old, f->display.str(), (u32)f->ime.text.len());
        damage_rows(ti, f, bc.y0, bc.y1);
      } else {
        field_build(ti, f);
        damage_field(ti, f);
      }
      caret_moved(ti, f);
      notify(ti, f);
      return true;
    }
    case EventKind::CompositionEnd:
      if (!f->ime.active) return false;
      ime_end(ti, f);
      return true;
    default: return false;
  }
}

// ---------------------------------------------------------------------------------------------
// Input methods of custom elements (use_ime)
//
// A seam owns the input method while its element does (ime_owner; ti->ime_seam). Its callbacks
// are user code under the rule at the top: each goes through seam_call, which says whether the seam
// stayed (Field), went (NoField: unmounted) or the TextInput went (Nothing).

using detail::ImeState;

IW_INLINE Element* seam_element(const ImeState* s) {
  Element** p = s->el.ptr();
  return p ? *p : nullptr;
}

IW_INLINE bool inside(const Element* ancestor, const Element* el) {
  for (; el; el = el->parent)
    if (el == ancestor) return true;
  return false;
}

template<typename F> Kept seam_call(TextInput* ti, Ref<ImeState> self, F&& fn) {
  FieldWatch watch(ti, nullptr);
  fn();
  if (!watch.ti) return Kept::Nothing;
  ImeState* s = self.ptr();
  return s && s->ti == ti ? Kept::Field : Kept::NoField;
}

IW_INLINE bool same_ref(Ref<Element*> a, Ref<Element*> b) { return a.index == b.index && a.gen == b.gen; }

enum class ImeMisuse : u8 { NotFocusable, TextField, ForeignRef, Duplicate, NoPreedit };

// Counted; debug builds log the first, with the use_ime call site and the element.
void ime_misuse(const ImeState* s, const Element* el, ImeMisuse what, const ImeState* keeper = nullptr) {
#if IW_DEBUG
  if (detail::g_ime_misuses++ != 0) return;
  String who, m;
  if (el) detail::append_element_attribution(who, el);
  else who.append("its element");
  const char* w = who.c_str();
  m.appendf("ui: use_ime (%s:%u): ", s->site.file, s->site.line);
  switch (what) {
    case ImeMisuse::NotFocusable:
      m.appendf("input methods never turn on for %s: it cannot take the focus. Give its node ->tab_index(0).", w);
      break;
    case ImeMisuse::TextField:
      m.appendf("%s is a text field, which runs its own compositions; this use_ime is ignored. Remove it.", w);
      break;
    case ImeMisuse::ForeignRef:
      m.appendf("the ref points at %s, but its node does not bind it (it was set by hand): input methods never turn on "
                "for it. Give its node ->ref(el).",
                w);
      break;
    case ImeMisuse::Duplicate:
      m.appendf("%s already has use_ime (%s:%u), which keeps it. Keep one use_ime per element.", w, keeper->site.file,
                keeper->site.line);
      break;
    case ImeMisuse::NoPreedit:
      m.appendf("no on_composition_change for %s: the preedit is invisible while composing (the input method's own "
                "composition window stays hidden). Draw it from on_composition_change.", w);
      break;
  }
  log_info("%s (later misuses are not logged)", m.c_str());
#else
  detail::g_ime_misuses++;
  (void)s;
  (void)el;
  (void)what;
  (void)keeper;
#endif
}

// s takes the ref of an element an earlier seam keeps: reported once.
void seam_duplicate(ImeState* s, const ImeState* keeper) {
  if (s->duplicate) return;
  s->duplicate = true;
  ime_misuse(s, seam_element(s), ImeMisuse::Duplicate, keeper);
}

// seam_of's answer goes (a seam took its ref, left it or unlinked): the next lookup walks the list.
IW_INLINE void seam_forget(TextInput* ti) {
  ti->ime_ref = {};
  ti->ime_ref_seam = nullptr;
}

// The first seam linked on r: a walk of the whole list (later seams on r are reported).
ImeState* seam_find(TextInput* ti, Ref<Element*> r) {
  ImeState* keeper = nullptr;
  for (ImeState* s = ti->ime_seams; s; s = s->next) {
    detail::g_ime_seam_steps++;
    if (!same_ref(s->el, r)) continue;
    if (!keeper) keeper = s;
    else seam_duplicate(s, keeper);
  }
  return keeper;
}

// The seam of el: the first linked on the ref its node binds (null for text fields, which compose
// on their own). The answer for the last ref stays until a seam takes it, leaves it or unlinks: while
// the focus stays, events and frames walk nothing; a focus change walks the list once.
ImeState* seam_of(TextInput* ti, const Element* el) {
  if (!el || !ti->ime_seams || is_control(el)) return nullptr;
  Ref<Element*> r = detail::element_ref(el);
  if (!r.index) return nullptr;
  if (!same_ref(r, ti->ime_ref)) {
    ti->ime_ref = r;
    ti->ime_ref_seam = seam_find(ti, r);
  }
  ImeState* s = ti->ime_ref_seam;
  return s && seam_element(s) == el ? s : nullptr;  // the ref given to two nodes binds the last one
}

// s's ref bound to an element (at its mount, or a render after the ref moved): the misuses there.
void seam_bind(ImeState* s) {
  Element* el = seam_element(s);
  s->bound = el;
  if (!el) return;
  if (is_control(el)) ime_misuse(s, el, ImeMisuse::TextField);
  else if (!el->focusable) ime_misuse(s, el, ImeMisuse::NotFocusable);
  else if (!same_ref(detail::element_ref(el), s->el)) ime_misuse(s, el, ImeMisuse::ForeignRef);
}

void seam_link(TextInput* ti, ImeState* s) {
  s->ti = ti;
  s->next = nullptr;
  s->prev = ti->ime_seams_tail;
  if (s->prev) s->prev->next = s;
  else ti->ime_seams = s;
  ti->ime_seams_tail = s;
  seam_bind(s);
  // On the ref seam_of answers for: s is its first seam, or a duplicate (linked after the first).
  if (s->el.index && same_ref(s->el, ti->ime_ref)) {
    if (!ti->ime_ref_seam) ti->ime_ref_seam = s;
    else seam_duplicate(s, ti->ime_ref_seam);
  }
  if (!s->o.on_composition_change) ime_misuse(s, s->bound, ImeMisuse::NoPreedit);
}

// Its component unmounts: a composition in progress goes without callbacks (the owner changes at
// the next event or frame, and the platform drops its own then).
void seam_unlink(ImeState* s) {
  TextInput* ti = s->ti;
  if (!ti) return;
  if (s->prev) s->prev->next = s->next;
  else ti->ime_seams = s->next;
  if (s->next) s->next->prev = s->prev;
  else ti->ime_seams_tail = s->prev;
  s->prev = s->next = nullptr;
  s->ti = nullptr;
  s->composing = false;
  if (ti->ime_seam == s) ti->ime_seam = nullptr;
  if (ti->ime_seam_lost == s) ti->ime_seam_lost = nullptr;
  if (ti->ime_ref_seam == s) seam_forget(ti);
}

// Text events to s's element, one per code point, as the platform sends them after its commits
// (a commit here without on_composition_commit). Stops when the element went or changed.
Kept seam_type(TextInput* ti, ImeState* s, Str text) {
  Element* el = seam_element(s);
  if (!el) return Kept::Field;
  Ref<ImeState> self = s->self;
  Document* doc = ti->doc;
  for (usize i = 0; i < text.len();) {
    u32 cp;
    i += utf8_decode(text.ptr + i, text.len() - i, &cp);
    if (cp < 32 || cp == 127) continue;  // what the platform's Text events leave out
    char buf[4];
    Str t(buf, utf8_encode(cp, buf));
    Kept k = seam_call(ti, self, [doc, el, t] {
      Event e;
      e.type = EventType::Text;
      e.target = el;
      e.text = t;
      dispatch(doc, e);
    });
    if (k != Kept::Field) return k;
    if (seam_element(self.ptr()) != el) return Kept::NoField;
  }
  return Kept::Field;
}

// The end of a composition, for the callbacks: the empty change (unless the preedit already was
// empty), then the commit (text not empty) or the cancel. local: ended here, so no Text events
// carry the text (without on_composition_commit, seam_type sends them).
Kept seam_end(TextInput* ti, ImeState* s, Str text, bool local) {
  Ref<ImeState> self = s->self;
  if (!s->empty) {
    s->empty = true;
    s->preedit.clear();
    if (s->o.on_composition_change) {
      Fn<void(const Preedit&)> change = s->o.on_composition_change;  // the callback may unmount s
      Kept k = seam_call(ti, self, [&change] { change(Preedit{}); });
      if (k != Kept::Field) return k;
      s = self.ptr();
    }
  }
  if (text.len()) {
    if (s->o.on_composition_commit) {
      Fn<void(Str)> commit = s->o.on_composition_commit;
      return seam_call(ti, self, [&commit, text] { commit(text); });
    }
    return local ? seam_type(ti, s, text) : Kept::Field;
  }
  if (!s->o.on_composition_cancel) return Kept::Field;
  Fn<void()> cancel = s->o.on_composition_cancel;
  return seam_call(ti, self, [&cancel] { cancel(); });
}

// Ends s's composition here (ime.commit() or cancel(), a press, the focus leaving, disabled): the
// platform drops its own, then the callbacks. commit: with the preedit (an empty one cancels).
Kept seam_finish(TextInput* ti, ImeState* s, bool commit) {
  if (!s->composing) return Kept::Field;
  s->composing = false;
  Ref<ImeState> self = s->self;
  ArenaScope scope(scratch());
  Str t = commit ? s->preedit.str() : Str();
  char* copy = arena_array<char>(scratch(), t.len() + 1);
  if (t.len()) memcpy(copy, t.ptr, t.len());
  if (cancel_native_preedit(ti) == Kept::Nothing) return Kept::Nothing;
  s = self.ptr();
  if (!s || s->ti != ti) return Kept::NoField;
  return seam_end(ti, s, Str(copy, t.len()), true);
}

// s's element stopped owning the input method (sync_ime_owner). removed: the element is being
// destroyed, no user code now (the cancel waits for the next frame); moved: the focus left it (a
// commit); else (disabled, or the ref moved): a cancel.
Kept seam_left(TextInput* ti, ImeState* s, bool removed, bool moved) {
  if (!s->composing) return cancel_native_preedit(ti);
  if (removed) {
    s->composing = false;
    ti->ime_seam_lost = s;  // one at most: a composition starts after it is delivered
    ti->pending = true;
    return cancel_native_preedit(ti);
  }
  return seam_finish(ti, s, moved);
}

// The cancel seam_left left for the next frame: Field, or Nothing.
Kept seam_deliver_lost(TextInput* ti) {
  ImeState* s = ti->ime_seam_lost;
  ti->ime_seam_lost = nullptr;
  return seam_end(ti, s, {}, true) == Kept::Nothing ? Kept::Nothing : Kept::Field;
}

// A composition event for the owner's seam (ti->ime_seam).
bool seam_composition(TextInput* ti, const platform::Event& e) {
  ImeState* s = ti->ime_seam;
  Ref<ImeState> self = s->self;
  switch (e.kind) {
    case EventKind::CompositionStart: {
      if (s->composing) return false;
      if (ti->ime_seam_lost) {
        if (seam_deliver_lost(ti) == Kept::Nothing) return true;
        s = self.ptr();
        if (!s || s != ti->ime_seam || s->composing) return true;
      }
      s->composing = true;
      s->empty = true;
      s->preedit.clear();
      if (s->o.on_composition_start) {
        Fn<void()> start = s->o.on_composition_start;
        seam_call(ti, self, [&start] { start(); });
      }
      return true;
    }
    case EventKind::CompositionUpdate: {
      if (!s->composing || (!e.text.len() && s->empty)) return false;
      s->preedit.clear();
      s->preedit.append(e.text);
      s->empty = !e.text.len();
      if (s->o.on_composition_change) {
        Fn<void(const Preedit&)> change = s->o.on_composition_change;
        Preedit p{e.text, min(e.caret, (u32)e.text.len()), e.segments};
        seam_call(ti, self, [&change, &p] { change(p); });
      }
      return true;
    }
    case EventKind::CompositionEnd: {
      if (!s->composing) return false;
      s->composing = false;
      if (e.text.len() && s->o.on_composition_commit) {
        // The Text events after it carry the same text: Runtime::input drops them.
        ti->ime_commit.clear();
        ti->ime_commit.append(e.text);
        ti->ime_commit_at = 0;
      }
      seam_end(ti, s, e.text, false);
      return true;
    }
    default: return false;
  }
}

// The owner's caret from s's caret_rect, in window logical px: Field (out set), NoField (no
// layout yet, a singular transform, or the owner changed: out unchanged), Nothing.
Kept seam_caret(TextInput* ti, ImeState* s, Rect* out) {
  Element* el = ti->ime_owner;
  Rect local{};
  if (s->o.caret_rect) {
    Fn<Rect()> caret = s->o.caret_rect;
    Kept k = seam_call(ti, s->self, [&caret, &local] { local = caret(); });
    if (k != Kept::Field) return k;
    if (ti->ime_owner != el) return Kept::NoField;
  }
  if (!el->style) return Kept::NoField;
  local = local.y1 > local.y0 ? translate(local, V2{} - el->scroll()) : Rect{0, 0, 0, el->rect.h()};
  ElementSpace space = element_space(el, ti->doc);
  if (!space.ok) return Kept::NoField;
  V2 a = gfx::apply(space.to_window, {local.x0, local.y0}), b = gfx::apply(space.to_window, {local.x1, local.y0});
  V2 c = gfx::apply(space.to_window, {local.x0, local.y1}), d = gfx::apply(space.to_window, {local.x1, local.y1});
  *out = {min(min(a.x, b.x), min(c.x, d.x)), min(min(a.y, b.y), min(c.y, d.y)), max(max(a.x, b.x), max(c.x, d.x)),
          max(max(a.y, b.y), max(c.y, d.y))};
  return Kept::Field;
}

// ---------------------------------------------------------------------------------------------
// Focus and forms

Kept dispatch_change(TextInput* ti, TextField* f) {
  u64 h = hash_bytes(f->edit.value.buf.data, f->edit.value.len());
  if (h == f->committed) return Kept::Field;
  f->committed = h;
  Event e;
  e.type = EventType::Change;
  e.target = f->el;
  e.text = value_of(f);
  return dispatch_at(ti, f, e);
}

// Field (the runtime stays) or Nothing.
Kept sync_ime_owner(TextInput* ti, Element* removed) {
  FieldWatch alive(ti, nullptr);
  Element* before = ti->ime_owner;
  Element* target = input_detail::eligible(ti->doc);
  if (ti->ime_owner && ti->ime_owner != target) {
    Element* old = ti->ime_owner;
    ti->ime_owner = nullptr;
    TextField* f = old->text_field();
    if (IW_UNLIKELY(ti->ime_seam)) {
      ImeState* s = ti->ime_seam;
      ti->ime_seam = nullptr;
      if (seam_left(ti, s, old == removed, old != ti->doc->focus) == Kept::Nothing) return Kept::Nothing;
    } else if (f && f->ime.active && old != removed && old != ti->doc->focus && input_type(old) != InputType::Password) {
      ime_commit(ti, f);
      if (!alive.ti) return Kept::Nothing;
    } else {
      FieldWatch live(ti, f);
      if (f && old == removed) f->ime.active = false;
      if (f && old != removed && input_type(old) == InputType::Password && !f->ime.active) {
        // A result-first message is rejected before the default edit can refresh the display.
        f->type = InputType::Password;
        field_build(ti, f);
        damage_field(ti, f);
      }
      if (cancel_native_preedit(ti) == Kept::Nothing) return Kept::Nothing;
      if (live.field && live.field->ime.active && ime_end(ti, live.field) == Kept::Nothing) return Kept::Nothing;
    }
    target = input_detail::eligible(ti->doc);  // native/application callbacks may redirect focus
  }
  ti->ime_owner = target;
  if (IW_UNLIKELY(ti->ime_seams)) {
    ImeState* s = seam_of(ti, target);
    if (s != ti->ime_seam) {
      ImeState* was = ti->ime_seam;
      ti->ime_seam = s;
      if (s) ti->pending = true;  // its caret is published after layout
      // The owner stayed but its seam changed (the previous one unmounted or its ref moved, and a
      // second use_ime keeps the element): the composition goes with the previous seam, at the next
      // frame for its callbacks (none when it unmounted).
      if (target && target == before) {
        Kept k = was && was->composing ? seam_left(ti, was, true, false) : cancel_native_preedit(ti);
        if (k == Kept::Nothing) return Kept::Nothing;
      }
    }
  }
  return Kept::Field;
}

// The focused element when the module edits it (null otherwise).
Element* focused_control(Document* doc) {
  Element* el = doc->focus;
  return !is_control(el) || file_input_detail::matches(el) || in_disabled(el) ? nullptr : el;
}

// The focused text control changed (events moved the focus, or Ui::focus, or the element went).
// tabbed: Tab moved it (an input selects all its text, like browsers). Field (the runtime stays)
// or Nothing.
Kept sync_focus(TextInput* ti, bool tabbed) {
  Element* now = focused_control(ti->doc);
  if (now != ti->focus) {
    Element* old = ti->focus;
    ti->focus = now;
    if (ti->drag == old) {
      ti->drag = nullptr;
      ti->scroll_at = 0;
    }
    if (old && old->text_field()) {
      TextField* f = old->text_field();
      damage_caret(ti, f);
      damage_selection(ti, f, f->edit.sel);
      if (!file_input_detail::matches(old) && dispatch_change(ti, f) == Kept::Nothing) return Kept::Nothing;
      // Change handlers may move the focus or remove the new control (which clears ti->focus):
      // start over from what is focused now; the control left has committed already.
      if (ti->focus != now || focused_control(ti->doc) != now) {
        ti->focus = nullptr;
        return sync_focus(ti, tabbed);
      }
    }
    ti->blink_at = 0;
    if (now) {
      TextField* f = field_of(ti, now);
      f->committed = hash_bytes(f->edit.value.buf.data, f->edit.value.len());
      Kept k = Kept::Field;
      if (tabbed && !f->multiline) k = f->normalize_selection ? move_to(ti, f, {(u32)value_of(f).len(), false}, false) : select_all(ti, f);
      if (k == Kept::Nothing) return k;
      if (k == Kept::Field) {
        damage_selection(ti, f, f->edit.sel);
        caret_moved(ti, f);
      }
    }
  }
  if (sync_ime_owner(ti, nullptr) == Kept::Nothing) return Kept::Nothing;
  ime_enable(ti, ti->ime_owner != nullptr);
  return Kept::Field;
}

TextField* focused_field(TextInput* ti) {
  Element* el = ti->focus;
  if (!el || el != ti->doc->focus) return nullptr;
  return field_of(ti, el);
}

// HTML's fields that block implicit submission: inputs of the text-like types (and unknown ones,
// which are text), not checkboxes, buttons, hidden or file inputs and the like.
bool blocks_implicit_submission(const Element* el) {
  if (el->tag != Tag::Input) return false;
  const Attr* a = find_attr(el, "type");
  if (!a) return true;
  static constexpr Str kOthers[] = {"hidden", "checkbox", "radio", "range", "color",
                                    "file",   "submit",   "image", "reset", "button"};
  for (Str o : kOthers)
    if (a->value == o) return false;
  return true;
}

// Enter in an input: the value is committed (Change), then the form is submitted (implicit
// submission): its default button is clicked; without one, Submit is dispatched unless the form
// has more than one field that blocks implicit submission (HTML: Enter in a login form without a
// button does nothing).
bool enter_in_input(TextInput* ti, TextField* f, u8 mods) {
  if (dispatch_change(ti, f) != Kept::Field) return true;
  Element* form = form_of(f->el);
  if (!form) return true;
  if (Element* b = default_button(form)) {
    if (!in_disabled(b)) click(ti->doc, b, mods);
    return true;
  }
  u32 fields = 0;
  for (Element* el = form->first; el && fields < 2;) {
    fields += blocks_implicit_submission(el);
    if (el->first) {
      el = el->first;
      continue;
    }
    while (el != form && !el->next) el = el->parent;
    el = el == form ? nullptr : el->next;
  }
  if (fields <= 1) submit(ti->doc, form, nullptr);
  return true;
}

// Up and Down in a number input: the value steps by its step attribute within min and max.
bool step_number(TextInput* ti, TextField* f, f64 dir) {
  if (!editable(f)) return false;
  f64 step = attr_f64(f->el, "step", 1);
  if (!(step > 0)) step = 1;
  f64 lo = attr_f64(f->el, "min", -1e300), hi = attr_f64(f->el, "max", 1e300);
  char buf[64];
  Str v = value_of(f);
  usize n = min(v.len(), sizeof buf - 1);
  if (n) memcpy(buf, v.ptr, n);
  buf[n] = 0;
  char* end = nullptr;
  f64 x = strtod(buf, &end);
  if (!n || !end || *end) x = lo > -1e300 ? lo : 0;
  else x += dir * step;
  x = clamp(x, lo, hi);
  i32 len = snprintf(buf, sizeof buf, "%.15g", x);
  if (len <= 0) return false;
  Str t(buf, (u32)len);
  if (t == v) return false;
  begin_edit(ti, f, 0, (u32)v.len(), (u32)t.len());
  TextChange c = edit_replace(&f->edit, 0, (u32)v.len(), t, EditKind::Replace, text_caret((u32)t.len()));
  value_changed(ti, f, c);
  return true;
}

// ---------------------------------------------------------------------------------------------
// Keys

bool key_down(TextInput* ti, const platform::Event& e) {
  TextField* f = focused_field(ti);
  if (!f || f->ime.active) return false;
  u8 m = e.mods;
  bool shift = (m & platform::ModShift) != 0, ctrl = (m & platform::ModCtrl) != 0, alt = (m & platform::ModAlt) != 0,
       super = (m & platform::ModSuper) != 0;
  bool sc = (m & kShortcut) != 0, word = (m & kWordMod) != 0;
  u32 len = (u32)f->edit.value.len();
  const TextSelection& s = f->edit.sel;
  u32 focus = s.focus.index;
  // Left and right on screen: a selection collapses to its end on the side the arrow points to,
  // the caret moves visually (Chrome's visual movement in bidirectional text).
  bool rtl = field_rtl(f);
  auto horizontal = [&](i32 dir) -> bool {
    auto& block = f->block;
    if (!block.paras.len || f->shows == FieldShows::Placeholder) return true;
    Caret c = display_caret(f);
    u32 pi = text_block_para(&block, c.index);
    auto* layout = text_block_lines(&block, pi);
    u32 start = block.paras[pi].start;
    Caret local = {c.index - start, c.upstream};
    u32 li = text_line_at(layout, local);
    bool line_rtl = layout->lines.len ? layout->lines[li].para_level != 0 : text::text_rtl(layout);
    bool back = (dir < 0) != line_rtl;
    if (!s.collapsed() && !shift) {
      Rect a = text_block_caret(&block, {to_display(f, s.anchor.index), s.anchor.upstream});
      Rect b = text_block_caret(&block, c);
      bool anchor = a.y0 == b.y0 && a.x0 != b.x0 ? (dir < 0) == (a.x0 < b.x0)
                                                   : back == (s.anchor.index < focus);
      move_to(ti, f, anchor ? s.anchor : s.focus, false);
      return true;
    }
    if (!text_move_visual(layout, local, dir, &c)) {
      if (back ? !pi : pi + 1 == block.paras.len) return true;
      pi = back ? pi - 1 : pi + 1;
      layout = text_block_lines(&block, pi);
      start = block.paras[pi].start;
      c = text::text_line_edge(layout, back && layout->lines.len ? layout->lines.len - 1 : 0, dir < 0);
    }
    move_to(ti, f, {to_value(f, start + c.index), c.upstream}, shift);
    return true;
  };
  auto left = [&]() -> bool { return horizontal(-1); };
  auto right = [&]() -> bool { return horizontal(1); };
  // Word moves follow the paragraph direction: left is backward in left to right text.
  auto word_left = [&]() -> bool {
    u32 from = shift || s.collapsed() ? focus : rtl ? s.end() : s.start();
    move_to(ti, f, {rtl ? word_after(f, from) : word_before(f, from), false}, shift);
    return true;
  };
  auto word_right = [&]() -> bool {
    u32 from = shift || s.collapsed() ? focus : rtl ? s.start() : s.end();
    move_to(ti, f, {rtl ? word_before(f, from) : word_after(f, from), false}, shift);
    return true;
  };
  auto backspace = [&](u32 from, EditKind kind) -> bool {
    if (!s.collapsed()) return delete_selection(ti, f, EditKind::Delete);
    return delete_range(ti, f, from, focus, kind);
  };
  auto forward_delete = [&](u32 to, EditKind kind) -> bool {
    if (!s.collapsed()) return delete_selection(ti, f, EditKind::Delete);
    return delete_range(ti, f, focus, to, kind);
  };
  auto updown = [&](f32 sign) -> bool {
    if (!f->multiline) {
      if (f->type == InputType::Number) return step_number(ti, f, sign < 0 ? 1 : -1);
      if (!kMac) return false;
      move_to(ti, f, {sign < 0 ? 0 : len, false}, shift);
      return true;
    }
    move_to(ti, f, vertical(f, sign * f->block.line_height), shift, true);
    return true;
  };
  auto page = [&](f32 sign) -> bool {
    if (!f->multiline) return false;
    FieldBox fb;
    if (!field_box(ti, f, &fb)) return false;
    f32 dy = max(f->block.line_height, fb.padding.h() - f->block.line_height) * sign;
    if (move_to(ti, f, vertical(f, dy), shift, true) != Kept::Field) return true;
    scroll_field(ti, f, f->el->scroll() + V2{0, dy});
    return true;
  };
  switch (e.key) {
    case Key::Left:
      if (kMac && super) return move_to(ti, f, rtl ? line_end(f) : line_start(f), shift), true;
      if (word) return word_left();
      return left();
    case Key::Right:
      if (kMac && super) return move_to(ti, f, rtl ? line_start(f) : line_end(f), shift), true;
      if (word) return word_right();
      return right();
    case Key::Up:
      if (kMac && super) return move_to(ti, f, {0, false}, shift), true;
      if (kMac && alt && f->multiline) {
        u32 p = paragraph_start(f, focus);
        if (p == focus && p > 0) p = paragraph_start(f, p - 1);
        return move_to(ti, f, {p, false}, shift), true;
      }
      return updown(-1);
    case Key::Down:
      if (kMac && super) return move_to(ti, f, {len, false}, shift), true;
      if (kMac && alt && f->multiline) {
        u32 p = paragraph_end(f, focus);
        if (p == focus && p < len) p = paragraph_end(f, p + 1);
        return move_to(ti, f, {p, false}, shift), true;
      }
      return updown(1);
    case Key::Home:
      if (!kMac && ctrl) return move_to(ti, f, {0, false}, shift), true;
      return move_to(ti, f, line_start(f), shift), true;
    case Key::End:
      if (!kMac && ctrl) return move_to(ti, f, {len, false}, shift), true;
      return move_to(ti, f, line_end(f), shift), true;
    case Key::PageUp: return page(-1);
    case Key::PageDown: return page(1);
    case Key::Backspace:
      if (kMac && super) return backspace(line_start(f).index, EditKind::Delete);
      if (word && !shift) return backspace(word_before(f, focus), EditKind::Delete);
      return backspace(text::backspace_prev(value_of(f), focus), EditKind::DeleteBackward);
    case Key::Delete:
      if (!kMac && shift && !ctrl) {  // Shift+Delete cuts
        if (!editable(f) || masked(f)) return false;
        copy_selection(ti, f);
        return delete_selection(ti, f, EditKind::Cut);
      }
      if (word) return forward_delete(word_after(f, focus), EditKind::Delete);
      return forward_delete(text::cluster_next(value_of(f), focus), EditKind::DeleteForward);
    case Key::Insert:
      if (kMac) return false;
      if (ctrl && !shift) return copy_selection(ti, f), true;
      if (shift && !ctrl) return paste(ti, f), true;
      return false;
    case Key::A:
      if (sc && !shift && !alt) return select_all(ti, f), true;
      if (kMac && ctrl) return move_to(ti, f, line_start(f), shift), true;
      return false;
    case Key::E:
      if (kMac && ctrl) return move_to(ti, f, line_end(f), shift), true;
      return false;
    case Key::B:
      if (kMac && ctrl) return horizontal(-1);
      return false;
    case Key::F:
      if (kMac && ctrl) return horizontal(1);
      return false;
    case Key::P:
      if (kMac && ctrl) return updown(-1);
      return false;
    case Key::N:
      if (kMac && ctrl) return updown(1);
      return false;
    case Key::D:
      if (kMac && ctrl) return forward_delete(text::cluster_next(value_of(f), focus), EditKind::DeleteForward);
      return false;
    case Key::H:
      if (kMac && ctrl) return backspace(text::backspace_prev(value_of(f), focus), EditKind::DeleteBackward);
      return false;
    case Key::K:
      if (kMac && ctrl) return forward_delete(max(line_end(f).index, focus), EditKind::Delete);
      return false;
    case Key::C:
      if (sc && !alt) return copy_selection(ti, f), true;
      return false;
    case Key::X:
      if (sc && !alt) {
        if (!editable(f) || masked(f)) return false;
        copy_selection(ti, f);
        return delete_selection(ti, f, EditKind::Cut);
      }
      return false;
    case Key::V:
      if (sc && !alt) return paste(ti, f), true;
      return false;
    case Key::Z: {
      if (!sc || alt || !editable(f)) return false;
      TextChange c;
      if (!(shift ? edit_redo(&f->edit, &c) : edit_undo(&f->edit, &c))) return true;
      f->marked = false;
      value_changed(ti, f, c);
      return true;
    }
    case Key::Y: {
      if (kMac || !ctrl || shift || alt || !editable(f)) return false;
      TextChange c;
      if (!edit_redo(&f->edit, &c)) return true;
      f->marked = false;
      value_changed(ti, f, c);
      return true;
    }
    case Key::Enter:
    case Key::KpEnter:
      if (!f->multiline) return enter_in_input(ti, f, m);
      if (ctrl || super || alt) return false;
      return insert_text(ti, f, "\n", EditKind::Replace);
    case Key::Escape:
      if (f->type != InputType::Search || !len || !editable(f)) return false;
      begin_edit(ti, f, 0, len, 0);
      value_changed(ti, f, edit_replace(&f->edit, 0, len, Str(), EditKind::Replace, text_caret(0)));
      return true;
    default: return false;
  }
}

// ---------------------------------------------------------------------------------------------
// Pointer

Kept extend_drag(TextInput* ti, TextField* f, V2 pos) {
  Caret c = hit_value(ti, f, pos);
  if (ti->drag_unit == 0) return set_selection(ti, f, {f->edit.sel.anchor, c});
  u32 a, b;
  if (ti->drag_unit == 1) word_at(f, c.index, &a, &b);
  else paragraph_at(f, c.index, &a, &b);
  if (c.index < ti->drag_from) return set_selection(ti, f, text_range(ti->drag_to, a));
  return set_selection(ti, f, text_range(ti->drag_from, max(b, ti->drag_to)));
}

bool pointer_press(TextInput* ti, const platform::Event& e, const EventResult& r) {
  Element* el = r.target;
  if (!is_control(el) || r.prevented || ti->doc->focus != el || el != ti->focus) return false;
  TextField* f = field_of(ti, el);
  if (f->ime.active) {
    if (!ime_commit(ti, f) || ti->focus != el || ti->doc->focus != el) return true;
  }
  if (e.button == MouseButton::Middle) {
    if (!kPrimarySelection || !editable(f)) return false;
    Caret c = hit_value(ti, f, e.pos);
    if (set_selection(ti, f, {c, c}) != Kept::Field) return true;
    return paste(ti, f, platform::Selection::Primary);
  }
  if (e.button != MouseButton::Left) return false;
  Caret c = hit_value(ti, f, e.pos);
  u8 unit = (u8)min(max<u32>(e.clicks, 1) - 1, 2u);
  bool shift = (e.mods & platform::ModShift) != 0;
  // A selection callback may take the field away: no caret, no drag.
  if (unit == 0) {
    if (set_selection(ti, f, shift ? TextSelection{f->edit.sel.anchor, c} : TextSelection{c, c}) != Kept::Field) return true;
    ti->drag_from = ti->drag_to = c.index;
  } else {
    u32 a, b;
    if (unit == 1) word_at(f, c.index, &a, &b);
    else paragraph_at(f, c.index, &a, &b);
    if (set_selection(ti, f, text_range(a, b)) != Kept::Field) return true;
    ti->drag_from = a;
    ti->drag_to = b;
  }
  caret_moved(ti, f);  // a press restarts the blink even when the caret stays
  ti->drag = el;
  ti->drag_unit = unit;
  ti->drag_pos = e.pos;
  return true;
}

// The view the pointer must leave to auto-scroll (window logical px).
bool drag_overshoot(TextInput* ti, TextField* f, V2 p, V2* d) {
  FieldBox fb;
  if (!field_box(ti, f, &fb)) return false;
  *d = {};
  if (f->multiline) {
    if (p.y < fb.padding.y0) d->y = p.y - fb.padding.y0;
    else if (p.y > fb.padding.y1) d->y = p.y - fb.padding.y1;
  } else {
    if (p.x < fb.content.x0) d->x = p.x - fb.content.x0;
    else if (p.x > fb.content.x1) d->x = p.x - fb.content.x1;
  }
  return d->x != 0 || d->y != 0;
}

void pointer_drag(TextInput* ti, V2 pos) {
  TextField* f = ti->drag->text_field();
  if (!f) return;
  ti->drag_pos = pos;
  if (extend_drag(ti, f, pos) != Kept::Field) return;
  V2 d;
  if (drag_overshoot(ti, f, pos, &d)) {
    if (!ti->scroll_at) ti->scroll_at = clock(ti) + kAutoScrollNs;
  } else {
    ti->scroll_at = 0;
  }
}

void pointer_release(TextInput* ti) {
  Element* el = ti->drag;
  ti->drag = nullptr;
  ti->scroll_at = 0;
  if (kPrimarySelection && el && el->text_field()) copy_selection(ti, el->text_field(), platform::Selection::Primary);
}

// One step of scrolling while a drag holds the pointer past the view's edge: further past, faster.
void autoscroll_step(TextInput* ti, u64 now) {
  if (!ti->drag || !ti->scroll_at || now < ti->scroll_at) return;
  TextField* f = ti->drag->text_field();
  V2 d;
  if (!f || !drag_overshoot(ti, f, ti->drag_pos, &d)) {
    ti->scroll_at = 0;
    return;
  }
  f32 lh = f->block.line_height > 0 ? f->block.line_height : 16;
  if (f->multiline) {
    f32 dy = clamp(d.y * 0.5f, -2 * lh, 2 * lh);
    if (dy > -1 && dy < 1) dy = d.y < 0 ? -1.0f : 1.0f;
    // A Scroll handler may take the field (the drag ends) or the runtime.
    Kept k = scroll_field(ti, f, f->el->scroll() + V2{0, dy});
    if (k == Kept::Nothing) return;
    if (k == Kept::NoField) {
      ti->scroll_at = 0;
      return;
    }
  } else {
    f32 dx = clamp(d.x * 0.5f, -2 * lh, 2 * lh);
    if (dx > -1 && dx < 1) dx = d.x < 0 ? -1.0f : 1.0f;
    f32 lo, hi;
    scroll_range(ti, f, content_width(f->el), &lo, &hi);
    f32 sx = clamp(f->scroll_x + dx, lo, hi);
    if (sx != f->scroll_x) {
      f->scroll_x = sx;
      damage_field(ti, f);
    }
  }
  Kept k = extend_drag(ti, f, ti->drag_pos);
  if (k == Kept::Nothing) return;
  if (k == Kept::NoField) {
    ti->scroll_at = 0;
    return;
  }
  ti->scroll_at = now + kAutoScrollNs;
  ti->pending = true;
}

// ---------------------------------------------------------------------------------------------
// Frames

// Scrolls the field the least that shows the caret's line (inputs: the caret with its width).
// Scroll handlers run: what is left after them.
Kept reveal(TextInput* ti, TextField* f) {
  f->reveal = false;
  FieldBox fb;
  if (!field_box(ti, f, &fb)) return Kept::Field;
  Rect c = translate(text::text_block_caret(&f->block, display_caret(f)), fb.origin);
  if (!f->multiline) {
    f32 cw = caret_width(ti), w = fb.content.w();
    f32 x = c.x0 - fb.content.x0, sx = f->scroll_x;
    if (x < 0) sx += x;
    else if (x + cw > w) sx += x + cw - w;
    f32 lo, hi;
    scroll_range(ti, f, w, &lo, &hi);
    sx = clamp(sx, lo, hi);
    if (sx != f->scroll_x) {
      f->scroll_x = sx;
      damage_field(ti, f);
    }
    return Kept::Field;
  }
  // The caret's line inside the content box: at the first and last lines the padding shows too.
  Rect l = line_box(f, {c.x0, c.y0 - fb.origin.y, c.x1, c.y1 - fb.origin.y});
  l = translate(l, {0, fb.origin.y});
  f32 dy = 0;
  if (l.y0 < fb.content.y0) dy = l.y0 - fb.content.y0;
  else if (l.y1 > fb.content.y1) dy = min(l.y1 - fb.content.y1, l.y0 - fb.content.y0);
  return dy != 0 ? scroll_field(ti, f, f->el->scroll() + V2{0, dy}) : Kept::Field;
}

}  // namespace tix
}  // namespace

namespace file_input_detail {

// Only outstanding requests are registered. Completions capture an id, never a document or
// element address (the allocator may reuse either before a dialog finishes).
struct Request {
  Document* doc;
  Element* el;
  u64 id;
  bool finishing;
  Request* next;
};
static thread_local Request* requests;
static thread_local u64 sequence;

static Request* lookup(u64 id) {
  for (Request* r = requests; r; r = r->next)
    if (r->id == id) return r;
  return nullptr;
}

void cancel(Document* doc, Element* el) {
  for (Request** link = &requests; *link; link = &(*link)->next) {
    Request* r = *link;
    if (r->doc != doc || (el && r->el != el)) continue;
    *link = r->next;
    heap_delete(r);
    return;  // at most one modal chooser per document
  }
}

void activate(Document* doc, Element* el) {
  if (!doc->text_input || !doc->text_input->host.choose_file) return;
  for (Request* r = requests; r; r = r->next)
    if (r->doc == doc) return;
  u64 id = ++sequence;
  requests = heap_new<Request>(Request{doc, el, id, false, requests});
  auto choose = doc->text_input->host.choose_file;
  choose([id](Str path) {
    Request* r = lookup(id);
    if (!r || r->finishing) return;
    r->finishing = true;
    Document* d = r->doc;
    Element* target = r->el;
    if (path.empty() || !matches(target) || tix::in_disabled(target)) {
      cancel(d, target);
      return;
    }
    Ui* ui = d->text_input->ui;
    // Every reconciled type=file has a tree-owned attribute buffer. A plain element's
    // set_attrs() only borrows its slice, even when attached to a mounted document.
    if (ui && ui->document() == d && target->cold && target->cold->attr_buf) {
      ui->set_element_text(target, path);
    } else {
      // A plain DOM input has no HostElement text buffer. Keep its basename in the field,
      // not in the host's borrowed result or the formatting scratch arena.
      TextField* f = tix::field_of(d->text_input, target);
      edit_reset(&f->edit, filename(path));
      target->text = tix::value_of(f);
      f->built = false;
      mark_dirty(target, DirtyLayout | DirtyPaint);
    }
    if (!lookup(id)) return;
    if (ui) {
      auto wake = ui->options.request_frame;
      if (wake) wake();
    }
    if (!lookup(id)) return;
    cancel(d, target);
    Event e;
    e.type = EventType::Change;
    e.target = target;
    e.text = path;
    dispatch(d, e);
  });
}

}  // namespace file_input_detail

// ---------------------------------------------------------------------------------------------
// Generic pieces

void composition_update(Composition* c, const platform::Event& e) {
  c->text.clear();
  c->text.append(e.text);
  c->caret = min(e.caret, (u32)e.text.len());
  c->clauses.clear();
  for (const platform::ImeSegment& s : e.segments) c->clauses.push(s);
}

void composition_update(Composition* c, const Preedit& p) {
  c->text.clear();
  c->text.append(p.text);
  c->caret = min(p.caret, (u32)p.text.len());
  c->clauses.clear();
  for (const platform::ImeSegment& s : p.clauses) c->clauses.push(s);
}

void paint_caret(gpu::DrawList* dl, Rect caret, f32 scale, f32 width, Color c) {
  if (c.a == 0) return;
  f32 w = max(1.0f, floorf(width * scale + 0.5f));
  f32 x = floorf(caret.x0 * scale + 0.5f);
  f32 y0 = floorf(caret.y0 * scale + 0.5f), y1 = floorf(caret.y1 * scale + 0.5f);
  if (y1 <= y0) y1 = y0 + 1;
  dl->rect({x, y0, x + w, y1}, c);
}

void paint_selection(gpu::DrawList* dl, Slice<const Rect> rects, f32 scale, Color c) {
  if (c.a == 0) return;
  for (const Rect& r : rects) {
    Rect d = {floorf(r.x0 * scale + 0.5f), floorf(r.y0 * scale + 0.5f), floorf(r.x1 * scale + 0.5f),
              floorf(r.y1 * scale + 0.5f)};
    if (d.x1 <= d.x0) d.x1 = d.x0 + 1;
    if (d.y1 > d.y0) dl->rect(d, c);
  }
}

void paint_composition_underline(gpu::DrawList* dl, Rect line, f32 baseline, f32 scale, platform::ImeStyle style, Color c) {
  if (c.a == 0) return;
  f32 th = max(1.0f, floorf((style == platform::ImeStyle::Target ? 2.0f : 1.0f) * scale + 0.5f));
  f32 inset = max(1.0f, floorf(scale + 0.5f));
  f32 x0 = floorf(line.x0 * scale + 0.5f) + inset, x1 = floorf(line.x1 * scale + 0.5f) - inset;
  if (x1 <= x0) x1 = x0 + 1;
  f32 y = floorf(baseline * scale + 0.5f) + max(1.0f, floorf(2 * scale + 0.5f));
  dl->rect({x0, y, x1, y + th}, c);
}

Color platform_selection_background(bool active) {
  if (!active) return rgb(0xC8C8C8);
#if IW_OS_MACOS
  return rgb(0xB3D7FF);  // the selected text background of the blue accent
#elif IW_OS_WINDOWS
  return rgb(0x0078D7);  // COLOR_HIGHLIGHT
#else
  return rgb(0x3584E4);  // Adwaita's selection
#endif
}

Color platform_selection_foreground(Color text, bool active) {
#if IW_OS_MACOS
  (void)active;
  return text;
#else
  return active ? rgb(0xFFFFFF) : text;
#endif
}

f32 caret_opacity_default(const TextInputOptions& o, u64 t) {
  f64 half = o.caret_blink_ms ? o.caret_blink_ms : tix::kBlinkMs;
  if (half < 0) return 1;
  f64 stop = o.caret_blink_stop_ms ? o.caret_blink_stop_ms : tix::kBlinkStopMs;
  f64 ms = (f64)t * 1e-6;
  if (ms >= stop) return 1;
  return ((u64)(ms / half) & 1) ? 0.0f : 1.0f;
}

u64 caret_next_default(const TextInputOptions& o, u64 t) {
  f64 half = o.caret_blink_ms ? o.caret_blink_ms : tix::kBlinkMs;
  if (half < 0) return 0;
  f64 stop = o.caret_blink_stop_ms ? o.caret_blink_stop_ms : tix::kBlinkStopMs;
  f64 ms = (f64)t * 1e-6;
  if (ms >= stop) return 0;
  f64 next = (floor(ms / half) + 1) * half;
  if (next >= stop) next = stop;
  return (u64)(next * 1e6 + 0.5);
}

// ---------------------------------------------------------------------------------------------
// use_ime

detail::ImeState::~ImeState() {
  if (ti) tix::seam_unlink(this);
}

bool input_detail::seam_takes(TextInput* ti, const Element* el) {
  detail::ImeState* s = tix::seam_of(ti, el);
  return s && !s->o.disabled;
}

Ime use_ime(Ref<Element*> el, const ImeOptions& o, Site site) {
  HookScope scope(site);
  Ref<detail::ImeState> rec = use_ref(detail::ImeState{});
  detail::ImeState* s = rec.ptr();
  if (!s) return {};
  s->self = rec;
  // Another ref: seam_of's answer for the one s leaves or the one it takes goes.
  if (IW_UNLIKELY(s->ti) && !tix::same_ref(s->el, el)) {
    Ref<Element*> kept = s->ti->ime_ref;
    if (tix::same_ref(s->el, kept) || tix::same_ref(el, kept)) tix::seam_forget(s->ti);
  }
  s->el = el;
  s->o = o;
  s->site = site;
  // The ref moved to another element since the last check (refs bind after each render).
  if (IW_UNLIKELY(s->ti) && tix::seam_element(s) != s->bound) tix::seam_bind(s);
  Document* doc = document();
  TextInput* ti = doc ? doc->text_input : nullptr;
  use_layout_effect([s, ti]() -> Fn<void()> {
    if (!ti) return nullptr;
    tix::seam_link(ti, s);
    return [s] { tix::seam_unlink(s); };
  });
  return Ime{rec};
}

bool Ime::composing() const {
  detail::ImeState* s = state.ptr();
  return s && s->composing;
}

void Ime::commit() const {
  detail::ImeState* s = state.ptr();
  if (s && s->ti && s->composing && s->ti->ime_seam == s) tix::seam_finish(s->ti, s, true);
}

void Ime::cancel() const {
  detail::ImeState* s = state.ptr();
  if (s && s->ti && s->composing && s->ti->ime_seam == s) tix::seam_finish(s->ti, s, false);
}

// ---------------------------------------------------------------------------------------------
// Runtime hooks

void text_input_init(TextInput* ti, Document* doc, Ui* ui, text::FontCollection* fonts, text::GlyphAtlas* atlas) {
  doc->text_input = ti;
  doc->focus_changed = [](Document* d, Element* removed) {
    TextInput* t = d->text_input;
    // Editing defaults (including Tab's select-all) still follow DOM dispatch. Publish just
    // what the input method needs now: programmatic focus may run after the last paint.
    if (tix::sync_ime_owner(t, removed) == Kept::Nothing) return;
    Element* el = t->ime_owner;
    auto* context = input_detail::active(d);
    if (el && (!context || el != context->press_focus) && t->host.ime_rect) {
      TextField* f = el->text_field();
      Rect c{};
      if (f) {
        Kept k = tix::reveal(t, f);
        if (k == Kept::Nothing) return;
        if (k == Kept::Field) c = tix::caret_window(t, f);
      } else if (t->ime_seam && tix::seam_caret(t, t->ime_seam, &c) == Kept::Nothing) {
        return;
      }
      tix::publish_ime_rect(t, c);
    }
    tix::ime_enable(t, t->ime_owner != nullptr);
  };
  ti->doc = doc;
  ti->ui = ui;
  ti->fonts = fonts ? fonts : text::fonts_system();
  ti->atlas = atlas;
}

void text_input_shutdown(TextInput* ti) {
  file_input_detail::cancel(ti->doc);
  if (ti->doc) {
    ti->doc->focus_changed = nullptr;
    ti->doc->text_input = nullptr;
  }
  // Fields go with their elements (text_input_release); a document torn down without the hook may
  // leave some behind.
  for (Element* el = ti->doc ? ti->doc->root : nullptr; el;) {
    if (el->text_field()) text_input_release(ti, el);
    if (el->first) {
      el = el->first;
      continue;
    }
    while (el && !el->next) el = el->parent;
    if (el) el = el->next;
  }
  ti->ime_owner = ti->focus = ti->drag = nullptr;
  ti->rects.release();
  // Seams linked still (their components outlive the runtime's input): their hooks see no TextInput.
  for (detail::ImeState* s = ti->ime_seams; s;) {
    detail::g_ime_seam_steps++;
    detail::ImeState* next = s->next;
    s->prev = s->next = nullptr;
    s->ti = nullptr;
    s->composing = false;
    s = next;
  }
  ti->ime_seams = ti->ime_seams_tail = ti->ime_seam = ti->ime_seam_lost = nullptr;
  tix::seam_forget(ti);
  ti->ime_commit.buf.release();
  ti->ime_commit_at = 0;
  // Callbacks on the stack may have freed the TextInput: their watches no longer touch it.
  for (FieldWatch* w = ti->field_watches; w; w = w->prev) w->ti = nullptr, w->field = nullptr;
  ti->field_watches = nullptr;
}

void input_detail::reveal_retained(Document* doc, Element* target) {
  TextInput* ti = doc->text_input;
  if (!ti || !target || target != doc->focus || target != ti->ime_owner || !ti->host.ime_rect) return;
  if (TextField* f = tix::field_of(ti, target)) {
    if (tix::reveal(ti, f) != Kept::Field) return;
    tix::publish_ime_rect(ti, tix::caret_window(ti, f));
  }
}

static bool type_text(TextInput* ti, Str text, input_detail::Origin origin) {
  using namespace tix;
  TextField* f = focused_field(ti);
  if (!f || !owns_result(ti, f, origin)) return false;
  bool ending = f->ime.active;
  if (ending) ime_end(ti, f, false);
  bool changed = insert_text(ti, f, text, EditKind::Typing, origin);
  if (!changed && ending && owns_result(ti, f, origin)) notify(ti, f);
  return changed;
}

bool input_detail::apply_result(TextInput* ti, Origin origin, u32 codepoint) {
  if (tix::sync_focus(ti, false) == Kept::Nothing) return true;
  char buf[4];
  return type_text(ti, Str(buf, utf8_encode(codepoint, buf)), origin);
}

bool text_input_event(TextInput* ti, const platform::Event& e, const EventResult& r) {
  using namespace tix;
  if (!ti->doc->root) return false;
  // User code may destroy the runtime anywhere below (the rule at the top): return at once then.
  FieldWatch alive(ti, nullptr);
  auto origin = input_detail::capture(ti->doc, e);
  if (origin.generation) {
    bool changed = input_detail::finish_result(ti, origin, e, r.prevented);
    if (!alive.ti) return true;
    if (!ti->busy && !input_detail::current(ti->doc, origin)) {
      // Reconcile a masked or otherwise invalidated owner even when no edit is applicable.
      ti->busy = true;
      if (sync_focus(ti, false) == Kept::Nothing) return true;
      ti->busy = false;
      changed |= input_detail::drain_results(ti);
      if (!alive.ti) return true;
    }
    return changed || ti->pending;
  }
  if (ti->busy) return false;
  ti->busy = true;
  bool changed = false;
  if (sync_focus(ti, e.kind == EventKind::KeyDown && e.key == Key::Tab) == Kept::Nothing) return true;
  using Role = EventResult::PointerRole;
  switch (e.kind) {
    case EventKind::MouseDown:
      if (r.pointer_role == Role::Takeover && ti->drag) {
        pointer_release(ti);  // the cancelled contact's selection drag ends here
        changed = true;
      }
      // A second contact or pen: no caret, no selection.
      if (r.pointer_role != Role::Primary && r.pointer_role != Role::Takeover) break;
      if (ti->focus && ti->focus->text_field() && ti->focus->text_field()->ime.active && r.target != ti->focus) {
        ime_commit(ti, ti->focus->text_field());
        if (!alive.ti) return true;
      }
      // A custom element's composition commits after the PointerDown dispatch, unless the press
      // was inside the element and prevented (the element ends it itself, ime.commit()).
      if (IW_UNLIKELY(ti->ime_seam) && ti->ime_seam->composing && !(r.prevented && inside(ti->ime_owner, r.target))) {
        if (seam_finish(ti, ti->ime_seam, true) == Kept::Nothing) return true;
        changed = true;
      }
      changed |= pointer_press(ti, e, r);
      break;
    case EventKind::MouseMove:
      if (ti->drag && r.pointer_role == Role::Pan) {
        pointer_release(ti);  // the contact pans: the selection stays as it was
        changed = true;
      } else if (ti->drag && r.pointer_role == Role::Primary) {
        pointer_drag(ti, e.pos);
        changed = true;
      }
      break;
    case EventKind::MouseCancel:
    case EventKind::MouseUp:
      if (r.pointer_role == Role::Secondary) break;
      if (ti->drag && (e.kind == EventKind::MouseCancel || e.button == MouseButton::Left)) {
        pointer_release(ti);
        changed = true;
      }
      break;
    case EventKind::KeyDown:
      if (!r.prevented) changed = key_down(ti, e);
      break;
    case EventKind::Text:
      if (!r.prevented) {
        char buf[4];
        changed = type_text(ti, e.text.len() ? e.text : Str(buf, utf8_encode(e.codepoint, buf)), {});
      }
      break;
    case EventKind::CompositionStart:
    case EventKind::CompositionUpdate:
    case EventKind::CompositionEnd:
      if (TextField* f = focused_field(ti)) changed = composition(ti, f, e);
      else if (IW_UNLIKELY(ti->ime_seam)) changed = seam_composition(ti, e);
      break;
    case EventKind::FocusIn:
    case EventKind::FocusOut:
      ti->window_active = e.kind == EventKind::FocusIn;
      if (ti->focus && ti->focus->text_field()) {
        TextField* f = ti->focus->text_field();
        damage_selection(ti, f, f->edit.sel);
        caret_moved(ti, f);
        if (!ti->window_active) ti->blink_at = 0;
        changed = true;
      }
      break;
    default: break;
  }
  if (!alive.ti) return true;
  ti->busy = false;
  // Ordinary typing retains its own default semantics (including supplied UTF-8 text).
  // Release its barrier without inserting again once it has been applied or prevented.
  auto* m = platform::ime_detail::emission;
  if (platform::ime_detail::matches(e) && !m->batch && m->client == ti->doc) {
    changed |= input_detail::finish_result(ti, {}, e, true);
    if (!alive.ti) return true;
  }
  changed |= input_detail::drain_results(ti);
  if (!alive.ti) return true;
  return changed || ti->pending;
}

bool text_input_consume(TextInput* ti, const platform::Event& e) {
  Str t = ti->ime_commit.str();
  if (e.kind == platform::EventKind::Text && ti->ime_commit_at < t.len()) {
    u32 cp;
    u32 n = utf8_decode(t.ptr + ti->ime_commit_at, t.len() - ti->ime_commit_at, &cp);
    if (cp == e.codepoint) {
      ti->ime_commit_at += n;
      if (ti->ime_commit_at >= t.len()) {
        ti->ime_commit.clear();
        ti->ime_commit_at = 0;
      }
      return true;
    }
  }
  ti->ime_commit.clear();
  ti->ime_commit_at = 0;
  return false;
}

void text_input_text_changed(TextInput* ti, Element* el) {
  if (ti->writing || !el->text_field()) return;
  // At once: a rejected edit is told apart from the app's value while the edit's mark holds.
  tix::field_resync(ti, el->text_field());
}

void text_input_frame(TextInput* ti) {
  using namespace tix;
  if (ti->busy || !ti->doc->root) return;
  FieldWatch alive(ti, nullptr);  // the rule at the top: user code may destroy the runtime
  ti->busy = true;
  if (sync_focus(ti, false) == Kept::Nothing) return;
  if (IW_UNLIKELY(ti->ime_seam_lost) && seam_deliver_lost(ti) == Kept::Nothing) return;
  u64 now = clock(ti);
  autoscroll_step(ti, now);
  if (!alive.ti) return;
  TextField* f = focused_field(ti);
  if (f && f->reveal) {
    Kept k = reveal(ti, f);
    if (k == Kept::Nothing) return;
    if (k == Kept::NoField) f = focused_field(ti);
  }
  if (f) {
    if (ti->blink_at && now >= ti->blink_at) {
      damage_caret(ti, f);
      u64 t = now >= f->blink_from ? now - f->blink_from : 0;
      u64 n = next_at(ti, t);
      ti->blink_at = n ? f->blink_from + n : 0;
    }
    // The candidate window follows the caret wherever it went: edits and moves, and scrolling,
    // resizing and layout shifts too (the platform hears only of changes).
    if (ti->ime_on && ti->host.ime_rect) publish_ime_rect(ti, caret_window(ti, f));
  } else if (IW_UNLIKELY(ti->ime_seam) && ti->ime_on && ti->host.ime_rect) {
    // A custom element's caret, pulled after layout: it follows scrolling without a render.
    Rect c;
    Kept k = seam_caret(ti, ti->ime_seam, &c);
    if (k == Kept::Nothing) return;
    if (k == Kept::Field) publish_ime_rect(ti, c);
  }
  // Rejected edits are told apart from the app's values until the frame after the edit (its render).
  if (ti->marked) {
    if (ti->marked->text_field()) ti->marked->text_field()->marked = false;
    ti->marked = nullptr;
  }
  ti->pending = false;
  ti->busy = false;
  input_detail::drain_results(ti);
}

bool text_input_pending(const TextInput* ti) {
  using namespace tix;
  if (ti->pending) return true;
  // The focus moved (events, Ui::focus, a removed element) and sync_focus has not seen it yet: the
  // control it left commits (Change) and its caret goes, the new one shows its caret. A focus change
  // restyles only controls whose styles test focus, so this frame is asked for here.
  if (ti->doc) {
    if (focused_control(ti->doc) != ti->focus) return true;
  }
  u64 now = tix::clock(ti);
  if (ti->blink_at && ti->blink_at <= now) return true;
  return ti->scroll_at && ti->scroll_at <= now;
}

u64 text_input_wake_at(const TextInput* ti) {
  u64 a = ti->blink_at, b = ti->scroll_at;
  if (!a) return b;
  if (!b) return a;
  return min(a, b);
}

MeasuredText text_input_measure(TextInput* ti, Element* el, f32 width) {
  MeasuredText m;
  TextField* f = text_field(ti, el);
  if (!f || !f->built) return m;
  text::TextBlock* b = &f->block;
  f32 w = text::text_block_max_content(b) + tix::caret_width(ti);  // the caret fits after the text
  if (!f->multiline || width < 0) {
    m.size = {w, text::text_block_height_at(b, -1)};
  } else {
    m.size = {min(w, width), text::text_block_height_at(b, width)};
  }
  // Fields neither clamp nor trim, so every paragraph is whole line boxes of the block's line height
  // (one when empty): its height counts them without visiting the paragraphs.
  f32 lh = b->paras.len ? b->paras[0].layout->line_height : 0;
  if (lh > 0) m.lines = (u32)(m.size.y / lh + 0.5f);
  if (b->paras.len) m.baseline = b->paras[0].layout->half_leading + b->paras[0].layout->ascent;
  return m;
}

void text_input_draw(TextInput* ti, const ContentPaint& cp) {
  using namespace tix;
  Element* el = cp.el;
  TextField* f = text_field(ti, el);
  if (!f || !f->built) return;
  gpu::DrawList* dl = cp.dl;
  f32 s = cp.scale;
  const Style& st = *el->style;
  const LayoutStyle& l = st.layout;
  f32 ref = el->parent ? el->parent->rect.w() : el->rect.w();
  Rect content = {cp.content.x0 / s, cp.content.y0 / s, cp.content.x1 / s, cp.content.y1 / s};
  Rect padding = {content.x0 - resolve(l.padding[SideLeft], ref), content.y0 - resolve(l.padding[SideTop], ref),
                  content.x1 + resolve(l.padding[SideRight], ref), content.y1 + resolve(l.padding[SideBottom], ref)};
  if (!f->multiline) {
    f32 lo, hi;
    scroll_range(ti, f, content.w(), &lo, &hi);
    f->scroll_x = clamp(f->scroll_x, lo, hi);
  }
  V2 origin = text_origin(f, content);
  Rect view = f->multiline ? padding : Rect{content.x0, padding.y0, content.x1, padding.y1};
  // Text shows inside the view only (text areas clip to their padding box, inputs across their
  // content box); paint's clip for the element is its parent's.
  u16 saved = dl->clip;
  const gpu::Clip& pc = dl->clips[saved];
  bool identity = gpu::is_identity(pc.transform);
  Rect clip = {pc.rect.x0 / s, pc.rect.y0 / s, pc.rect.x1 / s, pc.rect.y1 / s};
  f->caret_shown = {};
  if (identity) {
    Rect r = intersect(Rect{view.x0 * s, view.y0 * s, view.x1 * s, view.y1 * s}, pc.rect);
    if (r.empty()) return;
    const auto& a = pc.radius;
    f32 contour = pc.contour;
    dl->clip = dl->add_clip(r, gpu::CornerRadii::circular(a[0], a[1], a[2], a[3]));
    dl->clips[dl->clip].contour = contour;
    clip = intersect(clip, view);
  }
  Rect vis = intersect(clip, Rect{cp.damage.x0 / s, cp.damage.y0 / s, cp.damage.x1 / s, cp.damage.y1 / s});
  bool focused = el == ti->focus;
  bool active = ti->window_active;
  const TextSelection& sel = f->edit.sel;
  Color text_color = f->shows == FieldShows::Placeholder ? st.text.placeholder : st.text.color;
  auto fade = [&](Color c) {
    if (cp.opacity < 1) c.a = (u8)((f32)c.a * cp.opacity + 0.5f);
    return c;
  };
  // Selection.
  text::TextSpan span;
  bool selected = focused && !sel.collapsed() && f->shows != FieldShows::Placeholder && !f->ime.active;
  if (selected && !vis.empty()) {
    Color bg = st.text.selection_bg.a ? st.text.selection_bg : platform_selection_background(active);
    Color fg = st.text.selection_fg.a ? st.text.selection_fg : platform_selection_foreground(text_color, active);
    u32 d0 = to_display(f, sel.start()), d1 = to_display(f, sel.end());
    ti->rects.clear();
    text::text_block_selection(&f->block, d0, d1, vis.y0 - origin.y - f->block.line_height,
                               vis.y1 - origin.y + f->block.line_height, &ti->rects);
    for (Rect& r : ti->rects) r = translate(r, origin);
    paint_selection(dl, ti->rects.slice(), s, fade(bg));
    span = {d0, d1, fade(fg)};
  }
  // Text.
  text::TextDraw d;
  text::text_draw_style(st, &d);
  d.color = fade(text_color);
  d.decoration_color = fade(d.decoration_color);
  d.scale = s;
  d.origin = origin;
  d.clip = vis;
  if (selected && span.color.a && !(span.color == d.color)) d.spans = {&span, 1};
  if (!vis.empty()) text::text_block_draw(&f->block, dl, ti->atlas, ti->atlas->texture, d);
  // Preedit clause underlines.
  if (f->ime.active && f->ime.text.len() && !vis.empty()) {
    Color uc = fade(st.text.color);
    const text::TextLayout* t0 = f->block.paras.len ? f->block.paras[0].layout : nullptr;
    f32 base = t0 ? t0->half_leading + t0->ascent : 0;
    platform::ImeSegment whole = {0, (u32)f->ime.text.len(), platform::ImeStyle::Input};
    Slice<const platform::ImeSegment> clauses = f->ime.clauses.len ? f->ime.clauses.slice() : Slice<const platform::ImeSegment>(&whole, 1);
    for (const platform::ImeSegment& c : clauses) {
      ti->rects.clear();
      text::text_block_selection(&f->block, f->ime.at + c.start, f->ime.at + c.end, -1e30f, 1e30f, &ti->rects);
      for (const Rect& r : ti->rects) paint_composition_underline(dl, translate(r, origin), origin.y + r.y0 + base, s, c.style, uc);
    }
  }
  // Caret.
  u64 now = clock(ti);
  if (caret_shows(ti, f, now)) {
    Rect c = display_caret_at(ti, f, origin, view);
    f32 a = opacity_at(ti, now >= f->blink_from ? now - f->blink_from : 0);
    Color cc = st.text.caret.a ? st.text.caret : st.text.color;
    cc.a = (u8)((f32)cc.a * min(1.0f, a) * cp.opacity + 0.5f);
    paint_caret(dl, c, s, caret_width(ti), cc);
    f->caret_shown = {c.x0, c.y0, c.x0 + caret_width(ti), c.y1};
  }
  dl->clip = saved;
}

void text_input_release(TextInput* ti, Element* el) {
  file_input_detail::cancel(ti->doc, el);
  if (ti->focus == el) {  // a control focused before its field was made too (sync_focus reads it)
    ti->focus = nullptr;
    ti->blink_at = 0;
  }
  TextField* f = el->text_field();
  if (!f) return;
  for (auto* watch = ti->field_watches; watch; watch = watch->prev)
    if (watch->field == f) watch->field = nullptr;
  if (ti->ime_owner == el || f->ime.active) {
    ti->ime_owner = nullptr;
    f->ime.active = false;
    tix::cancel_native_preedit(ti);
  }
  if (ti->drag == el) {
    ti->drag = nullptr;
    ti->scroll_at = 0;
  }
  if (ti->marked == el) ti->marked = nullptr;
  if (el->text.ptr == tix::value_of(f).ptr) el->text = {};
  text::text_block_free(&f->block);
  heap_delete(f);
  el->set_text_field(nullptr);
}

// ---------------------------------------------------------------------------------------------
// Fields

TextField* text_field(TextInput* ti, Element* el) { return tix::field_of(ti, el); }

bool text_field_select(TextInput* ti, Element* el, u32 anchor, u32 focus) {
  if (file_input_detail::matches(el)) return false;
  TextField* f = text_field(ti, el);
  if (!f) return false;
  u32 len = (u32)f->edit.value.len();
  Str v = tix::value_of(f);
  anchor = text::cluster_snap(v, min(anchor, len), -1);
  focus = text::cluster_snap(v, min(focus, len), -1);
  return tix::set_selection(ti, f, text_range(anchor, focus)) == Kept::Field;
}

bool text_field_insert(TextInput* ti, Element* el, Str text) {
  TextField* f = text_field(ti, el);
  if (!f || f->ime.active) return false;
  return tix::insert_text(ti, f, text, EditKind::Paste);
}

Rect text_field_caret_rect(TextInput* ti, Element* el) {
  TextField* f = text_field(ti, el);
  if (!f) return {};
  Rect c = tix::caret_window(ti, f);
  if (c.y1 > c.y0) c.x1 = c.x0 + tix::caret_width(ti);
  return c;
}

bool text_field_caret_visible(TextInput* ti, Element* el) {
  TextField* f = text_field(ti, el);
  return f && tix::caret_shows(ti, f, tix::clock(ti));
}

TextFieldState text_field_state(TextInput* ti, Element* el) {
  TextFieldState s;
  TextField* f = text_field(ti, el);
  if (!f) return s;
  s.value = tix::value_of(f);
  s.selection_start = f->edit.sel.start();
  s.selection_end = f->edit.sel.end();
  s.backward = f->edit.sel.backward();
  s.composing = f->ime.active;
  s.composition_at = f->ime.at;
  s.composition = f->ime.text.str();
  s.caret = text_field_caret_rect(ti, el);
  return s;
}

void text_field_range_rects(TextInput* ti, Element* el, u32 from, u32 to, Array<Rect>* out) {
  out->clear();
  TextField* f = text_field(ti, el);
  tix::FieldBox fb;
  if (!f || !tix::field_box(ti, f, &fb)) return;
  u32 len = (u32)f->edit.value.len();
  from = min(from, len);
  to = min(to, len);
  if (to < from) swap(from, to);
  u32 a = tix::to_display(f, from), b = tix::to_display(f, to);
  if (a == b) {
    Rect c = translate(text::text_block_caret(&f->block, {a, false}), fb.origin);
    Rect r = {c.x0, max(c.y0, fb.view.y0), c.x0, min(c.y1, fb.view.y1)};
    if (r.y1 > r.y0 && c.x0 >= fb.view.x0 && c.x0 <= fb.view.x1) out->push(r);
    return;
  }
  text::text_block_selection(&f->block, a, b, -1e30f, 1e30f, out);
  u32 k = 0;
  for (u32 i = 0; i < out->len; i++) {
    Rect r = intersect(translate((*out)[i], fb.origin), fb.view);
    if (r.x1 > r.x0 && r.y1 > r.y0) (*out)[k++] = r;
  }
  out->resize(k);
}

u32 text_field_offset_at(TextInput* ti, Element* el, V2 pos) {
  TextField* f = text_field(ti, el);
  return f ? tix::hit_value(ti, f, pos).index : 0;
}

void text_field_line(TextInput* ti, Element* el, u32 offset, u32* start, u32* end) {
  TextField* f = text_field(ti, el);
  *start = *end = 0;
  if (!f) return;
  u32 len = (u32)f->edit.value.len();
  offset = min(offset, len);
  *end = len;
  if (!f->multiline) return;
  if (!f->built || f->shows == FieldShows::Placeholder) {
    *start = tix::paragraph_start(f, offset);
    *end = tix::paragraph_end(f, offset);
    return;
  }
  text::Caret c = {tix::to_display(f, offset), false};
  *start = tix::to_value(f, text::text_block_line_start(&f->block, c).index);
  *end = tix::to_value(f, text::text_block_line_end(&f->block, c).index);
}

template<class Emit>
static void visit_visible_text(TextInput* ti, Element* el, Emit emit) {
  TextField* f = text_field(ti, el);
  if (!f) return;
  tix::FieldBox fb;
  if (!tix::field_box(ti, f, &fb)) {
    emit(0, (u32)f->edit.value.len());
    return;
  }
  // What shows of the field: its view, within its scroll containers and the window.
  Rect view = f->multiline ? Rect{fb.view.x0, fb.content.y0, fb.view.x1, fb.content.y1} : fb.view;
  view = intersect(intersect(view, element_box(el, ti->doc).clip), Rect{0, 0, ti->doc->viewport.x, ti->doc->viewport.y});
  if (view.empty()) return;
  if (f->edit.value.len() == 0) {
    emit(0, 0);
    return;
  }
  if (!f->multiline) {
    f32 y = f->block.line_height * 0.5f;
    u32 a = tix::to_value(f, text::text_block_hit(&f->block, V2{view.x0 - fb.origin.x, y}).index);
    u32 b = tix::to_value(f, text::text_block_hit(&f->block, V2{view.x1 - fb.origin.x, y}).index);
    emit(min(a, b), max(a, b));
    return;
  }
  view = translate(view, {-fb.origin.x, -fb.origin.y});
  auto& block = f->block;
  text::detail::GraphemeCursor source;
  Array<text::detail::SourceSpan> spans;
  for (u32 i = text::text_block_para_at_y(&block, view.y0); i < block.paras.len; ++i) {
    const auto& para = block.paras[i];
    if (para.top >= view.y1) break;
    if (para.top + para.height <= view.y0) continue;
    auto* layout = text::text_block_lines(&block, i);
    if (layout->line_height <= 0) continue;
    u32 count = max(1u, layout->lines.len);
    u32 line = (u32)clamp(floorf((view.y0 - para.top) / layout->line_height), 0.0f, (f32)count);
    for (; line < count && para.top + line * layout->line_height < view.y1; ++line) {
      bool separator = line + 1 == count && i + 1 < block.paras.len;
      spans.clear();
      text::detail::clipped_line(layout, line, view.x0, view.x1, separator, &spans);
      for (const auto& span : spans) {
        u32 a = tix::to_value(f, para.start + span.from);
        u32 b = tix::to_value(f, para.start + span.to);
        if (a < b && layout->params.transform != TextTransform::None) {
          // A transformed display cluster can cover only part of the original value's grapheme.
          Str value = tix::value_of(f);
          a = source.snap(value, a, -1);
          b = source.snap(value, b, 1);
        }
        emit(a, b);
      }
    }
  }
}

void text_input_detail::visible_ranges(TextInput* ti, Element* el, Array<VisibleSpan>* out) {
  out->clear();
  visit_visible_text(ti, el, [&](u32 a, u32 b) {
    if (out->len && a <= out->last().to) out->last().to = max(out->last().to, b);
    else out->push({a, b});
  });
}

void text_field_visible(TextInput* ti, Element* el, u32* from, u32* to) {
  *from = *to = 0;
  bool first = true;
  visit_visible_text(ti, el, [&](u32 a, u32 b) {
    if (first) *from = a;
    first = false;
    *to = b;
  });
}

TextReveal text_field_reveal(TextInput* ti, Element* el, u32 from, u32 to, bool align_to_top) {
  TextField* f = text_field(ti, el);
  tix::FieldBox fb;
  if (!f || !tix::field_box(ti, f, &fb)) return TextReveal::NoLayout;
  u32 len = (u32)f->edit.value.len();
  from = min(from, len);
  to = min(to, len);
  if (to < from) swap(from, to);
  // Scrolling runs Scroll handlers (call-outs): when they take the field (its element going takes
  // it too) or the runtime, there is nothing to show.
  // The edge to show: the range's start (its first line), else its end (its last line).
  text::Caret edge = align_to_top ? text::Caret{tix::to_display(f, from), false} : text::Caret{tix::to_display(f, to), to > from};
  if (f->shows == FieldShows::Placeholder) edge = {0, false};
  Rect c = translate(text::text_block_caret(&f->block, edge), fb.origin);
  if (!f->multiline) {
    Rect a = translate(text::text_block_caret(&f->block, {tix::to_display(f, from), false}), fb.origin);
    Rect b = translate(text::text_block_caret(&f->block, {tix::to_display(f, to), to > from}), fb.origin);
    f32 cw = tix::caret_width(ti), w = fb.content.w();
    f32 x0 = min(a.x0, b.x0) - fb.content.x0, x1 = max(a.x0, b.x0) - fb.content.x0;
    f32 lo, hi;
    tix::scroll_range(ti, f, w, &lo, &hi);
    f32 sx = clamp(f->scroll_x + (align_to_top ? x0 : x1 + cw - w), lo, hi);
    if (sx != f->scroll_x) {
      f->scroll_x = sx;
      tix::damage_field(ti, f);
    }
    Kept k = tix::call_out(ti, f, [&] { scroll_rect_into_view(el, fb.view, align_to_top ? ScrollAlign::Start : ScrollAlign::End); });
    return k == Kept::Field ? TextReveal::Shown : TextReveal::Cancelled;
  }
  Rect l = translate(tix::line_box(f, {c.x0, c.y0 - fb.origin.y, c.x1, c.y1 - fb.origin.y}), {0, fb.origin.y});
  f32 dy = align_to_top ? l.y0 - fb.content.y0 : l.y1 - fb.content.y1;
  V2 was = el->scroll();
  if (dy != 0) {
    bool scrolled = false;
    if (tix::scroll_field(ti, f, was + V2{0, dy}, &scrolled) != Kept::Field) return TextReveal::Cancelled;
    if (scrolled) l = translate(l, {0, was.y - el->scroll().y});
  }
  // Then the page around it (a field that grows with its text does not scroll itself).
  Rect line = {fb.view.x0, l.y0, fb.view.x1, l.y1};
  Kept k = tix::call_out(ti, f, [&] { scroll_rect_into_view(el, line, align_to_top ? ScrollAlign::Start : ScrollAlign::End); });
  return k == Kept::Field ? TextReveal::Shown : TextReveal::Cancelled;
}
}  // namespace iw::ui
