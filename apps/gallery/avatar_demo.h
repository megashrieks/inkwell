#pragma once
#include "example.h"
#include "images_demo.h"
#include "overlay_demo.h"

namespace gallery {
inline Node* AvatarExamples() {
  using namespace iw::ui::components;
  Str picture = gallery_picture();
  auto person = [&](Str src, Str name, Str initials, AvatarSize size = AvatarSize::Default, Node* badge = nullptr) {
    return Avatar(AvatarProps{.image = {src, name}, .size = size, .fallback_delay_ms = 100,
                                  .fallback = AvatarFallback({}, initials)->aria("label", name)}, badge);
  };
  auto group = [&](Node* count) {
    return AvatarGroup({}, person(picture, "Erin Finch", "EF"), person({}, "Kit Reed", "KR"),
                       person({}, "Jo Gale", "JG"), count)->aria("label", "Team");
  };
  return div(kExampleList,
      example("Basic", person(picture, "Erin Finch", "EF")),
      example("Failed image", person("gallery:invalid", "Kit Reed", "KR")),
      example("Badge", person(picture, "Erin Finch", "EF", AvatarSize::Default, AvatarBadge({}))),
      example("Badge with icon", person({}, "Jo Gale", "JG", AvatarSize::Lg, AvatarBadge({}, icon("", icons::Check)))),
      example("Group", group(nullptr)),
      example("Group count", group(AvatarGroupCount({}, "+3")->aria("label", "3 more people"))),
      example("Group with icon", group(AvatarGroupCount({}, icon("", icons::UserPlus))->aria("label", "More people"))),
      example("Sizes", div("flex items-center gap-3", person(picture, "Erin Finch", "EF", AvatarSize::Sm),
                   person(picture, "Kit Reed", "KR"), person(picture, "Jo Gale", "JG", AvatarSize::Lg))),
      example("Dropdown", component(DropdownMenuDemo, person(picture, "Erin Finch", "EF"))));
}
}  // namespace gallery
