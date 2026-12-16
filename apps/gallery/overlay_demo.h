#pragma once
// Overlays (inkwell ui popover-demo, tooltip-demo, dialog-demo and dropdown-menu-demo): Popover,
// Tooltip and Dialog built here from the primitives of ui/overlay.h with the component's class
// strings, the way the component catalog builds them: portals into the top layer, anchored content,
// dismissable layers, focus scopes and a modal layer with its backdrop. The dropdown menu is the
// DropdownMenu component. (The animate-in / animate-out classes wait for the animation module.)
#include "example.h"
#include "ui/overlay.h"

namespace gallery {

namespace ov = iw::ui::overlay;

// inkwell ui class strings (popover.tsx, tooltip.tsx, dialog.tsx).
inline constexpr Str kPopoverContent =
    "z-50 w-72 origin-(--ui-popover-content-transform-origin) rounded-md border bg-popover p-4 text-popover-foreground "
    "shadow-md outline-hidden data-[side=bottom]:slide-in-from-top-2 data-[side=left]:slide-in-from-right-2 "
    "data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 data-[state=closed]:animate-out "
    "data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 data-[state=open]:animate-in "
    "data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95";
constexpr Str kTooltipContent =
    "z-50 w-fit origin-(--ui-tooltip-content-transform-origin) animate-in rounded-md bg-foreground px-3 py-1.5 text-xs "
    "text-balance text-background fade-in-0 zoom-in-95 data-[side=bottom]:slide-in-from-top-2 "
    "data-[side=left]:slide-in-from-right-2 data-[side=right]:slide-in-from-left-2 data-[side=top]:slide-in-from-bottom-2 "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95";
constexpr Str kTooltipArrow = "z-50 size-2.5 translate-y-[calc(-50%_-_2px)] rotate-45 rounded-[2px] bg-foreground fill-foreground";
constexpr Str kDialogOverlay =
    "fixed inset-0 z-50 bg-black/50 data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0";
inline constexpr Str kDialogContent =
    "fixed top-[50%] left-[50%] z-50 grid w-full max-w-[calc(100%-2rem)] translate-x-[-50%] translate-y-[-50%] gap-4 "
    "rounded-lg border bg-background p-6 shadow-lg duration-200 outline-none data-[state=closed]:animate-out "
    "data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 data-[state=open]:animate-in "
    "data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95 sm:max-w-lg";
constexpr Str kDialogClose =
    "absolute top-4 right-4 rounded-xs opacity-70 ring-offset-background transition-opacity hover:opacity-100 "
    "focus:ring-2 focus:ring-ring focus:ring-offset-2 focus:outline-hidden disabled:pointer-events-none "
    "data-[state=open]:bg-accent data-[state=open]:text-muted-foreground [&_svg]:pointer-events-none [&_svg]:shrink-0 "
    "[&_svg:not([class*='size-'])]:size-4";
constexpr Str kDialogHeader = "flex flex-col gap-2 text-center sm:text-left";
constexpr Str kDialogFooter = "flex flex-col-reverse gap-2 sm:flex-row sm:justify-end";
constexpr Str kDialogTitle = "text-lg leading-none font-semibold";
constexpr Str kDialogDescription = "text-sm text-muted-foreground";
inline bool overlay_demo_inside(const Element* ancestor, const Element* el) {
  for (const Element* p = el; p && ancestor; p = p->parent)
    if (p == ancestor) return true;
  return false;
}

// <Popover> with <PopoverContent className="w-80">: dimensions of a layer.
inline Node* PopoverDemo() {
  StateHandle<bool> open = use_state(false);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Ref<Element*> content = use_ref<Element*>(nullptr);
  ov::Layer* layer = ov::use_dismissable_layer(content,
      {.open = open.get(),
       // A press on the trigger toggles the popover rather than dismissing it (the reference PopoverContent).
       .on_interact_outside = [trigger](Event& e) {
         if (overlay_demo_inside(trigger.get(), e.target)) e.prevent_default();
       },
       .on_dismiss = [open] { open.set(false); }});
  ov::use_focus_scope(content, {.active = open.get(), .loop = true});
  auto field = [&](Str id, Str label, Str value) {
    return div("grid grid-cols-3 items-center gap-4", Label({.for_id = id}, label),
                  Input({.classes = "col-span-2 h-8", .id = id, .default_value = value}));
  };
  Node* body = nullptr;
  constexpr Str classes = class_literals::join([] { return class_literals::parts(kPopoverContent, "w-80"); });
  if (open.get())
    body = div(classes,
                  div("grid gap-4",
                         div("space-y-2", el(Tag::H4, "leading-none font-medium", "Dimensions"),
                                el(Tag::P, "text-sm text-muted-foreground", "Set the dimensions for the layer.")),
                         div("grid gap-2", field("gallery-width", "Width", "100%"),
                                field("gallery-max-width", "Max. width", "300px"), field("gallery-height", "Height", "25px"),
                                field("gallery-max-height", "Max. height", "none"))))
               ->ref(content)
               ->tab_index(-1)
               ->role("dialog")
               ->data("slot", "popover-content")
               ->data("state", "open")
               ->test_id("popover-content");
  return fragment(
      Button({.variant = ButtonVariant::Outline, .on_click = [open] { open.set(!open.get()); }}, "Open popover")
          ->ref(trigger)
          ->aria("haspopup", "dialog")
          ->aria("expanded", open.get() ? Str("true") : Str("false"))
          ->data("state", ov::data_state(open.get()))
          ->test_id("popover-trigger"),
      body ? ov::Portal({.slot = "popover-portal"},
                        ov::layer_scope(layer,
                                        ov::AnchoredContent({.anchor = trigger, .side_offset = 4, .name = "popover"},
                                                            body)))
           : nullptr);
}

// <Tooltip> with <TooltipContent>: on hover and on keyboard focus, with its arrow.
inline Node* TooltipDemo() {
  StateHandle<bool> open = use_state(false);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  Ref<Element*> content = use_ref<Element*>(nullptr);
  // Escape and a press anywhere close it (the reference TooltipContent is a dismissable layer that the
  // focus moving does not close).
  ov::Layer* layer = ov::use_dismissable_layer(content,
      {.open = open.get(), .on_focus_outside = [](Event& e) { e.prevent_default(); }, .on_dismiss = [open] { open.set(false); }});
  Document* doc = document();
  Node* tip = nullptr;
  if (open.get())
    tip = ov::Portal({.slot = "tooltip-portal"},
        ov::layer_scope(layer,
                        ov::AnchoredContent({.anchor = trigger, .side = SideTop, .name = "tooltip"},
                                            div(kTooltipContent, el(Tag::P, "", "Add to library"),
                                                   ov::AnchoredArrow({.classes = kTooltipArrow}))
                                                ->ref(content)
                                                ->role("tooltip")
                                                ->data("slot", "tooltip-content")
                                                ->data("state", "delayed-open")
                                                ->test_id("tooltip-content"))));
  return fragment(Button({.variant = ButtonVariant::Outline}, "Hover")
                         ->ref(trigger)
                         ->data("state", open.get() ? Str("delayed-open") : Str("closed"))
                         ->on_pointer_enter([open] { open.set(true); })
                         ->on_pointer_leave([open] { open.set(false); })
                         ->on_click([open] { open.set(false); })
                         ->on_focus([open, doc] {
                           if (last_input_keyboard(doc)) open.set(true);  // keyboard focus only, as in the reference
                         })
                         ->on_blur([open] { open.set(false); })
                         ->test_id("tooltip-trigger"),
                     tip);
}

// <Dialog> with <DialogContent className="sm:max-w-[425px]">: edit a profile.
inline Node* DialogDemo() {
  StateHandle<bool> open = use_state(false);
  Str title = use_id(), description = use_id();
  auto close = [open] { open.set(false); };
  Node* box = nullptr;
  constexpr Str classes = class_literals::join([] { return class_literals::parts(kDialogContent, "sm:max-w-[425px]"); });
  if (open.get())
    box = div(classes,
                 div(kDialogHeader, el(Tag::H2, kDialogTitle, "Edit profile")->attr("id", title)->data("slot", "dialog-title"),
                        el(Tag::P, kDialogDescription, "Make changes to your profile here. Click save when you're done.")
                            ->attr("id", description)
                            ->data("slot", "dialog-description"))
                     ->data("slot", "dialog-header"),
                 div("grid gap-4",
                        div("grid gap-3", Label({.for_id = "gallery-name"}, "Name"),
                               Input({.id = "gallery-name", .default_value = "Pedro Duarte"})),
                        div("grid gap-3", Label({.for_id = "gallery-username"}, "Username"),
                               Input({.id = "gallery-username", .default_value = "@peduarte"}))),
                 div(kDialogFooter, Button({.variant = ButtonVariant::Outline, .on_click = close}, "Cancel"),
                        Button({.on_click = close}, "Save changes"))
                     ->data("slot", "dialog-footer"),
                 el(Tag::Button, kDialogClose, icon("", icons::X), txt("sr-only", "Close"))
                     ->on_click(close)
                     ->data("slot", "dialog-close"))
              ->role("dialog")
              ->aria("labelledby", title)
              ->aria("describedby", description)
              ->data("slot", "dialog-content")
              ->test_id("dialog-content");
  return fragment(
      Button({.variant = ButtonVariant::Outline, .on_click = [open] { open.set(true); }}, "Open Dialog")
          ->aria("haspopup", "dialog")
          ->aria("expanded", open.get() ? Str("true") : Str("false"))
          ->data("state", ov::data_state(open.get()))
          ->test_id("dialog-trigger"),
      box ? ov::Modal({.backdrop = kDialogOverlay,
                       .backdrop_slot = "dialog-overlay",
                       .portal = {.slot = "dialog-portal"},
                       .layer = {.on_dismiss = close}},
                      box)
          : nullptr);
}

// <DropdownMenu> with <DropdownMenuContent className="w-56" align="start"> (ui/components/menu.h): a
// modal menu that opens on a press or with Enter, Space and ArrowDown, navigated with the arrow keys,
// Home, End and typing. With children, they are a ghost button's (an avatar's account menu).
inline Node* DropdownMenuDemo() {
  auto item = [&](Str label, Str shortcut = {}, bool disabled = false) {
    return DropdownMenuItem({.disabled = disabled}, label,
                            shortcut.len() ? DropdownMenuShortcut({}, shortcut) : nullptr);
  };
  Node* button = children().empty() ? Button({.variant = ButtonVariant::Outline}, "Open")
                                       : Button({.variant = ButtonVariant::Ghost}, children())->aria("label", "Account menu");
  return DropdownMenu({}, DropdownMenuTrigger({}, button),
                      DropdownMenuContent({.classes = "w-56", .align = ov::AnchoredAlign::Start},
                                          DropdownMenuLabel({}, "My Account"),
                                          DropdownMenuGroup({}, item("Profile", "Shift+Ctrl+P"), item("Billing", "Ctrl+B"),
                                                            item("Settings", "Ctrl+S"), item("Keyboard shortcuts", "Ctrl+K")),
                                          DropdownMenuSeparator({}),
                                          DropdownMenuGroup({}, item("Team"), item("New Team", "Ctrl+T")),
                                          DropdownMenuSeparator({}), item("Repository"), item("Support"),
                                          item("API", {}, true),
                                          DropdownMenuSeparator({}), item("Log out", "Shift+Ctrl+Q")));
}

inline Node* OverlayDemo() {
  return div(kExampleList, example("Popover", component(PopoverDemo)), example("Tooltip", component(TooltipDemo)),
                example("Dialog", component(DialogDemo)), example("Dropdown menu", component(DropdownMenuDemo)));
}

}  // namespace gallery
