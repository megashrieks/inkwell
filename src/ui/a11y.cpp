// Accessibility tree (ui/a11y.h): roles, names, states and values computed from the elements, the
// accessible tree's navigation, actions, and the nodes that tell what changed between frames.
#include "ui/a11y.h"

#include "text/boundaries.h"
#include "ui/events.h"
#include "ui/text_input.h"

namespace iw::ui {

namespace a11y_detail {

const char* const kAccessRoleNames[] = {
    "",           "alert",      "alertdialog", "application", "article",     "banner",       "blockquote",
    "button",     "caption",    "cell",        "checkbox",    "code",        "columnheader", "combobox",
    "complementary", "contentinfo", "definition", "dialog",   "document",    "feed",         "figure",
    "form",       "grid",       "gridcell",    "group",       "heading",     "img",          "link",
    "list",       "listbox",    "listitem",    "log",         "main",        "marquee",      "math",
    "menu",       "menubar",    "menuitem",    "menuitemcheckbox", "menuitemradio", "meter", "navigation",
    "note",       "option",     "paragraph",   "progressbar", "radio",       "radiogroup",   "region",
    "row",        "rowgroup",   "rowheader",   "scrollbar",   "search",      "searchbox",    "separator",
    "slider",     "spinbutton", "status",      "switch",      "tab",         "tablist",      "tabpanel",
    "table",      "term",       "text",        "textbox",     "timer",       "toolbar",      "tooltip",
    "tree",       "treegrid",   "treeitem",
};
static_assert(IW_COUNT(kAccessRoleNames) == (usize)Role::Count, "a name per role");

const char* const kAccessEventNames[] = {
    "focus",   "name",     "description", "value",    "range",         "toggle",       "expand",
    "selected", "enabled", "states",      "children", "live",          "alert",        "text-selection",
    "text-changed", "menu-opened", "menu-closed",
};
static_assert(IW_COUNT(kAccessEventNames) == (usize)AccessEventType::Count, "a name per event");

constexpr u16 kAccessDirty = DirtyAccess | DirtyAccessBelow | DirtyAccessKids;

IW_INLINE bool ax_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

bool ax_blank(Str s) {
  for (char c : s)
    if (!ax_space(c)) return false;
  return true;
}

Str ax_attr_value(const Element* el, Str name) {
  const Attr* a = find_attr(el, name);
  return a ? a->value : Str();
}

bool ax_attr_true(const Element* el, Str name) {
  const Attr* a = find_attr(el, name);
  return a && a->value == Str("true");
}

// ASCII case-insensitive equality (attribute values like "True", "Polite").
bool ax_same_ci(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z') x = (char)(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = (char)(y - 'A' + 'a');
    if (x != y) return false;
  }
  return true;
}

// Whitespace-separated tokens of an attribute value: f(token) until it returns true.
template<typename F> bool ax_each_token(Str s, F&& f) {
  usize i = 0;
  while (i < s.len()) {
    while (i < s.len() && ax_space(s[i])) i++;
    usize start = i;
    while (i < s.len() && !ax_space(s[i])) i++;
    if (i > start && f(sub(s, start, i - start))) return true;
  }
  return false;
}

Role ax_role_by_name(Str name) {
  for (u32 i = 1; i < (u32)Role::Count; i++)
    if (ax_same_ci(name, cstr(kAccessRoleNames[i]))) return (Role)i;
  if (ax_same_ci(name, "image")) return Role::Img;
  return Role::Count;  // unknown
}

bool ax_text_control(const Element* el) { return el->tag == Tag::Input || el->tag == Tag::TextArea; }

Str ax_input_type(const Element* el) {
  const Attr* t = find_attr(el, "type");
  return t ? t->value : Str("text");
}

bool ax_is_password(const Element* el) { return el->tag == Tag::Input && ax_same_ci(ax_input_type(el), "password"); }

// Inputs that are not text controls in HTML (checkbox, radio, buttons, range...).
bool ax_input_is_text(const Element* el) {
  if (el->tag == Tag::TextArea) return true;
  if (el->tag != Tag::Input) return false;
  Str t = ax_input_type(el);
  return !(ax_same_ci(t, "checkbox") || ax_same_ci(t, "radio") || ax_same_ci(t, "button") || ax_same_ci(t, "submit") ||
           ax_same_ci(t, "reset") || ax_same_ci(t, "image") || ax_same_ci(t, "range") || ax_same_ci(t, "hidden") ||
           ax_same_ci(t, "file") || ax_same_ci(t, "color"));
}

Role ax_implicit_role(const Element* el) {
  switch (el->tag) {
    case Tag::Text: return Role::Text;
    case Tag::Button: return Role::Button;
    case Tag::A: return find_attr(el, "href") ? Role::Link : Role::None;
    case Tag::Input: {
      Str type = ax_input_type(el);
      if (ax_same_ci(type, "checkbox")) return Role::Checkbox;
      if (ax_same_ci(type, "radio")) return Role::Radio;
      if (ax_same_ci(type, "button") || ax_same_ci(type, "submit") || ax_same_ci(type, "reset") || ax_same_ci(type, "image")) return Role::Button;
      if (ax_same_ci(type, "range")) return Role::Slider;
      if (ax_same_ci(type, "number")) return Role::SpinButton;
      if (ax_same_ci(type, "search")) return Role::SearchBox;
      if (ax_same_ci(type, "text") || ax_same_ci(type, "email") || ax_same_ci(type, "tel") || ax_same_ci(type, "url") || type.empty())
        return Role::Textbox;
      return Role::None;
    }
    case Tag::TextArea: return Role::Textbox;
    case Tag::H1:
    case Tag::H2:
    case Tag::H3:
    case Tag::H4:
    case Tag::H5:
    case Tag::H6: return Role::Heading;
    case Tag::Ul:
    case Tag::Ol: return Role::List;
    case Tag::Li: return Role::ListItem;
    case Tag::Nav: return Role::Navigation;
    case Tag::Main: return Role::Main;
    case Tag::Header: return Role::Banner;
    case Tag::Footer: return Role::ContentInfo;
    case Tag::Aside: return Role::Complementary;
    case Tag::Section:
      return find_attr(el, "aria-label") || find_attr(el, "aria-labelledby") ? Role::Region : Role::None;
    case Tag::Article: return Role::Article;
    case Tag::Form: return Role::Form;
    case Tag::Dialog: return Role::Dialog;
    case Tag::Img: {
      const Attr* alt = find_attr(el, "alt");
      return alt && alt->value.empty() ? Role::None : Role::Img;
    }
    case Tag::Icon:
      return find_attr(el, "aria-label") || find_attr(el, "aria-labelledby") ? Role::Img : Role::None;
    case Tag::Hr: return Role::Separator;
    case Tag::Table: return Role::Table;
    case Tag::Caption: return Role::Caption;
    case Tag::THead:
    case Tag::TBody:
    case Tag::TFoot: return Role::RowGroup;
    case Tag::Tr: return Role::Row;
    case Tag::Th: return Role::ColumnHeader;
    case Tag::Td: return Role::Cell;
    case Tag::Fieldset: return Role::Group;
    case Tag::P: return Role::Paragraph;
    case Tag::Blockquote: return Role::Blockquote;
    case Tag::Code: return Role::Code;
    default: return Role::None;
  }
}

u8 ax_heading_level(const Element* el) {
  switch (el->tag) {
    case Tag::H1: return 1;
    case Tag::H2: return 2;
    case Tag::H3: return 3;
    case Tag::H4: return 4;
    case Tag::H5: return 5;
    case Tag::H6: return 6;
    default: return 0;
  }
}

// Decimal number (aria-valuenow, aria-level...): sign, digits, fraction, exponent. False when s is
// not one.
bool ax_parse_number(Str s, f64* out) {
  usize i = 0;
  while (i < s.len() && ax_space(s[i])) i++;
  bool neg = false;
  if (i < s.len() && (s[i] == '-' || s[i] == '+')) neg = s[i++] == '-';
  f64 v = 0;
  bool digits = false;
  while (i < s.len() && s[i] >= '0' && s[i] <= '9') {
    v = v * 10 + (s[i++] - '0');
    digits = true;
  }
  if (i < s.len() && s[i] == '.') {
    i++;
    f64 scale = 0.1;
    while (i < s.len() && s[i] >= '0' && s[i] <= '9') {
      v += (s[i++] - '0') * scale;
      scale *= 0.1;
      digits = true;
    }
  }
  if (!digits) return false;
  if (i < s.len() && (s[i] == 'e' || s[i] == 'E')) {
    i++;
    bool eneg = false;
    if (i < s.len() && (s[i] == '-' || s[i] == '+')) eneg = s[i++] == '-';
    i32 e = 0;
    while (i < s.len() && s[i] >= '0' && s[i] <= '9') e = min(e * 10 + (s[i++] - '0'), 400);
    v *= pow(10.0, eneg ? -e : e);
  }
  while (i < s.len() && ax_space(s[i])) i++;
  if (i != s.len()) return false;
  *out = neg ? -v : v;
  return true;
}

bool ax_attr_number(const Element* el, Str name, f64* out) {
  const Attr* a = find_attr(el, name);
  return a && ax_parse_number(a->value, out);
}

// ---------------------------------------------------------------------------------------------
// Hiding

// el hides itself and its subtree: aria-hidden="true", hidden, inert, display: none, a decorative
// icon. (Not the modal layer's inertness: callers check that.)
bool ax_hides_subtree(const Element* el) {
  for (const Attr& a : el->attrs()) {
    if (a.name.len() < 5 || a.name.len() > 11) continue;
    if (a.name == Str("aria-hidden")) {
      if (ax_same_ci(a.value, "true")) return true;
    } else if (a.name == Str("hidden") || a.name == Str("inert")) {
      return true;
    }
  }
  const Style* s = computed_style(el);
  if (s && s->layout.display == Display::None) return true;
  if (el->tag == Tag::Icon && ax_implicit_role(el) == Role::None) {
    const Attr* r = find_attr(el, "role");
    if (!r || ax_role_by_name(r->value) != Role::Img) return true;
  }
  return false;
}

// visibility: hidden or collapse: not shown itself (its descendants may be).
bool ax_invisible(const Element* el) {
  const Style* s = computed_style(el);
  return s && s->visibility != Visibility::Visible;
}

// The modal layer hides el's subtree. An ancestor of the boundary is inert for input but holds the
// dialog, so it stays: its other children are checked on their own.
bool ax_modal_inert(const Document* doc, const Element* el) {
  if (!doc || !doc->modal || !is_inert(doc, el)) return false;
  for (const Element* p = doc->modal; p; p = p->parent)
    if (p == el) return false;
  return true;
}

bool ax_hidden_up(const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (ax_hides_subtree(p)) return true;
  return false;
}

// A user-scrollable scroll container (a node: the Scroll pattern).
bool ax_scroller(const Element* el) {
  const Style* s = computed_style(el);
  return s && is_scroll_container(s) && (user_scrollable(s, 0) || user_scrollable(s, 1));
}

// The element is a node of its own (not hidden, not presentational: the caller checked).
bool ax_accessible_self(const Element* el) {
  if (!el->parent) return true;  // the document root
  if (el->tag == Tag::Text) return !ax_blank(el->text) || find_attr(el, "role") || find_attr(el, "aria-label");
  if (role_of(el) != Role::None) return true;
  if (ax_text_control(el) || el->focusable) return true;
  for (const Attr& a : el->attrs()) {
    if (a.name == Str("aria-label") || a.name == Str("aria-labelledby")) {
      if (!ax_blank(a.value)) return true;
    } else if (a.name == Str("aria-live")) {
      if (!ax_same_ci(a.value, "off")) return true;
    }
  }
  return ax_scroller(el);
}

bool ax_has_presentational_children(const Element* el) {
  return el->parent && !ax_invisible(el) && role_children_presentational(role_of(el));
}

bool ax_presentational_above(const Element* el) {
  for (const Element* p = el->parent; p; p = p->parent)
    if (ax_has_presentational_children(p)) return true;
  return false;
}

// ---------------------------------------------------------------------------------------------
// Ids

const Element* ax_top_of(const Element* el) {
  while (el->parent) el = el->parent;
  return el;
}

Element* ax_search_id(Element* root, Str id) {
  for (Element* el = root; el;) {
    if (const Attr* a = find_attr(el, "id"); a && a->value == id) return el;
    if (el->first) {
      el = el->first;
      continue;
    }
    while (el != root && !el->next) el = el->parent;
    if (el == root) break;
    el = el->next;
  }
  return nullptr;
}

// The id index: ids maps an id's hash to the element last indexed under it; id_keys maps each
// indexed element to its key, so a renamed, cleared or destroyed id leaves no entry behind (a
// stale one would name a destroyed element).
void ax_unindex_id(AccessTree* t, const Element* el) {
  u64* k = t->id_keys.find(el);
  if (!k) return;
  t->owners_dirty |= t->owners.len != 0;
  if (Element** e = t->ids.find(*k); e && *e == el) t->ids.remove(*k);
  t->id_keys.remove(el);
}

void ax_index_id(AccessTree* t, Element* el) {
  const Attr* a = find_attr(el, "id");
  bool has = a && !a->value.empty();
  u64 h = has ? hash_of(a->value) : 0;
  if (u64* k = t->id_keys.find(el)) {
    if (has && *k == h) {
      if (Element** current = t->ids.find(h); current && *current == el) return;
      t->owners_dirty |= t->owners.len != 0;
      t->ids.set(h, el);
      return;
    }
    ax_unindex_id(t, el);
  }
  if (!has) return;
  t->owners_dirty |= t->owners.len != 0;
  t->ids.set(h, el);
  t->id_keys.set(el, h);
}

// ---------------------------------------------------------------------------------------------
// Names (accname 1.2)

struct AxNameCtx {
  const Document* doc;
  String* out;
  const Element* origin;  // the element whose name is computed
  bool include_hidden;    // inside a hidden element referenced by aria-labelledby
  u32 depth;
};

void ax_text_alternative(AxNameCtx& c, const Element* el, bool recursing, bool referenced, bool in_labelledby);

// Space around block-level content, so "<div>a</div><div>b</div>" reads "a b".
bool ax_inline_level(const Element* el) {
  if (el->tag == Tag::Text) return true;
  const Style* s = computed_style(el);
  if (!s) return true;
  switch (s->layout.display) {
    case Display::Inline:
    case Display::InlineBlock:
    case Display::InlineFlex:
    case Display::InlineGrid:
    case Display::Contents: return true;
    default: return false;
  }
}

void ax_from_content(AxNameCtx& c, const Element* el) {
  for (const Element* ch = el->first; ch; ch = ch->next) {
    bool block = !ax_inline_level(ch);
    if (block) c.out->append(' ');
    ax_text_alternative(c, ch, true, false, false);
    if (block) c.out->append(' ');
  }
}

// The label elements of a labelable control: label[for=id] anywhere, or an enclosing label.
const Element* ax_label_for(const Document* doc, const Element* el) {
  if (const Attr* id = find_attr(el, "id"); id && !id->value.empty()) {
    const Element* root = doc && doc->root ? doc->root : ax_top_of(el);
    for (const Element* e = root; e;) {
      if (e->tag == Tag::Label)
        if (const Attr* f = find_attr(e, "for"); f && f->value == id->value) return e;
      if (e->first) {
        e = e->first;
        continue;
      }
      while (e != root && !e->next) e = e->parent;
      if (e == root) break;
      e = e->next;
    }
  }
  for (const Element* p = el->parent; p; p = p->parent)
    if (p->tag == Tag::Label) return p;
  return nullptr;
}

bool ax_labelable(const Element* el) { return el->tag == Tag::Input || el->tag == Tag::TextArea || el->tag == Tag::Button; }

void ax_append_value(const Document* doc, const Element* el, String* out);

// accname's embedded controls: inside a label or content, a control contributes its value.
bool ax_embedded_value(AxNameCtx& c, const Element* el) {
  Role r = access_role(el);
  switch (r) {
    case Role::Textbox:
    case Role::SearchBox:
      if (!ax_text_control(el)) return false;
      ax_append_value(c.doc, el, c.out);
      return true;
    case Role::Combobox:
    case Role::ListBox: {
      if (ax_text_control(el)) {
        ax_append_value(c.doc, el, c.out);
        return true;
      }
      return false;  // a button-like combobox: its content (the selected value) follows
    }
    case Role::Slider:
    case Role::SpinButton:
    case Role::ProgressBar:
    case Role::ScrollBar:
    case Role::Meter: {
      if (const Attr* vt = find_attr(el, "aria-valuetext")) {
        c.out->append(vt->value);
        return true;
      }
      f64 v;
      if (ax_attr_number(el, "aria-valuenow", &v)) {
        c.out->appendf("%g", v);
        return true;
      }
      return false;
    }
    default: return false;
  }
}

void ax_text_alternative(AxNameCtx& c, const Element* el, bool recursing, bool referenced, bool in_labelledby) {
  if (c.depth > 64) return;
  c.depth++;
  // Hidden content contributes nothing, unless it is what aria-labelledby points at (then all of
  // it counts). (The element named itself may be hidden: its name is still its name.)
  if (!c.include_hidden && el != c.origin && (ax_hides_subtree(el) || (ax_invisible(el) && el->tag == Tag::Text))) {
    if (!referenced) {
      c.depth--;
      return;
    }
  }
  if (el->tag == Tag::Text) {
    if (const Attr* l = find_attr(el, "aria-label"); l && !ax_blank(l->value)) c.out->append(l->value);
    else c.out->append(el->text);
    c.depth--;
    return;
  }
  // aria-labelledby (not while following one already).
  if (!in_labelledby) {
    if (const Attr* lb = find_attr(el, "aria-labelledby")) {
      usize before = c.out->len();
      bool first = true;
      ax_each_token(lb->value, [&](Str id) {
        const Element* t = access_by_id(c.doc, el, id);
        if (!t) return false;
        if (!first) c.out->append(' ');
        first = false;
        bool saved = c.include_hidden;
        if (!c.include_hidden && ax_hidden_up(t)) c.include_hidden = true;
        ax_text_alternative(c, t, true, true, true);
        c.include_hidden = saved;
        return false;
      });
      if (!ax_blank(Str(c.out->c_str() + before, c.out->len() - before))) {
        c.depth--;
        return;
      }
    }
  }
  Role role = access_role(el);
  // Embedded controls inside a label or content give their value.
  if (recursing && el != c.origin && ax_embedded_value(c, el)) {
    c.depth--;
    return;
  }
  if (const Attr* l = find_attr(el, "aria-label"); l && !ax_blank(l->value)) {
    c.out->append(l->value);
    c.depth--;
    return;
  }
  // The host language's labels.
  if (role != Role::None || !recursing) {
    if (ax_labelable(el) && !recursing) {
      if (const Element* label = ax_label_for(c.doc, el)) {
        usize before = c.out->len();
        ax_from_content(c, label);
        if (!ax_blank(Str(c.out->c_str() + before, c.out->len() - before))) {
          c.depth--;
          return;
        }
      }
    }
    if (el->tag == Tag::Input) {
      Str type = ax_input_type(el);
      if (ax_same_ci(type, "button") || ax_same_ci(type, "submit") || ax_same_ci(type, "reset")) {
        if (const Attr* v = find_attr(el, "value"); v && !ax_blank(v->value)) c.out->append(v->value);
        else if (!ax_same_ci(type, "button")) c.out->append(ax_same_ci(type, "submit") ? Str("Submit") : Str("Reset"));
        c.depth--;
        return;
      }
    }
    if (el->tag == Tag::Img) {
      if (const Attr* alt = find_attr(el, "alt"); alt && !ax_blank(alt->value)) {
        c.out->append(alt->value);
        c.depth--;
        return;
      }
    }
    if (el->tag == Tag::Fieldset || el->tag == Tag::Table) {
      Tag want = el->tag == Tag::Fieldset ? Tag::Legend : Tag::Caption;
      for (const Element* ch = el->first; ch; ch = ch->next) {
        if (ch->tag != want) continue;
        usize before = c.out->len();
        ax_from_content(c, ch);
        if (!ax_blank(Str(c.out->c_str() + before, c.out->len() - before))) {
          c.depth--;
          return;
        }
        break;
      }
    }
  }
  // Content: roles named from it, every descendant while recursing, aria-labelledby's targets.
  if (role_named_from_content(role) || recursing || referenced) {
    usize before = c.out->len();
    if (!(ax_text_control(el) && recursing)) ax_from_content(c, el);
    if (!ax_blank(Str(c.out->c_str() + before, c.out->len() - before))) {
      c.depth--;
      return;
    }
  }
  if (!recursing || role != Role::None) {
    if (const Attr* t = find_attr(el, "title"); t && !ax_blank(t->value)) {
      c.out->append(t->value);
      c.depth--;
      return;
    }
  }
  if (!recursing && ax_text_control(el)) {
    if (const Attr* p = find_attr(el, "placeholder"); p && !ax_blank(p->value)) c.out->append(p->value);
    else if (const Attr* ap = find_attr(el, "aria-placeholder"); ap && !ax_blank(ap->value)) c.out->append(ap->value);
  }
  c.depth--;
}

// Collapses whitespace runs into one space and trims, in place, from byte `from` on.
void ax_normalize_tail(String* s, usize from) {
  if (!s->buf.len) return;
  char* d = s->buf.data;
  usize n = s->len(), w = from;
  bool space = false;
  for (usize i = from; i < n; i++) {
    char ch = d[i];
    if (ax_space(ch)) {
      space = w > from;
      continue;
    }
    if (space) d[w++] = ' ';
    space = false;
    d[w++] = ch;
  }
  if (w == 0) {
    s->buf.clear();
    return;
  }
  s->buf.len = (u32)w + 1;
  d[w] = 0;
}

// A text control's value: its field's (what the user typed, which the element's text catches up
// with at the next render), else the element's text. Selections index into this.
Str ax_field_value(const Element* el) {
  if (const TextField* f = el->text_field()) return f->edit.value.str();
  return el->text;
}

void ax_append_value(const Document* doc, const Element* el, String* out) {
  (void)doc;
  Str v = ax_field_value(el);
  if (ax_is_password(el)) {
    for (usize i = 0; i < v.len();) {
      u32 cp;
      i += utf8_decode(v.ptr + i, v.len() - i, &cp);
      out->append("\xE2\x80\xA2");  // U+2022 BULLET per character
    }
    return;
  }
  out->append(v);
}

}  // namespace a11y_detail

