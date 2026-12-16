#pragma once
// Select({.options = {rows, IW_COUNT(rows)}, .default_value = "apple", .name = "fruit"});
// Rows use NativeSelectOption (value, label, group, disabled); their strings are captured before
// returning. A controlled parent passes .value and .on_value_change:
//   Select({.options = {rows, IW_COUNT(rows)}, .value = fruit.get(), .on_value_change = [fruit](Str v) { fruit.set(String(v)); }});
// Closed: only the trigger and optional named form field mount. Opening mounts the options;
// pointer and keyboard navigation move real focus without rebuilding the list.
#include "ui/components/menu.h"
#include "ui/components/native_select.h"

namespace iw::ui::components {

enum class SelectPosition : u8 { ItemAligned, Anchored };
struct SelectContentProps {
  SelectPosition position = SelectPosition::ItemAligned;
  Side side = SideBottom;
  overlay::AnchoredAlign align = overlay::AnchoredAlign::Start;
  f32 side_offset = 4;
  f32 align_offset = 0;
  Str classes;
  bool operator==(const SelectContentProps&) const = default;
};

enum class SelectVariant : u8 { Default, Inline, Icon };

struct SelectProps {
  Slice<const NativeSelectOption> options;
  overlay::Controlled<Str> value;  // set: controlled
  Str default_value;
  bool disabled = false, required = false, invalid = false;  // invalid marks the trigger
  Str name, id, label, placeholder, classes;
  Fn<void(Str)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  SelectContentProps content;
  SelectVariant variant = SelectVariant::Default;
  IconId trigger_icon = icons::None;  // fallback icon for SelectVariant::Icon when no option icon is active
  u64 options_revision = 0;  // as in NativeSelect: advance after any edit, or leave zero to detect edits
  u64 key = 0;               // keyed lists: pass the stable key here, before capture
  Site site = {__builtin_FILE(), __builtin_LINE(), __builtin_COLUMN()};
};

namespace detail {
inline constexpr Str kSelectTrigger =
    "rounded-none flex h-8 w-fit items-center justify-between gap-2 whitespace-nowrap border border-transparent "
    "bg-transparent px-2 py-1 text-sm text-foreground outline-none transition-colors "
    "data-[placeholder]:text-muted-foreground hover:border-foreground/50 focus:border-foreground/50 "
    "aria-invalid:border-destructive aria-invalid:hover:border-destructive aria-invalid:focus:border-destructive "
    "aria-invalid:focus-visible:ring-1 aria-invalid:focus-visible:ring-destructive "
    "disabled:cursor-not-allowed disabled:bg-muted disabled:border-transparent disabled:text-muted-foreground";
inline constexpr Str kSelectTriggerInline =
    "inline-flex h-auto w-fit items-center gap-1 whitespace-nowrap rounded-none border-0 bg-transparent px-1 py-0.5 "
    "text-sm font-medium text-foreground transition-colors outline-none data-[placeholder]:text-muted-foreground "
    "hover:text-primary-text focus-visible:ring-1 focus-visible:ring-ring "
    "disabled:pointer-events-none disabled:opacity-50";
inline constexpr Str kSelectTriggerIcon =
    "inline-flex size-8 shrink-0 items-center justify-center rounded-none border border-input bg-background p-0 "
    "text-foreground outline-none transition-colors hover:bg-primary/10 hover:text-primary-text "
    "hover:border-primary-text focus-visible:ring-1 focus-visible:ring-ring aria-invalid:border-destructive "
    "aria-invalid:focus-visible:ring-1 aria-invalid:focus-visible:ring-destructive "
    "disabled:pointer-events-none disabled:bg-muted disabled:border-border disabled:text-muted-foreground";
inline constexpr Str kSelectContent =
    "relative z-50 min-w-[8rem] overflow-hidden rounded-none border border-border bg-popover text-popover-foreground "
    "shadow-lg data-[state=open]:animate-in data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
    "data-[state=open]:fade-in-0 data-[state=closed]:zoom-out-95 data-[state=open]:zoom-in-95";
inline constexpr Str kSelectOption =
    "group/option relative flex w-full cursor-default items-center gap-2 rounded-none py-1.5 pe-8 ps-2 text-sm outline-hidden "
    "select-none hover:bg-primary/10 hover:text-primary-text focus:bg-primary/10 focus:text-primary-text "
    "data-[disabled]:pointer-events-none data-[disabled]:opacity-50";

struct SelectInputs : SelectProps {
  u64 stamp;
  bool operator==(const SelectInputs& o) const {
    return options.data == o.options.data && options.len == o.options.len && stamp == o.stamp &&
           value == o.value && default_value == o.default_value &&
           disabled == o.disabled && required == o.required && invalid == o.invalid && name == o.name &&
           id == o.id && label == o.label && placeholder == o.placeholder && classes == o.classes && content == o.content &&
           variant == o.variant && trigger_icon == o.trigger_icon &&
           callbacks_equal(on_value_change, o.on_value_change);
  }
};

struct SelectModel {
  Slice<const NativeSelectOption> rows;
  overlay::ControllableSetter<Str> set;
  i32 index = -1;
  bool controlled = false, disabled = false;
  Ref<V2> press;
  u64 value_hash = 0;  // of the committed value: a new value cancels a pending trigger press

