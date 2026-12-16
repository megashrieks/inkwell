#pragma once
// The pages of the form controls and display components, one per component: its docs examples
// (inkwell ui's examples, and the reference docs' ones for what those leave out).
#include "alert_demo.h"
#include "button_group_demo.h"
#include "checkbox_demo.h"
#include "empty_demo.h"
#include "item_demo.h"
#include "radio_group_demo.h"
#include "switch_demo.h"
#include "tabs_demo.h"
#include "toggle_demo.h"
#include "toggle_group_demo.h"

namespace gallery {

inline Node* CheckboxPage() {
  return page(section("Checkbox", "A control that allows the user to toggle between checked and not checked.",
                             component(CheckboxExamples)));
}
inline Node* SwitchPage() {
  return page(section("Switch", "A control that allows the user to toggle between checked and not checked.",
                             component(SwitchExamples)));
}
inline Node* RadioGroupPage() {
  return page(section("Radio Group",
                             "A set of checkable buttons, known as radio buttons, where no more than one of the buttons can be "
                             "checked at a time.",
                             component(RadioGroupExamples)));
}
inline Node* TogglePage() {
  return page(section("Toggle", "A two-state button that can be either on or off.", component(ToggleExamples)));
}
inline Node* ToggleGroupPage() {
  return page(section("Toggle Group", "A set of two-state buttons that can be toggled on or off.",
                             component(ToggleGroupExamples)));
}
inline Node* TabsPage() {
  return page(section("Tabs", "A set of layered sections of content known as tab panels.", component(TabsExamples)));
}
inline Node* ButtonGroupPage() {
  return page(section("Button Group", "A group of buttons that are displayed together.", component(ButtonGroupExamples)));
}
inline Node* AlertPage() {
  return page(section("Alert", "Displays a callout for user attention.", component(AlertExamples)));
}
inline Node* EmptyPage() {
  return page(section("Empty", "Displays a state when there is no content.", component(EmptyExamples)));
}
inline Node* ItemPage() {
  return page(section("Item", "A composable item layout for lists and rows.", component(ItemExamples)));
}

}  // namespace gallery