using namespace a11y_detail;

// ---------------------------------------------------------------------------------------------
// Roles

Role role_of(const Element* el) {
  if (!el) return Role::None;
  if (const Attr* a = find_attr(el, "role")) {
    Role found = Role::Count;
    bool generic = false;
    ax_each_token(a->value, [&](Str tok) {
      if (ax_same_ci(tok, "none") || ax_same_ci(tok, "presentation") || ax_same_ci(tok, "generic")) {
        generic = true;
        return true;
      }
      Role r = ax_role_by_name(tok);
      if (r == Role::Count) return false;
      found = r;
      return true;
    });
    if (found != Role::Count) return found;
    // Presentation is ignored on focusable elements (ARIA's conflict resolution).
    if (generic && !el->focusable) return Role::None;
  }
  return ax_implicit_role(el);
}

Str role_name(Role r) { return (u32)r < (u32)Role::Count ? cstr(kAccessRoleNames[(u32)r]) : Str(); }

Role access_role(const Element* el) {
  if (!el) return Role::None;
  if (!el->parent) return Role::Document;
  Role r = role_of(el);
  if (ax_input_is_text(el) && r != Role::Combobox && r != Role::SpinButton)
    return r == Role::SearchBox || (el->tag == Tag::Input && ax_same_ci(ax_input_type(el), "search")) ? Role::SearchBox
                                                                                                  : Role::Textbox;
  if (r == Role::None && el->tag != Tag::Text) {
    if (el->focusable) return Role::Group;
    for (const Attr& a : el->attrs())
      if ((a.name == Str("aria-label") || a.name == Str("aria-labelledby")) && !ax_blank(a.value)) return Role::Group;
  }
  return r;
}

