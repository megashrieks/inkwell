#pragma once
#include "ui/components/numeric_attr.h"
// NativeSelect: a select-only combobox (WAI-ARIA) on the overlay primitives (ui/overlay.h).
// The trigger shows the selected option and is as wide as the widest one, like a select. Closed
// and focused on Windows and Linux: the arrow keys, Home and End change the value at
// once, typing selects the next option starting with what was typed in the last second (type-ahead,
// a repeated letter cycles), Space, F4 and Alt+Up / Alt+Down open the list (macOS: the arrows,
// Space and Enter open it). A press opens it too (on press, like a select: a label's click only
// focuses it). Open, the list is anchored below the trigger in the top layer while the focus stays
// on the trigger (aria-activedescendant): the arrows, Home, End, Page Up / Page Down and type-ahead
// move the highlight, Enter, Space, F4 and Alt+Up / Alt+Down choose the highlighted option, Tab
// chooses it and moves on, Escape or a press outside closes without a change; the pointer
// highlights an option and a click chooses it. Disabled options are skipped; consecutive options
// with the same group label form an optgroup. on_value_change reports each choice (the callback receives
// a view; with `value` set the parent owns the value and stores its own copy, the second call below).
//
//   const NativeSelectOption kStatus[] = {{.value = "", .label = "Select status"}, {.value = "todo", .label = "Todo"},
//                                         {.value = "done", .label = "Done"}};
//   NativeSelect({.options = {kStatus, IW_COUNT(kStatus)}, .on_value_change = [](Str v) { ... }})
//   NativeSelect({.options = {kStatus, IW_COUNT(kStatus)}, .value = status.get(),
//                     .on_value_change = [status](Str v) { status.set(String(v)); }})
//
// The field reads like an entry on a ruled index. The underline marks the input; in the list,
// a check records the chosen entry while a solid highlight tracks keyboard or pointer navigation.
#include "ui/components/common.h"
#include "ui/icons.h"
#include "ui/overlay.h"
#include "ui/typeahead_internal.h"
#include "ui/region_data.h"
#include "ui/text_input.h"
#include "text/text_layout.h"

namespace iw::ui::components {

enum class NativeSelectSize : u8 { Default, Sm };

struct NativeSelectOption {
  Str value;
  Str label;  // the text shown (empty: the value)
  Str group;  // the label of its optgroup (consecutive options with the same group form one); empty: none
  bool disabled = false;
  IconId icon = icons::None;
};

struct NativeSelectProps {
  Slice<const NativeSelectOption> options;  // snapshotted before returning, including value, label and group
  overlay::Controlled<Str> value;           // set: controlled
  Str default_value;                        // uncontrolled start (no option has it: the first enabled one)
  NativeSelectSize size = NativeSelectSize::Default;
  bool disabled = false;
  bool invalid = false;  // aria-invalid
  Str id;                // for <label htmlFor>
  Str label;             // aria-label, when no label names it
  Str classes;           // the select's, merged last
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  // Zero: detect in-place edits by scanning all options and their text bytes on each caller
  // render, even when closed. For an O(1) release check, pass a nonzero model revision and
  // bump it after every edit. A new slice or revision snapshots the rows and text once;
  // the same slice and revision keep the old snapshot, including on popup and keyboard events.
  // Debug warns once per unchanged slice and revision, without forcing a refresh:
  // NativeSelect({.options = model.rows.slice(), .options_revision = model.version});
  u64 options_revision = 0;
  // Supply the node key here, before the options are captured (zero: positional).
  // A nonzero key must be unique at this call site in one rendering component instance,
  // even across different host parents. Debug rejects duplicates; release copies ambiguous rows.
  // NativeSelect({.options = rows, .options_revision = version, .key = record_id});
  u64 key = 0;
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};  // captured at aggregate initialization
};

constexpr Str kNativeSelectWrapper = "group/native-select relative w-fit";
inline constexpr Str kNativeSelectUserAgent = "flex items-center gap-2 text-start";
inline constexpr Str kNativeSelect =
    "h-8 w-full min-w-0 appearance-none rounded-none border border-transparent bg-transparent ps-2 pe-8 py-1 text-sm "
    "text-foreground outline-none transition-colors hover:border-foreground/50 focus:border-foreground/50 "
    "aria-invalid:border-destructive aria-invalid:hover:border-destructive aria-invalid:focus:border-destructive "
    "aria-invalid:focus-visible:ring-1 aria-invalid:focus-visible:ring-destructive "
    "disabled:pointer-events-none disabled:cursor-not-allowed disabled:bg-muted disabled:border-transparent "
    "disabled:text-muted-foreground data-[size=sm]:h-7";
constexpr Str kNativeSelectIcon =
    "pointer-events-none absolute end-2 top-1/2 size-4 -translate-y-1/2 text-muted-foreground select-none";
constexpr Str kNativeSelectContent =
    "relative z-50 max-h-(--ui-native-select-content-available-height) min-w-(--ui-native-select-trigger-width) "
    "overflow-x-hidden overflow-y-auto rounded-none border border-border bg-popover p-1 text-popover-foreground shadow-lg";
