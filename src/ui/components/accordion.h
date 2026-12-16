#pragma once
// Accordion and Collapsible track which items are open:
//   - Accordion: one item open at a time (collapsible: the open one closes too), or several
//     (multiple). Triggers are buttons with aria-expanded and aria-controls in an h3 (the reference's
//     Header); ArrowDown, ArrowUp, Home and End move the focus between them.
//   - Content (AccordionContent, CollapsibleContent): data-state="open"/"closed" drive the component's
//     classes (animate-accordion-down/up: height from 0 to the content's height and back, see
//     ui/anim.h); presence keeps closing content mounted until its animation ends. Like the reference, the
//     content publishes its measured size as --ui-accordion-content-height/width
//     (--ui-collapsible-content-height/width) for classes that read it, and content that is open
//     when it mounts does not animate open.
//
//   Accordion({.collapsible = true, .default_value = "item-1", .classes = "w-full"},
//             AccordionItem({.value = "item-1"},
//                           AccordionTrigger({}, "Is it accessible?"),
//                           AccordionContent({}, "Yes. It adheres to the WAI-ARIA design pattern.")));
//
//   Collapsible({.classes = "flex w-[350px] flex-col gap-2"},
//               CollapsibleTrigger({}, Button({.variant = ButtonVariant::Ghost}, "Toggle")),
//               CollapsibleContent({.classes = "flex flex-col gap-2"}, ...));
#include "ui/anim.h"
#include "ui/components/common.h"
#include "ui/icons.h"
#include "ui/overlay.h"