bool role_named_from_content(Role r) {
  switch (r) {
    case Role::Button:
    case Role::Cell:
    case Role::Checkbox:
    case Role::ColumnHeader:
    case Role::GridCell:
    case Role::Heading:
    case Role::Link:
    case Role::MenuItem:
    case Role::MenuItemCheckbox:
    case Role::MenuItemRadio:
    case Role::Option:
    case Role::Radio:
    case Role::Row:
    case Role::RowHeader:
    case Role::Switch:
    case Role::Tab:
    case Role::Text:
    case Role::Tooltip:
    case Role::TreeItem: return true;
    default: return false;
  }
}

bool role_children_presentational(Role r) {
  switch (r) {
    case Role::Button:
    case Role::Checkbox:
    case Role::Img:
    case Role::Math:
    case Role::MenuItemCheckbox:
    case Role::MenuItemRadio:
    case Role::Meter:
    case Role::Option:
    case Role::ProgressBar:
    case Role::Radio:
    case Role::ScrollBar:
    case Role::Separator:
    case Role::Slider:
    case Role::Switch:
    case Role::Tab: return true;
    default: return false;
  }
}

Str access_event_name(AccessEventType t) { return (u32)t < (u32)AccessEventType::Count ? cstr(kAccessEventNames[(u32)t]) : Str(); }

// ---------------------------------------------------------------------------------------------
// Hidden, included

bool access_hidden(const Document* doc, const Element* el) {
  if (!el) return true;
  if (ax_hidden_up(el) || ax_invisible(el)) return true;
  return ax_modal_inert(doc, el);
}

bool access_included(const Document* doc, const Element* el) {
  if (!el) return false;
  if (!el->parent) return true;
  if (access_hidden(doc, el) || ax_presentational_above(el)) return false;
  return ax_accessible_self(el);
}

// ---------------------------------------------------------------------------------------------
// Ids and relations

Element* access_by_id(const Document* doc, const Element* el, Str id) {
  if (id.empty()) return nullptr;
  AccessTree* t = doc ? doc->access : nullptr;
  u64 h = hash_of(id);
  if (t) {
    if (Element** e = t->ids.find(h))
      if (const Attr* a = find_attr(*e, "id"); a && a->value == id) return *e;
  }
  Element* root = doc && doc->root ? doc->root : (el ? (Element*)ax_top_of(el) : nullptr);
  Element* found = root ? ax_search_id(root, id) : nullptr;
  if (found && t) ax_index_id(t, found);
  return found;
}

void access_id_list(const Document* doc, const Element* el, Str attr, Array<Element*>* out) {
  out->clear();
  const Attr* a = el ? find_attr(el, attr) : nullptr;
  if (!a) return;
  ax_each_token(a->value, [&](Str id) {
    if (Element* t = access_by_id(doc, el, id)) out->push(t);
    return false;
  });
}

Element* access_focus(const Document* doc) {
  if (!doc || !doc->focus) return nullptr;
  Element* f = doc->focus;
  if (const Attr* ad = find_attr(f, "aria-activedescendant"); ad && !ax_blank(ad->value)) {
    Str id = ad->value;
    while (id.len() && ax_space(id[0])) id = sub(id, 1);
    while (id.len() && ax_space(id[id.len() - 1])) id = sub(id, 0, id.len() - 1);
    if (Element* d = access_by_id(doc, f, id); d && access_included(doc, d)) return d;
  }
  return access_node_at(doc, f);
}

// ---------------------------------------------------------------------------------------------
// Names, descriptions, values

void access_name(const Document* doc, const Element* el, String* out) {
  out->clear();
  if (!el) return;
  AxNameCtx c{doc, out, el, false, 0};
  ax_text_alternative(c, el, false, false, false);
  ax_normalize_tail(out, 0);
}

void access_description(const Document* doc, const Element* el, String* out) {
  out->clear();
  if (!el) return;
  AxNameCtx c{doc, out, el, false, 0};
  if (const Attr* db = find_attr(el, "aria-describedby")) {
    bool first = true;
    ax_each_token(db->value, [&](Str id) {
      const Element* t = access_by_id(doc, el, id);
      if (!t) return false;
      if (!first) out->append(' ');
      first = false;
      c.include_hidden = ax_hidden_up(t);
      ax_text_alternative(c, t, true, true, true);
      return false;
    });
    ax_normalize_tail(out, 0);
    if (out->len()) return;
  }
  if (const Attr* d = find_attr(el, "aria-description"); d && !ax_blank(d->value)) {
    out->append(d->value);
    ax_normalize_tail(out, 0);
    return;
  }
  // title, when the name came from elsewhere.
  if (const Attr* t = find_attr(el, "title"); t && !ax_blank(t->value)) {
    ArenaScope scope(scratch());
    String name;
    access_name(doc, el, &name);
    if (name.str() != t->value) {
      out->append(t->value);
      ax_normalize_tail(out, 0);
    }
  }
}

void access_value(const Document* doc, const Element* el, String* out) {
  out->clear();
  if (!el) return;
  if (ax_text_control(el) && ax_input_is_text(el)) {
    ax_append_value(doc, el, out);
    return;
  }
  Role r = access_role(el);
  if (const Attr* vt = find_attr(el, "aria-valuetext")) {
    out->append(vt->value);
    return;
  }
  if (r == Role::Combobox) access_content(doc, el, out);
}

void access_content(const Document* doc, const Element* el, String* out) {
  out->clear();
  if (!el) return;
  AxNameCtx c{doc, out, el, false, 0};
  ax_from_content(c, el);
  ax_normalize_tail(out, 0);
}

// ---------------------------------------------------------------------------------------------
// States and properties

namespace a11y_detail {

bool ax_disabled_now(const Element* el) {
  for (const Element* p = el; p; p = p->parent) {
    if ((p->state & StateDisabled) && (p == el || p->tag == Tag::Fieldset)) return true;
    if (ax_attr_true(p, "aria-disabled")) return true;
  }
  return false;
}

bool ax_checkable_role(Role r) {
  return r == Role::Checkbox || r == Role::Switch || r == Role::Radio || r == Role::MenuItemCheckbox || r == Role::MenuItemRadio;
}

bool ax_selectable_role(Role r) {
  return r == Role::Option || r == Role::Tab || r == Role::TreeItem || r == Role::GridCell || r == Role::Row;
}

bool ax_range_role(Role r) {
  return r == Role::Slider || r == Role::ScrollBar || r == Role::ProgressBar || r == Role::SpinButton || r == Role::Meter;
}

// The orientation a role has without aria-orientation (0: none).
u32 ax_default_orientation(Role r) {
  switch (r) {
    case Role::Slider:
    case Role::Separator:
    case Role::TabList:
    case Role::Toolbar:
    case Role::MenuBar: return AxHorizontal;
    case Role::ScrollBar:
    case Role::ListBox:
    case Role::Menu:
    case Role::Tree:
    case Role::TreeGrid: return AxVertical;
    default: return 0;
  }
}

}  // namespace a11y_detail

u32 access_states(const Document* doc, const Element* el) {
  if (!el) return 0;
  Role r = access_role(el);
  u32 s = 0;
  bool disabled = ax_disabled_now(el);
  if (disabled) s |= AxDisabled;
  else if (el->focusable) s |= AxFocusable;
  if (doc && access_focus(doc) == el) s |= AxFocused;
  bool native_check = el->tag == Tag::Input && (ax_same_ci(ax_input_type(el), "checkbox") || ax_same_ci(ax_input_type(el), "radio"));
  if (native_check) {
    s |= AxCheckable;
    if (el->state & StateIndeterminate) s |= AxMixed;
    else if (el->state & StateChecked) s |= AxChecked;
  } else {
    const Attr* c = find_attr(el, "aria-checked");
    if (c || ax_checkable_role(r)) s |= AxCheckable;
    if (c) {
      if (ax_same_ci(c->value, "true")) s |= AxChecked;
      else if (ax_same_ci(c->value, "mixed")) s |= AxMixed;
    }
  }
  if (const Attr* p = find_attr(el, "aria-pressed"); p && (r == Role::Button || r == Role::None || r == Role::Group)) {
    if (!ax_same_ci(p->value, "undefined")) {
      s |= AxPressable;
      if (ax_same_ci(p->value, "true")) s |= AxPressed;
      else if (ax_same_ci(p->value, "mixed")) s |= AxMixed;
    }
  }
  if (const Attr* e = find_attr(el, "aria-expanded"); e && !ax_same_ci(e->value, "undefined")) {
    s |= AxExpandable;
    if (ax_same_ci(e->value, "true")) s |= AxExpanded;
  }
  if (const Attr* sel = find_attr(el, "aria-selected"); sel && !ax_same_ci(sel->value, "undefined")) {
    s |= AxSelectable;
    if (ax_same_ci(sel->value, "true")) s |= AxSelected;
  } else if (ax_selectable_role(r) && r != Role::Row && r != Role::GridCell) {
    s |= AxSelectable;
  }
  if (const Attr* inv = find_attr(el, "aria-invalid"); inv && !inv->value.empty() && !ax_same_ci(inv->value, "false")) s |= AxInvalid;
  if (el->state & StateInvalid) s |= AxInvalid;
  if ((el->state & StateRequired) || ax_attr_true(el, "aria-required")) s |= AxRequired;
  bool control = ax_text_control(el) && ax_input_is_text(el);
  if ((control && (el->state & StateReadOnly)) || ax_attr_true(el, "aria-readonly")) s |= AxReadOnly;
  if (ax_attr_true(el, "aria-busy")) s |= AxBusy;
  if (ax_attr_true(el, "aria-modal")) s |= AxModal;
  if (el->tag == Tag::TextArea || ax_attr_true(el, "aria-multiline")) s |= AxMultiline;
  if (ax_attr_true(el, "aria-multiselectable")) s |= AxMultiselectable;
  if (ax_is_password(el)) s |= AxProtected;
  if (const Attr* hp = find_attr(el, "aria-haspopup"); hp && !ax_same_ci(hp->value, "false")) s |= AxHasPopup;
  if (control && !(s & (AxReadOnly | AxDisabled))) s |= AxEditable;
  if (const Attr* o = find_attr(el, "aria-orientation")) {
    if (ax_same_ci(o->value, "horizontal")) s |= AxHorizontal;
    else if (ax_same_ci(o->value, "vertical")) s |= AxVertical;
  } else {
    s |= ax_default_orientation(r);
  }
  return s;
}