  void choose(i32 i) {
    if (disabled || i < 0 || (usize)i >= rows.len || rows[i].disabled || index == i) return;
    if (!controlled) index = i;
    set(rows[i].value);
  }
};

// The scroll arrows overlay the viewport. Keep a focused row clear of an arrow when there
// are rows beyond that edge. The generic scroll_into_view only knows about the scrollport.
inline f32 select_reveal_delta(Element* view, const Rect& row) {
  f32 limit = scroll_max(view).y;
  if (!limit) return 0;
  Rect port = element_box(view).padding;
  f32 y = view->scroll().y, inset = min(20.f, max(0.f, (port.h() - row.h()) * 0.5f));
  f32 to = y;
  if (row.y0 < port.y0 + inset) to += row.y0 - port.y0 - inset;
  else if (row.y1 > port.y1 - inset) to += row.y1 - port.y1 + inset;
  return clamp(to, 0.f, limit) - y;
}

// Called only by the focus scope's opening autofocus, after layout and the selected-row reveal.
inline void select_place(Document* doc, Element* trigger, Element* list, Element* item) {
  if (!trigger || !list->parent) return;
  Element* viewport = item ? item->parent : nullptr;
  while (viewport && viewport != list && !find_attr(viewport, "data-select-viewport")) viewport = viewport->parent;
  Rect t = element_box(trigger, doc).border, l = element_box(list, doc).border;
  Rect i = item ? element_box(item, doc).border : l;
  f32 scroll_delta = viewport && viewport != list ? select_reveal_delta(viewport, i) : 0;
  f32 y = l.y0 + (t.y0 + t.y1 - i.y0 - i.y1) * 0.5f + scroll_delta;
  V2 target{clamp(t.x0, 0.f, max(0.f, doc->viewport.x - l.w())),
            clamp(y, 0.f, max(0.f, doc->viewport.y - l.h()))};
  Element* wrapper = list->parent;
  wrapper->set_offset(wrapper->offset() + target - V2{l.x0, l.y0});
  if (viewport && viewport != list)
    scroll_to(viewport, viewport->scroll() + V2{0, scroll_delta + target.y - y});
}

struct SelectRowProps {
  Ref<SelectModel> model;
  u32 i;
  u32 selected;
  bool operator==(const SelectRowProps& p) const {
    return model.index == p.model.index && model.gen == p.model.gen && i == p.i && selected == p.selected && option == p.option;
  }
  const NativeSelectOption* option;
};

inline Node* select_row(const SelectRowProps& p) {
  const auto& o = *p.option;
  auto level = use_context(kMenuContentContext).level;
  Node* mark = p.selected ? el(Tag::Span, kNativeSelectIndicator, icon("size-4", icons::Check))
                                ->data("slot", "select-item-indicator")->aria("hidden", "true") : nullptr;
  Node* glyph = o.icon != icons::None ? icon("size-4 shrink-0 opacity-80", o.icon)->aria("hidden", "true") : nullptr;
  Node* row = div(kSelectOption, mark, glyph, el(Tag::Span, "", option_text(o)))->role("option")
                  ->aria("selected", p.selected ? Str("true") : Str("false"))->data("state", p.selected ? Str("checked") : Str("unchecked"))
                  ->data("slot", "select-item");
  return menu_item_node(row, level, o.disabled, {.on_select = [m = p.model, i = p.i](Event&) {
    if (auto* model = m.ptr()) model->choose(i);
  }}, p.model.get().press);
}

struct SelectRows {
  Ref<SelectModel> model;
  Slice<const NativeSelectOption> rows;
  i32 selected;
  bool operator==(const SelectRows& o) const {
    return model.index == o.model.index && model.gen == o.model.gen && rows.data == o.rows.data &&
           rows.len == o.rows.len && selected == o.selected;
  }
};

inline Node* select_rows(const SelectRows& p) {
  auto row = [&](u32 i) { return component(select_row, SelectRowProps{p.model, i, (i32)i == p.selected, &p.rows[i]})->key(i + 1); };
  Node** groups = alloc<Node*>(p.rows.len);
  u32 count = 0;
  for (u32 i = 0; i < p.rows.len;) {
    Str label = p.rows[i].group;
    if (!label.len()) { groups[count++] = row(i++); continue; }
    u32 start = i;
    while (i < p.rows.len && p.rows[i].group == label) ++i;
    groups[count++] = div("", div(kNativeSelectGroupLabel, label)->aria("hidden", "true")->data("slot", "select-label"),
                             repeat(i - start, [&](u32 k) { return row(start + k); }))
                          ->role("group")->aria("label", label)->data("slot", "select-group")->key((1ull << 32) + start);
  }
  return fragment(Slice<Node*>(groups, count));
}

inline Node* select_viewport() {
  auto view = use_ref<Element*>(nullptr);
  auto edges = use_state(0u);
  auto hover = use_state(0);
  auto open = use_context(kMenuContext).open;
  int dir = open ? hover.get() : 0;
  if ((dir < 0 && !(edges.get() & 1)) || (dir > 0 && !(edges.get() & 2))) dir = 0;
  use_interval([view, dir] {
    if (Element* e = view.get()) scroll_to(e, e->scroll() + V2{0, dir * 16.f});
  }, dir ? 50 : 0);
  auto update = [edges](Element* e) {
    edges.set(u32(e->scroll().y > 0) | (u32(e->scroll().y < scroll_max(e).y) << 1));
  };
  use_layout_effect([view, update] {
    if (Element* e = view.get()) { layout_observe(e, update); update(e); }
  });
  auto scroll_button = [&](bool up) -> Node* {
    if (!(edges.get() & (up ? 1u : 2u))) return nullptr;
    auto step = [view, up] {
      if (Element* e = view.get()) scroll_to(e, e->scroll() + V2{0, up ? -32.f : 32.f});
    };
    return div(up ? Str("absolute inset-x-0 top-0 z-10 flex h-5 items-center justify-center bg-popover")
                     : Str("absolute inset-x-0 bottom-0 z-10 flex h-5 items-center justify-center bg-popover"),
                  icon("size-4", up ? icons::ChevronUp : icons::ChevronDown))
        ->data("slot", up ? Str("select-scroll-up-button") : Str("select-scroll-down-button"))->aria("hidden", "true")
        ->on_pointer_enter([hover, up] { hover.set(up ? -1 : 1); })
        ->on_pointer_leave([hover] { hover.set(0); })
        ->on_pointer_down([](Event& e) { e.prevent_default(); })->on_click(step);
  };
  return div("relative", div("max-h-[45vh] overflow-y-auto p-1", children())->ref(view)
                                    ->data("slot", "select-viewport")->attr("data-select-viewport", "")
                                    ->on(EventType::FocusIn, [](Event& e) {
                                      if (!e.target) return;
                                      auto* view = e.current;
                                      f32 dy = select_reveal_delta(view, element_box(e.target).border);
                                      if (dy) scroll_to(view, view->scroll() + V2{0, dy});
                                    })
                                    ->on(EventType::Scroll, [update](Event& e) { if (e.target == e.current) update(e.current); }),
                scroll_button(true), scroll_button(false));
}

inline Node* select_content(const SelectContentProps& p) {
  auto c = use_context(kMenuContext);
  auto* l = c.level.ptr();
  auto trigger = l ? l->trigger : Ref<Element*>{};
  return menu_content({.classes = merge(kSelectContent, p.classes), .slot = "select-content",
      .portal_slot = "select-portal", .anchored = {.anchor = trigger, .side = p.side, .align = p.align,
      .side_offset = p.side_offset, .align_offset = p.align_offset, .name = "select"}, .return_focus = trigger,
      .trigger_toggles = true, .listbox = true, .place_on_open = p.position == SelectPosition::ItemAligned ? select_place : nullptr});
}

struct SelectTriggerView {
  Ref<SelectModel> model;
  Str shown, label, classes;
  bool disabled, required, invalid, placeholder;
  SelectVariant variant = SelectVariant::Default;
  IconId icon = icons::None;
  IconId trigger_icon = icons::None;
  bool operator==(const SelectTriggerView& o) const {
    return model.index == o.model.index && model.gen == o.model.gen && shown == o.shown && label == o.label &&
           classes == o.classes && disabled == o.disabled && required == o.required && invalid == o.invalid &&
           placeholder == o.placeholder && variant == o.variant && icon == o.icon && trigger_icon == o.trigger_icon;
  }
};
inline Node* select_trigger_view(const SelectTriggerView& p) {
  auto typing = use_ref(SelectTypeAhead{});
  Str base = p.variant == SelectVariant::Inline ? kSelectTriggerInline
           : p.variant == SelectVariant::Icon ? kSelectTriggerIcon
                                              : kSelectTrigger;
  Node* trigger = nullptr;
  if (p.variant == SelectVariant::Icon) {
    IconId glyph = p.icon != icons::None ? p.icon
                 : p.trigger_icon != icons::None ? p.trigger_icon
                                                 : icons::ChevronDown;
    trigger = el(Tag::Button, merge(base, p.classes),
                    icon("size-4 shrink-0", glyph)->aria("hidden", "true"))
                  ->role("combobox")->attr("type", "button")->data("slot", "select-trigger")->data("variant", "icon");
  } else {
    bool compact = p.variant == SelectVariant::Inline;
    Node* leading = p.icon != icons::None
        ? icon(compact ? Str("size-3.5 shrink-0 opacity-80") : Str("size-4 shrink-0 opacity-80"), p.icon)->aria("hidden", "true")
        : nullptr;
    trigger = el(Tag::Button, merge(base, p.classes), leading,
                    el(Tag::Span, "", p.shown)->data("slot", "select-value"),
                    icon(compact ? Str("size-3.5 shrink-0 opacity-70") : Str("size-4 text-muted-foreground"), icons::ChevronDown)
                        ->aria("hidden", "true"))
                  ->role("combobox")->attr("type", "button")->data("slot", "select-trigger")
                  ->data("variant", compact ? Str("inline") : Str("default"));
  }
  Str aria_name = p.label.len() ? p.label : (p.variant == SelectVariant::Icon ? p.shown : Str{});
  if (aria_name.len()) trigger->aria("label", aria_name);
  if (p.required) trigger->aria("required", "true");
  if (p.invalid) trigger->aria("invalid", "true");
  if (p.placeholder) trigger->data("placeholder", "");
  Ui* u = &current_ui();
  trigger->on_key_down([typing, u](Event& e) {
    if (e.key == platform::Key::Space && select_typing(typing.get(), u->now())) e.prevent_default();
  });
  trigger->on_text([m = p.model, typing, u](Event& e) {
    auto* model = m.ptr();
    if (!model || model->disabled || !e.text.len() || (u8)e.text[0] < 0x20 || e.text[0] == 0x7f ||
        (e.mods & (platform::ModAlt | platform::ModCtrl | platform::ModSuper))) return;
    e.prevent_default();
    model->choose(select_type_ahead(typing.get(), model->rows, model->index, e.text, u->now()));
  });
  return menu_trigger(trigger, p.disabled, p.model.get().press);
}

inline Node* select_root(const SelectInputs& p) {
  auto chosen = overlay::use_controllable_state(p.value, p.default_value, p.on_value_change);
  Str value = chosen.value;
  i32 index =
      use_memo([&] { return select_index(p.options, value, false); }, deps(p.options.data, p.options.len, p.stamp, value));
  auto model = use_ref(SelectModel{});
  u64 value_hash = hash_of(value);
  bool committed = model.get().value_hash != value_hash;
  model.set({p.options, chosen.set, index, p.value.set, p.disabled, use_ref(V2{}), value_hash});
  auto open = overlay::use_controllable_state(overlay::Controlled<bool>{}, false);
  if (p.disabled) open.value = false;
  use_effect([set = open.set, disabled = p.disabled] { if (disabled) set(false); }, p.disabled);
  auto trigger = use_ref<Element*>(nullptr);
  Str id = use_id(), trigger_id = use_id();
  auto level = use_menu_level(&kDropdownMenuStyle, open, trigger, {}, true);
  // A new value supersedes a trigger press still opening the popup, also one whose trigger handler
  // has not run yet (a capture listener changed it); a relabel or reorder does not.
  if (MenuLevel* l = committed ? level.ptr() : nullptr) {
    l->pending_press = 0;
    end_press_on(l->doc, trigger.get());
  }
  bool empty = index < 0;
  IconId active_icon = empty ? icons::None : p.options[index].icon;
  auto* button = component(select_trigger_view, SelectTriggerView{model, empty ? p.placeholder : option_text(p.options[index]),
                                                              p.label, p.classes, p.disabled, p.required, p.invalid, empty,
                                                              p.variant, active_icon, p.trigger_icon});
  auto* content = component(select_content, p.content,
                       component(select_viewport, component(select_rows, SelectRows{model, p.options, index})));
  Node* field = nullptr;
  if (p.name.len()) {
    field = el(Tag::Input, "hidden")->attr("type", "hidden")->attr("name", p.name)->value(value)->aria("hidden", "true");
    if (p.disabled) field->disabled();
  }
  return provide(kMenuContext, MenuContext{level, id, p.id.len() ? p.id : trigger_id, open.value},
                    fragment(button, field, content));
}
}  // namespace detail

inline Node* Select(const SelectProps& p) {
  NativeSelectProps capture{.options = p.options, .options_revision = p.options_revision, .key = p.key, .site = p.site};
  u64 hash = detail::select_options_hash(capture);
  detail::SelectInputs input{p, p.options_revision ? p.options_revision : hash};
  // Memo comparisons and event-driven rerenders can outlive or follow edits to caller strings.
  input.value.own();
  input.default_value = str(p.default_value);
  input.name = str(p.name);
  input.id = str(p.id);
  input.label = str(p.label);
  input.placeholder = str(p.placeholder);
  input.classes = str(p.classes);
  input.content.classes = str(p.content.classes);
  input.options = detail::select_snapshot(capture, input.stamp);
  Node* n = component(detail::select_root, input);
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, p.on_value_change || p.disabled,
                                    "Select: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
  n = component(detail::check_select_revision,
           detail::CheckedSelectInputs{(uintptr_t)p.options.data, p.options.len, p.options_revision, hash,
                                       input.label, p.key, p.site, "Select"}, n);
#endif
  return p.key ? n->key(p.key) : n;
}

}  // namespace iw::ui::components
