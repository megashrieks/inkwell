#pragma once
#include "platform/platform.h"

namespace iw::platform::cocoa_detail {

struct FullscreenRequest {
  bool pending = false;
  bool target = false;
  bool announced = false;  // only AppKit's will notification suppresses caption drags
  enum { Idle, Entering, Exiting } flight = Idle;
  u64 ack_deadline = 0;

  bool transitioning() const { return flight != Idle; }
  bool allows_caption(bool full) const { return !announced && !full; }
  void started(bool entering) {
    flight = entering ? Entering : Exiting;
    announced = true;
    ack_deadline = 0;
  }
  bool request(bool full) {
    bool schedule = !pending && !transitioning();
    target = full;
    pending = true;
    return schedule;
  }
  bool take_toggle(bool full, bool enabled, u64 now) {
    if (transitioning() || !pending) return false;
    pending = false;
    if (target == full || !enabled) return false;
    flight = target ? Entering : Exiting;  // don't send another toggle before a delayed will
    ack_deadline = now + 2'000'000'000ull;
    return true;
  }
  bool finished(bool entering) {
    if (flight != (entering ? Entering : Exiting)) return false;
    flight = Idle;
    announced = false;
    ack_deadline = 0;
    return pending;  // retry only a newer request, never loop on a failed toggle
  }
  void observe(bool full) {
    // The style bit was opposite the sent direction. A change rules out a silent no-op,
    // even if the bit changes back before the deadline or the caller changes its target.
    if (ack_deadline && full == (flight == Entering)) ack_deadline = 0;
  }
  template<class ReadFull>
  bool expire_if_ignored(u64 now, ReadFull read_full) {
    if (!ack_deadline || now < ack_deadline) return false;
    observe(read_full());
    if (!ack_deadline) return false;
    finished(flight == Entering);
    return true;
  }
};

struct CaptionPress {
  enum : u8 { Client, Caption, Second } phase = Client;
  bool first_caption = false;

  static bool hit(Slice<const HitRegion> regions, V2 p, u8 mods) {
    return !(mods & ModCtrl) && hit_area_at(regions, p) == HitArea::Caption;
  }
  template<class ClientDown, class Drag>
  void down(bool caption, i64 clicks, ClientDown client, Drag drag) {
    bool second = first_caption && clicks == 2;
    // AppKit can consume the first up after performWindowDragWithEvent:.
    first_caption = caption && clicks == 1;
    phase = caption ? (second ? Second : Caption) : Client;
    if (!caption) client();
    else if (!second) drag();
  }
  void cancel() {
    first_caption = false;
    if (phase == Second) phase = Caption;
  }
  template<class ClientUp, class Double>
  void up(bool caption, i64 clicks, ClientUp client, Double action) {
    auto old = phase;
    phase = Client;
    first_caption = old == Caption && first_caption && caption && clicks == 1;
    if (old == Client) client();
    else if (old == Second && caption && clicks == 2) action();
  }
};

}  // namespace iw::platform::cocoa_detail
