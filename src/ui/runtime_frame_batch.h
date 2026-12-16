#pragma once
#include "ui/runtime.h"

namespace iw::ui::runtime_detail {

// Host callbacks can synchronously close the runtime. Nested input, resize and frame work share
// the outer call's flag so the host is called after the operation finishes.
struct FrameRequestBatch {
  Runtime* owner = nullptr;
  enum class Action : u8 { None, Wake, Frame };
  Action action = Action::None;
  bool notifying_frame_hook = false;
  explicit FrameRequestBatch(Runtime& rt) {
    if (!rt.request_batch) {
      owner = &rt;
      rt.request_batch = this;
    }
  }
  template<typename Hook, typename... A> bool notify_frame_hook(Hook hook, A... args) {
    // The target may replace the hook or destroy the runtime. Only this stack record and
    // the local copy of the callable are needed to return from the notification.
    bool was = notifying_frame_hook;
    notifying_frame_hook = true;
    hook(args...);
    notifying_frame_hook = was;
    return owner != nullptr;
  }
  ~FrameRequestBatch() {
    if (!owner) return;
    owner->request_batch = nullptr;
    if (action == Action::None) return;
    if (action == Action::Frame) owner->request_work_frame();
    else owner->arm_work_wake();
  }
};

}  // namespace iw::ui::runtime_detail
