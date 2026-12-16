#pragma once
// Stories of the overlay and navigation components: dialogs, alert dialogs, sheets, menus, menubars,
// navigation menus, breadcrumbs, pagination, tooltips, hover cards, toasts and command palettes. The
// overlays start closed (their open switch, or their trigger, opens them), so a page screenshot shows
// the trigger and the props panel.
#include "stories.h"
#include "stories_inputs.h"

namespace playground {

inline Node* DialogStory() {
  StateHandle<bool> open = use_state(false);
  StateHandle<bool> modal = use_state(true);
  StateHandle<bool> close_button = use_state(true);
  StateHandle<bool> footer_close = use_state(false);
  Node* preview = Dialog({.open = open.get(), .on_open_change = [open](bool o) { open.set(o); }, .modal = modal.get()},
      DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "Edit profile")->test_id("story-dialog-trigger")),
      DialogContent({.classes = "sm:max-w-[425px]", .show_close_button = close_button.get()},
                    DialogHeader({}, DialogTitle({}, "Edit profile"),
                                 DialogDescription({}, "Make changes to your profile here. Click save when you are done.")),
                    div("grid gap-3", Label({.for_id = "story-dialog-name"}, "Name"), Input({.id = "story-dialog-name", .default_value = "Pedro Duarte"})),
                    DialogFooter({.show_close_button = footer_close.get()}, Button({.on_click = [open] { open.set(false); }}, "Save changes"))));
  Node* controls = fragment(SwitchControl("open", "story-dialog-open", open), SwitchControl("modal", "story-dialog-modal", modal),
                               SwitchControl("close button (X)", "story-dialog-close", close_button),
                               SwitchControl("footer close button", "story-dialog-footer-close", footer_close));
  return story("Dialog", preview, controls,
               fmt("Dialog({.open = %s, .on_open_change = ...%s}, DialogTrigger({}, button), "
                      "DialogContent({.show_close_button = %s}, header, body, DialogFooter({%s}, ...)))",
                      story_flag(open.get()), modal.get() ? "" : ", .modal = false", story_flag(close_button.get()),
                      footer_close.get() ? ".show_close_button = true" : ""));
}

constexpr Str kAlertDialogSizeNames[] = {"default", "sm"};
constexpr Str kAlertActionNames[] = {"default", "destructive"};

inline Node* AlertDialogStory() {
  StateHandle<bool> open = use_state(false);
  StateHandle<AlertDialogSize> size = use_state(AlertDialogSize::Default);
  StateHandle<bool> media = use_state(false);
  StateHandle<u32> action = use_state(1u);
  Node* preview = AlertDialog({.open = open.get(), .on_open_change = [open](bool o) { open.set(o); }},
      AlertDialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "Delete chat")->test_id("story-alert-dialog-trigger")),
      AlertDialogContent({.size = size.get()},
                         AlertDialogHeader({}, media.get() ? AlertDialogMedia({}, icon("", icons::Trash2)) : nullptr,
                                           AlertDialogTitle({}, "Delete this chat?"),
                                           AlertDialogDescription({}, "This deletes the chat and its messages. You cannot undo it.")),
                         AlertDialogFooter({}, AlertDialogCancel({}, "Cancel"),
                                           AlertDialogAction({.variant = action.get() ? ButtonVariant::Destructive : ButtonVariant::Default},
                                                             "Delete"))));
  Node* controls = fragment(SwitchControl("open", "story-alert-dialog-open", open),
                               OptionsControl("size", kAlertDialogSizeNames, size),
                               SwitchControl("media", "story-alert-dialog-media", media),
                               OptionsControl("action variant", kAlertActionNames, action));
  return story("Alert Dialog", preview, controls,
               fmt("AlertDialogContent({.size = AlertDialogSize::%s}, AlertDialogHeader(...), "
                      "AlertDialogFooter({}, cancel, AlertDialogAction({.variant = ButtonVariant::%s}, \"Delete\")))",
                      size.get() == AlertDialogSize::Sm ? "Sm" : "Default", action.get() ? "Destructive" : "Default"));
}