LiveSetting access_live(const Element* el, const Element** root) {
  for (const Element* p = el; p; p = p->parent) {
    LiveSetting l = LiveSetting::Off;
    bool found = false;
    if (const Attr* a = find_attr(p, "aria-live")) {
      found = true;
      l = ax_same_ci(a->value, "assertive") ? LiveSetting::Assertive : ax_same_ci(a->value, "polite") ? LiveSetting::Polite : LiveSetting::Off;
    } else {
      Role r = role_of(p);
      if (r == Role::Status || r == Role::Log) l = LiveSetting::Polite, found = true;
      else if (r == Role::Alert) l = LiveSetting::Assertive, found = true;
      else if (r == Role::Marquee || r == Role::Timer) found = true;
    }
    if (found) {
      if (root) *root = l == LiveSetting::Off ? nullptr : p;
      return l;
    }
  }
  if (root) *root = nullptr;
  return LiveSetting::Off;
}

AccessProps access_props(const Document* doc, const Element* el) {
  AccessProps p;
  if (!el) return p;
  p.role = access_role(el);
  p.states = access_states(doc, el);
  f64 v;
  if (ax_attr_number(el, "aria-level", &v) && v >= 1) p.level = (u8)min(v, 255.0);
  else if (p.role == Role::Heading) p.level = ax_heading_level(el) ? ax_heading_level(el) : 2;
  if (ax_attr_number(el, "aria-posinset", &v) && v >= 1) p.posinset = (u32)v;
  if (ax_attr_number(el, "aria-setsize", &v) && v >= 0) p.setsize = (u32)v;
  if (const Attr* a = find_attr(el, "aria-live")) {
    p.live = ax_same_ci(a->value, "assertive") ? LiveSetting::Assertive : ax_same_ci(a->value, "polite") ? LiveSetting::Polite : LiveSetting::Off;
  } else if (p.role == Role::Status || p.role == Role::Log) {
    p.live = LiveSetting::Polite;
  } else if (p.role == Role::Alert) {
    p.live = LiveSetting::Assertive;
  }
  if (ax_range_role(p.role) || (p.role == Role::Separator && el->focusable)) {
    AccessRange& r = p.range;
    r.has = true;
    r.min = 0;
    r.max = 100;
    if (p.role == Role::SpinButton) r.min = -1e300, r.max = 1e300;
    ax_attr_number(el, "aria-valuemin", &r.min);
    ax_attr_number(el, "aria-valuemax", &r.max);
    if (!ax_attr_number(el, "step", &r.step) || !(r.step > 0)) r.step = 0;
    if (ax_attr_number(el, "aria-valuenow", &r.now)) {
      // ok
    } else if (p.role == Role::ProgressBar) {
      r.indeterminate = true;
      r.now = r.min;
    } else if (p.role == Role::Slider || p.role == Role::ScrollBar || p.role == Role::Separator) {
      r.now = r.max < r.min ? r.min : r.min + (r.max - r.min) / 2;  // ARIA's default: halfway
    } else {
      r.now = r.min > -1e300 ? r.min : 0;
    }
  }
  p.current = ax_attr_value(el, "aria-current");
  if (ax_same_ci(p.current, "false")) p.current = Str();
  p.haspopup = ax_attr_value(el, "aria-haspopup");
  if (ax_same_ci(p.haspopup, "false")) p.haspopup = Str();
  p.roledescription = ax_attr_value(el, "aria-roledescription");
  p.keyshortcuts = ax_attr_value(el, "aria-keyshortcuts");
  p.placeholder = ax_attr_value(el, "placeholder");
  if (p.placeholder.empty()) p.placeholder = ax_attr_value(el, "aria-placeholder");
  p.id = ax_attr_value(el, "id");
  return p;
}
// ---------------------------------------------------------------------------------------------
// Navigation

namespace a11y_detail {

// The owner of an element aria-owns moved (null: none). Needs the tree's index.
Element* ax_owner_of(const Document* doc, const Element* el) {
  AccessTree* t = doc ? doc->access : nullptr;
  if (!t || !t->owned.len) return nullptr;
  u32* i = t->owned.find(el);
  return i ? t->owned_order[*i].owner : nullptr;
}

// What a pre-order step meets: a node (stop), a hidden subtree (skip it), or a generic element
// (look inside).
enum class AxMeet : u8 { Node, Skip, Enter };

AxMeet ax_meet(const Document* doc, const Element* el) {
  if (ax_hides_subtree(el) || ax_modal_inert(doc, el)) return AxMeet::Skip;
  if (ax_owner_of(doc, el)) return AxMeet::Skip;  // a child of its owner, not here
  if (ax_invisible(el)) return AxMeet::Enter;
  return ax_accessible_self(el) ? AxMeet::Node : AxMeet::Enter;
}

// The first node in root's subtree after `from` in pre-order (from's subtree entered when enter).
Element* ax_scan_forward(const Document* doc, const Element* root, const Element* from, bool enter) {
  const Element* el = from;
  bool down = enter;
  for (;;) {
    const Element* next = nullptr;
    if (down && el->first) {
      next = el->first;
    } else {
      while (el != root && !el->next) el = el->parent;
      if (el == root) return nullptr;
      next = el->next;
    }
    el = next;
    AxMeet m = ax_meet(doc, el);
    if (m == AxMeet::Node) return (Element*)el;
    down = m == AxMeet::Enter;
  }
}

// The last node in root's subtree before `from` in reverse pre-order (from: root itself for the
// last child). Generic elements are entered from their last child.
Element* ax_scan_backward(const Document* doc, const Element* root, const Element* from) {
  const Element* el = from;
  bool up = from != root;  // from a node: its previous sibling (or the generic parent's)
  if (!up) {
    if (!root->last) return nullptr;
    el = root->last;
  }
  for (;;) {
    if (up) {
      while (el != root && !el->prev) {
        el = el->parent;
        if (el == root) return nullptr;
      }
      if (el == root) return nullptr;
      el = el->prev;
    }
    AxMeet m = ax_meet(doc, el);
    if (m == AxMeet::Node) return (Element*)el;
    if (m == AxMeet::Enter && el->last) {
      el = el->last;
      up = false;
      continue;
    }
    up = true;
  }
}

// What an owner owns (AccessTree::owned_order), as nodes: from entry i (an entry of owner, or one
// past its ends) in direction dir, the first one that is a node.
Element* ax_owned_from(const AccessTree* t, const Element* owner, i64 i, i32 dir) {
  for (; i >= 0 && i < (i64)t->owned_order.len && t->owned_order[(u32)i].owner == owner; i += dir) {
    Element* e = t->owned_order[(u32)i].el;
    if (e && !ax_hidden_up(e) && !ax_invisible(e) && ax_accessible_self(e)) return e;
  }
  return nullptr;
}

// The first (or last) node an owner owns; null: none.
Element* ax_owned_end(const Document* doc, const Element* owner, bool last) {
  AccessTree* t = doc ? doc->access : nullptr;
  if (!t || !t->owned.len) return nullptr;
  u32* first = t->owner_first.find(owner);
  if (!first) return nullptr;
  if (!last) return ax_owned_from(t, owner, *first, 1);
  u32 end = *first;
  while (end < t->owned_order.len && t->owned_order[end].owner == owner) end++;
  return ax_owned_from(t, owner, (i64)end - 1, -1);
}

// The owned node after (dir 1) or before (-1) owned element el among its owner's; null: none.
Element* ax_owned_sibling(const Document* doc, const Element* el, i32 dir) {
  AccessTree* t = doc->access;
  u32* i = t->owned.find(el);
  return i ? ax_owned_from(t, t->owned_order[*i].owner, (i64)*i + dir, dir) : nullptr;
}

}  // namespace a11y_detail

Element* access_node_at(const Document* doc, Element* el) {
  if (!el) return nullptr;
  if (access_hidden(doc, el)) return nullptr;
  // Inside an element with presentational children: that element.
  Element* top = nullptr;
  for (Element* p = el->parent; p; p = p->parent)
    if (ax_has_presentational_children(p)) top = p;
  if (top) return top;
  for (Element* p = el; p; p = p->parent) {
    if (!p->parent) return p;
    if (!ax_invisible(p) && ax_accessible_self(p)) return p;
  }
  return nullptr;
}

Element* access_parent(const Document* doc, const Element* el) {
  if (!el || !el->parent) return nullptr;
  if (Element* o = ax_owner_of(doc, el)) return o;
  for (Element* p = el->parent; p; p = p->parent) {
    if (!p->parent) return p;
    if (!ax_invisible(p) && ax_accessible_self(p)) return p;
  }
  return nullptr;
}

Element* access_first_child(const Document* doc, const Element* el) {
  if (!el || ax_has_presentational_children(el)) return nullptr;
  if (Element* c = ax_scan_forward(doc, el, el, true)) return c;
  return ax_owned_end(doc, el, false);
}

Element* access_last_child(const Document* doc, const Element* el) {
  if (!el || ax_has_presentational_children(el)) return nullptr;
  if (Element* c = ax_owned_end(doc, el, true)) return c;
  return ax_scan_backward(doc, el, el);
}

Element* access_next_sibling(const Document* doc, const Element* el) {
  if (!el || !el->parent) return nullptr;
  if (ax_owner_of(doc, el)) return ax_owned_sibling(doc, el, 1);
  Element* p = access_parent(doc, el);
  if (!p) return nullptr;
  if (Element* c = ax_scan_forward(doc, p, el, false)) return c;
  return ax_owned_end(doc, p, false);
}

Element* access_prev_sibling(const Document* doc, const Element* el) {
  if (!el || !el->parent) return nullptr;
  if (Element* o = ax_owner_of(doc, el)) {
    if (Element* c = ax_owned_sibling(doc, el, -1)) return c;
    return ax_scan_backward(doc, o, o);  // the first owned one follows the owner's own last child
  }
  Element* p = access_parent(doc, el);
  return p ? ax_scan_backward(doc, p, el) : nullptr;
}

u32 access_child_count(const Document* doc, const Element* el) {
  u32 n = 0;
  for (Element* c = access_first_child(doc, el); c; c = access_next_sibling(doc, c)) n++;
  return n;
}

// ---------------------------------------------------------------------------------------------
// Geometry

Rect access_bounds(const Document* doc, const Element* el) {
  if (!el) return {};
  if (!el->parent && doc) return {0, 0, doc->viewport.x, doc->viewport.y};
  const Style* s = el->style;
  if (s && s->layout.display != Display::Contents && s->layout.display != Display::None) {
    Rect r = element_box(el, doc).border;
    if (r.x1 > r.x0 || r.y1 > r.y0 || !el->first) return r;
  }
  Rect u = {};
  bool any = false;
  for (const Element* c = el->first; c; c = c->next) {
    Rect r = access_bounds(doc, c);
    if (r.x1 <= r.x0 && r.y1 <= r.y0) continue;
    u = any ? Rect{min(u.x0, r.x0), min(u.y0, r.y0), max(u.x1, r.x1), max(u.y1, r.y1)} : r;
    any = true;
  }
  return u;
}

