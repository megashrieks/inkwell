#pragma once
// Dialog (inkwell ui dialog.tsx), AlertDialog (alert-dialog.tsx) and Sheet (sheet.tsx), with the
// behavior of the reference's Dialog and AlertDialog under them, on the overlay primitives (ui/overlay.h):
//   - The root (Dialog, AlertDialog, Sheet) holds the open state, its own (default_open) or the
//     parent's (open, with on_open_change), and renders no element: the parts below it find it.
//     A Sheet is a Dialog whose content is a panel on a side of the window.
//   - The trigger opens it (aria-haspopup="dialog", aria-expanded, aria-controls, data-state). Like
//     the reference's asChild, an element child (a Button) becomes the trigger.
//   - The content renders in a portal into the top layer (the reference's Portal): a dismissable layer
//     (role="dialog", "alertdialog" for AlertDialog, labelled by its title and described by its
//     description) with a focus scope: the focus moves inside when it opens (to the first
//     tabbable; AlertDialog: to its Cancel button), Tab and Shift+Tab cycle inside, and it returns
//     to the trigger when it closes. Modal (the default, always for AlertDialog): an overlay
//     (bg-black/50) covers the page, which is inert (no pointer events, no focus, no wheel: the
//     scroll lock). Escape closes the topmost one; a press outside closes a Dialog or Sheet (not a
//     secondary button press), never an AlertDialog. Not modal (DialogProps::modal false): no
//     overlay, the page stays interactive, Tab may leave, and a press or the focus outside closes it
//     (a press on the trigger toggles it instead).
//   - Exit animations: the content and the overlay stay mounted with data-state="closed" until
//     their animate-out classes end (presence, ui/anim.h); the page is interactive again at once.
//   - Close parts (DialogClose, the content's X button, AlertDialogAction, AlertDialogCancel) close
//     it, unless a click handler of theirs prevented the event.
//
//   Dialog({},
//          DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "Open Dialog")),
//          DialogContent({.classes = "sm:max-w-[425px]"},
//                        DialogHeader({}, DialogTitle({}, "Edit profile"),
//                                     DialogDescription({}, "Make changes to your profile here.")),
//                        ...,
//                        DialogFooter({}, DialogClose({}, Button({.variant = ButtonVariant::Outline}, "Cancel")),
//                                     Button({}, "Save changes"))));
//
// Differences: the Portal and Overlay parts are not separate components (the content renders
// them, as the registry's DialogContent does); Sheet's content also has data-side (as the newer registry
// registry bases do), so classes can test the side.
#include "ui/components/button.h"
#include "ui/components/overlay_parts.h"
#include "ui/icons.h"

