#pragma once
// Item: index rows. A leading rule marks outlined rows; compact rows tighten
// the reading gutter without shrinking their media or action targets.
#include "ui/components/layout.h"

namespace iw::ui::components {

enum class ItemVariant : u8 { Default, Outline, Muted, Count };
enum class ItemSize : u8 { Default, Sm, Count };
enum class ItemMediaVariant : u8 { Default, Icon, Image, Count };

constexpr Str kItemGroup = "group/item-group flex flex-col gap-1";
constexpr Str kItemSeparator = "my-0 opacity-75";
inline constexpr Str kItemBase =
    "group/item flex flex-wrap items-center rounded-none text-sm outline-none "
    "focus-visible:ring-1 focus-visible:ring-ring [a]:hover:bg-selection [a]:hover:text-selection-foreground";
inline constexpr Str kItemVariants[] = {
    "border-s-2 border-transparent",
    "border border-border border-s-2 border-s-primary-text",
    "border-s-2 border-transparent bg-muted text-muted-foreground",
};
inline constexpr Str kItemSizes[] = {
    "gap-3 px-4 py-3",
    "gap-2 px-3 py-1.5",
};
inline constexpr Str kItemMediaBase =
    "flex shrink-0 items-center justify-center gap-1.5 [&_svg]:pointer-events-none";
inline constexpr Str kItemMediaVariants[] = {
    "text-inherit",
    "size-9 rounded-none border border-border bg-secondary text-secondary-foreground [&_svg:not([class*='size-'])]:size-4",
    "size-11 overflow-hidden rounded-none [&_img]:size-full [&_img]:object-cover",
};
constexpr Str kItemContent = "flex min-w-0 flex-1 flex-col gap-0.5 [&+[data-slot=item-content]]:flex-none";
constexpr Str kItemTitle = "flex w-fit items-center gap-1.5 text-sm leading-tight font-semibold";
constexpr Str kItemDescription =
    "line-clamp-2 text-sm leading-snug text-muted-foreground group-[a:hover]/item:text-selection-foreground [&>a]:underline [&>a]:underline-offset-2 [&>a:hover]:text-primary-text";
constexpr Str kItemActions = "flex shrink-0 items-center gap-1.5";
constexpr Str kItemHeader = "flex basis-full items-center justify-between gap-3";
constexpr Str kItemFooter = "flex basis-full items-center justify-between gap-3";
static_assert(IW_COUNT(kItemVariants) == (u32)ItemVariant::Count && IW_COUNT(kItemSizes) == (u32)ItemSize::Count &&
              IW_COUNT(kItemMediaVariants) == (u32)ItemMediaVariant::Count);

inline constexpr auto kItemClasses = class_literals::variants<kItemBase, kItemVariants, kItemSizes>();
inline constexpr Str item_classes(ItemVariant variant, ItemSize size) {
  return kItemClasses[(u32)variant][(u32)size];
}

inline constexpr auto kItemMediaClasses = class_literals::variants<kItemMediaBase, kItemMediaVariants>();
inline constexpr Str item_media_classes(ItemMediaVariant variant) {
  return kItemMediaClasses[(u32)variant];
}

namespace detail {
inline Node* list_item_child(const Node* child) {
  if (!child) return nullptr;
  if (child->kind == NodeKind::Fragment) {
    Node* list = clone(child);
    Node** kids = alloc<Node*>(child->child_count);
    for (u32 i = 0; i < child->child_count; ++i) kids[i] = list_item_child(child->children[i]);
    list->children = kids;
    return list;
  }
  if (child->kind == NodeKind::Element) {
    const auto* el = (const ElementNode*)child;
    for (u16 i = 0; i < el->attr_count; ++i) {
      if (el->attrs[i].name != Str("data-slot")) continue;
      if (el->attrs[i].value == Str("item-separator")) return clone(child);
      if (el->attrs[i].value == Str("item") && el->tag == Tag::Div) return clone(child)->role("listitem");
    }
  }
  Node* wrapper = div("contents", child)->role("listitem");
  if (child->flags & NodeKeyed) wrapper->key(child->key_value);
  return wrapper;
}
}  // namespace detail

struct ItemPartProps {
  Str classes;
};

template<typename... C> Node* ItemGroup(const ItemPartProps& p, C&&... children) {
  Node* list =
      div(detail::merge(kItemGroup, p.classes), forward<C>(children)...)->role("list")->data("slot", "item-group");
  Node** kids = alloc<Node*>(list->child_count);
  for (u32 i = 0; i < list->child_count; ++i) kids[i] = detail::list_item_child(list->children[i]);
  list->children = kids;
  return list;
}

inline Node* ItemSeparator(const ItemPartProps& p = {}) {
  Node* n = Separator({.classes = detail::merge(kItemSeparator, p.classes)});
  return n->data("slot", "item-separator");
}

struct ItemProps {
  ItemVariant variant = ItemVariant::Default;
  ItemSize size = ItemSize::Default;
  Str classes;
};

// An item as another element (Tag::A: a link row).
template<typename... C> Node* ItemAs(Tag tag, const ItemProps& p, C&&... children) {
  static constexpr Str kVariantNames[] = {"default", "outline", "muted"};
  static constexpr Str kSizeNames[] = {"default", "sm"};
  return el(tag, detail::merge(item_classes(p.variant, p.size), p.classes), forward<C>(children)...)
      ->data("slot", "item")
      ->data("variant", kVariantNames[(u32)p.variant])
      ->data("size", kSizeNames[(u32)p.size]);
}
template<typename... C> Node* Item(const ItemProps& p, C&&... children) {
  return ItemAs(Tag::Div, p, forward<C>(children)...);
}

struct ItemMediaProps {
  ItemMediaVariant variant = ItemMediaVariant::Default;
  Str classes;
};

template<typename... C> Node* ItemMedia(const ItemMediaProps& p, C&&... children) {
  static constexpr Str kVariantNames[] = {"default", "icon", "image"};
  return div(detail::merge(item_media_classes(p.variant), p.classes), forward<C>(children)...)
      ->data("slot", "item-media")
      ->data("variant", kVariantNames[(u32)p.variant]);
}

template<typename... C> Node* ItemContent(const ItemPartProps& p, C&&... children) {
  return div(detail::merge(kItemContent, p.classes), forward<C>(children)...)->data("slot", "item-content");
}

template<typename... C> Node* ItemTitle(const ItemPartProps& p, C&&... children) {
  return div(detail::merge(kItemTitle, p.classes), forward<C>(children)...)->data("slot", "item-title");
}

template<typename... C> Node* ItemDescription(const ItemPartProps& p, C&&... children) {
  return el(Tag::P, detail::merge(kItemDescription, p.classes), forward<C>(children)...)->data("slot", "item-description");
}

template<typename... C> Node* ItemActions(const ItemPartProps& p, C&&... children) {
  return div(detail::merge(kItemActions, p.classes), forward<C>(children)...)->data("slot", "item-actions");
}

template<typename... C> Node* ItemHeader(const ItemPartProps& p, C&&... children) {
  return div(detail::merge(kItemHeader, p.classes), forward<C>(children)...)->data("slot", "item-header");
}

template<typename... C> Node* ItemFooter(const ItemPartProps& p, C&&... children) {
  return div(detail::merge(kItemFooter, p.classes), forward<C>(children)...)->data("slot", "item-footer");
}

}  // namespace iw::ui::components