inline Node* SheetStory() {
  StateHandle<bool> open = use_state(false);
  StateHandle<u32> side = use_state((u32)SideRight);
  StateHandle<bool> close_button = use_state(true);
  Node* preview = Sheet({.open = open.get(), .on_open_change = [open](bool o) { open.set(o); }},
      SheetTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open sheet")->test_id("story-sheet-trigger")),
      SheetContent({.side = (Side)side.get(), .show_close_button = close_button.get()},
                   SheetHeader({}, SheetTitle({}, "Edit profile"),
                               SheetDescription({}, "Make changes to your profile here.")),
                   div("grid gap-3 px-4", Label({.for_id = "story-sheet-name"}, "Name"), Input({.id = "story-sheet-name", .default_value = "Pedro Duarte"})),
                   SheetFooter({}, SheetClose({}, Button({.variant = ButtonVariant::Outline}, "Close")))));
  Node* controls = fragment(SwitchControl("open", "story-sheet-open", open), OptionsControl("side", kSideNames, side),
                               SwitchControl("close button (X)", "story-sheet-close", close_button));
  Str sn = kSideNames[side.get()];
  return story("Sheet", preview, controls,
               fmt("SheetContent({.side = Side%c%.*s%s}, SheetHeader(...), body, SheetFooter(...))", sn.ptr[0] - 32,
                      (int)sn.len() - 1, sn.ptr + 1, close_button.get() ? "" : ", .show_close_button = false"));
}

inline Node* DropdownMenuStory() {
  StateHandle<bool> open = use_state(false);
  StateHandle<u32> side = use_state((u32)SideBottom);
  StateHandle<u32> align = use_state(0u);
  StateHandle<bool> shortcuts = use_state(true);
  StateHandle<bool> status_bar = use_state(true);
  StateHandle<bool> modal = use_state(true);
  auto shortcut = [&](Str keys) { return shortcuts.get() ? DropdownMenuShortcut({}, keys) : nullptr; };
  Node* preview = DropdownMenu({.open = open.get(), .on_open_change = [open](bool o) { open.set(o); }, .modal = modal.get()},
      DropdownMenuTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open menu")->test_id("story-dropdown-trigger")),
      DropdownMenuContent({.classes = "w-56", .side = (Side)side.get(), .align = (overlay::AnchoredAlign)align.get()},
                          DropdownMenuLabel({}, "My account"),
                          DropdownMenuItem({}, "Profile", shortcut("Shift+Ctrl+P")),
                          DropdownMenuItem({}, "Settings", shortcut("Ctrl+S")), DropdownMenuSeparator({}),
                          DropdownMenuCheckboxItem({.checked = status_bar.get(), .on_checked_change = [status_bar](bool on) { status_bar.set(on); }},
                                                   "Status bar"),
                          DropdownMenuSeparator({}), DropdownMenuItem({.destructive = true}, "Log out", shortcut("Shift+Ctrl+Q"))));
  Node* controls = fragment(SwitchControl("open", "story-dropdown-open", open), OptionsControl("side", kSideNames, side),
                               OptionsControl("align", kAlignNames, align),
                               SwitchControl("shortcuts", "story-dropdown-shortcuts", shortcuts),
                               SwitchControl("status bar (checkbox item)", "story-dropdown-status", status_bar),
                               SwitchControl("modal", "story-dropdown-modal", modal));
  Str sn = kSideNames[side.get()], an = kAlignNames[align.get()];
  return story("Dropdown Menu", preview, controls,
               fmt("DropdownMenuContent({.side = Side%c%.*s, .align = AnchoredAlign::%c%.*s}, "
                      "DropdownMenuLabel(...), DropdownMenuItem({}, \"Profile\"%s), ...)",
                      sn.ptr[0] - 32, (int)sn.len() - 1, sn.ptr + 1, an.ptr[0] - 32, (int)an.len() - 1, an.ptr + 1,
                      shortcuts.get() ? ", DropdownMenuShortcut({}, \"Shift+Ctrl+P\")" : ""));
}

