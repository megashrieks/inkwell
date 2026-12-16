#pragma once
// Motion: the accordion, collapsible, spinner and skeleton demos of inkwell ui, the compiler's keyframe
// utilities, an enter/exit panel (animation presets classes kept mounted by presence while they play)
// and hover transitions. Everything animates from its class strings (ui/anim.h): no animation code
// here.
#include "example.h"

namespace gallery {

// inkwell ui accordion-demo.
inline Node* AccordionDemo() {
  auto item = [&](Str value, Str title, Str a, Str b) {
    return AccordionItem({.value = value}, AccordionTrigger({}, title),
                         AccordionContent({.classes = "flex flex-col gap-4 text-balance"}, el(Tag::P, "", a),
                                          el(Tag::P, "", b)));
  };
  return div(
      "w-full max-w-xl",
      Accordion({.collapsible = true, .default_value = "item-1", .classes = "w-full"},
                item("item-1", "Product Information",
                     "Our flagship product combines cutting-edge technology with sleek design. Built with premium materials, it "
                     "offers unparalleled performance and reliability.",
                     "Key features include advanced processing capabilities, and an intuitive user interface designed for both "
                     "beginners and experts."),
                item("item-2", "Shipping Details",
                     "We offer worldwide shipping through trusted courier partners. Standard delivery takes 3-5 business days, "
                     "while express shipping ensures delivery within 1-2 business days.",
                     "All orders are carefully packaged and fully insured. Track your shipment in real-time through our "
                     "dedicated tracking portal."),
                item("item-3", "Return Policy",
                     "We stand behind our products with a comprehensive 30-day return policy. If you're not completely "
                     "satisfied, simply return the item in its original condition.",
                     "Our hassle-free return process includes free return shipping and full refunds processed within 48 hours "
                     "of receiving the returned item.")))
      ->test_id("accordion");
}

// inkwell ui collapsible-demo, with the collapsible keyframes on its content.
constexpr Str kRepo = "py-1 font-mono text-sm";

inline Node* CollapsibleDemo() {
  return Collapsible({.classes = "flex w-[350px] flex-col gap-2"},
                     div("flex items-center justify-between gap-4",
                            el(Tag::H4, "text-sm font-semibold", "@peduarte starred 3 repositories"),
                            CollapsibleTrigger({},
                                               Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Icon,
                                                           .classes = "size-8"},
                                                      icon("", icons::ChevronsUpDown), txt("sr-only", "Toggle")))),
                     div(kRepo, "@ui/primitives"),
                     CollapsibleContent({.classes = "flex flex-col gap-2 overflow-hidden data-[state=open]:animate-collapsible-down "
                                                    "data-[state=closed]:animate-collapsible-up"},
                                        div(kRepo, "@ui/colors"), div(kRepo, "@ui/styles")));
}

// inkwell ui spinner-size, spinner-button and spinner-badge.
inline Node* SpinnerDemo() {
  return div(
      "flex flex-wrap items-center gap-10",
      div("flex items-center gap-6", Spinner({.classes = "size-3"}), Spinner({.classes = "size-4"}),
             Spinner({.classes = "size-6"}),
             Spinner({.classes = "size-8"}))
          ->test_id("spinners"),
      div("flex flex-col items-center gap-4", Button({.size = ButtonSize::Sm, .disabled = true}, Spinner(), "Loading..."),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .disabled = true}, Spinner(), "Please wait"),
             Button({.variant = ButtonVariant::Secondary, .size = ButtonSize::Sm, .disabled = true}, Spinner(), "Processing")),
      div("flex items-center gap-4 [--radius:1.2rem]", Badge({}, Spinner(), "Syncing"),
             Badge({.variant = BadgeVariant::Secondary}, Spinner(), "Updating"),
             Badge({.variant = BadgeVariant::Outline}, Spinner(), "Processing")));
}

// inkwell ui skeleton-demo.
inline Node* SkeletonDemo() {
  return div("flex items-center space-x-4", Skeleton({.classes = "h-12 w-12 rounded-full"}),
                div("space-y-2", Skeleton({.classes = "h-4 w-[250px]"}), Skeleton({.classes = "h-4 w-[200px]"})));
}

// A notification card that enters and leaves with animation presets (the component's popover and dropdown
// content classes); presence keeps it mounted while it leaves.
struct NotificationProps {
  bool open = false;
};

inline Node* Notification(const NotificationProps& p) {
  PresenceState pr = use_presence(p.open);
  if (!pr.mounted) return nullptr;
  return div("flex w-80 items-start gap-3 rounded-lg border bg-popover p-4 text-popover-foreground shadow-md "
                "data-[state=open]:animate-in data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
                "data-[state=open]:fade-in-0 data-[state=closed]:zoom-out-95 data-[state=open]:zoom-in-95 "
                "data-[state=open]:slide-in-from-top-2 data-[state=closed]:slide-out-to-top-2",
                icon("mt-0.5 size-4 shrink-0 text-muted-foreground", icons::Bell),
                div("grid gap-1", txt("text-sm leading-none font-medium", "Your call has been confirmed."),
                       txt("text-sm text-muted-foreground", "5 minutes ago")))
      ->data("state", pr.open ? Str("open") : Str("closed"))
      ->ref(pr.ref)
      ->test_id("notification");
}

constexpr Str kMotionSample = "flex flex-col items-start gap-3 text-xs text-muted-foreground";

inline Node* MotionDemo() {
  StateHandle<bool> shown = use_state(false);
  return div(
      kExampleList,
      example("Keyframes", div("flex flex-wrap gap-8",
             div(kMotionSample, icon("size-6 animate-spin", icons::RefreshCw), "animate-spin"),
             div(kMotionSample,
                    div("flex size-6 items-center justify-center",
                           el(Tag::Span, "relative flex size-3",
                                 el(Tag::Span, "absolute inline-flex h-full w-full animate-ping rounded-full bg-sky-400 opacity-75"),
                                 el(Tag::Span, "relative inline-flex size-3 rounded-full bg-sky-500"))),
                    "animate-ping"),
             div(kMotionSample, div("size-6 animate-pulse rounded-md bg-muted-foreground/40"), "animate-pulse"),
             div(kMotionSample, icon("size-6 animate-bounce", icons::ArrowDown), "animate-bounce"))),
      example("Enter and exit", div("flex flex-col items-start gap-4",
             Button({.variant = ButtonVariant::Outline, .on_click = [shown] { shown.set(!shown.get()); }},
                    shown.get() ? Str("Dismiss notification") : Str("Show notification"))
                 ->aria("expanded", shown.get() ? Str("true") : Str("false"))
                 ->test_id("notify"),
             component(Notification, NotificationProps{.open = shown.get()}))->test_id("notification-demo")),
      example("Hover transitions", div("flex flex-wrap gap-6",
             div("w-48 rounded-md py-2 text-sm transition-all duration-300 hover:-translate-y-1 "
                    "hover:shadow-lg",
                    txt("font-medium", "Lift"), txt("block text-muted-foreground", "transition-all, translate and shadow")),
             div("w-48 rounded-md py-2 text-sm transition-colors duration-500 hover:bg-primary "
                    "hover:text-primary-foreground",
                    txt("font-medium", "Fill"), txt("block", "transition-colors over 500 ms")),
             div("w-48 py-2 text-sm transition-transform duration-300 ease-out hover:scale-105 "
                    "hover:rotate-2",
                    txt("font-medium", "Tilt"), txt("block text-muted-foreground", "scale and rotate")))));
}

}  // namespace gallery