bool access_offscreen(const Document* doc, const Element* el) {
  if (!el) return true;
  if (!el->parent) return false;
  if (!el->style) return true;
  ElementBox b = element_box(el, doc);
  Rect r = b.border;
  if (doc) r = intersect(r, Rect{0, 0, doc->viewport.x, doc->viewport.y});
  r = intersect(r, b.clip);
  return r.x1 <= r.x0 || r.y1 <= r.y0;
}

Element* access_hit(Document* doc, V2 pos) {
  if (!doc || !doc->root) return nullptr;
  if (pos.x < 0 || pos.y < 0 || pos.x >= doc->viewport.x || pos.y >= doc->viewport.y) return nullptr;
  HitResult h = hit_test(doc, pos);
  Element* el = h.el ? h.el : doc->root;
  Element* n = access_node_at(doc, el);
  return n ? n : doc->root;
}

// ---------------------------------------------------------------------------------------------
// Actions

bool access_activate(Document* doc, Element* el) {
  if (!doc || !el || access_hidden(doc, el) || ax_disabled_now(el) || is_inert(doc, el)) return false;
  click(doc, el);
  return true;
}

bool access_set_focus(Document* doc, Element* el) {
  if (!doc || !el || !is_focusable(el) || is_inert(doc, el)) return false;
  focus(doc, el, true);
  return doc->focus == el;
}

bool access_set_value(Document* doc, TextInput* ti, Element* el, Str text) {
  if (!doc || !ti || !el || !ax_text_control(el) || !ax_input_is_text(el) || is_inert(doc, el)) return false;
  u32 s = access_states(doc, el);
  if (!(s & AxEditable)) return false;
  // The selection's handlers may take the field, el or the runtime: then the value is not set
  // (inserting into a field made again would append at its end instead of replacing the value).
  if (!text_field_select(ti, el, 0, (u32)ax_field_value(el).len())) return false;
  return text_field_insert(ti, el, text);
}

bool access_set_range(Document* doc, Element* el, f64 v, f64 step) {
  if (!doc || !el || ax_disabled_now(el) || is_inert(doc, el)) return false;
  AccessProps p = access_props(doc, el);
  if (!p.range.has || !(step > 0) || p.range.indeterminate || !(v >= p.range.min && v <= p.range.max)) return false;
  // Only what a user can move (a progress bar or meter is not), and only once it has the focus:
  // the keys go to the focused element.
  if (!(p.role == Role::Slider || p.role == Role::SpinButton || p.role == Role::ScrollBar || p.role == Role::Separator) ||
      (p.states & AxReadOnly))
    return false;
  // Home or End is one key at any distance; a distance that is no number of steps (NaN or
  // infinity) is refused before any handler runs.
  bool edge = v <= p.range.min || v >= p.range.max;
  f64 steps = round((v - p.range.now) / step);
  if (!edge && !__builtin_isfinite(steps)) return false;
  // Handlers run from here on (focus, the event, the keys): they may remove el (live clears it).
  Element* target = el;
  EventRoute live(doc, nullptr, {&target, 1});
  if (doc->focus != el && is_focusable(el)) focus(doc, el, true);
  if (!live.doc || !target || doc->focus != target) return false;
  // A control that takes the value: one proposal, exact.
  Event set;
  set.type = EventType::SetRange;
  set.target = target;
  set.value = v;
  // A splitter that handles exact positions may refuse one (a neighbor holds its panel).
  // Only a keyboard-only splitter should receive synthetic keys instead.
  bool exact_splitter = false;
  if (p.role == Role::Separator)
    for (const Handler& h : target->handlers())
      if (h.type == EventType::SetRange && !h.capture && h.fn) { exact_splitter = true; break; }
  dispatch(doc, set);
  if (set.prevented || exact_splitter) return set.prevented;
  if (!live.doc || !target || doc->focus != target) return false;
  // Only keys from here: more than kAccessMaxSteps of them is refused (checked as a float, before
  // the conversion).
  if (!edge && !(steps >= -kAccessMaxSteps && steps <= kAccessMaxSteps)) return false;
  // A key: its release goes where its press went, or nowhere (a handler of the press removed the
  // control or moved the focus away: false, the action is cancelled).
  auto press = [&](platform::Key k) {
    if (!live.doc || !target || doc->focus != target) return false;
    platform::Event e;
    e.kind = platform::EventKind::KeyDown;
    e.key = k;
    events_handle(doc, e);
    if (!live.doc || !target || doc->focus != target) return false;
    e.kind = platform::EventKind::KeyUp;
    events_handle(doc, e);
    return true;
  };
  // Up and Down: a slider's arrows that right-to-left layouts do not swap.
  bool updown = (p.states & AxVertical) || p.role == Role::SpinButton || p.role == Role::Slider;
  if (edge) return press(v <= p.range.min ? platform::Key::Home : platform::Key::End);
  i64 n = (i64)steps;  // within kAccessMaxSteps (checked above)
  platform::Key up = updown ? platform::Key::Up : platform::Key::Right;
  platform::Key down = updown ? platform::Key::Down : platform::Key::Left;
  for (i64 i = 0; i < (n < 0 ? -n : n); i++) {
    if (!press(n < 0 ? down : up)) return false;  // the keys would go elsewhere
  }
  return true;
}

bool access_scroll_into_view(Element* el) { return el && scroll_into_view(el); }
// ---------------------------------------------------------------------------------------------
// The tree