namespace iw::ui::components {

constexpr Str kAccordionItem = "border-b border-border last:border-b-0";
constexpr Str kAccordionTrigger =
    "flex flex-1 items-start justify-between gap-4 rounded-none py-4 text-start text-sm font-medium transition-all "
    "outline-none hover:underline focus-visible:ring-1 focus-visible:ring-ring "
    "disabled:pointer-events-none disabled:opacity-50 [&[data-state=open]>svg]:rotate-180";
constexpr Str kAccordionChevron =
    "pointer-events-none size-4 shrink-0 translate-y-0.5 text-muted-foreground transition-transform duration-200";
constexpr Str kAccordionContent =
    "overflow-hidden text-sm data-[state=closed]:animate-accordion-up data-[state=open]:animate-accordion-down";
constexpr Str kAccordionContentInner = "pt-0 pb-4";

struct AccordionProps {
  bool multiple = false;     // the reference type="multiple": items open and close independently
  bool collapsible = false;  // type="single": pressing the open item's trigger closes it
  bool disabled = false;
  // Uncontrolled: the values of the items open at first, separated by spaces ("item-1").
  Str default_value;
  // Controlled when set: the open values; presses call on_value_change only.
  overlay::Controlled<Str> value;
  Fn<void(Str value)> on_value_change;  // the new open values (space separated), valid during the call: copy to keep (String(v))
  Str classes;
  void own() { value.own(); }  // component calls it: copies a String value (overlay::Controlled)
};

struct AccordionItemProps {
  Str value;  // unique within its accordion, without spaces
  bool disabled = false;
  Str classes;
};

struct AccordionPartProps {
  Str classes;
};

struct CollapsibleProps {
  bool default_open = false;       // uncontrolled
  overlay::Controlled<bool> open;  // controlled when set
  bool disabled = false;
  Fn<void(bool open)> on_open_change;
  Str classes;
};

struct CollapsibleTriggerProps {
  // The only child is the trigger (asChild: a Button keeps its look); none: a plain button with
  // these classes wraps `label`.
  Str classes;
  Str label;
};

struct CollapsibleContentProps {
  Str classes;
};

namespace detail {

// Whether the space separated list has the value.
inline bool has_value(Str list, Str v) {
  for (usize i = 0; i < list.len();) {
    while (i < list.len() && list[i] == ' ') i++;
    usize j = i;
    while (j < list.len() && list[j] != ' ') j++;
    if (j > i && Str(list.ptr + i, j - i) == v) return true;
    i = j;
  }
  return false;
}

// What an accordion gives its items (trivially copyable).
struct AccordionContext {
  Str open;  // the open values, space separated (this render's copy)
  overlay::ControllableSetter<Str> set;
  bool multiple = false, collapsible = false, disabled = false;
  bool operator==(const AccordionContext& o) const {
    return open == o.open && set.own.index == o.set.own.index && set.own.gen == o.set.own.gen &&
           multiple == o.multiple && collapsible == o.collapsible && disabled == o.disabled;
  }
};
inline const Context<AccordionContext> kAccordionContext{};

struct AccordionItemContext {
  AccordionContext accordion;
  Str value;
  Str trigger_id, content_id;
  bool open = false, disabled = false;
  bool operator==(const AccordionItemContext& o) const {
    return accordion == o.accordion && value == o.value && trigger_id == o.trigger_id && content_id == o.content_id &&
           open == o.open && disabled == o.disabled;
  }
};
inline const Context<AccordionItemContext> kAccordionItemContext{};

// Presses an item's trigger: opens it (closing the others when single) or closes it.
inline void accordion_toggle(const AccordionItemContext& c) {
  const AccordionContext& a = c.accordion;
  String next;
  if (a.multiple) {
    for (usize i = 0; i < a.open.len();) {  // every other open value
      while (i < a.open.len() && a.open[i] == ' ') i++;
      usize j = i;
      while (j < a.open.len() && a.open[j] != ' ') j++;
      Str v(a.open.ptr + i, j - i);
      if (j > i && !(v == c.value)) {
        if (next.len()) next.append(' ');
        next.append(v);
      }
      i = j;
    }
    if (!c.open) {
      if (next.len()) next.append(' ');
      next.append(c.value);
    }
  } else if (!c.open) {
    next.append(c.value);
  } else if (!a.collapsible) {
    return;  // the open item stays open
  }
  a.set(next.str());
}

// ArrowDown, ArrowUp, Home, End on an accordion: the focus moves between its enabled triggers.
inline void accordion_key(Ui* ui, Event& e) {
  using platform::Key;
  if (e.key != Key::Down && e.key != Key::Up && e.key != Key::Home && e.key != Key::End) return;
  Element* triggers[64];
  u32 n = 0, at = 0xFFFFFFFF;
  for (Element* el = e.current->first; el && n < IW_COUNT(triggers);) {
    const Attr* slot = find_attr(el, "data-slot");
    if (slot && slot->value == "accordion-trigger" && !(el->state & StateDisabled)) {
      if (el == e.target || (e.target && e.target->parent == el)) at = n;
      triggers[n++] = el;
    }
    if (el->first && !(slot && slot->value == "accordion-content")) {
      el = el->first;
      continue;
    }
    while (el && el != e.current && !el->next) el = el->parent;
    if (!el || el == e.current) break;
    el = el->next;
  }
  if (!n || at == 0xFFFFFFFF) return;
  u32 to = e.key == Key::Home ? 0 : e.key == Key::End ? n - 1 : e.key == Key::Down ? (at + 1) % n : (at + n - 1) % n;
  e.prevent_default();
  ui->focus(triggers[to]);
}

// What the content of an accordion item or a collapsible shares.
struct ContentArgs {
  bool open = false;
  bool accordion = false;  // the accordion's variables and slot, else the collapsible's
  Str id, labelledby;
  Str classes;             // the content's own classes
};

// The content element: presence, data-state, the size variables, no animation when it mounts open.
inline Node* content_node(const ContentArgs& a, Node* inner) {
  PresenceState pr = use_presence(a.open);
  StateHandle<V2> size = use_state(V2{});
  Document* doc = document();
  Ref<Element*> ref = pr.ref;
  bool initial = pr.initial;
  // After the layout of each open or close (the reference measures on open changes too): the size the
  // variables publish. Content that mounts open shows open at once.
  use_layout_effect(
      [doc, ref, size, initial] {
        Element* el = ref.get();
        if (!el) return;
        if (initial) anim_finish(doc, el);
        V2 s = {el->rect.w(), anim_content_height(el)};
        if (!(s == size.get())) size.set(s);
      },
      pr.open);
  if (!pr.mounted) return nullptr;
  V2 s = size.get();
  Str h = s.y > 0 ? fmt("%gpx", (f64)s.y) : Str(), w = s.x > 0 ? fmt("%gpx", (f64)s.x) : Str();
  Node* n = (inner ? div(a.classes, inner) : div(a.classes))
                ->data("slot", a.accordion ? Str("accordion-content") : Str("collapsible-content"))
                ->data("state", pr.open ? Str("open") : Str("closed"))
                ->ref(ref);
  if (a.id.len()) n->attr("id", a.id);
  if (a.labelledby.len()) n->role("region")->aria("labelledby", a.labelledby);
  if (h.len()) n->var(a.accordion ? Str("--ui-accordion-content-height") : Str("--ui-collapsible-content-height"), h);
  if (w.len()) n->var(a.accordion ? Str("--ui-accordion-content-width") : Str("--ui-collapsible-content-width"), w);
  return n;
}

struct CollapsibleContext {
  overlay::ControllableSetter<bool> set;
  Str content_id;
  bool open = false, disabled = false;
  bool operator==(const CollapsibleContext& o) const {
    return set.own.index == o.set.own.index && set.own.gen == o.set.own.gen && content_id == o.content_id &&
           open == o.open && disabled == o.disabled;
  }
};
inline const Context<CollapsibleContext> kCollapsibleContext{};

// <Accordion>: its children are AccordionItem components.
inline Node* Accordion(const AccordionProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, p.on_value_change || p.disabled,
                                    "Accordion: .value with no on_value_change drops every change; "
                                    "use .default_value for a starting value");
#endif
  overlay::Controllable<Str> value = overlay::use_controllable_state(p.value, p.default_value, p.on_value_change);
  detail::AccordionContext c;
  c.open = value.value;
  c.set = value.set;
  c.multiple = p.multiple;
  c.collapsible = p.collapsible;
  c.disabled = p.disabled;
  Ui* u = &current_ui();
  return provide(detail::kAccordionContext, c,
                    div(p.classes, children())
                        ->data("slot", "accordion")
                        ->data("orientation", "vertical")
                        ->on(EventType::KeyDown, [u](Event& e) { detail::accordion_key(u, e); }));
}

// <AccordionItem value=...>: an AccordionTrigger and an AccordionContent.
inline Node* AccordionItem(const AccordionItemProps& p) {
  const detail::AccordionContext& a = use_context(detail::kAccordionContext);
  detail::AccordionItemContext c;
  c.accordion = a;
  c.value = str(p.value);
  c.trigger_id = use_id();
  c.content_id = use_id();
  c.open = detail::has_value(a.open, p.value);
  c.disabled = a.disabled || p.disabled;
  Node* n = div(detail::merge(kAccordionItem, p.classes), children())
                ->data("slot", "accordion-item")
                ->data("state", c.open ? Str("open") : Str("closed"))
                ->data("orientation", "vertical");
  if (c.disabled) n->data("disabled", "");
  return provide(detail::kAccordionItemContext, c, n);
}

// <AccordionTrigger>: the children are the label; the chevron turns when the item opens.
inline Node* AccordionTrigger(const AccordionPartProps& p) {
  const detail::AccordionItemContext& c = use_context(detail::kAccordionItemContext);
  Str state = c.open ? Str("open") : Str("closed");
  detail::AccordionItemContext* copy = alloc<detail::AccordionItemContext>(1);  // callbacks capture 32 bytes
  IW_NEW(copy) detail::AccordionItemContext(c);
  Node* b = el(Tag::Button, detail::merge(kAccordionTrigger, p.classes), children(),
                  icon(kAccordionChevron, icons::ChevronDown))
                ->data("slot", "accordion-trigger")
                ->data("state", state)
                ->data("orientation", "vertical")
                ->attr("id", c.trigger_id)
                ->aria("controls", c.content_id)
                ->aria("expanded", c.open ? Str("true") : Str("false"))
                ->on_click([copy] { detail::accordion_toggle(*copy); });
  if (c.disabled) b->disabled();
  if (c.open && !c.accordion.multiple && !c.accordion.collapsible) b->aria("disabled", "true");
  return el(Tag::H3, "flex", b)->data("state", state)->data("orientation", "vertical");
}

// <AccordionContent>: the children are the content (inside the component's padded div).
inline Node* AccordionContent(const AccordionPartProps& p) {
  const detail::AccordionItemContext& c = use_context(detail::kAccordionItemContext);
  detail::ContentArgs a{.open = c.open, .accordion = true, .id = c.content_id, .labelledby = c.trigger_id, .classes = kAccordionContent};
  return detail::content_node(a, div(detail::merge(kAccordionContentInner, p.classes), children()));
}

inline Node* collapsible_root(const CollapsibleProps& p, Str slot) {
  overlay::Controllable<bool> open = overlay::use_controllable_state(p.open, p.default_open, p.on_open_change);
  detail::CollapsibleContext c;
  c.set = open.set;
  c.content_id = use_id();
  c.open = open.value;
  c.disabled = p.disabled;
  Node* n = div(p.classes, children())->data("slot", slot)->data("state", c.open ? Str("open") : Str("closed"));
  if (c.disabled) n->data("disabled", "");
  return provide(detail::kCollapsibleContext, c, n);
}

// <Collapsible>: its children include a CollapsibleTrigger and a CollapsibleContent.
inline Node* Collapsible(const CollapsibleProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.open, p.on_open_change || p.disabled,
                                    "Collapsible: .open with no on_open_change drops every change; "
                                    "use .default_open for a starting value");
#endif
  return detail::collapsible_root(p, "collapsible");
}

