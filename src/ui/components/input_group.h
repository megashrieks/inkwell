#pragma once
// Input Group: an input or a textarea with addons around it, drawn as
// one field. InputGroup is the bordered box; it takes the control's focus ring and invalid colors
// from its input-group-control slot. Addon states do not mark the field invalid.
// InputGroupAddon holds icons, text, kbds and buttons at an inline edge (beside the
// control) or a block edge (above or below it; the group becomes a column); a click on an addon,
// not on a button in it, focuses the group's input. Place addons after the control (focus order)
// and position them with align. InputGroupButton is a small ghost Button (type button);
// InputGroupText muted text; InputGroupInput and InputGroupTextarea are Input and Textarea without
// their own border, ring and background (data-slot input-group-control). Any element with
// ->data("slot", "input-group-control") is a control to the group (a custom input).
//
//   InputGroup({.classes = "max-w-xs"}, InputGroupInput({.placeholder = "Search..."}),
//              InputGroupAddon({}, icon("", icons::Search)),
//              InputGroupAddon({.align = InputGroupAlign::InlineEnd}, "12 results"))
#include "ui/components/button.h"
#include "ui/components/form.h"

namespace iw::ui::components {

enum class InputGroupAlign : u8 { InlineStart, InlineEnd, BlockStart, BlockEnd, Count };
enum class InputGroupButtonSize : u8 { Xs, Sm, IconXs, IconSm, Count };

constexpr Str kInputGroup =
    "group/input-group relative flex w-full items-center rounded-none border border-transparent bg-transparent "
    "transition-colors outline-none h-8 min-w-0 hover:border-foreground/50 has-[>textarea]:h-auto "
    "has-[>[data-align=inline-start]]:[&>input]:ps-2 has-[>[data-align=inline-end]]:[&>input]:pe-2 "
    "has-[>[data-align=block-start]]:h-auto has-[>[data-align=block-start]]:flex-col "
    "has-[>[data-align=block-start]]:[&>input]:pb-2 has-[>[data-align=block-end]]:h-auto "
    "has-[>[data-align=block-end]]:flex-col has-[>[data-align=block-end]]:[&>input]:pt-2 "
    "[&_[data-slot=input-group-control]]:border-0 [&_[data-slot=input-group-control]]:border-transparent "
    "[&_[data-slot=input-group-control]]:hover:border-transparent "
    "[&_[data-slot=input-group-control]]:focus:border-transparent "
    "[&_[data-slot=input-group-control]]:ring-0 [&_[data-slot=input-group-control]]:focus-visible:ring-0 "
    "[&_[data-slot=input-group-control]]:aria-invalid:focus-visible:ring-0 "
    "[&_[data-slot=input-group-control]]:shadow-none "
    "has-[[data-slot=input-group-control]:focus]:border-foreground/50 "
    "has-[[data-slot=input-group-control][aria-invalid=true]]:border-destructive "
    "has-[[data-slot=input-group-control][aria-invalid=true]]:hover:border-destructive "
    "has-[[data-slot=input-group-control][aria-invalid=true]:focus-visible]:ring-1 "
    "has-[[data-slot=input-group-control][aria-invalid=true]:focus-visible]:ring-destructive "
    "has-[[data-slot=input-group-control]:disabled]:bg-muted "
    "has-[[data-slot=input-group-control]:disabled]:border-transparent "
    "data-[disabled=true]:bg-muted data-[disabled=true]:border-transparent";
inline constexpr Str kInputGroupAddon =
    "flex h-auto cursor-text items-center justify-center gap-2 py-1 text-sm font-medium text-muted-foreground "
    "select-none group-data-[disabled=true]/input-group:opacity-50 [&>kbd]:rounded-none "
    "[&>svg:not([class*='size-'])]:size-4";
inline constexpr Str kInputGroupAddonAligns[] = {
    "order-first ps-2.5 has-[>button]:ms-[-0.35rem] has-[>kbd]:ms-[-0.25rem]",
    "order-last pe-2.5 has-[>button]:me-[-0.35rem] has-[>kbd]:me-[-0.25rem]",
    "order-first w-full justify-start px-2.5 pt-2.5 group-has-[>input]/input-group:pt-2 [.border-b]:pb-2.5",
    "order-last w-full justify-start px-2.5 pb-2.5 group-has-[>input]/input-group:pb-2 [.border-t]:pt-2.5",
};
static_assert(IW_COUNT(kInputGroupAddonAligns) == (u32)InputGroupAlign::Count);
constexpr Str kInputGroupAlignNames[] = {"inline-start", "inline-end", "block-start", "block-end"};
inline constexpr Str kInputGroupButton = "flex items-center gap-2 text-sm shadow-none";
inline constexpr Str kInputGroupButtonSizes[] = {
    "h-6 gap-1 rounded-none px-2 has-[>svg]:px-2 [&>svg:not([class*='size-'])]:size-3.5",
    "h-7 gap-1.5 rounded-none px-2.5 has-[>svg]:px-2.5",
    "size-6 rounded-none p-0 has-[>svg]:p-0",
    "size-7 rounded-none p-0 has-[>svg]:p-0",
};
static_assert(IW_COUNT(kInputGroupButtonSizes) == (u32)InputGroupButtonSize::Count);
constexpr Str kInputGroupButtonSizeNames[] = {"xs", "sm", "icon-xs", "icon-sm"};
constexpr Str kInputGroupText =
    "flex items-center gap-2 text-sm text-muted-foreground [&_svg]:pointer-events-none "
    "[&_svg:not([class*='size-'])]:size-4";
constexpr Str kInputGroupInput =
    "flex-1 rounded-none border-0 bg-transparent shadow-none focus-visible:ring-0 aria-invalid:focus-visible:ring-0 "
    "hover:border-transparent focus:border-transparent disabled:bg-transparent";
constexpr Str kInputGroupTextarea =
    "flex-1 resize-none rounded-none border-0 bg-transparent py-2 shadow-none focus-visible:ring-0 "
    "aria-invalid:focus-visible:ring-0 hover:border-transparent focus:border-transparent disabled:bg-transparent";

struct InputGroupPartProps {
  Str classes;
};

// <InputGroup>: role group. A disabled group is ->data("disabled", "true") (its addons dim).
template<typename... C> Node* InputGroup(const InputGroupPartProps& p, C&&... children) {
  return div(detail::merge(kInputGroup, p.classes), forward<C>(children)...)->data("slot", "input-group")->role("group");
}

struct InputGroupAddonProps {
  InputGroupAlign align = InputGroupAlign::InlineStart;
  Str classes;
};

namespace detail {
inline constexpr auto kInputGroupAddonClasses = class_literals::variants<kInputGroupAddon, kInputGroupAddonAligns>();
inline constexpr Str input_group_addon_classes(InputGroupAlign a) {
  return kInputGroupAddonClasses[(u32)a];
}

// The first input (an <input>, as querySelector("input") finds) in el's subtree.
inline Element* first_input(Element* el) {
  for (Element* p = el ? el->first : nullptr; p;) {
    if (p->tag == Tag::Input) return p;
    if (p->first) {
      p = p->first;
      continue;
    }
    while (p && p != el && !p->next) p = p->parent;
    if (!p || p == el) break;
    p = p->next;
  }
  return nullptr;
}
}  // namespace detail

// <InputGroupAddon>: role group; a click on it (not on a button inside) focuses the group's input.
template<typename... C> Node* InputGroupAddon(const InputGroupAddonProps& p, C&&... children) {
  Document* doc = document();
  return div(detail::merge(detail::input_group_addon_classes(p.align), p.classes), forward<C>(children)...)
      ->role("group")
      ->data("slot", "input-group-addon")
      ->data("align", kInputGroupAlignNames[(u32)p.align])
      ->on_click([doc](Event& e) {
        for (Element* t = e.target; t && t != e.current; t = t->parent)
          if (t->tag == Tag::Button) return;
        if (e.current && e.current->tag != Tag::Button)
          if (Element* input = detail::first_input(e.current->parent)) focus(doc, input, true);
      });
}

struct InputGroupButtonProps {
  ButtonVariant variant = ButtonVariant::Ghost;
  InputGroupButtonSize size = InputGroupButtonSize::Xs;
  Str classes;  // merged last (cn)
  bool disabled = false;
  Str label;    // aria-label (icon buttons)
  Fn<void()> on_click;
};

inline constexpr auto kInputGroupButtonClasses = class_literals::selectable_table<IW_COUNT(kButtonVariants), IW_COUNT(kInputGroupButtonSizes)>(
    [](usize variant, usize size) {
      return class_literals::parts(kButtonBase, kButtonVariants[variant], kButtonSizes[(u32)ButtonSize::Default],
                                   kInputGroupButton, kInputGroupButtonSizes[size]);
    });

// <InputGroupButton>: a Button of type button (Button's own size classes, then the group's).
// Keep the selector at the call site: constant props retain only the selected literal.
template<typename... C> IW_INLINE Node* InputGroupButton(const InputGroupButtonProps& p, C&&... children) {
  Node* n = detail::button_element({.variant = p.variant, .classes = p.classes, .disabled = p.disabled,
                                        .on_click = p.on_click},
                                   kInputGroupButtonClasses((u32)p.variant, (u32)p.size),
                                   kInputGroupButtonSizeNames[(u32)p.size], detail::child_view(forward<C>(children))...)
                ->attr("type", "button");
  if (p.label.len()) n->aria("label", p.label);
  return n;
}

template<typename... C> Node* InputGroupText(const InputGroupPartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kInputGroupText, p.classes), forward<C>(children)...);
}

// <InputGroupInput> and <InputGroupTextarea>: Input and Textarea props (their classes merged last).
inline Node* InputGroupInput(const InputProps& p) {
  InputProps q = p;
  q.classes = detail::merge(kInputGroupInput, p.classes);
  return Input(q)->data("slot", "input-group-control");
}
inline Node* InputGroupTextarea(const InputProps& p) {
  InputProps q = p;
  q.classes = detail::merge(kInputGroupTextarea, p.classes);
  return Textarea(q)->data("slot", "input-group-control");
}

}  // namespace iw::ui::components