namespace a11y_detail {

AccessNode* ax_find_node(const AccessTree* t, const Element* el) {
  if (!(el->access & AccessIncluded)) return nullptr;
  AccessNode* const* n = t->nodes.find(el);
  return n ? *n : nullptr;
}

void ax_ownership_membership_changed(AccessTree* t, Element* el) {
  if (t->owners.len && (t->id_keys.contains(el) || find_attr(el, "aria-owns"))) t->owners_dirty = true;
}

AccessNode* ax_node_new(AccessTree* t, Element* el) {
  if (!t->free_nodes) {
    AccessNode* b = (AccessNode*)heap_alloc(sizeof(AccessNode) * kAccessNodeBlock);
    t->blocks.push(b);
    for (u32 i = kAccessNodeBlock; i-- > 0;) {
      IW_NEW(&b[i]) AccessNode();
      b[i].next_free = t->free_nodes;
      t->free_nodes = &b[i];
    }
  }
  AccessNode* n = t->free_nodes;
  t->free_nodes = n->next_free;
  *n = AccessNode{};
  n->el = el;
  n->id = t->next_id++;
  t->nodes.set(el, n);
  ax_ownership_membership_changed(t, el);
  el->access |= AccessIncluded;
  t->stats.nodes++;
  return n;
}

AccessHears ax_hears(const AccessTree* t) { return t->listening ? t->listening() : AccessHears::All; }

// One event per node, type and frame (Node::queued): a repeat updates the queued one's new states.
// A node that appeared this frame reports only what its appearing means (focus, menus, alerts):
// its parent's Children event tells clients about it, and they read it as it is now.
void ax_queue_event(AccessTree* t, AccessEventType type, AccessNode* n, u32 old_states = 0, u32 new_states = 0) {
  if (t->quiet || !n) return;
  if ((n->flags & AccessNodeFresh) && type != AccessEventType::Focus && type != AccessEventType::MenuOpened &&
      type != AccessEventType::MenuClosed && type != AccessEventType::Alert)
    return;
  if (t->delivering) {
    // on_events is reading `events`: this one goes out after it (Node::queued is theirs). Only
    // what the subscriptions hear now: one made later in this delivery must not hear of it.
    if (type != AccessEventType::Focus && ax_hears(t) != AccessHears::All) return;
    for (AccessEvent& e : t->later)
      if (e.node == n && e.type == type) {
        e.new_states = new_states;
        return;
      }
    t->later.push({type, n, old_states, new_states});
    return;
  }
  u32 bit = 1u << (u32)type;
  if (n->queued & bit) {
    for (u32 i = t->events.len; i-- > 0;)
      if (t->events[i].node == n && t->events[i].type == type) {
        t->events[i].new_states = new_states;
        break;
      }
    return;
  }
  n->queued |= bit;
  AccessEvent& e = t->events.emplace();
  e.type = type;
  e.node = n;
  e.old_states = old_states;
  e.new_states = new_states;
}
static_assert((u32)AccessEventType::Count <= 32, "AccessNode::queued has a bit per event type");

// Marks a node made by this frame's update (while events are reported).
void ax_fresh(AccessTree* t, AccessNode* n) {
  if (t->quiet) return;
  n->flags |= AccessNodeFresh;
  t->fresh.push(n);
}

bool ax_menu_role(Role r) { return r == Role::Menu; }

void ax_remove_ref_user(AccessTree* t, AccessNode* n) {
  for (u32 i = 0; i < t->ref_users.len; i++)
    if (t->ref_users[i] == n) {
      t->ref_users.remove_swap(i);
      return;
    }
}

// The node goes (its element is destroyed, hidden or no longer a node): out of the map now, freed
// at the end of the frame, after the events that name it.
void ax_retire(AccessTree* t, AccessNode* n) {
  if (n->flags & AccessNodeDead) return;
  if (ax_menu_role(n->role)) ax_queue_event(t, AccessEventType::MenuClosed, n);
  if (n->el) {
    ax_ownership_membership_changed(t, n->el);
    t->nodes.remove(n->el);
    n->el->access &= (u8)~AccessIncluded;
    n->el = nullptr;
  }
  if (t->focus == n) t->focus = nullptr;
  if (n->flags & AccessNodeRefs) ax_remove_ref_user(t, n);
  n->flags = AccessNodeDead;
  t->dead.push(n);
  t->stats.nodes--;
}

void ax_queue_kids(AccessTree* t, AccessNode* n) {
  if (!n || (n->flags & (AccessNodeKids | AccessNodeDead))) return;
  n->flags |= AccessNodeKids;
  t->kids.push(n);
}

void ax_queue_recheck(AccessTree* t, AccessNode* n) {
  if (!n || (n->flags & (AccessNodeRecheck | AccessNodeDead))) return;
  n->flags |= AccessNodeRecheck;
  t->rechecks.push(n);
}

void ax_queue_live(AccessTree* t, AccessNode* n) {
  if (!n || (n->flags & (AccessNodeLive | AccessNodeDead))) return;
  n->flags |= AccessNodeLive;
  t->lives.push(n);
}

u64 ax_text_hash(const String& s) { return hash_bytes(s.c_str(), s.len()); }

f64 ax_range_now(const Document* doc, const Element* el, Role r) {
  if (!ax_range_role(r) && !(r == Role::Separator && el->focusable)) return 0;
  return access_props(doc, el).range.now;
}

void ax_text_selection(const Element* el, u32* start, u32* end) {
  *start = *end = (u32)ax_field_value(el).len();
  if (const TextField* f = el->text_field()) {
    *start = f->edit.sel.start();
    *end = f->edit.sel.end();
  }
}

// Brings a node's report up to date; with emit, queues events for what changed.
void ax_snapshot(AccessTree* t, AccessNode* n, bool emit) {
  Element* el = n->el;
  const Document* doc = t->doc;
  t->stats.checked++;
  Role role = access_role(el);
  u32 states = access_states(doc, el) & ~(u32)AxFocused;
  access_name(doc, el, &t->scratch);
  u64 name = ax_text_hash(t->scratch);
  access_description(doc, el, &t->scratch);
  u64 desc = ax_text_hash(t->scratch);
  access_value(doc, el, &t->scratch);
  u64 value = ax_text_hash(t->scratch);
  f64 range = ax_range_now(doc, el, role);
  u32 s0 = 0, s1 = 0;
  bool control = ax_text_control(el) && ax_input_is_text(el);
  if (control) ax_text_selection(el, &s0, &s1);
  if (emit) {
    if (role != n->role) {
      if (Element* pe = access_parent(doc, el)) ax_queue_kids(t, ax_find_node(t, pe));
    }
    u32 diff = states ^ n->states;
    constexpr u32 kToggle = AxCheckable | AxChecked | AxMixed | AxPressable | AxPressed;
    constexpr u32 kExpand = AxExpandable | AxExpanded;
    constexpr u32 kSelect = AxSelectable | AxSelected;
    // A radio's checked state is its selection (platforms expose it as a selection item).
    bool radio = role == Role::Radio || role == Role::MenuItemRadio;
    u32 toggle = radio ? kToggle & ~(AxCheckable | AxChecked | AxMixed) : kToggle;
    u32 select = radio ? kSelect | AxCheckable | AxChecked | AxMixed : kSelect;
    if (diff & toggle) ax_queue_event(t, AccessEventType::Toggle, n, n->states, states);
    if (diff & kExpand) ax_queue_event(t, AccessEventType::Expand, n, n->states, states);
    if (diff & select) ax_queue_event(t, AccessEventType::Selected, n, n->states, states);
    if (diff & AxDisabled) ax_queue_event(t, AccessEventType::Enabled, n, n->states, states);
    if (diff & ~(toggle | kExpand | select | AxDisabled)) ax_queue_event(t, AccessEventType::States, n, n->states, states);
    if (name != n->name) ax_queue_event(t, AccessEventType::Name, n);
    if (desc != n->description) ax_queue_event(t, AccessEventType::Description, n);
    if (value != n->value) {
      if (control) ax_queue_event(t, AccessEventType::TextChanged, n);
      ax_queue_event(t, AccessEventType::Value, n);
    }
    if (range != n->range) ax_queue_event(t, AccessEventType::Range, n);
    if (control && (s0 != n->sel_start || s1 != n->sel_end)) ax_queue_event(t, AccessEventType::TextSelection, n);
  }
  n->role = role;
  n->states = states;
  n->name = name;
  n->description = desc;
  n->value = value;
  n->range = range;
  n->sel_start = s0;
  n->sel_end = s1;
  n->live = access_props(doc, el).live;
  bool refs = find_attr(el, "aria-labelledby") || find_attr(el, "aria-describedby");
  if (refs && !(n->flags & AccessNodeRefs)) {
    n->flags |= AccessNodeRefs;
    t->ref_users.push(n);
  } else if (!refs && (n->flags & AccessNodeRefs)) {
    n->flags &= (u8)~AccessNodeRefs;
    ax_remove_ref_user(t, n);
  }
}

// Names and descriptions only (names computed from content above a change, labelledby users).
void ax_recheck(AccessTree* t, AccessNode* n) {
  const Document* doc = t->doc;
  t->stats.checked++;
  access_name(doc, n->el, &t->scratch);
  u64 name = ax_text_hash(t->scratch);
  access_description(doc, n->el, &t->scratch);
  u64 desc = ax_text_hash(t->scratch);
  if (name != n->name) ax_queue_event(t, AccessEventType::Name, n);
  if (desc != n->description) ax_queue_event(t, AccessEventType::Description, n);
  n->name = name;
  n->description = desc;
}

// A node appeared where the tree already was (not at the first build).
void ax_appeared(AccessTree* t, AccessNode* n) {
  if (ax_menu_role(n->role)) ax_queue_event(t, AccessEventType::MenuOpened, n);
  if (n->role == Role::Alert) ax_queue_event(t, AccessEventType::Alert, n);
}

// Content changed at el: the names computed from content above it, the label it is in (the
// control it labels), the live region around it.
void ax_content_changed(AccessTree* t, Element* el) {
  bool naming = true;
  bool live = false;
  for (Element* p = el; p; p = p->parent) {
    if (p != el && naming && (p->access & AccessIncluded)) {
      AccessNode* n = ax_find_node(t, p);
      if (n && role_named_from_content(n->role)) ax_queue_recheck(t, n);
      else naming = false;
    }
    if (p->tag == Tag::Label) {
      Element* control = nullptr;
      if (const Attr* f = find_attr(p, "for")) control = access_by_id(t->doc, p, f->value);
      else
        for (Element* c = p->first; c && !control; c = c->next)
          if (ax_labelable(c)) control = c;
      if (control) ax_queue_recheck(t, ax_find_node(t, control));
    }
    if (!live) {
      LiveSetting l = LiveSetting::Off;
      bool found = false;
      if (const Attr* a = find_attr(p, "aria-live")) {
        found = true;
        l = ax_same_ci(a->value, "off") ? LiveSetting::Off : LiveSetting::Polite;
      } else {
        Role r = role_of(p);
        if (r == Role::Status || r == Role::Log || r == Role::Alert) found = true, l = LiveSetting::Polite;
        else if (r == Role::Marquee || r == Role::Timer) found = true;
      }
      if (found) {
        live = true;
        if (l != LiveSetting::Off && !ax_attr_true(p, "aria-busy")) ax_queue_live(t, ax_find_node(t, p));
      }
    }
    if (!naming && live) break;
  }
}

void ax_track_owner(AccessTree* t, Element* el) {
  bool has = find_attr(el, "aria-owns") != nullptr;
  for (u32 i = 0; i < t->owners.len; i++) {
    if (t->owners[i] != el) continue;
    if (!has) t->owners.remove_swap(i);
    t->owners_dirty = true;
    return;
  }
  if (has) {
    t->owners.push(el);
    t->owners_dirty = true;
  }
}

bool ax_ancestor_of(const Element* a, const Element* el) {
  for (const Element* p = el; p; p = p->parent)
    if (p == a) return true;
  return false;
}

// True when e is o or above it in the accessibility tree as owned so far (its element ancestors,
// or their owners): owning e would make a cycle.
bool ax_owns_up(const AccessTree* t, const Element* o, const Element* e) {
  for (const Element* p = o; p;) {
    if (p == e) return true;
    if (const u32* i = t->owned.find(p)) p = t->owned_order[*i].owner;
    else p = p->parent;
  }
  return false;
}

// Whether the indexed tree exposes a native child through a wrapper. Before the
// membership walk this describes the old projection; after reindexing it describes the new.
bool ax_exposes_native_child(const AccessTree* t, const Element* wrapper) {
  for (const Element* e = wrapper->first; e;) {
    if (!(e->access & AccessHides) && !ax_owner_of(t->doc, e)) {
      if (e->access & AccessIncluded) return true;
      if (e->first) {
        e = e->first;
        continue;
      }
    }
    while (e != wrapper && !e->next) e = e->parent;
    if (e == wrapper) break;
    e = e->next;
  }
  return false;
}

void ax_rebuild_owned(AccessTree* t, bool notify) {
  ArenaScope scope(scratch());
  struct Position {
    Element* child;
    Element* parent;
    Element* prev;
    Position* next;
  };
  Position* positions = nullptr;
  auto remember = [&](Element* e, Element* parent) {
    Element* prev = e && parent ? access_prev_sibling(t->doc, e) : nullptr;
    positions = arena_new<Position>(scratch(), Position{e, parent, prev, positions});
  };
  if (notify)
    for (const auto& edge : t->owned_order) remember(edge.el, edge.owner);

  // Resolve candidates while navigation still sees the previous index.
  struct Claim {
    Element* owner;
    Element* child;
    Claim* next;
  };
  Claim* claims = nullptr;
  Claim** tail = &claims;
  for (Element* o : t->owners) {
    const Attr* a = find_attr(o, "aria-owns");
    if (!a || !(o->access & AccessIncluded) || ax_has_presentational_children(o)) continue;
    ax_each_token(a->value, [&](Str id) {
#ifdef IW_TEST_OWNS_ID
      IW_TEST_OWNS_ID();
#endif
      Element* e = access_by_id(t->doc, o, id);
      if (e && (e->access & AccessIncluded)) {
        *tail = arena_new<Claim>(scratch(), Claim{o, e, nullptr});
        tail = &(*tail)->next;
        if (notify && !t->owned.contains(e) && !(ax_find_node(t, e)->flags & AccessNodeFresh))
          remember(e, access_parent(t->doc, e));
      }
      return false;
    });
  }
  t->owned.clear();
  t->owner_first.clear();
  t->owned_order.clear();
  for (Claim* c = claims; c; c = c->next) {
    if (t->owned.contains(c->child) || ax_owns_up(t, c->owner, c->child)) continue;
    u32 i = t->owned_order.len;
    if (!i || t->owned_order[i - 1].owner != c->owner) t->owner_first.set(c->owner, i);
    t->owned.set(c->child, i);
    t->owned_order.push({c->owner, c->child});
  }
  t->owners_dirty = false;
  // Other native children retain their relative order. A candidate changes the sequence
  // only if its effective parent or the sibling immediately before it changes.
  for (Position* p = positions; p; p = p->next) {
    Element* e = p->child;
    Element* parent = e && (e->access & AccessIncluded) ? access_parent(t->doc, e) : nullptr;
    // An owned wrapper can disappear without hiding its descendants (visibility overrides).
    // Native children that now traverse through it have appeared at its native parent.
    if (e && !parent && p->parent && !(e->access & AccessHides) && ax_exposes_native_child(t, e)) {
      if (Element* native = access_parent(t->doc, e)) ax_queue_kids(t, ax_find_node(t, native));
    }
    if (parent == p->parent && (!parent || access_prev_sibling(t->doc, e) == p->prev)) continue;
    if (parent) ax_queue_kids(t, ax_find_node(t, parent));
    if (p->parent) ax_queue_kids(t, ax_find_node(t, p->parent));
  }
}

struct AxWalkCtx {
  bool hidden = false;          // an ancestor hides its subtree
  bool presentational = false;  // an ancestor has presentational children
  AccessNode* parent = nullptr; // the nearest node above
};

// Use the old ownership index and native parent before retiring the node. Its DOM
// parent need not have been its accessible parent.
void ax_disappeared(AccessTree* t, AccessNode* n, AccessNode* native_parent) {
  Element* owner = ax_owner_of(t->doc, n->el);
  ax_queue_kids(t, owner ? ax_find_node(t, owner) : native_parent);
  ax_retire(t, n);
}

void ax_drop_subtree(AccessTree* t, Element* el, AccessNode* native_parent) {
  Element* covered = nullptr;
  for (Element* e = el; e;) {
    if (AccessNode* n = ax_find_node(t, e)) {
      ax_disappeared(t, n, covered ? nullptr : native_parent);
      if (!covered) covered = e;  // native children below this node lose their parent too
    }
    if (e->first) {
      e = e->first;
      continue;
    }
    while (e != el && !e->next) {
      if (e == covered) covered = nullptr;
      e = e->parent;
    }
    if (e == el) break;
    if (e == covered) covered = nullptr;
    e = e->next;
  }
}

// Builds (or refreshes) the nodes of el's whole subtree. emit: a part of the tree that appeared
// (menus opened, alerts); a rebuild compares without emitting.
void ax_build(AccessTree* t, Element* el, AxWalkCtx c, bool emit) {
  t->stats.visited++;
  el->dirty &= (u16)~kAccessDirty;
  ax_index_id(t, el);
  ax_track_owner(t, el);
  bool root = !el->parent;
  AxWalkCtx cc = c;
  bool hides = !root && !c.hidden && (ax_hides_subtree(el) || ax_modal_inert(t->doc, el));
  if (!c.hidden) el->access = (u8)((el->access & ~AccessHides) | (hides ? AccessHides : 0));
  AccessNode* n = ax_find_node(t, el);
  if (c.hidden || hides) {
    if (n) ax_retire(t, n);
    cc.hidden = true;
  } else {
    bool inc = root || (!c.presentational && !ax_invisible(el) && ax_accessible_self(el));
    if (inc) {
      if (!n) {
        n = ax_node_new(t, el);
        ax_snapshot(t, n, false);
        if (emit) {
          ax_fresh(t, n);
          ax_appeared(t, n);
        }
      } else {
        ax_snapshot(t, n, emit);
      }
      n->flags |= AccessNodeSeen;
    } else if (n) {
      ax_retire(t, n);
      n = nullptr;
    }
    if (n) {
      cc.parent = n;
      if (!root && role_children_presentational(n->role)) cc.presentational = true;
    }
  }
  for (Element* ch = el->first; ch; ch = ch->next) ax_build(t, ch, cc, emit);
}

// Visits the dirty paths (DirtyAccess, DirtyAccessKids and their Below bits).
void ax_walk(AccessTree* t, Element* el, AxWalkCtx c) {
  t->stats.visited++;
  u16 d = el->dirty;
  el->dirty &= (u16)~kAccessDirty;
  const Document* doc = t->doc;
  bool root = !el->parent;
  AxWalkCtx cc = c;
  if (d & (DirtyAccess | DirtyAccessKids)) {
    if ((d & DirtyAccessKids) && t->owners.len) t->owners_dirty = true;
    ax_index_id(t, el);
    ax_track_owner(t, el);
    if (c.hidden) {
      cc.hidden = true;
    } else {
      bool hides = !root && (ax_hides_subtree(el) || ax_modal_inert(doc, el));
      bool was = (el->access & AccessHides) != 0;
      if (hides != was) {
        el->access = (u8)((el->access & ~AccessHides) | (hides ? AccessHides : 0));
        ax_content_changed(t, el);
        if (hides) {
          ax_drop_subtree(t, el, c.parent);
          cc.hidden = true;
        } else {
          ax_build(t, el, c, true);  // its subtree was hidden: no nodes yet; clears the subtree's bits
          return;
        }
      } else if (hides) {
        cc.hidden = true;
      } else {
        bool inc = root || (!c.presentational && !ax_invisible(el) && ax_accessible_self(el));
        AccessNode* n = ax_find_node(t, el);
        bool presented = n && !root && role_children_presentational(n->role);
        if (inc && !n) {
          if (!t->quiet && t->owners.len && t->id_keys.contains(el) && ax_exposes_native_child(t, el))
            ax_queue_kids(t, c.parent);
          n = ax_node_new(t, el);
          ax_snapshot(t, n, false);
          ax_fresh(t, n);
          ax_appeared(t, n);
          ax_content_changed(t, el);
        } else if (!inc && n) {
          ax_disappeared(t, n, c.parent);
          n = nullptr;
          ax_content_changed(t, el);
        } else {
          if (n) ax_snapshot(t, n, true);
          if (d & DirtyAccess) ax_content_changed(t, el);
        }
        if (d & DirtyAccessKids) {
          ax_queue_kids(t, n ? n : c.parent);
          ax_content_changed(t, el);
          if (n && role_named_from_content(n->role)) ax_queue_recheck(t, n);
        }
        if (n) {
          cc.parent = n;
          if (!root && role_children_presentational(n->role)) cc.presentational = true;
        }
        if (!c.presentational && cc.presentational != presented) {
          // Even clean descendants gain or lose their nodes when this boundary changes.
          for (Element* ch = el->first; ch; ch = ch->next) ax_build(t, ch, cc, true);
          return;
        }
      }
    }
  } else if (!c.hidden) {
    // On the way to dirty descendants: what the element was at the last update still holds.
    if (el->access & AccessHides) cc.hidden = true;
    else if (AccessNode* n = ax_find_node(t, el)) {
      cc.parent = n;
      if (!root && role_children_presentational(n->role)) cc.presentational = true;
    }
  }
  if (d & DirtyAccessBelow) each_dirty_child(el, kAccessDirty, [&](Element* ch) { ax_walk(t, ch, cc); });
}

void ax_free_dead(AccessTree* t) {
  t->delivering++;
  while (t->dead.len) {
    AccessNode* n = t->dead.last();
    t->dead.pop();
    if (n->platform && t->release_platform) {
      Fn<void(AccessNode*)> release = t->release_platform;
      release(n);
    }
    n->platform = nullptr;
    n->next_free = t->free_nodes;
    t->free_nodes = n;
  }
  t->delivering--;
}

void ax_destroy(AccessTree* t) {
  for (AccessNode* b : t->blocks) heap_free(b);
  heap_delete(t);
}

// The end of an update: the events are out (or dropped), the dead nodes go. Returns false if
// release_platform disabled the tree (destroying it once the last active frame exits).
bool ax_end_frame(AccessTree* t) {
  for (const AccessEvent& e : t->events)
    if (e.node) e.node->queued = 0;
  t->events.clear();
  for (AccessNode* n : t->fresh) n->flags &= (u8)~AccessNodeFresh;
  t->fresh.clear();
  ax_free_dead(t);
  if (t->disable_after) {
    if (!t->delivering) ax_destroy(t);
    return false;
  }
  return true;
}

// Calls on_events with the queued events, then with those queued while it ran (a client acted from
// inside it), a few rounds at most. on_events reads a list that stays put and nodes that stay
// allocated (ax_end_frame frees them, after this).
void ax_deliver(AccessTree* t) {
  if (!t->on_events || !t->events.len) return;
  t->delivering++;
  for (u32 round = 0; round < 4 && t->events.len && !t->disable_after; round++) {
    t->on_events(t);
    if (t->disable_after) break;
    for (const AccessEvent& e : t->events)
      if (e.node) e.node->queued = 0;
    t->events.clear();
    swap(t->events, t->later);
    for (const AccessEvent& e : t->events) e.node->queued |= 1u << (u32)e.type;
  }
  t->delivering--;
  t->later.clear();
}

// Rebuilds every node (enable, the modal layer changed).
void ax_resync(AccessTree* t) {
  t->stats.resyncs++;
  t->nodes.each([](const Element*, AccessNode*& n) { n->flags &= (u8)~AccessNodeSeen; });
  if (t->doc->root) ax_build(t, t->doc->root, AxWalkCtx{}, false);
  // Nodes whose elements the walk did not reach are not in the document anymore.
  ArenaScope scope(scratch());
  AccessNode** gone = arena_array<AccessNode*>(scratch(), t->nodes.len + 1);
  u32 k = 0;
  t->nodes.each([&](const Element*, AccessNode*& n) {
    if (!(n->flags & AccessNodeSeen)) gone[k++] = n;
    n->flags &= (u8)~AccessNodeSeen;
  });
  for (u32 i = 0; i < k; i++) ax_retire(t, gone[i]);
  if (t->owners_dirty) ax_rebuild_owned(t, false);
  t->resync = false;
}

// Clears the accessibility bits left on dirty paths (the tree goes away).
void ax_clear_bits(Element* el) {
  u16 d = el->dirty;
  el->dirty &= (u16)~kAccessDirty;
  if (d & DirtyAccessBelow) each_dirty_child(el, kAccessDirty, [](Element* ch) { ax_clear_bits(ch); });
}

// Moves the accessibility marks on the dirty paths into AccessTree::dormant (the tree falls asleep).
void ax_stash_bits(AccessTree* t, Element* el) {
  u16 d = el->dirty;
  el->dirty &= (u16)~kAccessDirty;
  if (u16 own = d & (DirtyAccess | DirtyAccessKids)) access_mark_dormant(t, el, own);
  if (d & DirtyAccessBelow) each_dirty_child(el, kAccessDirty, [t](Element* ch) { ax_stash_bits(t, ch); });
}

// Puts the marks kept while asleep back on the elements (the tree wakes).
void ax_unstash_bits(AccessTree* t) {
  if (!t->dormant.len) return;
  t->dormant.each([](const Element* el, u16& bits) {
    Element* e = (Element*)el;
    e->access &= (u8)~AccessDormant;
    mark_dirty(e, bits);
  });
  t->dormant.release();
}

}  // namespace a11y_detail