// <CollapsibleTrigger>: toggles the collapsible.
inline Node* CollapsibleTrigger(const CollapsibleTriggerProps& p) {
  const detail::CollapsibleContext& c = use_context(detail::kCollapsibleContext);
  Slice<const Node* const> kids = children();
  const Node* child = kids.len ? kids[0] : nullptr;
  Node* n = child && child->kind == NodeKind::Element ? clone(child) : el(Tag::Button, p.classes, p.label);
  overlay::ControllableSetter<bool> set = c.set;
  bool next = !c.open;
  n->data("slot", "collapsible-trigger")
      ->data("state", c.open ? Str("open") : Str("closed"))
      ->aria("controls", c.content_id)
      ->aria("expanded", c.open ? Str("true") : Str("false"))
      ->on_click([set, next] { set(next); });
  if (c.disabled) n->disabled();
  return n;
}

// <CollapsibleContent>: the children show while open (inkwell ui leaves the classes to the caller:
// data-[state=open]:animate-collapsible-down data-[state=closed]:animate-collapsible-up overflow-hidden).
inline Node* CollapsibleContent(const CollapsibleContentProps& p) {
  const detail::CollapsibleContext& c = use_context(detail::kCollapsibleContext);
  detail::ContentArgs a{.open = c.open, .id = c.content_id, .classes = p.classes};
  Slice<const Node* const> kids = children();
  return detail::content_node(a, kids.len ? fragment(kids) : nullptr);
}

}  // namespace detail

inline constexpr LibraryComponent<detail::Accordion> Accordion{};
inline constexpr LibraryComponent<detail::AccordionItem> AccordionItem{};
inline constexpr LibraryComponent<detail::AccordionTrigger> AccordionTrigger{};
inline constexpr LibraryComponent<detail::AccordionContent> AccordionContent{};
inline constexpr LibraryComponent<detail::Collapsible> Collapsible{};
inline constexpr LibraryComponent<detail::CollapsibleTrigger> CollapsibleTrigger{};
inline constexpr LibraryComponent<detail::CollapsibleContent> CollapsibleContent{};

}  // namespace iw::ui::components
