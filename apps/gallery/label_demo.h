#pragma once
// Label (inkwell ui label-demo): a checkbox named by its label; clicking the label toggles it.
#include "example.h"

namespace gallery {

inline Node* LabelDemo() {
  StateHandle<bool> terms = use_state(false);
  return div("", div("flex items-center space-x-2",
                           Checkbox({.checked = terms.get(), .id = "label-demo-terms",
                                         .on_checked_change = [terms](bool on) { terms.set(on); }}),
                           Label({.for_id = "label-demo-terms"}, "Accept terms and conditions")));
}

inline Node* LabelExamples() { return div(kExampleList, example("Demo", component(LabelDemo))); }

}  // namespace gallery