AccessTree* access_enable(Document* doc, TextInput* ti, bool build_now) {
  if (AccessTree* t = doc->access) {
    if (ti) t->text_input = ti;
    return t;
  }
  AccessTree* t = heap_new<AccessTree>();
  t->doc = doc;
  t->text_input = ti;
  t->modal = doc->modal;
  doc->access = t;
  if (build_now && doc->root) {
    t->quiet = true;
    ax_resync(t);
    t->quiet = false;
    t->built = true;
    Element* f = access_focus(doc);
    t->focus_el = f;
    t->focus = f ? ax_find_node(t, f) : nullptr;
    ax_free_dead(t);
  }
  return t;
}

void access_disable(Document* doc) {
  AccessTree* t = doc->access;
  if (!t) return;
  doc->access = nullptr;
  t->disable_after = true;
  // Finish all DOM, Document, and tree state cleanup before any release_platform callback runs:
  // a synchronous callback may unmount or destroy Runtime/Document, or re-enter teardown.
  t->nodes.each([&](const Element* el, AccessNode*& n) {
    ((Element*)el)->access = 0;
    n->el = nullptr;
    n->flags = AccessNodeDead;
    if (n->platform) t->dead.push(n);
  });
  t->nodes.clear();
  if (doc->root) ax_clear_bits(doc->root);
  t->dormant.each([](const Element* el, u16&) { ((Element*)el)->access &= (u8)~AccessDormant; });
  t->dormant.clear();
  t->later.clear();
  t->doc = nullptr;
  t->text_input = nullptr;
  t->focus = nullptr;
  t->focus_el = nullptr;
  t->modal = nullptr;
  t->stats.nodes = 0;
  // Release platform handles synchronously while the backend still exists:
  // ~Runtime, ~AppWindow, and backend detach may destroy them right after access_disable returns.
  // Backends delivering events must check t->disable_after and hold local ownership across raises.
  ax_free_dead(t);
  if (t->delivering) return;  // access_frame frees t once on_events or ax_end_frame returns
  t->events.clear();
  ax_destroy(t);
}

AccessNode* access_node(const AccessTree* t, const Element* el) { return t && el ? ax_find_node(t, el) : nullptr; }

AccessNode* access_node_make(AccessTree* t, Element* el) {
  if (!t || !el) return nullptr;
  if (AccessNode* n = ax_find_node(t, el)) return n;
  if (!access_included(t->doc, el)) return nullptr;
  AccessNode* n = ax_node_new(t, el);
  bool q = t->quiet;
  t->quiet = true;
  ax_snapshot(t, n, false);
  t->quiet = q;
  return n;
}

