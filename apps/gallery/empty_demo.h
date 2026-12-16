#pragma once
// Empty page: examples from inkwell ui empty docs.
#include "example.h"

namespace gallery {

inline Node* EmptyDemo() {
  return Empty({},
      EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::FolderCode)),
                  EmptyTitle({}, "No Projects Yet"),
                  EmptyDescription({}, "You have not created any projects yet. Create your first project.")),
      EmptyContent({}, div("flex gap-2", Button({}, "Create Project"),
                                  Button({.variant = ButtonVariant::Outline}, "Import Project"))),
      Button({.variant = ButtonVariant::Link, .size = ButtonSize::Sm, .classes = "text-muted-foreground", .as = Tag::A},
             "Learn more", icon("", icons::ArrowUpRight))->attr("href", "#learn-more"));
}

inline Node* EmptyIconDemo() {
  auto tile = [&](IconId ic, Str title, Str description) {
    return Empty({}, EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", ic)),
                                     EmptyTitle({}, title), EmptyDescription({}, description)));
  };
  return div("grid gap-8 md:grid-cols-2",
                tile(icons::Bell, "No messages", "Your inbox is empty. New messages appear here."),
                tile(icons::Star, "No favorites", "Items marked favorite appear here."),
                tile(icons::Heart, "No likes yet", "Content you like is saved here."),
                tile(icons::Bookmark, "No bookmarks", "Save interesting content by bookmarking it."));
}

inline Node* EmptyOutlineDemo() {
  return Empty({.classes = "border border-dashed"},
      EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Cloud)),
                  EmptyTitle({}, "Cloud Storage Empty"),
                  EmptyDescription({}, "Upload files to your cloud storage to access them anywhere.")),
      EmptyContent({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Upload Files")));
}

inline Node* EmptyBackgroundDemo() {
  return Empty({.classes = "h-full bg-gradient-to-b from-muted/50 from-30% to-background"},
      EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::Icon}, icon("", icons::Bell)),
                  EmptyTitle({}, "No Notifications"),
                  EmptyDescription({}, "You are all caught up. New notifications appear here.")),
      EmptyContent({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, icon("", icons::RefreshCcw),
                                  "Refresh")));
}

inline Node* EmptyExamples() {
  return div(kExampleList, example("Demo", component(EmptyDemo)), example("Icon", component(EmptyIconDemo)),
                example("Outline", component(EmptyOutlineDemo)),
                example("Background", component(EmptyBackgroundDemo)));
}

}  // namespace gallery