namespace iw::ui::components {

constexpr Str kDialogOverlay =
    "fixed inset-0 z-50 bg-black/40 data-[state=closed]:animate-out data-[state=closed]:fade-out-0 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0";
constexpr Str kDialogContent =
    "fixed top-[50%] left-[50%] z-50 grid w-full max-w-[calc(100%-2rem)] translate-x-[-50%] translate-y-[-50%] gap-4 "
    "rounded-md border border-border bg-background p-6 text-sm shadow-lg duration-200 outline-none "
    "data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95 sm:max-w-lg";
constexpr Str kDialogClose =
    "absolute top-4 end-4 rounded-none opacity-70 ring-offset-background transition-opacity hover:opacity-100 "
    "focus:ring-1 focus:ring-ring focus:ring-offset-1 focus:outline-hidden disabled:pointer-events-none "
    "data-[state=open]:bg-accent data-[state=open]:text-muted-foreground [&_svg]:pointer-events-none [&_svg]:shrink-0 "
    "[&_svg:not([class*='size-'])]:size-4";
constexpr Str kDialogHeader = "flex flex-col gap-2 text-center sm:text-start";
constexpr Str kDialogFooter = "flex flex-col-reverse gap-2 sm:flex-row sm:justify-end";
constexpr Str kDialogTitle = "text-lg leading-none font-semibold";
constexpr Str kDialogDescription = "text-sm text-muted-foreground";

constexpr Str kAlertDialogContent =
    "group/alert-dialog-content fixed top-[50%] left-[50%] z-50 grid w-full max-w-[calc(100%-2rem)] translate-x-[-50%] "
    "translate-y-[-50%] gap-4 rounded-md border border-border bg-card p-6 text-sm shadow-lg duration-200 "
    "data-[size=sm]:max-w-xs data-[state=closed]:animate-out data-[state=closed]:fade-out-0 data-[state=closed]:zoom-out-95 "
    "data-[state=open]:animate-in data-[state=open]:fade-in-0 data-[state=open]:zoom-in-95 data-[size=default]:sm:max-w-lg";
constexpr Str kAlertDialogHeader =
    "grid grid-rows-[auto_1fr] place-items-center gap-1.5 text-center has-data-[slot=alert-dialog-media]:grid-rows-[auto_auto_1fr] "
    "has-data-[slot=alert-dialog-media]:gap-x-6 sm:group-data-[size=default]/alert-dialog-content:place-items-start "
    "sm:group-data-[size=default]/alert-dialog-content:text-start "
    "sm:group-data-[size=default]/alert-dialog-content:has-data-[slot=alert-dialog-media]:grid-rows-[auto_1fr]";
constexpr Str kAlertDialogFooter =
    "flex flex-col-reverse gap-2 group-data-[size=sm]/alert-dialog-content:grid "
    "group-data-[size=sm]/alert-dialog-content:grid-cols-2 sm:flex-row sm:justify-end";
constexpr Str kAlertDialogTitle =
    "text-lg font-semibold "
    "sm:group-data-[size=default]/alert-dialog-content:group-has-data-[slot=alert-dialog-media]/alert-dialog-content:col-start-2";
constexpr Str kAlertDialogDescription = "text-sm text-muted-foreground";
constexpr Str kAlertDialogMedia =
    "mb-2 inline-flex size-16 items-center justify-center rounded-none bg-muted "
    "sm:group-data-[size=default]/alert-dialog-content:row-span-2 *:[svg:not([class*='size-'])]:size-8";

inline constexpr Str kSheetContent =
    "fixed z-50 flex flex-col gap-4 rounded-none bg-background text-sm shadow-lg transition ease-in-out "
    "data-[state=closed]:animate-out data-[state=closed]:duration-300 data-[state=open]:animate-in "
    "data-[state=open]:duration-500";
// By Side (SideTop, SideRight, SideBottom, SideLeft).
inline constexpr Str kSheetSides[] = {
    "inset-x-0 top-0 h-auto border-b border-border data-[state=closed]:slide-out-to-top data-[state=open]:slide-in-from-top",
    "inset-y-0 right-0 h-full w-3/4 border-l border-border data-[state=closed]:slide-out-to-right data-[state=open]:slide-in-from-right "
    "sm:max-w-sm",
    "inset-x-0 bottom-0 h-auto border-t border-border data-[state=closed]:slide-out-to-bottom data-[state=open]:slide-in-from-bottom",
    "inset-y-0 left-0 h-full w-3/4 border-r border-border data-[state=closed]:slide-out-to-left data-[state=open]:slide-in-from-left "
    "sm:max-w-sm",
};
constexpr Str kSheetClose =
    "absolute top-4 end-4 rounded-none opacity-70 ring-offset-background transition-opacity hover:opacity-100 "
    "focus:ring-1 focus:ring-ring focus:ring-offset-1 focus:outline-hidden disabled:pointer-events-none "
    "data-[state=open]:bg-secondary";
constexpr Str kSheetHeader = "flex flex-col gap-1.5 p-4";
constexpr Str kSheetFooter = "mt-auto flex flex-col gap-2 p-4";
constexpr Str kSheetTitle = "text-base font-semibold text-foreground";
constexpr Str kSheetDescription = "text-sm text-muted-foreground";

// <Dialog>, <Sheet>: the open state.
struct DialogProps {
  overlay::Controlled<bool> open;  // set: the parent owns the state (the parts call on_open_change only)
  bool default_open = false;       // uncontrolled: open at first
  Fn<void(bool open)> on_open_change;
  bool modal = true;  // false: no overlay, the page stays interactive, the focus is not trapped
};
using SheetProps = DialogProps;

// <AlertDialog>: always modal.
struct AlertDialogProps {
  overlay::Controlled<bool> open;
  bool default_open = false;
  Fn<void(bool open)> on_open_change;
};

// Triggers and close parts: the only child when it is an element (asChild), else a button with
// these classes around the children.
struct DialogTriggerProps {
  Str classes;
};
using DialogCloseProps = DialogTriggerProps;

// The content's callbacks (the reference's): prevent_default skips what they come before.
struct DialogContentProps {
  Str classes;
  bool show_close_button = true;  // the X button in the top right corner
  // The focus is about to move inside (on open) or back to the trigger (on close).
  Fn<void(Event&)> on_open_auto_focus;
  Fn<void(Event&)> on_close_auto_focus;
  // Escape, a press outside, then a press or the focus outside: the dialog is about to close.
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_interact_outside;
};

struct SheetContentProps {
  Str classes;
  Side side = SideRight;
  bool show_close_button = true;
  Fn<void(Event&)> on_open_auto_focus;
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
  Fn<void(Event&)> on_pointer_down_outside;
  Fn<void(Event&)> on_interact_outside;
  Fn<void(Event&)> on_key_down;
};

enum class AlertDialogSize : u8 { Default, Sm };

// No outside press or focus closes an alert dialog (the reference leaves those callbacks out).
struct AlertDialogContentProps {
  Str classes;
  AlertDialogSize size = AlertDialogSize::Default;
  Fn<void(Event&)> on_open_auto_focus;
  Fn<void(Event&)> on_close_auto_focus;
  Fn<void(Event&)> on_escape_key_down;
};

// Titles and descriptions (the content is labelled and described by them).
struct DialogTextProps {
  Str classes;
};

// Headers, footers and the alert dialog's media.
struct DialogPartProps {
  Str classes;
};

struct DialogFooterProps {
  Str classes;
  bool show_close_button = false;  // an outline "Close" button at the end
};

// AlertDialogAction, AlertDialogCancel: Buttons that close the dialog.
struct AlertDialogActionProps {
  ButtonVariant variant = ButtonVariant::Default;
  ButtonSize size = ButtonSize::Default;
  Str classes;
  bool disabled = false;
  Fn<void(Event&)> on_click;  // before it closes: prevent_default keeps the dialog open
};
struct AlertDialogCancelProps {
  ButtonVariant variant = ButtonVariant::Outline;
  ButtonSize size = ButtonSize::Default;
  Str classes;
  bool disabled = false;
  Fn<void(Event&)> on_click;
};

namespace detail {

// What a root gives its parts (trivially copyable).
struct DialogContext {
  overlay::ControllableSetter<bool> set;
  Ref<Element*> trigger;  // the focus returns there
  Ref<Element*> cancel;   // AlertDialogCancel: the initial focus
  Str content_id, title_id, description_id;
  bool open = false;
  bool modal = true;
  bool operator==(const DialogContext& o) const {
    return set.own.index == o.set.own.index && set.own.gen == o.set.own.gen && trigger.index == o.trigger.index &&
           trigger.gen == o.trigger.gen && content_id == o.content_id && open == o.open && modal == o.modal;
  }
};
// Dialog and Sheet share the reference's Dialog context (a DialogClose closes a Sheet); AlertDialog has its own.
inline const Context<DialogContext> kDialogContext{};
inline const Context<DialogContext> kAlertDialogContext{};

inline Node* dialog_root(const Context<DialogContext>& ctx, overlay::Controlled<bool> open, bool default_open,
                         const Fn<void(bool)>& on_open_change, bool modal, Str content_id = {}) {
  overlay::Controllable<bool> state = overlay::use_controllable_state(open, default_open, on_open_change);
  DialogContext c;
  c.set = state.set;
  c.trigger = use_ref<Element*>(nullptr);
  c.cancel = use_ref<Element*>(nullptr);
  Str generated_id = use_id();
  c.content_id = content_id.len() ? content_id : generated_id;
  c.title_id = use_id();
  c.description_id = use_id();
  c.open = state.value;
  c.modal = modal;
  return provide(ctx, c, children());
}

// Closes the dialog on a click its other handlers did not prevent.
inline Node* dialog_close_on_click(Node* n, overlay::ControllableSetter<bool> set) {
  return n->on(EventType::Click, [set](Event& e) {
    if (!e.prevented) set(false);
  });
}

inline Node* dialog_trigger(const Context<DialogContext>& ctx, Str classes, Str slot) {
  const DialogContext& c = use_context(ctx);
  overlay::ControllableSetter<bool> set = c.set;
  bool next = !c.open;
  return trigger_node(classes, slot)
      ->ref(c.trigger)
      ->aria("haspopup", "dialog")
      ->aria("expanded", c.open ? Str("true") : Str("false"))
      ->aria("controls", c.content_id)
      ->data("state", overlay::data_state(c.open))
      ->on(EventType::Click, [set, next](Event& e) {
        if (!e.prevented) set(next);
      });
}

inline Node* dialog_close(const Context<DialogContext>& ctx, Str classes, Str slot) {
  return dialog_close_on_click(trigger_node(classes, slot), use_context(ctx).set);
}

inline Node* dialog_text(const Context<DialogContext>& ctx, Tag tag, Str classes, Str slot, bool title) {
  const DialogContext& c = use_context(ctx);
  return el(tag, classes, children())->attr("id", title ? c.title_id : c.description_id)->data("slot", slot);
}

// The content's callbacks, kept in a ref so the layer's and the scope's handlers call the latest.
struct DialogCallbacks {
  Fn<void(Event&)> on_open_auto_focus, on_close_auto_focus, on_escape_key_down, on_pointer_down_outside,
      on_interact_outside;
};

struct DialogContentArgs {
  Str classes;
  Str portal_slot, overlay_slot, content_slot;
  Str close_classes;  // the X button's (empty: none)
  Str close_slot;     // its data-slot (empty: none)
  Str close_icon;     // its icon's classes
  Str size, side;     // data-size (AlertDialog), data-side (Sheet)
  bool alert = false;
  DialogCallbacks on;
  Fn<void(Event&)> on_key_down;
};

struct DialogPanel {
  Node* content;  // the dialog's presence, layer and focus scope
  Node* root;     // content itself or its positioning wrapper
};

// The portal with the overlay and the content, each with its presence (exit animations), the
// content a dismissable layer with a focus scope.
template<typename Panel>
inline Node* dialog_content(const Context<DialogContext>& ctx, const DialogContentArgs& a, Panel panel) {
  const DialogContext& c = use_context(ctx);
  u8 provided = use_context(kDirectionContext);  // the top layer does not inherit the trigger's dir
  bool alert = a.alert, modal = c.modal || a.alert;
  PresenceState pr = use_presence(c.open);
  PresenceState bp = use_presence(c.open && modal);
  Ref<DialogCallbacks> on = use_ref(DialogCallbacks{});
  if (DialogCallbacks* cb = on.ptr()) *cb = a.on;
  // Not modal: whether a press or the focus went outside since it opened (the focus then stays
  // where the user put it when it closes, as in the reference's hasInteractedOutside).
  Ref<bool> outside = use_ref(false);
  Ref<Element*> trigger = c.trigger;
  overlay::ControllableSetter<bool> set = c.set;
  overlay::Layer* layer = overlay::use_dismissable_layer(
      pr.ref,
      {.open = pr.open,
       .modal = modal,
       .on_escape_key_down =
           [on](Event& e) {
             if (DialogCallbacks* cb = on.ptr()) call_handler(cb->on_escape_key_down, e);
           },
       .on_pointer_down_outside =
           [on, modal, alert](Event& e) {
             if (DialogCallbacks* cb = on.ptr()) call_handler(cb->on_pointer_down_outside, e);
             if (alert || (modal && secondary_press(e))) e.prevent_default();
           },
       // Modal: the focus scope keeps the focus inside, nothing to dismiss for.
       .on_focus_outside =
           [modal](Event& e) {
             if (modal) e.prevent_default();
           },
       .on_interact_outside =
           [on, trigger, outside, modal, alert](Event& e) {
             if (DialogCallbacks* cb = on.ptr()) call_handler(cb->on_interact_outside, e);
             if (alert) {
               e.prevent_default();
               return;
             }
             if (modal) return;
             if (!e.prevented)
               if (bool* o = outside.ptr()) *o = true;
             if (overlay_within(trigger.get(), e.target)) e.prevent_default();  // the trigger toggles it
           },
       .on_dismiss = [set] { set(false); }});
  overlay::use_focus_scope(pr.ref,
                           {.active = pr.open,
                            .trapped = modal,
                            .loop = true,
                            .initial_focus = alert ? c.cancel : Ref<Element*>{},
                            .return_focus = c.trigger,
                            .on_mount_auto_focus =
                                [on](Event& e) {
                                  if (DialogCallbacks* cb = on.ptr()) call_handler(cb->on_open_auto_focus, e);
                                },
                            .on_unmount_auto_focus =
                                [on, outside, modal](Event& e) {
                                  if (DialogCallbacks* cb = on.ptr()) call_handler(cb->on_close_auto_focus, e);
                                  bool* o = outside.ptr();
                                  if (!modal && o && *o) e.prevent_default();
                                  if (o) *o = false;
                                }});
  if (!pr.mounted && !bp.mounted) return nullptr;
  Node* backdrop = nullptr;
  if (bp.mounted)
    backdrop = div(kDialogOverlay)->data("slot", a.overlay_slot)->data("state", overlay::data_state(bp.open))->ref(bp.ref);
  Node* content = nullptr;
  if (pr.mounted) {
    Node* x = nullptr;
    if (a.close_classes.len()) {
      x = dialog_close_on_click(el(Tag::Button, a.close_classes, icon(a.close_icon, icons::X), el(Tag::Span, "sr-only", "Close"))
                                    ->attr("type", "button"),
                                set);
      if (a.close_slot.len()) x->data("slot", a.close_slot);
    }
    DialogPanel nodes = panel(x);
    content = nodes.content
                  ->ref(pr.ref)
                  ->tab_index(-1)
                  ->role(alert ? Str("alertdialog") : Str("dialog"))
                  ->attr("id", c.content_id)
                  ->aria("labelledby", c.title_id)
                  ->aria("describedby", c.description_id)
                  ->data("slot", a.content_slot)
                  ->data("state", overlay::data_state(pr.open));
    if (!pr.open) content->attr("inert", "");
    if (a.size.len()) content->data("size", a.size);
    if (a.side.len()) content->data("side", a.side);
    if (provided) content->attr("dir", direction_name((Direction)(provided - 1)));
    if (a.on_key_down) content->on_key_down(a.on_key_down);
    content = overlay::layer_scope(layer, nodes.root);
  }
  return overlay::Portal({.open = pr.open, .slot = a.portal_slot}, backdrop, content);
}

inline Node* dialog_content(const Context<DialogContext>& ctx, const DialogContentArgs& a) {
  return dialog_content(ctx, a, [&](Node* x) {
    Node* n = div(a.classes, children(), x);
    return DialogPanel{n, n};
  });
}

inline constexpr auto kSheetClasses = class_literals::variants<kSheetContent, kSheetSides>();
inline constexpr Str sheet_classes(Side side) { return kSheetClasses[side & 3]; }

}  // namespace detail

// ---- Dialog

namespace detail {

// <Dialog>: its children hold a DialogTrigger and a DialogContent.
inline Node* Dialog(const DialogProps& p) {
  return detail::dialog_root(detail::kDialogContext, p.open, p.default_open, p.on_open_change, p.modal);
}
inline Node* DialogTrigger(const DialogTriggerProps& p) {
  return detail::dialog_trigger(detail::kDialogContext, p.classes, "dialog-trigger");
}
// <DialogContent>: the portal, the overlay (modal) and the dialog box holding the children and the
// X button.
inline Node* DialogContent(const DialogContentProps& p) {
  detail::DialogContentArgs a;
  a.classes = detail::merge(kDialogContent, p.classes);
  a.portal_slot = "dialog-portal";
  a.overlay_slot = "dialog-overlay";
  a.content_slot = "dialog-content";
  if (p.show_close_button) a.close_classes = kDialogClose;
  a.close_slot = "dialog-close";
  a.on = {p.on_open_auto_focus, p.on_close_auto_focus, p.on_escape_key_down, p.on_pointer_down_outside, p.on_interact_outside};
  return detail::dialog_content(detail::kDialogContext, a);
}
inline Node* DialogClose(const DialogCloseProps& p) {
  return detail::dialog_close(detail::kDialogContext, p.classes, "dialog-close");
}
inline Node* DialogTitle(const DialogTextProps& p) {
  return detail::dialog_text(detail::kDialogContext, Tag::H2, detail::merge(kDialogTitle, p.classes), "dialog-title", true);
}
inline Node* DialogDescription(const DialogTextProps& p) {
  return detail::dialog_text(detail::kDialogContext, Tag::P, detail::merge(kDialogDescription, p.classes),
                             "dialog-description", false);
}

}  // namespace detail

inline constexpr LibraryComponent<detail::Dialog> Dialog{};
inline constexpr LibraryComponent<detail::DialogTrigger> DialogTrigger{};
inline constexpr LibraryComponent<detail::DialogContent> DialogContent{};
inline constexpr LibraryComponent<detail::DialogClose> DialogClose{};
inline constexpr LibraryComponent<detail::DialogTitle> DialogTitle{};
inline constexpr LibraryComponent<detail::DialogDescription> DialogDescription{};

template<typename... C> Node* DialogHeader(const DialogPartProps& p, C&&... children) {
  return div(detail::merge(kDialogHeader, p.classes), forward<C>(children)...)->data("slot", "dialog-header");
}
template<typename... C> Node* DialogFooter(const DialogFooterProps& p, C&&... children) {
  Node* close = p.show_close_button
                    ? DialogClose({}, Button({.variant = ButtonVariant::Outline}, "Close"))
                    : nullptr;
  return div(detail::merge(kDialogFooter, p.classes), forward<C>(children)..., close)->data("slot", "dialog-footer");
}

// ---- AlertDialog

namespace detail {

inline Node* AlertDialog(const AlertDialogProps& p) {
  return detail::dialog_root(detail::kAlertDialogContext, p.open, p.default_open, p.on_open_change, true);
}
inline Node* AlertDialogTrigger(const DialogTriggerProps& p) {
  return detail::dialog_trigger(detail::kAlertDialogContext, p.classes, "alert-dialog-trigger");
}
inline Node* AlertDialogContent(const AlertDialogContentProps& p) {
  detail::DialogContentArgs a;
  a.classes = detail::merge(kAlertDialogContent, p.classes);
  a.portal_slot = "alert-dialog-portal";
  a.overlay_slot = "alert-dialog-overlay";
  a.content_slot = "alert-dialog-content";
  a.size = p.size == AlertDialogSize::Sm ? Str("sm") : Str("default");
  a.alert = true;
  a.on.on_open_auto_focus = p.on_open_auto_focus;
  a.on.on_close_auto_focus = p.on_close_auto_focus;
  a.on.on_escape_key_down = p.on_escape_key_down;
  return detail::dialog_content(detail::kAlertDialogContext, a);
}
inline Node* AlertDialogTitle(const DialogTextProps& p) {
  return detail::dialog_text(detail::kAlertDialogContext, Tag::H2, detail::merge(kAlertDialogTitle, p.classes),
                             "alert-dialog-title", true);
}
inline Node* AlertDialogDescription(const DialogTextProps& p) {
  return detail::dialog_text(detail::kAlertDialogContext, Tag::P, detail::merge(kAlertDialogDescription, p.classes),
                             "alert-dialog-description", false);
}

}  // namespace detail

inline constexpr LibraryComponent<detail::AlertDialog> AlertDialog{};
inline constexpr LibraryComponent<detail::AlertDialogTrigger> AlertDialogTrigger{};
inline constexpr LibraryComponent<detail::AlertDialogContent> AlertDialogContent{};
inline constexpr LibraryComponent<detail::AlertDialogTitle> AlertDialogTitle{};
inline constexpr LibraryComponent<detail::AlertDialogDescription> AlertDialogDescription{};

template<typename... C> Node* AlertDialogHeader(const DialogPartProps& p, C&&... children) {
  return div(detail::merge(kAlertDialogHeader, p.classes), forward<C>(children)...)->data("slot", "alert-dialog-header");
}
template<typename... C> Node* AlertDialogFooter(const DialogPartProps& p, C&&... children) {
  return div(detail::merge(kAlertDialogFooter, p.classes), forward<C>(children)...)->data("slot", "alert-dialog-footer");
}
// An icon or image above (size sm) or beside the title.
template<typename... C> Node* AlertDialogMedia(const DialogPartProps& p, C&&... children) {
  return div(detail::merge(kAlertDialogMedia, p.classes), forward<C>(children)...)->data("slot", "alert-dialog-media");
}

namespace detail {

// The confirming button: the children are its label.
inline Node* AlertDialogAction(const AlertDialogActionProps& p) {
  const detail::DialogContext& c = use_context(detail::kAlertDialogContext);
  Node* b = Button({.variant = p.variant, .size = p.size, .classes = p.classes, .disabled = p.disabled}, children())
                ->data("slot", "alert-dialog-action")
                ->attr("type", "button");
  if (p.on_click) b->on(EventType::Click, p.on_click);
  return detail::dialog_close_on_click(b, c.set);
}
// The cancelling button, focused when the dialog opens.
inline Node* AlertDialogCancel(const AlertDialogCancelProps& p) {
  const detail::DialogContext& c = use_context(detail::kAlertDialogContext);
  Node* b = Button({.variant = p.variant, .size = p.size, .classes = p.classes, .disabled = p.disabled}, children())
                ->data("slot", "alert-dialog-cancel")
                ->attr("type", "button")
                ->ref(c.cancel);
  if (p.on_click) b->on(EventType::Click, p.on_click);
  return detail::dialog_close_on_click(b, c.set);
}

}  // namespace detail

inline constexpr LibraryComponent<detail::AlertDialogAction> AlertDialogAction{};
inline constexpr LibraryComponent<detail::AlertDialogCancel> AlertDialogCancel{};

// ---- Sheet

namespace detail {

inline Node* Sheet(const SheetProps& p) {
  return detail::dialog_root(detail::kDialogContext, p.open, p.default_open, p.on_open_change, p.modal);
}
inline Node* SheetTrigger(const DialogTriggerProps& p) {
  return detail::dialog_trigger(detail::kDialogContext, p.classes, "sheet-trigger");
}
// <SheetContent side=...>: a panel along a side of the window, sliding in from it.
inline Node* SheetContent(const SheetContentProps& p) {
  detail::DialogContentArgs a;
  a.classes = detail::merge(detail::sheet_classes(p.side), p.classes);
  a.portal_slot = "sheet-portal";
  a.overlay_slot = "sheet-overlay";
  a.content_slot = "sheet-content";
  if (p.show_close_button) a.close_classes = kSheetClose;
  a.close_icon = "size-4";
  a.side = overlay::side_name(p.side);
  a.on_key_down = p.on_key_down;
  a.on = {p.on_open_auto_focus, p.on_close_auto_focus, p.on_escape_key_down, p.on_pointer_down_outside, p.on_interact_outside};
  return detail::dialog_content(detail::kDialogContext, a);
}
inline Node* SheetClose(const DialogCloseProps& p) {
  return detail::dialog_close(detail::kDialogContext, p.classes, "sheet-close");
}
inline Node* SheetTitle(const DialogTextProps& p) {
  return detail::dialog_text(detail::kDialogContext, Tag::H2, detail::merge(kSheetTitle, p.classes), "sheet-title", true);
}
inline Node* SheetDescription(const DialogTextProps& p) {
  return detail::dialog_text(detail::kDialogContext, Tag::P, detail::merge(kSheetDescription, p.classes),
                             "sheet-description", false);
}

}  // namespace detail

inline constexpr LibraryComponent<detail::Sheet> Sheet{};
inline constexpr LibraryComponent<detail::SheetTrigger> SheetTrigger{};
inline constexpr LibraryComponent<detail::SheetContent> SheetContent{};
inline constexpr LibraryComponent<detail::SheetClose> SheetClose{};
inline constexpr LibraryComponent<detail::SheetTitle> SheetTitle{};
inline constexpr LibraryComponent<detail::SheetDescription> SheetDescription{};

template<typename... C> Node* SheetHeader(const DialogPartProps& p, C&&... children) {
  return div(detail::merge(kSheetHeader, p.classes), forward<C>(children)...)->data("slot", "sheet-header");
}
template<typename... C> Node* SheetFooter(const DialogPartProps& p, C&&... children) {
  return div(detail::merge(kSheetFooter, p.classes), forward<C>(children)...)->data("slot", "sheet-footer");
}

}  // namespace iw::ui::components
