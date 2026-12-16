#pragma once
// Marker (inkwell ui marker docs examples).
#include "example.h"

namespace gallery {

inline Node* MarkerDemo() {
  return div(
      "flex w-full max-w-sm flex-col gap-8",
      Marker({}, MarkerIcon({}, icon("", icons::GitBranch)), MarkerContent({}, "Switched to a new branch")),
      Marker({}, MarkerIcon({}, Spinner()), MarkerContent({.classes = "shimmer"}, "Thinking..."))->role("status"),
      Marker({.variant = MarkerVariant::Separator}, MarkerContent({}, "Conversation compacted")),
      Marker({}, MarkerIcon({}, icon("", icons::Search)), MarkerContent({}, "Explored 4 files")));
}

inline Node* MarkerVariantsExample() {
  return div("flex w-full max-w-sm flex-col gap-8",
                Marker({}, MarkerContent({}, "A default marker for inline notes.")),
                Marker({.variant = MarkerVariant::Separator}, MarkerContent({}, "A separator marker")),
                Marker({.variant = MarkerVariant::Border}, MarkerContent({}, "A border marker for row boundaries.")));
}

inline Node* MarkerStatusExample() {
  return div("flex w-full max-w-sm flex-col gap-8",
                Marker({}, MarkerIcon({}, Spinner()), MarkerContent({}, "Compacting conversation"))->role("status"),
                Marker({.variant = MarkerVariant::Separator}, MarkerIcon({}, Spinner()),
                       MarkerContent({}, "Running tests"))
                    ->role("status"));
}

inline Node* MarkerShimmerExample() {
  return div("flex w-full max-w-sm flex-col gap-8", Marker({}, MarkerContent({.classes = "shimmer"}, "Thinking..."))->role("status"),
                Marker({.variant = MarkerVariant::Separator}, MarkerContent({.classes = "shimmer"}, "Reading 4 files"))->role("status"));
}

inline Node* MarkerSeparatorExample() {
  return div("flex w-full max-w-sm flex-col gap-8",
                Marker({.variant = MarkerVariant::Separator}, MarkerContent({}, "Today")),
                Marker({.variant = MarkerVariant::Separator}, MarkerContent({}, "Worked for 42s")),
                Marker({.variant = MarkerVariant::Separator}, MarkerContent({}, "Conversation compacted")));
}

inline Node* MarkerBorderExample() {
  return div(
      "flex w-full max-w-sm flex-col gap-3",
      Marker({.variant = MarkerVariant::Border}, MarkerIcon({}, icon("", icons::GitBranch)),
             MarkerContent({}, "Switched to release-candidate")),
      Marker({.variant = MarkerVariant::Border}, MarkerIcon({}, icon("", icons::Search)),
             MarkerContent({}, "Reviewed 8 related files")),
      Marker({.variant = MarkerVariant::Border}, MarkerIcon({}, icon("", icons::FileText)),
             MarkerContent({}, "Opened implementation notes")));
}

inline Node* MarkerIconExample() {
  return div("flex w-full max-w-sm flex-col gap-12",
                Marker({}, MarkerIcon({}, icon("", icons::GitBranch)), MarkerContent({}, "Switched to a new branch")),
                Marker({.variant = MarkerVariant::Separator}, MarkerIcon({}, icon("", icons::Search)),
                       MarkerContent({}, "Explored 4 files")),
                Marker({.classes = "flex-col"}, MarkerIcon({}, icon("", icons::BadgeCheck)),
                       MarkerContent({}, "Syncing completed")));
}

inline Node* MarkerLinksButtonsExample() {
  return div(
      "flex w-full max-w-sm flex-col gap-8",
      MarkerAs(Tag::A, {}, MarkerIcon({}, icon("", icons::GitBranch)),
               MarkerContent({}, "View the pull request"))->attr("href", "#"),
      MarkerAs(Tag::Button, {}, MarkerIcon({}, icon("", icons::RotateCcw)),
               MarkerContent({}, "Revert this change"))->attr("type", "button"));
}

inline Node* MarkerExamples() {
  return div(kExampleList, example("Demo", component(MarkerDemo)),
                example("Variants", component(MarkerVariantsExample)),
                example("Status", component(MarkerStatusExample)),
                example("Shimmer", component(MarkerShimmerExample)),
                example("Separator", component(MarkerSeparatorExample)),
                example("Border", component(MarkerBorderExample)),
                example("With Icon", component(MarkerIconExample)),
                example("Links and Buttons", component(MarkerLinksButtonsExample)));
}

}  // namespace gallery
