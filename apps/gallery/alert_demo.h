#pragma once
// Alert page: inkwell ui alert-demo and alert-destructive.
#include "example.h"

namespace gallery {

inline Node* AlertDemo() {
  return div(
      "grid w-full max-w-xl items-start gap-4",
      Alert({}, icon("", icons::Check), AlertTitle({}, "Success! Your changes have been saved"),
            AlertDescription({}, "This is an alert with icon, title and description.")),
      Alert({}, icon("", icons::Bell), AlertTitle({}, "This alert has a title and an icon. No description.")),
      Alert({.variant = AlertVariant::Destructive}, icon("", icons::CircleHelp),
            AlertTitle({}, "Unable to process your payment."),
            AlertDescription({}, el(Tag::P, "", "Please verify your billing information and try again."),
                             el(Tag::Ul, "list-inside list-disc text-sm", el(Tag::Li, "", "Check your card details"),
                                   el(Tag::Li, "", "Ensure sufficient funds"),
                                   el(Tag::Li, "", "Verify billing address")))));
}

inline Node* AlertDestructive() {
  return Alert({.variant = AlertVariant::Destructive}, icon("", icons::CircleHelp), AlertTitle({}, "Error"),
               AlertDescription({}, "Your session has expired. Please log in again."));
}

inline Node* AlertExamples() {
  return div(kExampleList, example("Demo", component(AlertDemo)),
                example("Destructive", component(AlertDestructive)));
}

}  // namespace gallery