namespace a11y_detail {

// The effective focus: its node takes it, and a change is queued (unless quiet).
void ax_take_focus(AccessTree* t) {
  Element* f = access_focus(t->doc);
  t->focus_el = f;
  AccessNode* fn = f ? access_node_make(t, f) : nullptr;
  if (fn != t->focus) {
    t->focus = fn;
    ax_queue_event(t, AccessEventType::Focus, fn);
  }
}

// Brings the nodes up to date with the dirty paths and (unless keep_focus) the focus, queuing
// events unless quiet.
void ax_update(AccessTree* t, bool keep_focus = false) {
  Document* doc = t->doc;
  t->stats.visited = t->stats.checked = 0;
  t->changed = false;
  if (doc->modal != t->modal) {
    t->modal = doc->modal;
    t->resync = true;
  }
  if (doc->root) {
    if (t->resync) {
      bool report = t->built;
      bool q = t->quiet;
      t->quiet = q || !report;
      ax_resync(t);
      t->quiet = q;
      if (report) ax_queue_kids(t, ax_find_node(t, doc->root));
      t->built = true;
      t->changed = true;
    } else if (doc->root->dirty & kAccessDirty) {
      t->changed = true;
      ax_walk(t, doc->root, AxWalkCtx{});
    }
  }
  if (t->owners_dirty) ax_rebuild_owned(t, !t->quiet);
  // A new node had no previous parent. Report its arrival only after ownership is current.
  for (AccessNode* n : t->fresh)
    if (n->el)
      if (Element* p = access_parent(doc, n->el)) ax_queue_kids(t, ax_find_node(t, p));
  if (t->changed)
    for (AccessNode* n : t->ref_users) ax_queue_recheck(t, n);
  for (u32 i = 0; i < t->rechecks.len; i++) {
    AccessNode* n = t->rechecks[i];
    n->flags &= (u8)~AccessNodeRecheck;
    if (!(n->flags & AccessNodeDead)) ax_recheck(t, n);
  }
  t->rechecks.clear();
  for (AccessNode* n : t->kids) {
    n->flags &= (u8)~AccessNodeKids;
    if (!(n->flags & AccessNodeDead)) ax_queue_event(t, AccessEventType::Children, n);
  }
  t->kids.clear();
  for (AccessNode* n : t->lives) {
    n->flags &= (u8)~AccessNodeLive;
    if (!(n->flags & AccessNodeDead)) ax_queue_event(t, AccessEventType::Live, n);
  }
  t->lives.clear();
  if (!keep_focus) ax_take_focus(t);
  t->stats.work += t->stats.visited + t->stats.checked;
}

// Brings a tree that slept up to date without events (a client's call, a subscription, an idle
// focus change). keep_focus: focus is listened to, the focus stays as last reported (the next frame
// reports a change).
void ax_catch_up(AccessTree* t, bool keep_focus) {
  t->asleep = false;  // first: the update may call back into the bridge (which syncs)
  ax_unstash_bits(t);
  t->stats.syncs++;
  t->quiet = true;
  u64 w = t->stats.work;
  ax_update(t, keep_focus);
  t->stats.synced += t->stats.work - w;
}


}  // namespace a11y_detail

void access_frame(Document* doc) {
  AccessTree* t = doc->access;
  if (!t) return;
  if (t->delivering) return;  // a frame run from inside on_events: the dirty bits wait for the next
  AccessHears hears = ax_hears(t);
  if (hears != AccessHears::All) {
    // No walk: the dirty bits wait for a client (access_sync) or a subscription (access_listen).
    // With Focus, a focus change is still reported (it costs a look at the effective focus): the
    // tree catches up first, then the focus is compared with the one last taken.
    t->stats.skipped++;
    t->stats.visited = t->stats.checked = t->stats.events = 0;
    t->stats.ms = 0;
    if (hears == AccessHears::Focus && access_focus(doc) != t->focus_el) {
      ax_catch_up(t, true);
      t->events.clear();
      t->quiet = false;
      ax_take_focus(t);
      ax_deliver(t);
      if (t->disable_after) {
        if (!t->delivering) ax_destroy(t);
        return;
      }
      if (ax_hears(t) == AccessHears::All) {
        // Subscribed while the focus was raised (access_listen caught up then): what the handlers
        // changed after it is reported next frame.
        ax_end_frame(t);
        return;
      }
    }
    t->quiet = true;
    if (doc->root && (doc->root->dirty & kAccessDirty)) ax_stash_bits(t, doc->root);
    t->asleep = true;
    ax_end_frame(t);
    return;
  }
  // Changes made while asleep are not news: catch up quietly, then report this frame's. (A
  // subscription caught up already: access_listen.)
  if (t->asleep) ax_catch_up(t, false);
  u64 t0 = time_ns();
  t->quiet = false;
  ax_update(t);
  t->stats.events = t->events.len;
  ax_deliver(t);
  if (t->disable_after) {
    if (!t->delivering) ax_destroy(t);
    return;
  }
  if (!ax_end_frame(t)) return;
  t->stats.ms = (f64)(time_ns() - t0) * 1e-6;
}

void access_sync(Document* doc) {
  AccessTree* t = doc ? doc->access : nullptr;
  if (!t || !t->asleep) return;
  ax_catch_up(t, ax_hears(t) != AccessHears::Nothing);
  // A client's call is on the stack: the dead nodes go at the next access_frame.
  t->events.clear();
}

void access_listen(Document* doc, AccessHears was) {
  AccessTree* t = doc ? doc->access : nullptr;
  if (!t) return;
  // The new listener's baseline is the page now: catch up quietly.
  bool quiet = t->quiet;
  ax_catch_up(t, was == AccessHears::Focus);
  if (t->delivering) {
    // on_events is reading `events` (what it raises makes `later`): both stay, the catch-up queued
    // nothing.
    t->quiet = quiet;
    return;
  }
  t->events.clear();
  // Heard from now on: a change before the next frame (a menu going) is news.
  t->quiet = ax_hears(t) != AccessHears::All;
}

void access_style_changed(Document* doc, Element* el, const Style* old) {
  if (!doc->access) return;
  const Style* now = computed_style(el);
  if (!now) return;
  bool none = now->layout.display == Display::None, vis = now->visibility == Visibility::Visible;
  bool scroll = is_scroll_container(now);
  if (!old) {
    if (none || !vis || scroll) mark_dirty(el, access_mark(doc, el, DirtyAccess));
    return;
  }
  bool was_none = old->layout.display == Display::None, was_vis = old->visibility == Visibility::Visible;
  if (none != was_none || vis != was_vis || scroll != is_scroll_container(old)) mark_dirty(el, access_mark(doc, el, DirtyAccess));
}

void access_text_changed(Document* doc, Element* el) {
  if (el) mark_dirty(el, access_mark(doc, el, DirtyAccess));
}

void access_mark_dormant(AccessTree* t, Element* el, u16 bits) {
  t->dormant.get_or_add(el) |= bits;
  el->access |= AccessDormant;
}

void access_destroyed(Document* doc, Element* el) {
  AccessTree* t = doc->access;
  if (!t) return;
  if (t->focus_el == el) t->focus_el = nullptr;  // a new element may get its address
  ax_unindex_id(t, el);
  if (t->owners.len || t->owned.len) {
    for (u32 i = 0; i < t->owners.len; i++)
      if (t->owners[i] == el) {
        t->owners.remove_swap(i);
        break;
      }
    // Navigation may run before the rebuild (a client's call): no entry may name el.
    if (u32* i = t->owned.find(el)) {
      t->owned_order[*i].el = nullptr;
      t->owned.remove(el);
    }
    if (u32* first = t->owner_first.find(el)) {
      // Keep the surviving endpoint for the next structural diff. A null owner restores native
      // navigation immediately; owned still locates the child if it too is destroyed first.
      for (u32 i = *first; i < t->owned_order.len && t->owned_order[i].owner == el; i++)
        t->owned_order[i].owner = nullptr;
      t->owner_first.remove(el);
    }
    t->owners_dirty = true;
  }
  if (AccessNode* n = ax_find_node(t, el)) ax_retire(t, n);
  if (el->access & AccessDormant) t->dormant.remove(el);
  el->access = 0;
}

// ---------------------------------------------------------------------------------------------
// Dump

namespace a11y_detail {

void ax_dump_string(String& o, Str s) {
  o.append('"');
  for (char ch : s) {
    if (ch == '"' || ch == '\\') o.append('\\');
    if (ch == '\n') {
      o.append("\\n");
      continue;
    }
    o.append(ch);
  }
  o.append('"');
}

void ax_dump_node(const Document* doc, const Element* el, u32 depth, String& o) {
  for (u32 i = 0; i < depth; i++) o.append("  ");
  AccessProps p = access_props(doc, el);
  Str rn = role_name(p.role);
  o.append(rn.empty() ? Str("generic") : rn);
  ArenaScope scope(scratch());
  String s;
  access_name(doc, el, &s);
  if (s.len()) {
    o.append(' ');
    ax_dump_string(o, s.str());
  }
  u32 st = p.states;
  auto flag = [&](u32 bit, const char* word) {
    if (st & bit) o.appendf(" %s", word);
  };
  flag(AxFocusable, "focusable");
  flag(AxFocused, "focused");
  flag(AxDisabled, "disabled");
  if (st & AxCheckable) o.append(st & AxMixed ? Str(" mixed") : st & AxChecked ? Str(" checked") : Str(" unchecked"));
  if (st & AxPressable) o.append(st & AxMixed ? Str(" pressed=mixed") : st & AxPressed ? Str(" pressed") : Str(" not-pressed"));
  if (st & AxExpandable) o.append(st & AxExpanded ? Str(" expanded") : Str(" collapsed"));
  flag(AxSelected, "selected");
  flag(AxInvalid, "invalid");
  flag(AxRequired, "required");
  flag(AxReadOnly, "readonly");
  flag(AxBusy, "busy");
  flag(AxModal, "modal");
  flag(AxMultiline, "multiline");
  flag(AxMultiselectable, "multiselectable");
  flag(AxProtected, "protected");
  if (st & AxHasPopup) {
    o.append(" haspopup");
    if (!p.haspopup.empty() && !ax_same_ci(p.haspopup, "true")) {
      o.append('=');
      o.append(p.haspopup);
    }
  }
  if (const Attr* a = find_attr(el, "aria-orientation")) {
    o.append(' ');
    o.append(a->value);
  }
  if (p.level) o.appendf(" level=%u", (u32)p.level);
  if (p.posinset || p.setsize) o.appendf(" pos=%u/%u", p.posinset, p.setsize);
  if (p.live != LiveSetting::Off) o.append(p.live == LiveSetting::Assertive ? Str(" live=assertive") : Str(" live=polite"));
  if (!p.current.empty()) {
    o.append(" current=");
    o.append(p.current);
  }
  if (p.range.has) {
    if (p.range.indeterminate) o.append(" range=indeterminate");
    else o.appendf(" range=%g [%g, %g]", p.range.now, p.range.min, p.range.max);
  }
  access_value(doc, el, &s);
  if (s.len()) {
    o.append(" value=");
    ax_dump_string(o, s.str());
  }
  access_description(doc, el, &s);
  if (s.len()) {
    o.append(" description=");
    ax_dump_string(o, s.str());
  }
  o.append('\n');
  for (Element* c = access_first_child(doc, el); c; c = access_next_sibling(doc, c)) ax_dump_node(doc, c, depth + 1, o);
}

}  // namespace a11y_detail

String access_dump(const Document* doc, const Element* root) {
  String o;
  const Element* r = root ? root : (doc ? doc->root : nullptr);
  if (!r) return o;
  if (!r->parent || access_included(doc, r)) {
    ax_dump_node(doc, r, 0, o);
    return o;
  }
  // A generic element: the nodes inside it.
  if (access_hidden(doc, r)) return o;
  for (Element* c = ax_scan_forward(doc, r, r, true); c; c = ax_scan_forward(doc, r, c, false)) ax_dump_node(doc, c, 0, o);
  return o;
}

#if IW_OS_MACOS
// The macOS (NSAccessibility) bridge is not written yet: nothing answers.
void access_window_open(AppWindow*) {}
void access_window_close(AppWindow*) {}
#endif

}  // namespace iw::ui