#pragma once
// Tabs page: inkwell ui tabs-demo and extra manual and vertical examples from reference behavior.
#include "example.h"

namespace gallery {

inline Node* TabsDemo() {
  return div(
      "flex w-full max-w-sm flex-col gap-6",
      Tabs({.default_value = "account"},
           TabsList({.label = "Account settings"},
                    TabsTrigger({.value = "account"}, "Account"),
                    TabsTrigger({.value = "password"}, "Password")),
           TabsContent({.value = "account"},
                       Card({},
                            CardHeader({}, CardTitle({}, "Account"),
                                       CardDescription({}, "Make changes to your account here. Click save when done.")),
                            CardContent({.classes = "grid gap-6"},
                                        div("grid gap-3", Label({.for_id = "tabs-name"}, "Name"),
                                               Input({.id = "tabs-name", .default_value = "Pedro Duarte"})),
                                        div("grid gap-3", Label({.for_id = "tabs-username"}, "Username"),
                                               Input({.id = "tabs-username", .default_value = "@peduarte"}))),
                            CardFooter({}, Button({}, "Save changes")))),
           TabsContent({.value = "password"},
                       Card({},
                            CardHeader({}, CardTitle({}, "Password"),
                                       CardDescription({}, "Change your password here. After saving, you are logged out.")),
                            CardContent({.classes = "grid gap-6"},
                                        div("grid gap-3", Label({.for_id = "tabs-current"}, "Current password"),
                                               Input({.type = "password", .id = "tabs-current"})),
                                        div("grid gap-3", Label({.for_id = "tabs-new"}, "New password"),
                                               Input({.type = "password", .id = "tabs-new"}))),
                            CardFooter({}, Button({}, "Save password"))))));
}

inline Node* TabsManual() {
  return div(
      "flex w-full max-w-sm flex-col gap-4",
      Tabs({.default_value = "profile", .manual = true},
           TabsList({},
                    TabsTrigger({.value = "profile"}, "Profile"),
                    TabsTrigger({.value = "billing"}, "Billing"),
                    TabsTrigger({.value = "team"}, "Team")),
           TabsContent({.value = "profile"},
                       el(Tag::P, "text-sm text-muted-foreground", "Arrow keys move focus. Enter or Space activates.")),
           TabsContent({.value = "billing"},
                       el(Tag::P, "text-sm text-muted-foreground", "Billing settings panel.")),
           TabsContent({.value = "team"},
                       el(Tag::P, "text-sm text-muted-foreground", "Team settings panel."))));
}

inline Node* TabsVertical() {
  return div("flex w-full max-w-md",
                Tabs({.default_value = "general", .orientation = Orientation::Vertical, .classes = "w-full"},
                     TabsList({.variant = TabsListVariant::Line, .classes = "w-40"},
                              TabsTrigger({.value = "general"}, "General"),
                              TabsTrigger({.value = "members"}, "Members"),
                              TabsTrigger({.value = "security"}, "Security")),
                     TabsContent({.value = "general"},
                                 el(Tag::P, "text-sm text-muted-foreground", "General settings.")),
                     TabsContent({.value = "members"},
                                 el(Tag::P, "text-sm text-muted-foreground", "Members settings.")),
                     TabsContent({.value = "security"},
                                 el(Tag::P, "text-sm text-muted-foreground", "Security settings."))));
}

inline Node* TabsExamples() {
  return div(kExampleList, example("Demo", component(TabsDemo)), example("Manual activation", component(TabsManual)),
                example("Vertical", component(TabsVertical)));
}

}  // namespace gallery
