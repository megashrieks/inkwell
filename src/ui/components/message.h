#pragma once
// Message: one row in a conversation with optional avatar, header, and
// footer around bubble content.
#include "ui/components/common.h"

namespace iw::ui::components {

enum class MessageAlign : u8 { Start, End };

struct MessageProps {
  MessageAlign align = MessageAlign::Start;
  Str classes;
};

constexpr Str kMessageGroup = "flex min-w-0 flex-col gap-2";
constexpr Str kMessage =
    "group/message relative flex w-full min-w-0 select-text gap-2 text-sm data-[align=end]:flex-row-reverse";
constexpr Str kMessageAvatar =
    "flex w-fit min-w-8 shrink-0 items-center justify-center self-end overflow-hidden rounded-full bg-muted "
    "group-has-data-[slot=message-footer]/message:-translate-y-8";
constexpr Str kMessageContent =
    "flex w-full min-w-0 flex-col gap-2.5 wrap-break-word group-data-[align=end]/message:*:data-slot:self-end";
constexpr Str kMessageHeader =
    "flex max-w-full min-w-0 items-center px-3 text-xs font-medium text-muted-foreground "
    "group-has-data-[variant=ghost]/message:px-0";
constexpr Str kMessageFooter =
    "flex max-w-full min-w-0 items-center px-3 text-xs font-medium text-muted-foreground "
    "group-has-data-[variant=ghost]/message:px-0 group-data-[align=end]/message:justify-end";
constexpr Str kMessageAlignNames[] = {"start", "end"};

struct MessagePartProps {
  Str classes;
};

template<typename... C> Node* MessageGroup(const MessagePartProps& p, C&&... children) {
  return div(detail::merge(kMessageGroup, p.classes), forward<C>(children)...)->data("slot", "message-group");
}

template<typename... C> Node* Message(const MessageProps& p, C&&... children) {
  return div(detail::merge(kMessage, p.classes), forward<C>(children)...)
      ->data("slot", "message")
      ->data("align", kMessageAlignNames[(u32)p.align]);
}

template<typename... C> Node* MessageAvatar(const MessagePartProps& p, C&&... children) {
  return div(detail::merge(kMessageAvatar, p.classes), forward<C>(children)...)->data("slot", "message-avatar");
}

template<typename... C> Node* MessageContent(const MessagePartProps& p, C&&... children) {
  return div(detail::merge(kMessageContent, p.classes), forward<C>(children)...)->data("slot", "message-content");
}

template<typename... C> Node* MessageHeader(const MessagePartProps& p, C&&... children) {
  return div(detail::merge(kMessageHeader, p.classes), forward<C>(children)...)->data("slot", "message-header");
}

template<typename... C> Node* MessageFooter(const MessagePartProps& p, C&&... children) {
  return div(detail::merge(kMessageFooter, p.classes), forward<C>(children)...)->data("slot", "message-footer");
}

}  // namespace iw::ui::components
