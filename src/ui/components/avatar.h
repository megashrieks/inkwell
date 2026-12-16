#pragma once
#include "ui/components/common.h"
#include "ui/images.h"

namespace iw::ui::components {

enum class AvatarSize : u8 { Sm, Default, Lg };

struct AvatarImage {
  Str src, alt;
};

struct AvatarProps {
  AvatarImage image;
  AvatarSize size = AvatarSize::Default;
  u32 fallback_delay_ms = 0;  // only while loading; an absent or failed source shows the fallback immediately
  const Node* fallback = nullptr;
};

struct AvatarPartProps {
  Str classes;
};

template<typename... C> Node* AvatarFallback(const AvatarPartProps& p, C&&... content) {
  return el(Tag::Span,
               detail::merge("flex size-full items-center justify-center overflow-hidden rounded-full font-semibold "
                                 "bg-muted text-muted-foreground",
                             p.classes),
               forward<C>(content)...)->data("slot", "avatar-fallback");
}

template<typename... C> Node* AvatarBadge(const AvatarPartProps& p, C&&... content) {
  return el(Tag::Span,
               detail::merge("absolute right-0 bottom-0 flex size-2.5 items-center justify-center rounded-full "
                                 "bg-primary text-primary-foreground ring-2 ring-background [&>svg]:size-2",
                             p.classes),
               forward<C>(content)...)->data("slot", "avatar-badge");
}

namespace avatar_detail {

inline Node* WaitingFallback(const u32& delay) {
  auto visible = use_state(false);
  use_timeout([visible] { visible.set(true); }, delay);
  return visible.get() ? fragment(children()) : nullptr;
}

inline Node* View(const AvatarProps& p) {
  ImageStatus status = use_image_status(p.image.src);
  const Node* face = p.fallback;
  Node* image = nullptr;
  if (p.image.src.len() && status != ImageStatus::Error) {
    image = img("absolute inset-0 size-full object-cover rounded-full", p.image.src, p.image.alt)->data("slot", "avatar-image");
    if (status != ImageStatus::Loaded) image->aria("hidden", "true");
  }
  if (status == ImageStatus::Loaded) face = nullptr;
  else if (face && status == ImageStatus::Loading && p.fallback_delay_ms)
    face = component(avatar_detail::WaitingFallback, p.fallback_delay_ms, face)->key(p.image.src);
  static constexpr Str sizes[] = {"relative inline-flex size-6 shrink-0 select-none rounded-full text-xs",
                                  "relative inline-flex size-8 shrink-0 select-none rounded-full text-sm",
                                  "relative inline-flex size-10 shrink-0 select-none rounded-full text-base"};
  static constexpr Str names[] = {"sm", "default", "lg"};
  return el(Tag::Span, sizes[(u32)p.size], image, face, children())->data("slot", "avatar")->data("size", names[(u32)p.size]);
}
}  // namespace avatar_detail

// Avatar({.image = {local_path.str(), name}, .fallback = AvatarFallback({}, initials)}, badge)
// Call directly, not through component(): src and alt are copied before the caller's local strings die.
inline constexpr struct CallAvatarDirectly {
  using Deferred = Node* (*)();
  [[clang::unavailable("use Avatar(props, children...) directly so local image strings are copied before return")]]
  operator Deferred() const;
  template<typename... C> Node* operator()(AvatarProps p = {}, C&&... children) const {
    p.image.src = str(p.image.src);
    p.image.alt = str(p.image.alt);
    return component(avatar_detail::View, p, forward<C>(children)...);
  }
} Avatar;

template<typename... C> Node* AvatarGroup(const AvatarPartProps& p, C&&... members) {
  return div(detail::merge("flex w-fit items-center -space-x-2 [&>*]:ring-1 [&>*]:ring-background", p.classes),
                forward<C>(members)...)
      ->role("group")->data("slot", "avatar-group");
}

template<typename... C> Node* AvatarGroupCount(const AvatarPartProps& p, C&&... content) {
  return el(Tag::Span,
               detail::merge("relative flex size-8 shrink-0 items-center justify-center rounded-full text-sm "
                                 "font-semibold bg-muted text-muted-foreground [&>svg]:size-4",
                             p.classes),
               forward<C>(content)...)->data("slot", "avatar-group-count");
}

}  // namespace iw::ui::components