inline Node* ContextMenuStory() {
  StateHandle<u32> side = use_state((u32)SideRight);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> loop = use_state(false);
  StateHandle<bool> bookmarks = use_state(true);
  Node* preview = ContextMenu({},
      ContextMenuTrigger({.disabled = disabled.get()},
                         div("flex h-[150px] w-[300px] items-center justify-center rounded-md border border-dashed text-sm", "Right click here")
                             ->test_id("story-context-trigger")),
      ContextMenuContent({.classes = "w-52", .side = (Side)side.get(), .loop = loop.get()},
                         ContextMenuItem({.inset = true}, "Back", ContextMenuShortcut({}, "Alt+Left")),
                         ContextMenuItem({.inset = true, .disabled = true}, "Forward", ContextMenuShortcut({}, "Alt+Right")),
                         ContextMenuItem({.inset = true}, "Reload", ContextMenuShortcut({}, "Ctrl+R")), ContextMenuSeparator({}),
                         ContextMenuCheckboxItem({.checked = bookmarks.get(), .on_checked_change = [bookmarks](bool on) { bookmarks.set(on); }},
                                                 "Show bookmarks")));
  Node* controls = fragment(OptionsControl("side", kSideNames, side),
                               SwitchControl("trigger disabled", "story-context-disabled", disabled),
                               SwitchControl("loop (arrows wrap)", "story-context-loop", loop),
                               SwitchControl("show bookmarks (checkbox item)", "story-context-bookmarks", bookmarks));
  Str sn = kSideNames[side.get()];
  return story("Context Menu", preview, controls,
               fmt("ContextMenu({}, ContextMenuTrigger({%s}, area), ContextMenuContent({.side = Side%c%.*s%s}, items...))",
                      disabled.get() ? ".disabled = true" : "", sn.ptr[0] - 32, (int)sn.len() - 1, sn.ptr + 1, loop.get() ? ", .loop = true" : ""));
}

inline Node* MenubarStory() {
  StateHandle<bool> loop = use_state(true);
  StateHandle<bool> shortcuts = use_state(true);
  StateHandle<String> open = use_state(String());
  auto item = [&](Str label, Str keys = {}) {
    return MenubarItem({}, label, shortcuts.get() && keys.len() ? MenubarShortcut({}, keys) : nullptr);
  };
  auto menu = [&](Str label, auto... entries) {
    return MenubarMenu({.value = label}, MenubarTrigger({}, label),
                       MenubarContent({}, entries...));
  };
  Node* preview = div("", Menubar({.classes = "w-fit", .loop = loop.get(),
                                         .on_value_change = [open](Str v) { open.set(String(v)); }},
                                     menu("File", item("New Tab", "Ctrl+T"), item("New Window", "Ctrl+N"),
                                          MenubarSeparator({}), item("Print", "Ctrl+P")),
                                     menu("Edit", item("Undo", "Ctrl+Z"), item("Redo", "Ctrl+Y"), MenubarSeparator({}), item("Cut"),
                                          item("Copy"), item("Paste")),
                                     menu("View", item("Reload", "Ctrl+R"), item("Toggle Fullscreen"))))
                      ->test_id("story-menubar");
  Node* controls = fragment(SwitchControl("loop (arrows wrap)", "story-menubar-loop", loop),
                               SwitchControl("shortcuts", "story-menubar-shortcuts", shortcuts),
                               reported_value("story-menubar-value", fmt("open: \"%s\"", open.get().c_str())));
  return story("Menubar", preview, controls,
               fmt("Menubar({%s.on_value_change = ...}, MenubarMenu({.value = \"File\"}, "
                      "MenubarTrigger({}, \"File\"), MenubarContent({}, items...)), ...)",
                      loop.get() ? "" : ".loop = false, "));
}
inline Node* BreadcrumbStory() {
  StateHandle<bool> slash = use_state(false);
  StateHandle<bool> collapsed = use_state(true);
  auto separator = [&] { return slash.get() ? BreadcrumbSeparator({}, icon("", icons::Slash)) : BreadcrumbSeparator(); };
  Node* preview = div("", Breadcrumb({},
                                        BreadcrumbList({}, BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Home")), separator(),
                                                       collapsed.get() ? BreadcrumbItem({}, BreadcrumbEllipsis()) : nullptr,
                                                       collapsed.get() ? separator() : nullptr,
                                                       BreadcrumbItem({}, BreadcrumbLink({.to = "/"}, "Components")), separator(),
                                                       BreadcrumbItem({}, BreadcrumbPage({}, "Breadcrumb")))))
                      ->test_id("story-breadcrumb");
  Node* controls = fragment(SwitchControl("slash separator", "story-breadcrumb-slash", slash),
                               SwitchControl("collapsed (ellipsis)", "story-breadcrumb-collapsed", collapsed));
  return story("Breadcrumb", preview, controls,
               fmt("Breadcrumb({}, BreadcrumbList({}, BreadcrumbItem({}, BreadcrumbLink({.to = \"/\"}, \"Home\")), "
                      "BreadcrumbSeparator(%s), ...))",
                      slash.get() ? "{}, icon(\"\", icons::Slash)" : ""));
}

