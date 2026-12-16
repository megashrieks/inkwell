// Headless testing toolkit (ui/testing.h): queries, user events with a minimal dispatch, fake
// timers, tree dumps.
#include "ui/testing.h"
#include "ui/images.h"
#include "ui/diagnostics_internal.h"
#include "ui/static_selection_internal.h"
#include "base/diagnostics_internal.h"

#include <stdio.h>

namespace iw::ui::testing {

using platform::Key;

namespace {

using detail::kTagNames;

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

// Collapses whitespace runs into one space and trims (testing-library's default normalizer).
void normalize(Str s, String* out) {
  out->clear();
  bool space = false;
  for (char c : s) {
    if (is_space(c)) {
      space = out->len() > 0;
      continue;
    }
    if (space) out->append(' ');
    space = false;
    out->append(c);
  }
}

bool matches(Str actual, Str wanted, Match m) {
  String a, w;
  normalize(actual, &a);
  normalize(wanted, &w);
  if (m == Match::Exact) return a.str() == w.str();
  return find(a.str(), w.str()) >= 0;
}

// Text elements without classes are text nodes (ui/dom.h is_text_node): part of their parent's text.

bool is_hidden(const Element* el) {
  if (find_attr(el, "hidden")) return true;
  const Attr* a = find_attr(el, "aria-hidden");
  return a && a->value == Str("true");
}

bool inaccessible(const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (is_hidden(p)) return true;
  return false;
}

void collect_text(const Element* el, String* out, bool skip_hidden) {
  if (skip_hidden && is_hidden(el)) return;
  if (el->tag == Tag::Text) {
    out->append(el->text);
    return;
  }
  for (const Element* c = el->first; c; c = c->next) collect_text(c, out, skip_hidden);
}

// Own text: the text of a styled text element, else of the direct text-node children.
void own_text(const Element* el, String* out) {
  out->clear();
  if (el->tag == Tag::Text) {
    out->append(el->text);
    return;
  }
  for (const Element* c = el->first; c; c = c->next)
    if (is_text_node(c)) out->append(c->text);
}

const Element* document_root(const Element* el) {
  while (el->parent) el = el->parent;
  return el;
}

const Element* find_by_id(const Element* root, Str id) {
  if (const Attr* a = find_attr(root, "id"))
    if (a->value == id) return root;
  for (const Element* c = root->first; c; c = c->next)
    if (const Element* f = find_by_id(c, id)) return f;
  return nullptr;
}

bool is_labelable(const Element* el) {
  return el->tag == Tag::Input || el->tag == Tag::TextArea || el->tag == Tag::Button;
}

const Element* first_labelable(const Element* el) {
  for (const Element* c = el->first; c; c = c->next) {
    if (is_labelable(c)) return c;
    if (const Element* f = first_labelable(c)) return f;
  }
  return nullptr;
}

// The control a label element labels.
const Element* labelled_control(const Element* label) {
  if (const Attr* f = find_attr(label, "for")) return find_by_id(document_root(label), f->value);
  return first_labelable(label);
}

void append_escaped(String& o, Str s) {
  for (char c : s) {
    if (c == '"' || c == '\\') o.append('\\');
    if (c == '\n') {
      o.append("\\n");
      continue;
    }
    o.append(c);
  }
}

void dump(String& o, const Element* el, u32 depth) {
  for (u32 i = 0; i < depth; i++) o.append("  ");
  if (is_text_node(el)) {
    o.append('"');
    append_escaped(o, el->text);
    o.append("\"\n");
    return;
  }
  o.append('<');
  o.append(cstr(kTagNames[(u32)el->tag]));
  if (!el->classes.empty()) {
    o.append(" class=\"");
    append_escaped(o, el->classes);
    o.append('"');
  }
  for (const Attr& a : el->attrs()) {
    o.append(' ');
    o.append(a.name);
    if (!a.value.empty()) {
      o.append("=\"");
      append_escaped(o, a.value);
      o.append('"');
    }
  }
  if ((el->tag == Tag::Input || el->tag == Tag::TextArea) && !el->text.empty()) {
    o.append(" value=\"");
    append_escaped(o, el->text);
    o.append('"');
  }
  if (el->tag == Tag::Icon) o.appendf(" icon=%u", el->icon);
  if (el->tag == Tag::Text) {
    o.append('>');
    append_escaped(o, el->text);
    o.append("</text>\n");
    return;
  }
  if (!el->first) {
    o.append(" />\n");
    return;
  }
  o.append(">\n");
  for (const Element* c = el->first; c; c = c->next) dump(o, c, depth + 1);
  for (u32 i = 0; i < depth; i++) o.append("  ");
  o.append("</");
  o.append(cstr(kTagNames[(u32)el->tag]));
  o.append(">\n");
}

// ---- Queries

enum class By : u8 { Text, Role, Label, Placeholder, TestId };

struct Query {
  By by;
  Str text;
  Match m = Match::Exact;
  Role role = Role::None;
};

void describe(String& o, const Query& q) {
  const char* how = q.m == Match::Substring ? " containing" : "";
  switch (q.by) {
    case By::Text: o.appendf("text%s \"%.*s\"", how, (int)q.text.len(), q.text.ptr); break;
    case By::Role:
      o.append("role ");
      o.append(role_name(q.role));
      if (!q.text.empty()) o.appendf(" named%s \"%.*s\"", how, (int)q.text.len(), q.text.ptr);
      break;
    case By::Label: o.appendf("label text%s \"%.*s\"", how, (int)q.text.len(), q.text.ptr); break;
    case By::Placeholder: o.appendf("placeholder%s \"%.*s\"", how, (int)q.text.len(), q.text.ptr); break;
    case By::TestId: o.appendf("test id \"%.*s\"", (int)q.text.len(), q.text.ptr); break;
  }
}

void add_unique(Array<Element*>* out, const Element* el) {
  for (Element* e : *out)
    if (e == el) return;
  out->push((Element*)el);
}

bool labelled_by_text(const Element* el, const Query& q) {
  if (const Attr* a = find_attr(el, "aria-label"))
    if (matches(a->value, q.text, q.m)) return true;
  if (const Attr* a = find_attr(el, "aria-labelledby")) {
    String text;
    const Element* root = document_root(el);
    Str ids = a->value;
    usize i = 0;
    while (i < ids.len()) {
      while (i < ids.len() && is_space(ids[i])) i++;
      usize start = i;
      while (i < ids.len() && !is_space(ids[i])) i++;
      if (i == start) break;
      if (const Element* t = find_by_id(root, sub(ids, start, i - start))) {
        if (text.len()) text.append(' ');
        collect_text(t, &text, false);
      }
    }
    if (text.len() && matches(text.str(), q.text, q.m)) return true;
  }
  return false;
}

void visit(const Element* el, const Query& q, Array<Element*>* out) {
  bool text_node = is_text_node(el);
  switch (q.by) {
    case By::Text: {
      if (text_node) break;
      String own;
      own_text(el, &own);
      if (own.len() && matches(own.str(), q.text, q.m)) out->push((Element*)el);
      break;
    }
    case By::Role:
      if (text_node || role_of(el) != q.role || inaccessible(el)) break;
      if (q.text.empty() || matches(accessible_name(el).str(), q.text, q.m)) out->push((Element*)el);
      break;
    case By::Label:
      if (el->tag == Tag::Label) {
        String text;
        collect_text(el, &text, false);
        if (matches(text.str(), q.text, q.m))
          if (const Element* c = labelled_control(el)) add_unique(out, c);
      }
      if (!text_node && el->tag != Tag::Label && labelled_by_text(el, q)) add_unique(out, el);
      break;
    case By::Placeholder:
      if (const Attr* a = find_attr(el, "placeholder"))
        if (matches(a->value, q.text, q.m)) out->push((Element*)el);
      break;
    case By::TestId:
      if (const Attr* a = find_attr(el, "data-testid"))
        if (a->value == q.text) out->push((Element*)el);
      break;
  }
  for (const Element* c = el->first; c; c = c->next) visit(c, q, out);
}

Array<Element*> find_all(const Queries& qs, const Query& q) {
  Array<Element*> out;
  if (Element* root = qs.root()) visit(root, q, &out);
  return out;
}

Element* find_one(const Queries& qs, const Query& q, bool required) {
  Array<Element*> all = find_all(qs, q);
  if (all.len == 1) return all[0];
  if (!qs.screen) return all.len ? all[0] : nullptr;
  String what;
  describe(what, q);
  if (all.len == 0) {
    if (required) qs.screen->fail("unable to find an element by %s in:\n%s", what.c_str(), qs.screen->debug(qs.root()).c_str());
    return nullptr;
  }
  qs.screen->fail("found %u elements by %s (use get_all_by_* or a narrower query)", all.len, what.c_str());
  return nullptr;
}

Array<Element*> find_many(const Queries& qs, const Query& q, bool required) {
  Array<Element*> all = find_all(qs, q);
  if (required && !all.len && qs.screen) {
    String what;
    describe(what, q);
    qs.screen->fail("unable to find any element by %s in:\n%s", what.c_str(), qs.screen->debug(qs.root()).c_str());
  }
  return all;
}

// ---- Events

bool is_text_control(const Element* el) { return el && (el->tag == Tag::Input || el->tag == Tag::TextArea); }

// The key that types a code point (letters, digits, space, line feed, tab), Unknown for the rest.
Key key_for(u32 cp, u8* mods) {
  *mods = 0;
  if (cp >= 'a' && cp <= 'z') return (Key)((u32)Key::A + (cp - 'a'));
  if (cp >= 'A' && cp <= 'Z') {
    *mods = platform::ModShift;
    return (Key)((u32)Key::A + (cp - 'A'));
  }
  if (cp >= '0' && cp <= '9') return (Key)((u32)Key::Num0 + (cp - '0'));
  if (cp == ' ') return Key::Space;
  if (cp == '\n') return Key::Enter;
  if (cp == '\t') return Key::Tab;
  return Key::Unknown;
}

}  // namespace

bool is_disabled(const Element* el) {
  if (!el) return false;
  if (el->state & StateDisabled) return true;
  const Attr* aria = find_attr(el, "aria-disabled");
  return aria && aria->value == Str("true");
}

Str value(const Element* el) { return is_text_control(el) ? el->text : Str(); }

String text_content(const Element* el) {
  String out;
  if (el) collect_text(el, &out, false);
  return out;
}

String accessible_name(const Element* el) {
  String out;
  access_name(nullptr, el, &out);
  return out;
}

// ------------------------------------------------------------------------------------------
// Queries

Element* Queries::root() const { return scope ? scope : (screen ? screen->doc.root : nullptr); }

Element* Queries::get_by_text(Str text, Match m) const { return find_one(*this, Query{By::Text, text, m}, true); }
Element* Queries::query_by_text(Str text, Match m) const { return find_one(*this, Query{By::Text, text, m}, false); }
Array<Element*> Queries::get_all_by_text(Str text, Match m) const { return find_many(*this, Query{By::Text, text, m}, true); }
Array<Element*> Queries::query_all_by_text(Str text, Match m) const {
  return find_many(*this, Query{By::Text, text, m}, false);
}

Element* Queries::get_by_role(Role role, Str name, Match m) const {
  return find_one(*this, Query{By::Role, name, m, role}, true);
}
Element* Queries::query_by_role(Role role, Str name, Match m) const {
  return find_one(*this, Query{By::Role, name, m, role}, false);
}
Array<Element*> Queries::get_all_by_role(Role role, Str name, Match m) const {
  return find_many(*this, Query{By::Role, name, m, role}, true);
}
Array<Element*> Queries::query_all_by_role(Role role, Str name, Match m) const {
  return find_many(*this, Query{By::Role, name, m, role}, false);
}

Element* Queries::get_by_label_text(Str text, Match m) const { return find_one(*this, Query{By::Label, text, m}, true); }
Element* Queries::query_by_label_text(Str text, Match m) const {
  return find_one(*this, Query{By::Label, text, m}, false);
}

Element* Queries::get_by_placeholder(Str text, Match m) const {
  return find_one(*this, Query{By::Placeholder, text, m}, true);
}
Element* Queries::query_by_placeholder(Str text, Match m) const {
  return find_one(*this, Query{By::Placeholder, text, m}, false);
}

Element* Queries::get_by_test_id(Str id) const { return find_one(*this, Query{By::TestId, id}, true); }
Element* Queries::query_by_test_id(Str id) const { return find_one(*this, Query{By::TestId, id}, false); }

// ------------------------------------------------------------------------------------------
// Screen

Screen::Screen() : rt(RuntimeOptions{.now = [this] { return clock; }}), doc(rt.doc), ui(rt.ui) { init({}); }

Screen::Screen(const ScreenOptions& o)
    : rt(RuntimeOptions{.fonts = o.fonts, .now = [this] { return clock; }}), doc(rt.doc), ui(rt.ui) {
  init(o);
}

void Screen::init(const ScreenOptions& o) {
  screen = this;
  Screen* self = this;
  rt.request_frame = [self] { self->frames_requested++; };
  rt.on_chrome = [self](const platform::WindowChrome&) { self->chrome_changes++; };
  rt.on_hit_regions = [self](Slice<const platform::HitRegion> r) {
    self->hit_regions.clear();
    self->hit_regions.append(r.data, (u32)r.len);
    self->hit_region_changes++;
  };
  rt.on_window_command = [self](WindowCommand c, V2) { self->window_commands.push(c); };
  rt.options.instant_animations = !o.animate;
  TextInputHost& h = rt.text_input.host;
  h.ime_rect = [self](Rect r) {
    self->ime_rect = r;
    self->ime_rect_calls++;
  };
  h.ime_enabled = [self](bool on) { self->ime_enabled = on; };
  h.ime_finish = [self](bool) { self->ime_finishes++; };
  h.clipboard_write = [self](Str t, platform::Selection s) {
    String& c = s == platform::Selection::Primary ? self->primary : self->clipboard;
    c.clear();
    c.append(t);
    return true;
  };
  h.clipboard_read = [self](Arena& a, Str* out, platform::Selection s) {
    const String& c = s == platform::Selection::Primary ? self->primary : self->clipboard;
    char* p = arena_array<char>(a, c.len() + 1);
    memcpy(p, c.c_str(), c.len() + 1);
    *out = Str(p, c.len());
    return true;
  };
  fail_unknown_ = o.fail_on_unknown_classes;
  detail::set_unknown_class_sink(&doc, [self](const Element* el, const ClassSet* set) { self->collect_unknown(el, set); });
  // Image results apply when act() waits for them (images_wait), never in between: deterministic.
  doc.manual_images = true;
  if (o.pixels) canvas = gpu::create_cpu_backend(nullptr);
  rt.resize(o.viewport, o.scale);
  if (canvas) canvas->resize({(i32)ceilf(o.viewport.x * o.scale), (i32)ceilf(o.viewport.y * o.scale)});
}

Screen::~Screen() {
  ui.unmount();  // while the canvas (the atlas texture's backend) exists
  detail::set_unknown_class_sink(&doc, {});
  if (fail_unknown_ && !unknown_.empty()) {
    String message("unknown classes:");
    const u32 shown = min(unknown_.len, 8u);
    for (u32 i = 0; i < shown; i++) {
      const UnknownClass& hit = unknown_[i];
      message.append(" ");
      message.append(hit.token);
      if (!hit.component.empty()) {
        message.append(" in ");
        message.append(hit.component);
      }
      message.append(';');
    }
    if (shown != unknown_.len) message.appendf(" %u more (see unknown_classes())", unknown_.len - shown);
    if (!on_error) IW_PANIC("ui testing: %s", message.c_str());
    fail("%s", message.c_str());
  }
  rt.detach_backend(canvas);
  heap_delete(canvas);
}

void Screen::collect_unknown(const Element* el, const ClassSet* set) {
  ArenaScope scope(scratch());
  Str* tokens = arena_array<Str>(scratch(), set->token_count);
  u32 count = classes_unknown(set, tokens, set->token_count);
  String owner;
#if IW_DEBUG
  detail::append_element_attribution(owner, el);
#else
  (void)el;
#endif
  Str attribution = owner.str();
  unknown_text_.push(move(owner));
  for (u32 i = 0; i < count; i++) {
    unknown_text_.push(String(tokens[i]));
    unknown_.push({unknown_text_.last().str(), attribution});
  }
}

void Screen::element_removed(Element* el) { rt.element_destroyed(el); }

#if IW_DEBUG
// The short spelling starts after the last outer scope separator, not one inside <app::Item>.
static Str short_render_name(Str name) {
  usize start = 0, depth = 0;
  for (usize i = 0; i < name.len(); ++i) {
    if (name[i] == '<') ++depth;
    else if (name[i] == '>' && depth) --depth;
    else if (!depth && name[i] == ':' && i + 1 < name.len() && name[i + 1] == ':') start = i + 2;
  }
  return sub(name, start);
}
bool Screen::expect_rendered(Slice<const Str> names) const {
  auto entries = ui.render_log();
  for (usize i = 0; i < max(names.len, entries.len); ++i) {
    Str wanted = i < names.len ? names[i] : Str("<end>");
    Str actual = i < entries.len ? entries[i].component : Str("<end>");
    if (i < names.len && i < entries.len && (wanted == actual || wanted == short_render_name(actual))) continue;
    fail("expect_rendered: entry %zu expected %.*s, got %.*s; check ui.render_log()", i,
         (int)wanted.len(), wanted.ptr, (int)actual.len(), actual.ptr);
    return false;
  }
  return true;
}
#else
void Screen::mount(Node* (*fn)()) {
  rt.mount(fn);
  act();
}
#endif

void Screen::fail(const char* format, ...) const {
  va_list args;
  va_start(args, format);
  last_error.clear();
  last_error.vappendf(format, args);
  va_end(args);
  errors++;
  if (on_error) on_error(last_error.c_str());
  else log_info("ui testing: %s", last_error.c_str());
}

void Screen::act() {
  for (u32 i = 0; i < 100; i++) {
    if (!rt.pending()) {
      if (hold_images || !images_busy(&doc)) return;
      images_wait(&doc);  // the decodes the last frames asked for, then the frames they need
      continue;
    }
    rt.frame(canvas);
  }
#if IW_DEBUG
  String dirty, newly_warned;
  if (detail::describe_act_loop(rt.ui, dirty, newly_warned)) {
    last_error.clear();
    last_error.appendf("act: frames keep scheduling frames: %s; check state updates in effects", dirty.c_str());
    errors++;
    if (on_error) on_error(last_error.c_str());
    else if (newly_warned.len()) {
      String warning("ui testing: act: frames keep scheduling frames: ");
      warning.append(newly_warned.str());
      warning.append("; check state updates in effects");
      diagnostics_internal::write_log(warning.c_str());
    }
    return;
  }
#endif
  fail("act: frames keep scheduling frames");
}

void Screen::load_images() {
  bool held = hold_images;
  hold_images = false;
  act();
  hold_images = held;
}

void Screen::advance(f64 ms) {
  if (!(ms > 0)) return;
  f64 ns = ms * 1e6 + 0.5;
  u64 delta = ns < 1.8e19 ? (u64)ns : ~0ull;
  u64 target = delta <= ~0ull - clock ? clock + delta : ~0ull;
  // Frames run when the runtime asks for them, in order: timers, animation frames (60 Hz while
  // something animates), a caret blink, auto-scrolling, overlay scrollbars fading out.
  for (u32 i = 0; i < 100000; i++) {
    u64 due = rt.wake_at();
    if (!due || due > target) break;
    if (due > clock) clock = due;
    act();  // due timers run in its frame
    if (rt.stats.at != clock && !rt.trim_idle(canvas)) rt.frame(canvas);  // an animation, a blink
    if (rt.wake_at() == due) break;  // nothing moved it: the final act() below covers it
  }
  clock = target;
  act();
  if (rt.anim_wake_at() && rt.stats.at != clock) rt.frame(canvas);  // the animations at the target time
}

void Screen::resize(V2 viewport, f32 scale) {
  rt.resize(viewport, scale);
  if (canvas) {
    canvas->resize({(i32)ceilf(viewport.x * scale), (i32)ceilf(viewport.y * scale)});
    rt.repaint();  // a resized canvas starts blank; its textures survive
  }
  act();
}

void Screen::system_theme(const platform::SystemTheme& theme) {
  rt.set_system_theme(theme);
  act();
}

void Screen::window_frame(const platform::WindowFrame& f) {
  rt.set_window_frame(f);
  if (doc.root) act();  // before mounting, the first frame comes with mount()
}

platform::HitArea Screen::hit_area(V2 p) const { return platform::hit_area_at(hit_regions.slice(), p); }

Queries Screen::within(Element* el) {
  if (!el) fail("within: no element");
  return Queries{this, el};
}

void Screen::dispatch(Event& e) { ui::dispatch(&doc, e); }

Rect Screen::box(const Element* el) const { return element_box(el, &doc).border; }

namespace {
Rect test_content_box(Screen& s, Element* el) {
  Rect r = element_box(el, &s.doc).padding;
  const auto& l = el->style->layout;
  f32 basis = el->parent ? el->parent->rect.w() : el->rect.w();
  return {r.x0 + resolve(l.padding[SideLeft], basis), r.y0 + resolve(l.padding[SideTop], basis),
          r.x1 - resolve(l.padding[SideRight], basis), r.y1 - resolve(l.padding[SideBottom], basis)};
}
struct LabelBand {
  f32 top = 1e30f, bottom = -1e30f;
  void line(const TextLayout& t, f32 baseline) {
    const auto* font = t.faces.len ? t.faces[0].font : nullptr;
    if (font && font->cap_height > 0) {
      top = min(top, baseline - t.params.size * font->cap_height / font->upem);
      bottom = max(bottom, baseline);
    } else {
      f32 y = baseline - t.ascent - t.half_leading;
      top = min(top, y);
      bottom = max(bottom, y + t.line_height);
    }
  }
};
void measure_label(Screen& s, Element* e, LabelBand& ink) {
  if (!e->style || e->style->layout.display == Display::None || e->style->visibility != Visibility::Visible ||
      e->style->opacity == 0) return;
  if (e->tag == Tag::Input) {
    TextField* f = text_field(&s.rt.text_input, e);
    Rect caret = text_field_caret_rect(&s.rt.text_input, e);
    if (f && f->block.paras.len && caret.h() > 0) {
      const TextLayout* t = f->block.paras[0].layout;
      ink.line(*t, caret.y0 + t->ascent);
    }
    return;
  }
  if (e->tag == Tag::Text && !e->text.empty()) {
    Rect r = test_content_box(s, e);
    TextLayout* t = s.rt.text_of(e);
    for (const auto& ln : t->lines) ink.line(*t, r.y0 + ln.baseline);
    return;
  }
  for (Element* c=e->first;c;c=c->next) {
    if (c->style && (c->style->layout.position == Position::Absolute || c->style->layout.position == Position::Fixed)) continue;
    measure_label(s,c,ink);
  }
}
}  // namespace

bool Screen::expect_text_centered(Element* el, f32 tolerance) {
  if (!el || !el->style || !(tolerance >= 0)) {
    fail("expect_text_centered: pass a mounted control and a nonnegative tolerance in logical px");
    return false;
  }
  LabelBand ink;
  measure_label(*this, el, ink);
  if (ink.top > ink.bottom) {
    fail("expect_text_centered: <%s> has no laid-out label; pass a visible text control, not an icon-only button", kTagNames[(u32)el->tag]);
    return false;
  }
  Rect r = test_content_box(*this,el);
  f32 actual = (ink.top + ink.bottom)*0.5f, expected = (r.y0+r.y1)*0.5f;
  if (abs(actual-expected) <= tolerance) return true;
  fail("expect_text_centered: <%s class='%.*s'> text center %.2f, content center %.2f (offset %+.2f, tolerance %.2f CSS px); check the control's line height and vertical alignment",
       kTagNames[(u32)el->tag],(int)el->classes.len(),el->classes.ptr,(f64)actual,(f64)expected,(f64)(actual-expected),(f64)tolerance);
  return false;
}

Color Screen::pixel(i32 x, i32 y) {
  if (!canvas) {
    fail("pixel: the screen has no canvas (ScreenOptions::pixels)");
    return {};
  }
  V2 v = doc.viewport;
  f32 fw = ceilf(v.x * doc.scale), fh = ceilf(v.y * doc.scale);
  if (!(fw > 0 && fh > 0 && fw < 2147483648.0f && fh < 2147483648.0f)) return {};
  i32 w = (i32)fw, h = (i32)fh;
  if (x < 0 || y < 0 || x >= w || y >= h) return {};
  usize bytes = (usize)w * (usize)h * 4;
  if (bytes > 0xFFFFFFFFu) return {};
  if (pixels_frame_ != rt.stats.frame || pixels_.len != (u32)bytes) {
    pixels_.resize((u32)bytes);
    pixels_frame_ = ~0ull;
    if (!canvas->read_pixels({0, 0, w, h}, pixels_.data)) return {};
    pixels_frame_ = rt.stats.frame;
  }
  usize off = ((usize)y * (usize)w + (usize)x) * 4;
  if (off + 4 > pixels_.len) return {};
  const u8* p = &pixels_[(u32)off];
  return {p[0], p[1], p[2], p[3]};
}

void Screen::send(platform::Event e) {
  e.time = clock;
  EventResult r = rt.input(e);
  (void)r;
  act();
}

bool Screen::point_on(Element* el, const char* what, V2* out) {
  if (!el) {
    fail("%s: no element", what);
    return false;
  }
  act();
  Rect vp = {0, 0, doc.viewport.x, doc.viewport.y};
  for (u32 attempt = 0; attempt < 2; attempt++) {
    ElementBox b = element_box(el, &doc);
    Rect r = intersect(intersect(b.border, b.clip), vp);
    if (!r.empty()) {
      V2 p = {(r.x0 + r.x1) * 0.5f, (r.y0 + r.y1) * 0.5f};
      HitResult h = hit_test(&doc, p);
      Element* t = h.el;
      while (t && is_text_node(t) && t != el) t = t->parent;
      for (Element* a = t; a; a = a->parent) {
        if (a != el) continue;
        *out = p;
        return true;
      }
      String who = debug(t ? t : doc.root);
      fail("%s: the element is covered at (%g, %g) by:\n%s", what, (f64)p.x, (f64)p.y, who.c_str());
      return false;
    }
    if (attempt == 0 && scroll_into_view(el)) act();  // like a user scrolling to it first
  }
  fail("%s: the element has no visible box (border box [%g %g %g %g])", what, (f64)element_box(el, &doc).border.x0,
       (f64)element_box(el, &doc).border.y0, (f64)element_box(el, &doc).border.x1, (f64)element_box(el, &doc).border.y1);
  return false;
}

void Screen::pointer_move(V2 pos) { send({.kind = platform::EventKind::MouseMove, .pos = pos}); }

void Screen::click_at(V2 pos) {
  using platform::EventKind;
  using platform::MouseButton;
  pointer_move(pos);
  send({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 1, .pos = pos});
  send({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = pos});
}

void Screen::click(Element* el) {
  V2 p;
  if (point_on(el, "click", &p)) click_at(p);
}

void Screen::pointer_down(V2 pos, platform::MouseButton button) {
  pointer_move(pos);
  send({.kind = platform::EventKind::MouseDown, .button = button, .clicks = 1, .pos = pos});
}

void Screen::pointer_up(V2 pos, platform::MouseButton button) {
  pointer_move(pos);
  send({.kind = platform::EventKind::MouseUp, .button = button, .pos = pos});
}

void Screen::drag(Element* el, V2 by, u32 steps, f64 ms) {
  V2 p;
  if (point_on(el, "drag", &p)) drag_at(p, by, steps, ms);
}

void Screen::drag_at(V2 from, V2 by, u32 steps, f64 ms) {
  pointer_down(from);
  if (!steps) steps = 1;
  for (u32 i = 1; i <= steps; i++) {
    advance(ms / steps);
    f32 t = (f32)i / (f32)steps;
    pointer_move({from.x + by.x * t, from.y + by.y * t});
  }
  V2 to = {from.x + by.x, from.y + by.y};
  send({.kind = platform::EventKind::MouseUp, .button = platform::MouseButton::Left, .pos = to});
}

void Screen::double_click(Element* el) {
  using platform::EventKind;
  using platform::MouseButton;
  V2 p;
  if (!point_on(el, "double_click", &p)) return;
  click_at(p);
  send({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = 2, .pos = p});
  send({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = p});
}

void Screen::triple_click(Element* el) {
  using platform::EventKind;
  using platform::MouseButton;
  V2 p;
  if (!point_on(el, "triple_click", &p)) return;
  click_at(p);
  for (u8 clicks = 2; clicks <= 3; clicks++) {
    send({.kind = EventKind::MouseDown, .button = MouseButton::Left, .clicks = clicks, .pos = p});
    send({.kind = EventKind::MouseUp, .button = MouseButton::Left, .pos = p});
  }
}

namespace {
// The text leaf position at byte `at` of collect_text(el): of the positions there (the end of one
// leaf is the start of the next), the first one in selectable text.
bool text_point(const Document* doc, Element* el, u32 at, static_selection::Point* out) {
  usize start = 0;
  bool found = false;
  for (Element* e = el; e;) {
    if (e->tag == Tag::Text) {
      usize len = e->text.len();
      if (at >= start && at <= start + len) {
        static_selection::Point p{e, at - start};
        if (static_selection::root_of(doc, p)) {
          *out = p;
          return true;
        }
        if (!found) *out = p;
        found = true;
      }
      start += len;
    }
    if (e->tag != Tag::Text && e->first) {
      e = e->first;
      continue;
    }
    while (e != el && !e->next) e = e->parent;
    e = e == el ? nullptr : e->next;
  }
  return found;
}
}  // namespace

bool Screen::select_text(Element* el, u32 from, u32 to) {
  if (!el) {
    fail("select_text: no element");
    return false;
  }
  act();
  static_selection::Point a, b;
  if (!text_point(&doc, el, from, &a) || !text_point(&doc, el, to, &b)) {
    fail("select_text: [%u, %u) is outside the element's text", from, to);
    return false;
  }
  if (!static_selection::select(rt, a, b) &&
      !(a.text == b.text && a.offset == b.offset && static_selection::root_of(&doc, a))) {
    act();
    fail("select_text: [%u, %u) is not text of one selectable region (UserSelect::Text or All)", from, to);
    return false;
  }
  act();
  return true;
}

String Screen::selected_text() const { return static_selection::extract(&doc); }

void Screen::hover(Element* el) {
  V2 p;
  if (point_on(el, "hover", &p)) pointer_move(p);
}

void Screen::press(Element* el, platform::MouseButton button) {
  using platform::EventKind;
  V2 p;
  if (!point_on(el, "press", &p)) return;
  pointer_move(p);
  send({.kind = EventKind::MouseDown, .button = button, .clicks = 1, .pos = p});
  send({.kind = EventKind::MouseUp, .button = button, .pos = p});
}

void Screen::unhover() { send({.kind = platform::EventKind::MouseLeave}); }

void Screen::pointer_input(platform::EventKind kind, V2 pos, const platform::PointerInfo& pointer,
                           platform::MouseButton button) {
  using platform::EventKind;
  platform::Event e{.kind = kind, .pos = pos};
  if (kind == EventKind::MouseDown || kind == EventKind::MouseUp) e.button = button;
  if (kind == EventKind::MouseDown) e.clicks = 1;
  e.pointer = pointer;
  send(e);
}

static platform::PointerInfo screen_touch_contact(u32 id) {
  return {.id = id, .type = platform::PointerType::Touch, .pressure = 0.5f};
}

void Screen::touch_down(u32 id, V2 pos) { pointer_input(platform::EventKind::MouseDown, pos, screen_touch_contact(id)); }

void Screen::touch_move(u32 id, V2 pos) { pointer_input(platform::EventKind::MouseMove, pos, screen_touch_contact(id)); }

void Screen::touch_up(u32 id, V2 pos) {
  pointer_input(platform::EventKind::MouseUp, pos, screen_touch_contact(id));
  pointer_input(platform::EventKind::MouseLeave, pos, screen_touch_contact(id));
}

void Screen::touch_cancel(u32 id, V2 pos) {
  pointer_input(platform::EventKind::MouseCancel, pos, screen_touch_contact(id));
  pointer_input(platform::EventKind::MouseLeave, pos, screen_touch_contact(id));
}
void Screen::wheel(Element* el, V2 notches) {
  V2 p;
  if (point_on(el, "wheel", &p)) send({.kind = platform::EventKind::Wheel, .pos = p, .wheel = notches});
}

void Screen::focus(Element* el) {
  if (!el) {
    fail("focus: no element");
    return;
  }
  ui::focus(&doc, el, last_input_keyboard(&doc));
  act();
}

void Screen::blur() {
  ui::blur(&doc);
  act();
}

void Screen::key(Key k, u8 mods) {
  using platform::EventKind;
  send({.kind = EventKind::KeyDown, .mods = mods, .key = k});
  send({.kind = EventKind::KeyUp, .mods = mods, .key = k});
}

void Screen::tab(bool shift) { key(Key::Tab, shift ? platform::ModShift : 0); }

void Screen::type(Element* el, Str text) {
  using platform::EventKind;
  if (!el) {
    fail("type: no element");
    return;
  }
  click(el);
  // Like user-event, typing continues the value: the caret goes to its end.
  if (doc.focus == el && is_text_control(el)) {
    u32 end = (u32)el->text.len();
    text_field_select(&rt.text_input, el, end, end);
    act();
  }
  for (usize i = 0; i < text.len();) {
    u32 cp;
    u32 used = utf8_decode(text.ptr + i, text.len() - i, &cp);
    i += used;
    u8 mods;
    Key k = key_for(cp, &mods);
    platform::Event down = {.kind = EventKind::KeyDown, .mods = mods, .key = k};
    down.time = clock;
    EventResult r = rt.input(down);
    act();
    // Control characters arrive as keys only (Enter, Tab), like platform input.
    if (!r.prevented && cp >= 0x20 && cp != 0x7F) send({.kind = EventKind::Text, .mods = mods, .codepoint = cp});
    send({.kind = EventKind::KeyUp, .mods = mods, .key = k});
  }
}
String Screen::debug(const Element* el) const {
  String o;
  if (el) {
    dump(o, el, 0);
  } else if (doc.root) {
    for (const Element* c = doc.root->first; c; c = c->next) dump(o, c, 0);
  }
  return o;
}

}  // namespace iw::ui::testing
