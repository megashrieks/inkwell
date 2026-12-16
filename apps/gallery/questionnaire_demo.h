#pragma once
#include "section.h"

namespace gallery {

inline Node* QuestionnaireDemo() {
  auto grid = use_state(false);
  auto labels = use_state(false);
  auto result = use_state(-1);
  return div("flex flex-col gap-4",
      Questionnaire({.on_submit = [grid, labels, result] { result.set(int(grid.get()) + 2 * int(labels.get())); }},
          Field({.orientation = FieldOrientation::Horizontal},
                Checkbox({.checked = grid.get(), .id = "preview-grid", .on_checked_change = [grid](bool on) { grid.set(on); }}),
                FieldLabel({.for_id = "preview-grid"}, "Show the grid?")),
          Field({.orientation = FieldOrientation::Horizontal},
                Checkbox({.checked = labels.get(), .id = "preview-labels", .on_checked_change = [labels](bool on) { labels.set(on); }}),
                FieldLabel({.for_id = "preview-labels"}, "Show labels?"))),
      txt("text-sm text-muted-foreground", result.get() < 0 ? Str("Not submitted") :
              fmt("Submitted: grid %s, labels %s", result.get() & 1 ? "on" : "off", result.get() & 2 ? "on" : "off")));
}

}  // namespace gallery