constexpr Str kPaginatorCountNames[] = {"5", "10", "20"};
constexpr u32 kPaginatorCounts[] = {5, 10, 20};

inline Node* PaginationStory() {
  StateHandle<u32> count = use_state(1u);
  StateHandle<f32> siblings = use_state(1.0f);
  StateHandle<u32> page = use_state(1u);
  u32 pages = kPaginatorCounts[count.get()];
  u32 at = page.get() > pages ? pages : page.get();
  Node* preview = div("", Paginator({.page = at, .count = pages, .siblings = (u32)siblings.get(),
                                            .on_change = [page](u32 n) { page.set(n); }}))
                      ->test_id("story-pagination");
  Node* controls = fragment(OptionsControl("pages", kPaginatorCountNames, count),
                               StepperControl<{0, 3, 1}>("siblings", siblings, fmt("%u", (u32)siblings.get())),
                               reported_value("story-pagination-value", fmt("page: %u", at)));
  return story("Pagination", preview, controls,
               fmt("Paginator({.page = %u, .count = %u, .siblings = %u, .on_change = ...})", at, pages, (u32)siblings.get()));
}

inline Node* NavigationMenuStory() {
  StateHandle<bool> viewport = use_state(true);
  StateHandle<bool> indicator = use_state(true);
  StateHandle<String> open = use_state(String());
  Node* preview =
      div("", NavigationMenu({.on_value_change = [open](Str v) { open.set(String(v)); }, .viewport = viewport.get()},
                                NavigationMenuList({},
                                                   NavigationMenuItem({.value = "home"}, NavigationMenuTrigger({}, "Home"),
                                                                      gallery::nav_menu_home_content()),
                                                   NavigationMenuItem({.value = "components"}, NavigationMenuTrigger({}, "Components"),
                                                                      gallery::nav_menu_components_content()),
                                                   NavigationMenuItem({}, NavigationMenuLink({.href = "/docs", .classes = kNavigationMenuTriggerStyle}, "Docs")),
                                                   viewport.get() && indicator.get() ? NavigationMenuIndicator() : nullptr))
                         ->key(viewport.get() ? 2u : 1u))
          ->test_id("story-navigation-menu");
  Node* controls = fragment(SwitchControl("viewport (shared, morphing)", "story-navigation-menu-viewport", viewport),
                               SwitchControl("indicator", "story-navigation-menu-indicator", indicator),
                               reported_value("story-navigation-menu-value", fmt("open: \"%s\"", open.get().c_str())));
  return story("Navigation Menu", preview, controls,
               fmt("NavigationMenu({%s.on_value_change = ...}, NavigationMenuList({}, NavigationMenuItem({.value = \"home\"}, "
                      "NavigationMenuTrigger({}, \"Home\"), content), ...%s))",
                      viewport.get() ? "" : ".viewport = false, ", viewport.get() && indicator.get() ? ", NavigationMenuIndicator()" : ""));
}
inline Node* TooltipStory() {
  StateHandle<bool> open = use_state(false);
  StateHandle<u32> side = use_state((u32)SideTop);
  StateHandle<u32> align = use_state(1u);
  StateHandle<f32> offset = use_state(0.0f);
  StateHandle<f32> delay = use_state(0.0f);
  StateHandle<String> text = use_state(String("Add to library"));
  Node* preview = TooltipProvider({.delay_duration = delay.get()},
      Tooltip({.open = open.get(), .on_open_change = [open](bool o) { open.set(o); }},
              TooltipTrigger({}, Button({.variant = ButtonVariant::Outline}, "Hover")->test_id("story-tooltip-trigger")),
              TooltipContent({.side = (Side)side.get(), .align = (overlay::AnchoredAlign)align.get(), .side_offset = offset.get()},
                             txt("", text.get().str()))));
  Node* controls = fragment(SwitchControl("open", "story-tooltip-open", open), OptionsControl("side", kSideNames, side),
                               OptionsControl("align", kAlignNames, align),
                               StepperControl<{0, 24, 4}>("side offset", offset, fmt("%.0f px", (f64)offset.get())),
                               StepperControl<{0, 1000, 100}>("delay", delay, fmt("%.0f ms", (f64)delay.get())),
                               TextControl("text", "story-tooltip-text", text));
  Str sn = kSideNames[side.get()];
  return story("Tooltip", preview, controls,
               fmt("TooltipProvider({.delay_duration = %.0f}, Tooltip({}, TooltipTrigger({}, button), "
                      "TooltipContent({.side = Side%c%.*s, .side_offset = %.0f}, \"%s\")))",
                      (f64)delay.get(), sn.ptr[0] - 32, (int)sn.len() - 1, sn.ptr + 1, (f64)offset.get(), text.get().c_str()));
}

