#pragma once
// Progress (the reference docs' demo): the bar starts at 13 and moves to 66 half a second after
// mount, easing there with the indicator's transition-all.
#include "section.h"
#include "ui/components/progress.h"

namespace gallery {

inline Node* ProgressDemo() {
  StateHandle<f32> progress = use_state(13.0f);
  use_timeout([progress] { progress.set(66); }, 500);
  return Progress({.value = progress.get(), .classes = "w-[60%]"});
}

}  // namespace gallery