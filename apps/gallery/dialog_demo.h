#pragma once
// Dialog, Alert Dialog and Sheet: the component guide's docs examples (dialog-demo, dialog-close-button,
// dialog-no-close-button, dialog-scrollable-content, dialog-sticky-footer; alert-dialog-basic,
// -small, -media, -small-media, -destructive; sheet-demo, sheet-side, sheet-no-close-button) on
// ui/components/dialog.h. The examples' Field and FieldGroup parts are written out as the grids
// they lay out.
#include "section.h"

namespace gallery {

inline Node* dialog_title(Str text) { return DialogTitle({}, text); }
inline Node* dialog_description(Str text) { return DialogDescription({}, text); }

constexpr Str kLoremIpsum =
    "Lorem ipsum dolor sit amet, consectetur adipiscing elit. Sed do eiusmod tempor incididunt ut labore et dolore "
    "magna aliqua. Ut enim ad minim veniam, quis nostrud exercitation ullamco laboris nisi ut aliquip ex ea commodo "
    "consequat. Duis aute irure dolor in reprehenderit in voluptate velit esse cillum dolore eu fugiat nulla pariatur. "
    "Excepteur sint occaecat cupidatat non proident, sunt in culpa qui officia deserunt mollit anim id est laborum.";

// dialog-demo: edit a profile.
inline Node* DialogEditProfile() {
  auto field = [&](Str id, Str name, Str label, Str value) {
    return div("grid gap-3", Label({.for_id = id}, label), Input({.id = id, .name = name, .default_value = value}));
  };
  return Dialog({},
                DialogTrigger({},
                              Button({.variant = ButtonVariant::Outline}, "Open Dialog")->test_id("dialog-trigger")),
                DialogContent({.classes = "sm:max-w-sm"},
                              DialogHeader({}, dialog_title("Edit profile"),
                                           dialog_description("Make changes to your profile here. "
                                                                  "Click save when you're done.")),
                              div("grid gap-4", field("gallery-dialog-name", "name", "Name", "Pedro Duarte"),
                                     field("gallery-dialog-username", "username", "Username", "@peduarte")),
                              DialogFooter({}, DialogClose({}, Button({.variant = ButtonVariant::Outline}, "Cancel")),
                                           Button({}, "Save changes"))));
}

// dialog-close-button: a share link with a custom close button.
inline Node* DialogShareLink() {
  constexpr Str kSrOnlyLabel = class_literals::join([] { return class_literals::parts(kLabel, "sr-only"); });
  return Dialog({}, DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "Share")),
                DialogContent({.classes = "sm:max-w-md"},
                              DialogHeader({}, dialog_title("Share link"),
                                           dialog_description("Anyone who has this link will be able to view this.")),
                              div("flex items-center gap-2",
                                     div("grid flex-1 gap-2",
                                            el(Tag::Label, kSrOnlyLabel, "Link")->attr("for", "gallery-share-link")->data("slot", "label"),
                                            Input({.id = "gallery-share-link",
                                                       .default_value = "https://example.com/docs/installation",
                                                       .read_only = true}))),
                              DialogFooter({.classes = "sm:justify-start"}, DialogClose({}, Button({}, "Close")))));
}

inline Node* DialogNoCloseButton() {
  return Dialog({},
                DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "No Close Button")),
                DialogContent({.show_close_button = false},
                              DialogHeader({}, dialog_title("No Close Button"),
                                           dialog_description("This dialog doesn't have a close button "
                                                                  "in the top-right corner."))));
}

inline Node* lorem_paragraphs(Str classes) {
  return repeat(10, [&](u32 i) { return el(Tag::P, classes, kLoremIpsum)->key(i); });
}

// dialog-scrollable-content and dialog-sticky-footer: long content scrolls inside the dialog.
inline Node* DialogScrollableContent() {
  return Dialog({},
                DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "Scrollable Content")),
                DialogContent({},
                              DialogHeader({}, dialog_title("Scrollable Content"),
                                           dialog_description("This is a dialog with scrollable content.")),
                              div("-mx-4 no-scrollbar max-h-[50vh] overflow-y-auto px-4",
                                     lorem_paragraphs("mb-4 leading-normal"))));
}

inline Node* DialogStickyFooter() {
  return Dialog({},
                DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "Sticky Footer")),
                DialogContent({},
                              DialogHeader({}, dialog_title("Sticky Footer"),
                                           dialog_description("This dialog has a sticky footer that stays visible while the content scrolls.")),
                              div("-mx-4 no-scrollbar max-h-[50vh] overflow-y-auto px-4",
                                     lorem_paragraphs("mb-4 leading-normal")),
                              DialogFooter({}, DialogClose({}, Button({.variant = ButtonVariant::Outline}, "Close")))));
}

inline Node* DialogExamples() {
  return div("flex flex-wrap items-center gap-3", component(DialogEditProfile), component(DialogShareLink), component(DialogNoCloseButton),
                component(DialogScrollableContent), component(DialogStickyFooter));
}

// ---- Alert Dialog

struct AlertDialogExampleProps {
  Str trigger;
  ButtonVariant trigger_variant = ButtonVariant::Outline;
  AlertDialogSize size = AlertDialogSize::Default;
  IconId media = icons::None;
  Str media_classes;
  Str title, description, cancel, action;
  ButtonVariant action_variant = ButtonVariant::Default;
};