inline Node* HoverCardStory() {
  StateHandle<bool> open = use_state(false);
  StateHandle<u32> side = use_state((u32)SideBottom);
  StateHandle<f32> open_delay = use_state(700.0f);
  StateHandle<f32> close_delay = use_state(300.0f);
  Node* preview = HoverCard({.open = open.get(), .on_open_change = [open](bool o) { open.set(o); }, .open_delay = open_delay.get(),
       .close_delay = close_delay.get()},
      HoverCardTrigger({}, Button({.variant = ButtonVariant::Link}, "@inkwell")->test_id("story-hover-card-trigger")),
      HoverCardContent({.classes = "w-80", .side = (Side)side.get()},
                       div("flex justify-between gap-4", Avatar({.fallback = AvatarFallback({}, "IW")}),
                              div("flex flex-col gap-1", el(Tag::H4, "text-sm font-semibold", "@inkwell"),
                                     el(Tag::P, "text-sm", "A native UI library with its own renderer."),
                                     txt("text-xs text-muted-foreground", "Joined December 2024")))));
  Node* controls = fragment(SwitchControl("open", "story-hover-card-open", open), OptionsControl("side", kSideNames, side),
                               StepperControl<{0, 2000, 100}>("open delay", open_delay, fmt("%.0f ms", (f64)open_delay.get())),
                               StepperControl<{0, 2000, 100}>("close delay", close_delay, fmt("%.0f ms", (f64)close_delay.get())));
  Str sn = kSideNames[side.get()];
  return story("Hover Card", preview, controls,
               fmt("HoverCard({.open_delay = %.0f, .close_delay = %.0f}, HoverCardTrigger({}, link), "
                      "HoverCardContent({.side = Side%c%.*s}, card))",
                      (f64)open_delay.get(), (f64)close_delay.get(), sn.ptr[0] - 32, (int)sn.len() - 1, sn.ptr + 1));
}

