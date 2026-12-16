#pragma once
// Cards (inkwell ui card-demo, and a notifications card with a switch).
#include "section.h"

namespace gallery {

inline Node* LoginCard() {
  return Card({.classes = "w-full max-w-sm"},
              CardHeader({}, CardTitle({}, "Login to your account"),
                         CardDescription({}, "Enter your email below to login to your account"),
                         CardAction({}, Button({.variant = ButtonVariant::Link}, "Sign Up"))),
              CardContent({},
                          el(Tag::Form, "",
                                div("flex flex-col gap-6",
                                       div("grid gap-2", Label({.for_id = "email"}, "Email"),
                                              Input({.placeholder = "m@example.com", .type = "email", .id = "email"})),
                                       div("grid gap-2",
                                              div("flex items-center", Label({.for_id = "password"}, "Password"),
                                                     el(Tag::A, "ml-auto inline-block text-sm underline-offset-4 hover:underline",
                                                           "Forgot your password?")),
                                              Input({.type = "password", .id = "password"}))))),
              CardFooter({.classes = "flex-col gap-2"}, Button({.classes = "w-full"}, "Login"),
                         Button({.variant = ButtonVariant::Outline, .classes = "w-full"}, "Login with Google")));
}

inline Node* NotificationsCard() {
  StateHandle<bool> push = use_state(true);
  return Card({.classes = "w-full max-w-sm"},
              CardHeader({}, CardTitle({}, "Notifications"), CardDescription({}, "You have 3 unread messages.")),
              CardContent({.classes = "grid gap-4"},
                          div("flex items-center gap-4 rounded-md border p-4", icon("", icons::Bell),
                                 div("flex-1 space-y-1",
                                        el(Tag::P, "text-sm leading-none font-medium", "Push Notifications"),
                                        el(Tag::P, "text-sm text-muted-foreground", "Send notifications to device.")),
                                 Switch({.checked = push.get(),
                                             .label = "Push notifications",
                                             .on_checked_change = [push](bool on) { push.set(on); }}))),
              CardFooter({}, Button({.classes = "w-full"}, icon("", icons::Check), "Mark all as read")));
}

inline Node* CardDemo() { return div("flex flex-wrap items-start gap-6", component(LoginCard), component(NotificationsCard)); }

}  // namespace gallery