constexpr Str kNativeSelectItem =
    "group/option relative flex w-full cursor-default items-center gap-2 whitespace-nowrap rounded-none py-1.5 ps-2 pe-8 text-sm select-none "
    "hover:bg-primary/10 hover:text-primary-text data-[highlighted]:bg-primary/10 data-[highlighted]:text-primary-text "
    "data-[disabled]:pointer-events-none data-[disabled]:opacity-50";
constexpr Str kNativeSelectIndicator =
    "absolute end-2 flex size-4 items-center justify-center text-primary-text";
constexpr Str kNativeSelectGroupLabel = "px-2 py-0.5 text-[10px] font-semibold uppercase text-foreground";

namespace detail {

struct SelectSource {
  uintptr_t address;
  usize count;
  u64 revision, stamp, key;
  bool operator==(const SelectSource&) const = default;
};

inline Slice<const NativeSelectOption> select_snapshot(const NativeSelectProps& p, u64 stamp) {
  namespace tree = iw::ui::detail;
  Ui& ui = current_ui();
  using Rows = Slice<const NativeSelectOption>;
  struct Memo {
    Ui& ui;
    tree::Region* region = nullptr;
    Rows value;
    SelectSource deps{};
    explicit Memo(Ui& u) : ui(u) {}
    ~Memo() { tree::replace_region_data(ui, region, 0); }
  };
  SelectSource key{p.options_revision ? (uintptr_t)p.options.data : 0, p.options.len, p.options_revision, stamp, p.key};
  // Subscribe only while this call is present; a remount starts with a fresh snapshot.
  bool fresh = false;
  auto* slot = p.key ? tree::keyed_capture_slot(ui, p.site, p.key, fresh)
                     : tree::hook_get(ui, p.site, tree::HookKind::Subscription, tree::type_tag<Memo>());
  auto* m = slot ? (Memo*)slot->value : nullptr;
  if (fresh || !m || !(m->deps == key)) {
    if (tree::verifying(ui)) {
      // Replaying the same render can put a local array at a different address.
      bool same = m && key.count == m->deps.count && key.revision == m->deps.revision &&
                  key.stamp == m->deps.stamp && key.key == m->deps.key;
      for (usize i = 0; same && i < key.count; ++i) {
        const auto& a = p.options[i];
        const auto& b = m->value[i];
        same = a.value == b.value && a.label == b.label && a.group == b.group &&
               a.disabled == b.disabled && a.icon == b.icon;
      }
      if (!same) tree::verify_mismatch(ui, p.site, "NativeSelect options or key changed without a render");
      return m ? m->value : Rows{};
    }
    if (!m) m = tree::hook_construct<Memo>(ui, slot, ui);
    usize bytes;
    IW_CHECK(!__builtin_mul_overflow(key.count, sizeof(NativeSelectOption), &bytes));
    for (const auto& o : p.options) {
      IW_CHECK(!__builtin_add_overflow(bytes, o.value.len(), &bytes));
      IW_CHECK(!__builtin_add_overflow(bytes, o.label.len(), &bytes));
      IW_CHECK(!__builtin_add_overflow(bytes, o.group.len(), &bytes));
    }
    auto* rows = (NativeSelectOption*)tree::replace_region_data(ui, m->region, bytes);
    char* text = rows ? (char*)(rows + key.count) : nullptr;
    auto copy = [&](Str s) -> Str {
      if (!s.len()) return {};
      char* start = text;
      memcpy(start, s.ptr, s.len());
      text += s.len();
      return {start, s.len()};
    };
    for (usize i = 0; i < key.count; ++i) {
      const auto& o = p.options[i];
      IW_NEW(rows + i) NativeSelectOption{copy(o.value), copy(o.label), copy(o.group), o.disabled, o.icon};
    }
    m->deps = key;
    m->value = {rows, key.count};
  }
  tree::pin_region(ui, m->region);
  return m->value;
}

struct NativeSelectInputs : NativeSelectProps {
  u64 stamp;
  // component calls it: operator== reads these texts at the next render, when a caller's String (the
  // parent's state) may have freed its buffer, so they are copied into the render region.
  void own() {
    value.own();
    default_value = str(default_value);
    id = str(id);
    label = str(label);
    classes = str(classes);
  }
  bool operator==(const NativeSelectInputs& o) const {
    return options.data == o.options.data && options.len == o.options.len && stamp == o.stamp &&
           options_revision == o.options_revision && value == o.value && default_value == o.default_value &&
           size == o.size && disabled == o.disabled && invalid == o.invalid &&
           id == o.id && label == o.label && classes == o.classes &&
           ((!on_value_change && !o.on_value_change) || callbacks_equal(on_value_change, o.on_value_change));
  }
};

inline Str option_text(const NativeSelectOption& o) { return o.label.len() ? o.label : o.value; }

// The next enabled option from `from` in direction dir (-1, 1), or -1.
inline i32 select_step(Slice<const NativeSelectOption> o, i32 from, i32 dir) {
  for (i32 i = from + dir; i >= 0 && i < (i32)o.len; i += dir)
    if (!o[(u32)i].disabled) return i;
  return -1;
}
inline i32 select_edge(Slice<const NativeSelectOption> o, bool last) {
  return select_step(o, last ? (i32)o.len : -1, last ? -1 : 1);
}

// Which option a value selects: the first with it; none: -1, or with fallback the first enabled
// option (a select without a selected option shows its first one).
inline i32 select_index(Slice<const NativeSelectOption> o, Str value, bool fallback) {
  for (u32 i = 0; i < o.len; i++)
    if (o[i].value == value) return (i32)i;
  if (!fallback) return -1;
  return select_edge(o, false);
}

inline char select_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

// Whether text (leading spaces skipped) starts with prefix, ASCII letters compared case-insensitively.
inline bool select_starts(Str text, Str prefix) {
  usize k = 0;
  while (k < text.len() && text[k] == ' ') k++;
  if (text.len() - k < prefix.len()) return false;
  for (usize i = 0; i < prefix.len(); i++)
    if (select_lower(text[k + i]) != select_lower(prefix[i])) return false;
  return true;
}

// Chromium's type-ahead for selects: characters typed less than a second apart build a prefix
// searched from the option after the current one (from the current one once the prefix has two
// characters), wrapping; a repeated first character cycles through the options starting with it.
struct SelectTypeAhead {
  char buf[64];
  u32 len = 0;
  u64 last = 0;     // when the last character came (the UI clock)
  bool consume_space = false;
};
constexpr u64 kSelectTypeAheadNs = 1000000000ull;

inline bool select_typing(const SelectTypeAhead& t, u64 now) { return t.len && now - t.last < kSelectTypeAheadNs; }

inline i32 select_type_ahead(SelectTypeAhead& t, Slice<const NativeSelectOption> o, i32 current, Str typed, u64 now) {
  if (!typed.len() || !o.len) return -1;
  if (!select_typing(t, now)) t.len = 0;
  t.last = now;
  if (t.len + typed.len() <= sizeof t.buf) {
    memcpy(t.buf + t.len, typed.ptr, typed.len());
    t.len += (u32)typed.len();
  }
  Str prefix(t.buf, t.len);
  i32 offset = 1;
  Str cycle = typeahead_detail::cycling_prefix(prefix);
  if (cycle.len()) prefix = cycle;
  else if (t.len > typed.len()) offset = 0;
  i32 n = (i32)o.len;
  i32 i = current < 0 ? 0 : (current + offset) % n;
  for (i32 k = 0; k < n; k++, i = (i + 1) % n)
    if (!o[(u32)i].disabled && select_starts(option_text(o[(u32)i]), prefix)) return i;
  return -1;
}

inline bool select_inside(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p && ancestor; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

// Store only grouped ranges. Ungrouped lists need no index. Offsets include each header exactly
// once, including when the window starts in the middle of an optgroup.
struct SelectMetrics {
  Slice<const NativeSelectOption> options;
  u64 revision = 0;
  struct Group { u32 first, end; };
  Array<Group> groups;
  f32 row = 32, header = 28;
  void reset(const NativeSelectInputs& p) {
    auto o = p.options;
    bool same = options.data == o.data && options.len == o.len;
    if (same && revision == p.stamp) return;
    options = o;
    revision = p.stamp;
    groups.clear();
    for (u32 i = 0; i < o.len;) {
      if (!o[i].group.len()) { ++i; continue; }
      u32 first = i++;
      while (i < o.len && o[i].group == o[first].group) ++i;
      groups.push({first, i});
    }
  }
  u32 headers_before(u32 i) const {
    u32 lo = 0, hi = groups.len;
    while (lo < hi) {
      u32 mid = lo + (hi - lo) / 2;
      if (groups[mid].first < i) lo = mid + 1; else hi = mid;
    }
    return lo;
  }
  f32 top(u32 i) const { return i * row + headers_before(i) * header; }
  const Group* group_at(u32 i) const {
    u32 count = headers_before(i + 1);
    return count && i < groups[count - 1].end ? &groups[count - 1] : nullptr;
  }
  u32 index_at(f32 y) const {
    if (!groups.len) return min((u32)options.len, (u32)(max(0.0f, y) / row));
    u32 lo = 0, hi = options.len;
    while (lo < hi) {
      u32 mid = lo + (hi - lo) / 2;
      if (top(mid + 1) <= y) lo = mid + 1; else hi = mid;
    }
    return lo;
  }
};

struct SelectWindow {
  u32 first = 0, end = 0;
  bool operator==(const SelectWindow&) const = default;
};

// Handlers read the latest options and callback, even before a pending choice re-renders.
struct NativeSelectLive {
  Slice<const NativeSelectOption> options;
  Fn<void(Str)> on_change;
  bool controlled = false;
  i32 selected = -1;  // the option shown (a choice updates it at once, before the render)
};

struct SelectRowBinding {
  StateHandle<u32> revision;
  Ref<Element*> element;
};
struct SelectHighlight {
  i32 at = -1;
  StateHandle<u32> trigger_revision;
  HashMap<u32, SelectRowBinding> rows;  // mounted options only
  StateHandle<SelectWindow> window;
  StateHandle<u32> popup_revision;
  bool opening = false;
};

struct NativeSelectHooks {
  Ui* ui;
  Ref<String> own;  // option value survives insertions, removals and reorder
  Ref<bool> has_own;
  StateHandle<u32> selection_revision;
  StateHandle<bool> open;
  Ref<SelectHighlight> highlight;
  Ref<SelectTypeAhead> typing;
  Ref<NativeSelectLive> live;
  Ref<Element*> list;
  Ref<SelectMetrics> metrics;

  SelectWindow range(f32 scroll, f32 height) const {
    auto& m = metrics.get();
    return {m.index_at(scroll - 2 * m.row), min((u32)m.options.len, m.index_at(scroll + height + 2 * m.row) + 1)};
  }

  void sync_window(Element* el) const {
    if (!el) return;
    auto& hl = highlight.get();
    // The first layout may have unbounded height. Reveal once the anchor publishes the real
    // available height, never in response to subsequent resizes during independent scrolling.
    if (hl.opening && el->parent && find_attr(el->parent, "--ui-native-select-content-available-height")) {
      hl.opening = false;
      reveal(hl.at);
    }
    hl.window.set(range(el->scroll().y, min(el->rect.h(), ui->document()->viewport.y)));
  }

  void reveal(i32 i) const {
    Element* el = list.get();
    if (!el || i < 0) return;
    auto& m = metrics.get();
    f32 bottom = m.top((u32)i + 1) + resolve(el->style->layout.padding[SideTop], el->rect.w());
    f32 top = bottom - m.row, y = el->scroll().y;
    f32 height = el->rect.h() - el->style->layout.border[SideTop] - el->style->layout.border[SideBottom];
    scroll_to(el, {el->scroll().x, min(top, max(y, bottom - height))});
  }

  // A choice: the value changes (uncontrolled), the parent hears it.
  void choose(i32 i) const {
    NativeSelectLive* l = live.ptr();
    if (!l || i < 0 || i >= (i32)l->options.len || l->options[(u32)i].disabled || i == l->selected) return;
    Str value = l->options[(u32)i].value;
    if (!l->controlled) {
      l->selected = i;
      own.get().clear();
      own.get().append(value);
      has_own.set(true);
      selection_revision.set(selection_revision.get() + 1);
    }
    Fn<void(Str)> notify = l->on_change;
    if (!notify) return;
    // Snapshot value into scratch so a synchronous unmount inside notify cannot free it.
    ArenaScope scope(scratch());
    if (value.len()) {
      char* copy = arena_array<char>(scratch(), value.len());
      memcpy(copy, value.ptr, value.len());
      value = {copy, value.len()};
    }
    notify(value);
  }

  // Opens the list, the selected option highlighted (else the first enabled one) and in view.
  void show() const {
    NativeSelectLive* l = live.ptr();
    if (!l) return;
    i32 at = l->selected;
    if (at < 0 || l->options[(u32)at].disabled) at = select_edge(l->options, false);
    highlight.get().at = at;
    highlight.get().opening = true;
    open.set(true);
  }

  void move_highlight(i32 to, bool reveal = true) const {
    auto& hl = highlight.get();
    if (to < 0 || (u32)to >= live.get().options.len) return;
    if (to == hl.at) { if (reveal) this->reveal(to); return; }
    i32 old = hl.at;
    hl.at = to;
    auto invalidate = [](StateHandle<u32> r) { if (r.alive()) r.set(r.get() + 1); };
    if (auto* r = hl.rows.find((u32)old)) invalidate(r->revision);
    if (auto* r = hl.rows.find((u32)to)) invalidate(r->revision);
    invalidate(hl.trigger_revision);
    auto w = hl.window.get();
    if ((u32)old < w.first || (u32)old >= w.end || (u32)to < w.first || (u32)to >= w.end)
      invalidate(hl.popup_revision);  // the one offscreen active descendant changes
    if (reveal) this->reveal(to);
  }

  void key(Event& e) const {
    using platform::Key;
    NativeSelectLive* l = live.ptr();
    if (!l) return;
    Slice<const NativeSelectOption> o = l->options;
    bool alt = (e.mods & platform::ModAlt) != 0;
    bool plain = !(e.mods & (platform::ModAlt | platform::ModCtrl | platform::ModSuper));
    bool typing_now = select_typing(typing.get(), ui->now());
    Key k = e.key;
    typing.get().consume_space = false;
    if (!open.get()) {
      bool opens = (k == Key::F4 && plain) || (alt && (k == Key::Up || k == Key::Down)) || (k == Key::Space && !typing_now);
#if IW_OS_MACOS
      opens = opens || ((k == Key::Up || k == Key::Down || k == Key::Enter) && plain);
#endif
      if (opens) {
        e.prevent_default();
        typing.get().consume_space = k == Key::Space;
        show();
        return;
      }
      if (k == Key::Space) {
        e.prevent_default();  // part of a type-ahead (its Text event): no activation
        return;
      }
      if (!plain) return;
      i32 to = -1;
      if (k == Key::Down || k == Key::Right) to = select_step(o, l->selected, 1);
      else if (k == Key::Up || k == Key::Left) to = l->selected < 0 ? select_edge(o, false) : select_step(o, l->selected, -1);
      else if (k == Key::Home) to = select_edge(o, false);
      else if (k == Key::End) to = select_edge(o, true);
      else return;
      e.prevent_default();
      choose(to);
      return;
    }
    i32 h = highlight.get().at;
    if (k == Key::Escape) {
      e.prevent_default();
      open.set(false);
      return;
    }
    if (k == Key::Enter || k == Key::KpEnter || (k == Key::Space && !typing_now) || (k == Key::F4 && plain) ||
        (alt && (k == Key::Up || k == Key::Down))) {
      e.prevent_default();
      typing.get().consume_space = k == Key::Space;
      StateHandle<bool> close = open;
      choose(h);
      if (close.alive()) close.set(false);
      return;
    }
    if (k == Key::Space) {
      e.prevent_default();
      return;
    }
    if (k == Key::Tab) {  // chooses, and the focus moves on
      StateHandle<bool> close = open;
      choose(h);
      if (close.alive()) close.set(false);
      return;
    }
    i32 to = -1;
    if (k == Key::Down) to = select_step(o, h, 1);
    else if (k == Key::Up) to = h < 0 ? select_edge(o, false) : select_step(o, h, -1);
    else if (k == Key::Home) to = select_edge(o, false);
    else if (k == Key::End) to = select_edge(o, true);
    else if (k == Key::PageDown || k == Key::PageUp) {
      // A page: as many options as the list shows, less one.
      f32 rh = metrics.get().row, lh = list.get() ? list.get()->rect.h() : 0;
      i32 page = rh > 0 ? max(1, (i32)(lh / rh) - 1) : 1;
      i32 dir = k == Key::PageDown ? 1 : -1;
      to = h;
      for (i32 s = 0; s < page; s++) {
        i32 next = select_step(o, to, dir);
        if (next < 0) break;
        to = next;
      }
    } else {
      return;
    }
    e.prevent_default();
    move_highlight(to);
  }

  // Type-ahead: closed, it chooses; open, it highlights.
  void text(Event& e) const {
    NativeSelectLive* l = live.ptr();
    SelectTypeAhead* t = typing.ptr();
    if (!l || !t || (e.mods & (platform::ModCtrl | platform::ModAlt | platform::ModSuper)) || !e.text.len()) return;
    if ((u8)e.text[0] < 0x20 || e.text[0] == 0x7f) return;
    e.prevent_default();
    bool consume = t->consume_space && e.text == Str(" ");
    t->consume_space = false;
    if (consume) return;
    bool is_open = open.get();
    i32 to = select_type_ahead(*t, l->options, is_open ? highlight.get().at : l->selected, e.text, ui->now());
    if (to < 0) return;
    if (is_open) move_highlight(to);
    else choose(to);
  }
};

// A highlight inside the window only schedules the trigger and the two affected rows.
struct SelectViewPart {
  Ref<NativeSelectHooks> hooks;
  Str base;
  i32 index;
  bool open;
};
inline Node* select_view_part(const SelectViewPart& p) {
  auto revision = use_state(0u);
  const NativeSelectHooks* h = p.hooks.ptr();
  Node* n = clone(children()[0]);
  if (!h) return n;
  auto& hl = h->highlight.get();
  if (p.index < 0) {
    hl.trigger_revision = revision;
    if (p.open && hl.at >= 0) n->attr("aria-activedescendant", decimal_attr_value((u32)hl.at, p.base, "-option-"));
  } else {
    Ref<Element*> row = use_ref<Element*>(nullptr);
    u32 index = (u32)p.index;
    hl.rows.set(index, {revision, row});
    n->ref(row);
    if (p.index == hl.at) n->data("highlighted", Str());
  }
  return n;
}
struct SelectFont {
  FontFamily family;
  u16 weight;
  bool italic, tabular;
  TextTransform transform;
  f32 size, spacing, scale;
  text::FontCollection* fonts;
  bool operator==(const SelectFont&) const = default;
};
struct SelectWidth {
  SelectFont font{};
  f32 width = -1;
  f32 measure(Document* doc, Element* el, Slice<const NativeSelectOption> options) {
    auto p = text::text_params(*el->style, doc->scale);
    p.white_space = WhiteSpace::NoWrap;
    auto* fonts = doc->text_input ? doc->text_input->fonts : nullptr;
    SelectFont key{p.family, p.weight, p.italic, p.tabular_nums, p.transform, p.size, p.letter_spacing, p.scale, fonts};
    if (width >= 0 && font == key) return width;
    font = key;
    width = 0;
    TextLayout scratch;
    scratch.fonts = fonts ? fonts : text::fonts_system();
    for (const auto& option : options) {
      text::text_layout_set(&scratch, option_text(option), p);
      f32 extra = option.icon != icons::None ? 24.f : 0.f;
      width = max(width, text::text_max_content(&scratch) + extra);
    }
    return width;
  }
};

struct SelectPopup {
  Ref<NativeSelectHooks> h;
  Str base;
  Slice<const NativeSelectOption> options;
  u64 revision;
  i32 selected;
  bool operator==(const SelectPopup& o) const {
    return h.index == o.h.index && h.gen == o.h.gen && options.data == o.options.data && options.len == o.options.len &&
           selected == o.selected && base == o.base && revision == o.revision;
  }
};

inline Node* select_popup(const SelectPopup& p) {
  Ref<NativeSelectHooks> hr = p.h;
  const NativeSelectHooks* h = hr.ptr();
  if (!h) return nullptr;
  auto& hl = h->highlight.get();
  auto& m = h->metrics.get();
  auto opts = p.options;
  f32 view = document()->viewport.y;
  auto window = use_state_with([&] { return h->range(0, view); });
  hl.window = window;
  hl.popup_revision = use_state(0u);
  SelectWindow w = window.get();
  w.end = min(w.end, (u32)opts.len);
  w.first = min(w.first, w.end);
  // These bindings are filled by the row renders below. Drop the old window without retaining
  // a cleanup (and a whole popup render region) on every row.
  hl.rows.clear();

  Str set_size = decimal_attr_value((u32)opts.len);
  auto option = [&](u32 i) {
    const NativeSelectOption& o = opts[i];
    bool sel = (i32)i == p.selected;
    Str label = option_text(o);
    // A blank option still gets the same font line box as a labeled one, at any device scale.
    Node* text = label.len() ? el(Tag::Span, "", label) : el(Tag::Span, "whitespace-pre", " ")->aria("hidden", "true");
    Node* glyph = o.icon != icons::None ? icon("size-4 shrink-0 opacity-80", o.icon)->aria("hidden", "true") : nullptr;
    auto* n = static_cast<ElementNode*>(div(kNativeSelectItem, glyph, text,
        sel ? el(Tag::Span, kNativeSelectIndicator, icon("size-4", icons::Check)) : nullptr));
    n->attr_cap = o.disabled ? 8 : 6;
    n->attrs = alloc<Attr>(n->attr_cap);
    n->role("option")->attr("id", decimal_attr_value(i, p.base, "-option-"))
        ->attr("aria-selected", sel ? Str("true") : Str("false"))
        ->attr("data-slot", "native-select-option")
        ->attr("aria-posinset", decimal_attr_value(i + 1))->attr("aria-setsize", set_size);
    i32 idx = (i32)i;
    if (o.disabled) n->attr("data-disabled", Str())->attr("aria-disabled", "true");
    else
      n->on_pointer_enter([hr, idx] {
         if (const NativeSelectHooks* cur = hr.ptr()) cur->move_highlight(idx, false);
       })->on_click([hr, idx] {
        const NativeSelectHooks* cur = hr.ptr();
        if (!cur) return;
        StateHandle<bool> close = cur->open;
        cur->choose(idx);
        if (close.alive()) close.set(false);
      });
    return component(select_view_part, SelectViewPart{hr, {}, idx, true}, n)->key(i);
  };
  auto spacer = [&](f32 height) {
    return div("h-(--select-spacer)")->var("--select-spacer", fmt("%.4fpx", (f64)height))->aria("hidden", "true");
  };
  Ref<Element*> header = use_ref<Element*>(nullptr);
  Node** rows = alloc<Node*>(w.end - w.first + 3);
  u32 nrows = 0;
  bool have_header = false;
  if (w.first) rows[nrows++] = spacer(m.top(w.first))->key("before");
  bool pinned = hl.at >= 0 && ((u32)hl.at < w.first || (u32)hl.at >= w.end);
  u32 active = (u32)max(hl.at, 0);
  const auto* active_group = pinned ? m.group_at(active) : nullptr;
  auto pin = [&] {
    return div("absolute inset-x-1 top-(--select-offset)", option(active))
        ->var("--select-offset", fmt("%.4fpx", (f64)(m.top(active + 1) - m.row + 4)))->key("active");
  };
  u32 next_group = m.headers_before(w.first);
  if (next_group && m.groups[next_group - 1].end > w.first) --next_group;
  for (u32 i = w.first; i < w.end;) {
    // Group membership, keys and offsets all use the same revision, even if a caller
    // edits its source rows before advancing the revision.
    if (next_group == m.groups.len || m.groups[next_group].first > i) {
      rows[nrows++] = option(i++);
      continue;
    }
    const auto* group = &m.groups[next_group++];
    u32 end = min(w.end, group->end);
    u32 start = group->first;
    Str group_label = opts[start].group;
    Node** items = alloc<Node*>(end - i + 2);
    u32 n = 0;
    if (i == start) {
      Node* label = div(kNativeSelectGroupLabel, group_label)->role("presentation")
                        ->data("slot", "native-select-optgroup-label");
      if (!have_header) label->ref(header);
      have_header = true;
      items[n++] = label;
    }
    for (u32 k = i; k < end; k++) items[n++] = option(k);
    if (pinned && active_group == group) {
      items[n++] = pin();
      pinned = false;
    }
    rows[nrows++] = div("", Slice<Node*>(items, n))->role("group")->aria("label", group_label)
                        ->data("slot", "native-select-optgroup")->key((1ull << 32) + start);
    i = end;
  }
  if (w.end < opts.len) rows[nrows++] = spacer(m.top(opts.len) - m.top(w.end))->key("after");
  // Wheel scrolling does not change the keyboard highlight. Keep its ID in the accessibility
  // tree at the actual offscreen position, without mounting the intervening options.
  if (pinned) {
    Node* off = pin();
    if (active_group) {
      off = div("", off)->role("group")->aria("label", opts[active_group->first].group)->data("slot", "native-select-optgroup")
              ->key((1ull << 32) + active_group->first);
    }
    rows[nrows++] = off;
  }
  use_layout_effect(
      [hr, header, w] {
        const NativeSelectHooks* cur = hr.ptr();
        if (!cur) return;
        auto& m = cur->metrics.get();
        f32 row = m.row, group = m.header;
        if (auto* r = cur->highlight.get().rows.find(w.first))
          if (auto* el = r->element.get(); el && el->rect.h() > 0) m.row = el->rect.h();
        if (auto* el = header.get(); el && el->rect.h() > 0) m.header = el->rect.h();
        if (row != m.row || group != m.header) {
          auto rev = cur->highlight.get().popup_revision;
          if (rev.alive()) rev.set(rev.get() + 1);
        }
        if (auto* el = cur->list.get()) {
          cur->sync_window(el);
          layout_observe(el, [hr](Element* sc) {
            if (const NativeSelectHooks* live = hr.ptr()) live->sync_window(sc);
          });
        }
      },
      w, opts.data, opts.len, p.revision);
  return fragment(Slice<Node*>(rows, nrows));
}

inline Node* native_select(const NativeSelectInputs& p) {
  Slice<const NativeSelectOption> opts = p.options;
  Ref<NativeSelectHooks> hr = use_ref(NativeSelectHooks{});
  NativeSelectHooks* h = hr.ptr();
  *h = {.ui = &current_ui(),
        .own = use_ref<String>({}),
        .has_own = use_ref(false),
        .selection_revision = use_state(0u),
        .open = use_state(false),
        .highlight = use_ref(SelectHighlight{}),
        .typing = use_ref(SelectTypeAhead{}),
        .live = use_ref(NativeSelectLive{}),
        .list = use_ref<Element*>(nullptr),
        .metrics = use_ref(SelectMetrics{})};
  h->metrics.get().reset(p);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Str base = use_id();
  // Not use_controllable_state: with no option at the stored value, the render adopts the first
  // enabled option as its own value, a write a state setter cannot make during the render.
  bool controlled = p.value.set;
  Str requested = controlled ? p.value.value : h->has_own.get() ? h->own.get().str() : p.default_value;
  i32 selected = use_memo([&] { return select_index(opts, requested, !controlled); },
                             deps(opts.data, opts.len, p.stamp, requested, controlled));
  if (!controlled && selected >= 0 && (!h->has_own.get() || opts[(u32)selected].value != requested)) {
    h->has_own.set(true);
    h->own.get().clear();
    h->own.get().append(opts[(u32)selected].value);
  }
  if (NativeSelectLive* l = h->live.ptr()) *l = {opts, p.on_value_change, controlled, selected};
  bool is_open = h->open.get() && !p.disabled;
  if (!is_open && h->highlight.get().rows.len) h->highlight.get().rows.clear();

  StateHandle<bool> open = h->open;
  overlay::Layer* layer = overlay::use_dismissable_layer(
      h->list,
      {.open = is_open,
       // A press on the trigger closes the list itself (its own handler).
       .on_pointer_down_outside = [trigger](Event& e) {
         if (select_inside(trigger.get(), e.target)) e.prevent_default();
       },
       .on_dismiss = [open] { open.set(false); }});
  if (is_open && h->highlight.get().at >= (i32)opts.len) h->highlight.get().at = selected;
  Str shown = selected >= 0 ? option_text(opts[(u32)selected]) : Str();
  IconId shown_icon = selected >= 0 ? opts[(u32)selected].icon : icons::None;
  auto width = use_ref(SelectWidth{});
  Node* leading =
      shown_icon != icons::None ? icon("size-4 shrink-0 opacity-80", shown_icon)->aria("hidden", "true") : nullptr;
  Node* value = el(Tag::Span, "min-w-0 flex-1 truncate", shown)->data("slot", "native-select-value");
  use_layout_effect(
      [hr, width, trigger] {
        width.get().width = -1;
        if (auto* el = trigger.get())
          ui::detail::layout_intrinsic_width(el, [hr, width](Element* e) {
            if (const NativeSelectHooks* cur = hr.ptr())
              return width.get().measure(cur->ui->document(), e, cur->live.get().options);
            return 0.0f;
          });
      },
      opts.data, opts.len, p.stamp);
  constexpr Str kTrigger = class_literals::joined<kNativeSelectUserAgent, kNativeSelect>;
  Node* select = el(Tag::Button, merge(kTrigger, p.classes), leading, value)
                     ->ref(trigger)
                     ->attr("type", "button")
                     ->role("combobox")
                     ->data("slot", "native-select")
                     ->data("size", p.size == NativeSelectSize::Sm ? Str("sm") : Str("default"))
                     ->aria("haspopup", "listbox")
                     ->aria("expanded", is_open ? Str("true") : Str("false"))
                     ->on(EventType::KeyDown,
                          [hr](Event& e) {
                            if (const NativeSelectHooks* cur = hr.ptr()) cur->key(e);
                          })
                     ->on(EventType::Text,
                          [hr](Event& e) {
                            if (const NativeSelectHooks* cur = hr.ptr()) cur->text(e);
                          })
                     ->on_pointer_down([hr](Event& e) {
                       if (e.button != platform::MouseButton::Left) return;
                       if (const NativeSelectHooks* cur = hr.ptr()) {
                         if (cur->open.get()) cur->open.set(false);
                         else cur->show();
                       }
                     });
  if (p.id.len()) select->attr("id", p.id);
  if (p.label.len()) select->aria("label", p.label);
  if (p.disabled) select->disabled();
  if (p.invalid) select->aria("invalid", "true");
  // The popup is the only element using the component's unique id.
  if (is_open) select->aria("controls", base);
  select = component(select_view_part, SelectViewPart{hr, base, -1, is_open}, select);

  Node* popup = nullptr;
  if (is_open) {
    Node* content = div(kNativeSelectContent, component(select_popup, SelectPopup{hr, base, opts, p.stamp, selected}))
                        ->ref(h->list)
                        ->attr("id", base)
                        ->role("listbox")
                        ->data("slot", "native-select-content")
                        ->data("state", "open")
                        ->on(EventType::Scroll,
                             [hr](Event& e) {
                               if (e.current == e.target)
                                 if (const NativeSelectHooks* cur = hr.ptr()) cur->sync_window(e.current);
                             })
                        ->on_pointer_down([](Event& e) { e.prevent_default(); });
    if (p.label.len()) content->aria("label", p.label);
    popup = overlay::Portal(
        {.slot = "native-select-portal"},
        overlay::layer_scope(layer,
                             overlay::AnchoredContent({.anchor = trigger, .align = overlay::AnchoredAlign::Start,
                                                       .side_offset = 4, .collision_padding = 8, .name = "native-select"},
                                                      content)));
  }
  return div(kNativeSelectWrapper, select,
                icon(kNativeSelectIcon, icons::ChevronDown)->aria("hidden", "true")->data("slot", "native-select-icon"), popup)
      ->data("slot", "native-select-wrapper");
}

#if IW_DEBUG
inline u32 select_stale_revisions = 0;

struct CheckedSelectInputs {
  uintptr_t source;
  usize count;
  u64 revision, hash;
  Str label;
  u64 key;
  Site site;
  Str component = "NativeSelect";
  void debug_check_node_key(u64 applied) const {
    if (!key || applied != key)
      log_info("warning: %.*s at %s:%u:%u: key arrives after capture; pass it in props",
               (int)component.len(), component.ptr, site.file, site.line, site.column);
  }
};

// The verifier can compare the caller-built child. Forward it unchanged so it keeps its region.
inline Node* check_select_revision(const CheckedSelectInputs& p) {
  struct Snapshot { uintptr_t source; usize count; u64 revision, hash; bool warned; };
  auto last = use_ref(Snapshot{});
  auto& prev = last.get();
  if (prev.revision != p.revision || prev.source != p.source || prev.count != p.count)
    prev = {p.source, p.count, p.revision, p.hash, false};
  else if (p.revision && !prev.warned && prev.hash != p.hash) {
    prev.warned = true;
    ++select_stale_revisions;
    log_info("warning: %.*s '%.*s' at %s:%u:%u: options changed without advancing options_revision; bump it after edits or omit it for automatic detection",
             (int)p.component.len(), p.component.ptr, (int)p.label.len(), p.label.ptr ? p.label.ptr : "", p.site.file, p.site.line, p.site.column);
  }
  return const_cast<Node*>(children()[0]);
}
#endif

inline u64 select_options_hash(const NativeSelectProps& p) {
  u64 hash = 0;
  if (!p.options_revision || IW_DEBUG) {
    // Snapshot before the component memo check: comparing two slices after an in-place edit
    // would compare the new data with itself. Hash text bytes, not just their addresses.
    for (const auto& o : p.options) {
      hash = hash_bytes(o.value.ptr, o.value.len(), hash);
      hash = hash_bytes(o.label.ptr, o.label.len(), hash);
      hash = hash_bytes(o.group.ptr, o.group.len(), hash ^ (u64)o.disabled ^ ((u64)o.icon << 8));
    }
  }
  return hash;
}
}  // namespace detail

// <NativeSelect>: a component (its open state, highlight and type-ahead live in its instance).
inline Node* NativeSelect(const NativeSelectProps& p) {
  u64 hash = detail::select_options_hash(p);
  detail::NativeSelectInputs input{p, p.options_revision ? p.options_revision : hash};
  input.options = detail::select_snapshot(p, input.stamp);
  auto* select = component(detail::native_select, input);
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, p.on_value_change || p.disabled,
                                    "NativeSelect: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
  select = component(detail::check_select_revision,
                detail::CheckedSelectInputs{(uintptr_t)p.options.data, p.options.len, p.options_revision, hash,
                                            p.label, p.key, p.site}, select);
#endif
  return p.key ? select->key(p.key) : select;
}

}  // namespace iw::ui::components
