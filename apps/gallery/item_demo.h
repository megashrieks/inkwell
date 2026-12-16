#pragma once
// Item page: examples from inkwell ui item docs.
#include "example.h"

namespace gallery {

inline Node* ItemDemo() {
  return div(
      "flex w-full max-w-md flex-col gap-6",
      Item({.variant = ItemVariant::Outline},
           ItemContent({}, ItemTitle({}, "Basic Item"),
                       ItemDescription({}, "A simple item with title and description.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Action"))),
      ItemAs(Tag::A, {.variant = ItemVariant::Outline, .size = ItemSize::Sm},
           ItemMedia({}, icon("size-5", icons::BadgeCheck)),
           ItemContent({}, ItemTitle({}, "Your profile has been verified.")),
           ItemActions({}, icon("size-4", icons::ChevronRight)))->attr("href", "#profile"));
}

inline Node* ItemVariantDemo() {
  return div(
      "flex flex-col gap-6",
      Item({},
           ItemContent({}, ItemTitle({}, "Default Variant"),
                       ItemDescription({}, "Standard styling with subtle background and borders.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))),
      Item({.variant = ItemVariant::Outline},
           ItemContent({}, ItemTitle({}, "Outline Variant"),
                       ItemDescription({}, "Outlined style with clear borders and transparent background.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))),
      Item({.variant = ItemVariant::Muted},
           ItemContent({}, ItemTitle({}, "Muted Variant"),
                       ItemDescription({}, "Subdued appearance for secondary content.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Open"))));
}

inline Node* ItemIconDemo() {
  return div(
      "flex w-full max-w-lg flex-col gap-6",
      Item({.variant = ItemVariant::Outline},
           ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::ShieldAlert)),
           ItemContent({}, ItemTitle({}, "Security Alert"),
                       ItemDescription({}, "New login detected from unknown device.")),
           ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Review"))));
}

inline Node* ItemGroupDemo() {
  struct Person {
    Str name, email;
  };
  static constexpr Person kPeople[] = {{"Alex", "alex@example.com"},
                                       {"Morgan", "morgan@example.com"},
                                       {"Sam", "sam@example.com"}};
  return div(
      "flex w-full max-w-md flex-col gap-6",
      ItemGroup({},
          repeat(IW_COUNT(kPeople), [&](u32 i) {
            const Person& person = kPeople[i];
            return fragment(
                Item({}, ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::User)),
                     ItemContent({.classes = "gap-1"}, ItemTitle({}, person.name), ItemDescription({}, person.email)),
                     ItemActions({}, Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Icon, .classes = "rounded-full"},
                                                 icon("", icons::Plus))->aria("label", "Invite"))),
                i + 1 < IW_COUNT(kPeople) ? ItemSeparator() : nullptr);
          })));
}

inline Node* ItemHeaderDemo() {
  return div(
      "flex w-full max-w-xl flex-col gap-6",
      ItemGroup({.classes = "grid grid-cols-3 gap-4"},
          Item({.variant = ItemVariant::Outline},
               ItemHeader({}, div("aspect-square w-full rounded-sm bg-muted")),
               ItemContent({}, ItemTitle({}, "v0-1.5-sm"), ItemDescription({}, "Everyday tasks and UI generation."))),
          Item({.variant = ItemVariant::Outline},
               ItemHeader({}, div("aspect-square w-full rounded-sm bg-muted")),
               ItemContent({}, ItemTitle({}, "v0-1.5-lg"), ItemDescription({}, "Advanced reasoning tasks."))),
          Item({.variant = ItemVariant::Outline},
               ItemHeader({}, div("aspect-square w-full rounded-sm bg-muted")),
               ItemContent({}, ItemTitle({}, "v0-2.0-mini"), ItemDescription({}, "Open source model.")))));
}

inline Node* ItemExamples() {
  return div(kExampleList, example("Demo", component(ItemDemo)), example("Variant", component(ItemVariantDemo)),
                example("Icon", component(ItemIconDemo)), example("Group", component(ItemGroupDemo)),
                example("Header", component(ItemHeaderDemo)));
}

}  // namespace gallery