constexpr Str kToastPositionNames[] = {"top-left", "top-center", "top-right", "bottom-left", "bottom-center", "bottom-right"};
constexpr Str kToastPositionCode[] = {"TopLeft", "TopCenter", "TopRight", "BottomLeft", "BottomCenter", "BottomRight"};

// The playground's shell has no Toaster: this story mounts one with its props, so the page's toasts
// (the story's and the gallery examples' under it) show where it says.
inline Node* ToasterStory() {
  StateHandle<ToastPosition> position = use_state(ToastPosition::BottomRight);
  StateHandle<bool> expand = use_state(false);
  StateHandle<bool> close_button = use_state(false);
  StateHandle<bool> rich = use_state(false);
  auto fire = [&](Str label, Fn<void()> click) {
    return Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = click}, label);
  };
  Node* preview = div("flex flex-wrap justify-center gap-2",
                         fire("Default", [] { toast("Event has been created", {.description = "Sunday, December 03 at 9:00 AM"}); })
                             ->test_id("story-toast"),
                         fire("Success", [] { toast_success("Event has been created"); }),
                         fire("Warning", [] { toast_warning("Event start time cannot be earlier than 8am"); }),
                         fire("Error", [] { toast_error("Event has not been created"); }),
                         Toaster({.position = position.get(), .expand = expand.get(), .close_button = close_button.get(),
                                      .rich_colors = rich.get()}));
  Node* controls = fragment(OptionsControl("position", kToastPositionNames, position),
                               SwitchControl("expand", "story-toaster-expand", expand),
                               SwitchControl("close button", "story-toaster-close", close_button),
                               SwitchControl("rich colors", "story-toaster-rich", rich));
  Str pc = kToastPositionCode[(u32)position.get()];
  return story("Toaster", preview, controls,
               fmt("Toaster({.position = ToastPosition::%.*s%s%s%s}); toast(\"Event has been created\")", (int)pc.len(),
                      pc.ptr, expand.get() ? ", .expand = true" : "", close_button.get() ? ", .close_button = true" : "",
                      rich.get() ? ", .rich_colors = true" : ""));
}

inline Node* CommandStory() {
  StateHandle<bool> dialog = use_state(false);
  StateHandle<bool> groups = use_state(true);
  StateHandle<bool> disabled = use_state(true);
  StateHandle<Str> chosen = use_state(Str("None"));
  static constexpr Str kLabels[] = {"Open workspace", "Switch workspace", "Archive workspace", "New note", "Open note", "Find in notes"};
  CommandItem items[IW_COUNT(kLabels)];
  for (u32 i = 0; i < IW_COUNT(kLabels); i++)
    items[i] = {.label = kLabels[i], .group = groups.get() ? (i < 3 ? Str("Workspace") : Str("Notes")) : Str(), .disabled = disabled.get() && i == 2};
  CommandProps props{.items = {items, IW_COUNT(items)}, .on_select = [chosen](u32 i) { chosen.set(kLabels[i]); }};
  Node* palette = dialog.get() ? CommandDialog(CommandDialogProps{.command = move(props)})
                               : div("w-full max-w-sm rounded-lg border", Command(move(props)))->test_id("story-command");
  Str last = chosen.get();
  Node* preview = div("flex w-full flex-col items-center gap-3", palette,
                         el(Tag::P, "text-sm text-muted-foreground", fmt("Last command: %.*s", (int)last.len(), last.ptr)));
  Node* controls = fragment(SwitchControl("dialog", "story-command-dialog", dialog), SwitchControl("groups", "story-command-groups", groups),
                               SwitchControl("disabled item", "story-command-disabled", disabled));
  return story("Command", preview, controls,
               fmt(dialog.get() ? "CommandDialog(CommandDialogProps{.command = {.items = {items, %u}, .on_select = run}})"
                                   : "Command(CommandProps{.items = {items, %u}, .on_select = run})",
                      (unsigned)IW_COUNT(items)));
}

}  // namespace playground
