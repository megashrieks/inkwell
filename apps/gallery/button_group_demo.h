#pragma once
// Button Group page: examples from inkwell ui button-group docs.
#include "example.h"

namespace gallery {

inline Node* ButtonGroupDemo() {
  return ButtonGroup(ButtonGroupProps{},
              Button({.variant = ButtonVariant::Outline}, "Archive"),
              Button({.variant = ButtonVariant::Outline}, "Report"),
              Button({.variant = ButtonVariant::Outline}, "Snooze"));
}

inline Node* ButtonGroupSeparatorDemo() {
  return ButtonGroup(ButtonGroupProps{},
              Button({.variant = ButtonVariant::Secondary, .size = ButtonSize::Sm}, "Copy"),
              ButtonGroupSeparator(),
              Button({.variant = ButtonVariant::Secondary, .size = ButtonSize::Sm}, "Paste"));
}

inline Node* ButtonGroupOrientationDemo() {
  return ButtonGroup(ButtonGroupProps{.orientation = Orientation::Vertical, .classes = "h-fit"},
              Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Icon}, icon("", icons::Plus))->aria("label", "Plus"),
              Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Icon}, icon("", icons::Minus))->aria("label", "Minus"));
}

inline Node* ButtonGroupSizeDemo() {
  return div(
      "flex flex-col items-start gap-8",
      ButtonGroup(ButtonGroupProps{}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Small"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Button"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Group"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::IconSm}, icon("", icons::Plus))->aria("label", "Add")),
      ButtonGroup(ButtonGroupProps{}, Button({.variant = ButtonVariant::Outline}, "Default"),
           Button({.variant = ButtonVariant::Outline}, "Button"), Button({.variant = ButtonVariant::Outline}, "Group"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Icon}, icon("", icons::Plus))->aria("label", "Add")),
      ButtonGroup(ButtonGroupProps{}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Lg}, "Large"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Lg}, "Button"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Lg}, "Group"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::IconLg}, icon("", icons::Plus))->aria("label", "Add")));
}

inline Node* ButtonGroupNestedDemo() {
  return ButtonGroup({},
      ButtonGroup(ButtonGroupProps{}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "1"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "2"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "3"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "4"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "5")),
      ButtonGroup(ButtonGroupProps{},
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::IconSm}, icon("", icons::ArrowLeft))
               ->aria("label", "Previous"),
           Button({.variant = ButtonVariant::Outline, .size = ButtonSize::IconSm}, icon("", icons::ArrowRight))
               ->aria("label", "Next")));
}

inline Node* ButtonGroupInputDemo() {
  return ButtonGroup(ButtonGroupProps{}, Input({.placeholder = "Search..."}),
              Button({.variant = ButtonVariant::Outline}, icon("", icons::Search))->aria("label", "Search"));
}

inline Node* ButtonGroupTextDemo() {
  return ButtonGroup({}, ButtonGroupText({}, "https://"),
                     Input({.placeholder = "example.com"})->aria("label", "Website"));
}

inline Node* ButtonGroupExamples() {
  return div(kExampleList, example("Demo", component(ButtonGroupDemo)),
                example("Separator", component(ButtonGroupSeparatorDemo)),
                example("Orientation", component(ButtonGroupOrientationDemo)),
                example("Size", component(ButtonGroupSizeDemo)),
                example("Nested", component(ButtonGroupNestedDemo)),
                example("Input", component(ButtonGroupInputDemo)),
                example("Text", component(ButtonGroupTextDemo)));
}

}  // namespace gallery