inline Node* AlertDialogExample(const AlertDialogExampleProps& p) {
  return AlertDialog({},
                     AlertDialogTrigger({}, Button({.variant = p.trigger_variant}, p.trigger)),
                     AlertDialogContent({.size = p.size},
                                        AlertDialogHeader({},
                                                          p.media ? AlertDialogMedia({.classes = p.media_classes},
                                                                                     icon("", p.media)) : nullptr,
                                                          AlertDialogTitle({}, p.title),
                                                          AlertDialogDescription({}, p.description)),
                                        AlertDialogFooter({}, AlertDialogCancel({}, p.cancel),
                                                          AlertDialogAction({.variant = p.action_variant}, p.action))));
}

inline Node* AlertDialogExamples() {
  return div(
      "flex flex-wrap items-center gap-3",
      component(AlertDialogExample,
           AlertDialogExampleProps{.trigger = "Show Dialog",
                                   .title = "Are you absolutely sure?",
                                   .description = "This action cannot be undone. This will permanently delete your account "
                                                  "and remove your data from our servers.",
                                   .cancel = "Cancel",
                                   .action = "Continue"}),
      component(AlertDialogExample,
           AlertDialogExampleProps{.trigger = "Small",
                                   .size = AlertDialogSize::Sm,
                                   .title = "Allow accessory to connect?",
                                   .description = "Do you want to allow the USB accessory to connect to this device?",
                                   .cancel = "Don't allow",
                                   .action = "Allow"}),
      component(AlertDialogExample,
           AlertDialogExampleProps{.trigger = "Share Project",
                                   .media = icons::CirclePlus,
                                   .title = "Share this project?",
                                   .description = "Anyone with the link will be able to view and edit this project.",
                                   .cancel = "Cancel",
                                   .action = "Share"}),
      component(AlertDialogExample,
           AlertDialogExampleProps{.trigger = "Small with Media",
                                   .size = AlertDialogSize::Sm,
                                   .media = icons::Wifi,
                                   .title = "Allow accessory to connect?",
                                   .description = "Do you want to allow the USB accessory to connect to this device?",
                                   .cancel = "Don't allow",
                                   .action = "Allow"}),
      component(AlertDialogExample,
           AlertDialogExampleProps{.trigger = "Delete Chat",
                                   .trigger_variant = ButtonVariant::Destructive,
                                   .size = AlertDialogSize::Sm,
                                   .media = icons::Trash2,
                                   .media_classes = "bg-destructive/10 text-destructive dark:bg-destructive/20 dark:text-destructive",
                                   .title = "Delete chat?",
                                   .description = "This will permanently delete this chat conversation. View Settings delete any "
                                                  "memories saved during this chat.",
                                   .cancel = "Cancel",
                                   .action = "Delete",
                                   .action_variant = ButtonVariant::Destructive}));
}

// ---- Sheet

inline Node* sheet_title(Str text) { return SheetTitle({}, text); }
inline Node* sheet_description(Str text) { return SheetDescription({}, text); }

// sheet-demo: edit a profile in a panel on the right.
inline Node* SheetEditProfile() {
  auto field = [&](Str id, Str label, Str value) {
    return div("grid gap-3", Label({.for_id = id}, label), Input({.id = id, .default_value = value}));
  };
  return Sheet({}, SheetTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open")),
               SheetContent({},
                            SheetHeader({}, sheet_title("Edit profile"),
                                        sheet_description("Make changes to your profile here. Click save when you're done.")),
                            div("grid flex-1 auto-rows-min gap-6 px-4", field("gallery-sheet-name", "Name", "Pedro Duarte"),
                                   field("gallery-sheet-username", "Username", "@peduarte")),
                            SheetFooter({}, Button({}, "Save changes"),
                                        SheetClose({}, Button({.variant = ButtonVariant::Outline}, "Close")))));
}

struct SheetSideProps {
  Side side = SideRight;
};

// sheet-side: a sheet on each side of the window.
inline Node* SheetOnSide(const SheetSideProps& p) {
  constexpr Str kNames[] = {"top", "right", "bottom", "left"};
  return Sheet({},
               SheetTrigger({}, Button({.variant = ButtonVariant::Outline, .classes = "capitalize"}, kNames[p.side])),
               SheetContent({.classes = "data-[side=bottom]:max-h-[50vh] data-[side=top]:max-h-[50vh]", .side = p.side},
                            SheetHeader({}, sheet_title("Edit profile"),
                                        sheet_description("Make changes to your profile here. Click save when you're done.")),
                            div("no-scrollbar overflow-y-auto px-4", lorem_paragraphs("mb-2 leading-relaxed")),
                            SheetFooter({}, Button({}, "Save changes"),
                                        SheetClose({}, Button({.variant = ButtonVariant::Outline}, "Cancel")))));
}

inline Node* SheetNoCloseButton() {
  return Sheet({}, SheetTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open Sheet")),
               SheetContent({.show_close_button = false},
                            SheetHeader({}, sheet_title("No Close Button"),
                                        sheet_description("This sheet doesn't have a close button "
                                                              "in the top-right corner. Click outside to close."))));
}

inline Node* SheetExamples() {
  return div("flex flex-wrap items-center gap-3", component(SheetEditProfile),
                component(SheetOnSide, SheetSideProps{.side = SideTop}), component(SheetOnSide, SheetSideProps{.side = SideRight}),
                component(SheetOnSide, SheetSideProps{.side = SideBottom}), component(SheetOnSide, SheetSideProps{.side = SideLeft}),
                component(SheetNoCloseButton));
}

}  // namespace gallery
