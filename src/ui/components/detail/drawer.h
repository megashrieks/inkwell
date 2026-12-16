#pragma once
#include "ui/components/dialog.h"
#include "ui/gesture.h"

namespace iw::ui::components::detail {

// Dialog({}, DialogTrigger({}, "Open"),
//        component(DrawerContent, DialogContentProps{}, DialogTitle({}, "Details")));
inline Node* DrawerContent(const DialogContentProps& p) {
  const DialogContext c = use_context(kDialogContext);
  auto motion = use_ref();
  struct Behavior {
    decltype(motion) panel;
    overlay::ControllableSetter<bool> set;
    Ref<iw::ui::detail::DragState> drag;
    Fn<void(Event&)> on_escape;
    bool open = false;
    u32 dismiss_seq = 0;
  };
  auto behavior = use_ref(Behavior{});
  Ref<Element*> grip = use_ref<Element*>(nullptr);
  Drag drag =
      use_drag({.axis = DragAxis::Y,
                    .disabled = !c.open,
                    .accept = [grip](const Event& e) { return grip.get() && overlay_within(grip.get(), e.target); },
                    .on_move = [motion](const DragInfo& d) { motion->set_translate(0, d.offset.y > 0 ? d.offset.y : 0.f); },
                    .on_end =
                        [behavior](const DragInfo& d) {
                          bool dismiss = !d.cancelled && d.offset.y > 0 && d.offset.y >= d.box.h() * 0.5f;
                          if (dismiss) {
                            // Keep live_translate for the exit animation; a controlled refusal resets it in the
                            // layout effect once the render commits with open still true.
                            if (auto* b = behavior.ptr()) {
                              ++b->dismiss_seq;
                              auto set = b->set;
                              set(false);
                            }
                            return;
                          }
                          if (auto* b = behavior.ptr(); b && b->open) b->panel->set_translate(0, 0);
                        }});
  {
    Behavior& b = behavior.get();
    b.panel = motion;
    b.set = c.set;
    b.drag = drag.state;
    b.on_escape = p.on_escape_key_down;
    b.open = c.open;
  }
  use_layout_effect(
      [behavior] {
        if (auto* b = behavior.ptr(); b && b->open) {
          const auto* s = b->drag.ptr();
          if (!s || (s->phase != iw::ui::detail::DragPhase::Starting && s->phase != iw::ui::detail::DragPhase::Dragging))
            b->panel->set_translate(0, 0);
        }
      },
      c.open, drag.dragging, behavior.get().dismiss_seq);
  DialogContentArgs a;
  constexpr Str base =
      "pointer-events-auto relative flex max-h-[90vh] flex-col overflow-hidden rounded-none border-t border-border "
      "bg-background p-4 shadow-lg data-[state=closed]:pointer-events-none";
  a.classes = merge(base, p.classes);
  a.portal_slot = "drawer-portal";
  a.overlay_slot = "drawer-overlay";
  a.content_slot = "drawer-content";
  if (p.show_close_button) a.close_classes = kSheetClose;
  a.close_slot = "drawer-close";
  a.close_icon = "size-4";
  a.on = {p.on_open_auto_focus, p.on_close_auto_focus,
          [behavior](Event& e) {
            auto* b = behavior.ptr();
            if (!b) return;
            // The gesture can install its Escape listener before another render.
            if (const auto* s = b->drag.ptr(); s && s->listener) {
              e.prevent_default();
              return;
            }
            if (auto handler = b->on_escape) handler(e);
          },
          p.on_pointer_down_outside, p.on_interact_outside};
  return dialog_content(kDialogContext, a, [&](Node* x) {
    Node* handle =
        div("flex h-8 shrink-0 touch-none items-center justify-center", div("h-1 w-12 rounded-full bg-muted-foreground"))
            ->ref(grip)
            ->data("slot", "drawer-grip")
            ->aria("hidden", "true");
    Node* body = div("flex min-h-0 flex-1 flex-col overflow-y-auto", children())->tab_index(-1);
    Node* content = drag.bind(div(a.classes, handle, body, x));
    return DialogPanel{content, div("fixed inset-x-0 bottom-0 z-50 pointer-events-none", content)->ref(motion)};
  });
}

}  // namespace iw::ui::components::detail
