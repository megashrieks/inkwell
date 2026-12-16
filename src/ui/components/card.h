#pragma once
// Card: Card with CardHeader (CardTitle, CardDescription, CardAction),
// CardContent and CardFooter. The header is a query container and a grid that puts CardAction in a
// second column when present (has-data-[slot=card-action]).
#include "ui/components/common.h"

namespace iw::ui::components {

constexpr Str kCard = "flex flex-col rounded-none border border-border bg-card text-card-foreground";
constexpr Str kCardHeader =
    "@container/card-header grid auto-rows-min grid-rows-[auto_auto] items-start gap-1.5 border-b border-border "
    "px-4 py-3 last:border-b-0 has-data-[slot=card-action]:grid-cols-[1fr_auto]";
constexpr Str kCardTitle = "text-base leading-none font-semibold";
constexpr Str kCardDescription = "text-sm text-muted-foreground";
constexpr Str kCardAction = "col-start-2 row-span-2 row-start-1 self-start justify-self-end";
constexpr Str kCardContent = "px-4 py-4";
constexpr Str kCardFooter = "flex items-center border-t border-border px-4 py-3 first:border-t-0";

struct CardPartProps {
  Str classes;
};

// Each part takes extra classes (merged last) and its children.
template<typename... C> Node* Card(const CardPartProps& p, C&&... children) {
  return div(detail::merge(kCard, p.classes), forward<C>(children)...)->data("slot", "card");
}
template<typename... C> Node* CardHeader(const CardPartProps& p, C&&... children) {
  return div(detail::merge(kCardHeader, p.classes), forward<C>(children)...)->data("slot", "card-header");
}
template<typename... C> Node* CardTitle(const CardPartProps& p, C&&... children) {
  return div(detail::merge(kCardTitle, p.classes), forward<C>(children)...)->data("slot", "card-title");
}
template<typename... C> Node* CardDescription(const CardPartProps& p, C&&... children) {
  return div(detail::merge(kCardDescription, p.classes), forward<C>(children)...)->data("slot", "card-description");
}
template<typename... C> Node* CardAction(const CardPartProps& p, C&&... children) {
  return div(detail::merge(kCardAction, p.classes), forward<C>(children)...)->data("slot", "card-action");
}
template<typename... C> Node* CardContent(const CardPartProps& p, C&&... children) {
  return div(detail::merge(kCardContent, p.classes), forward<C>(children)...)->data("slot", "card-content");
}
template<typename... C> Node* CardFooter(const CardPartProps& p, C&&... children) {
  return div(detail::merge(kCardFooter, p.classes), forward<C>(children)...)->data("slot", "card-footer");
}

}  // namespace iw::ui::components
