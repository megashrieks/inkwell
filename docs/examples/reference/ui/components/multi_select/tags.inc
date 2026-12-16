#include "ui/components/multi_select.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  static constexpr MultiSelectOption tags[] = {
      {"ui", "UI"}, {"layout", "Layout"}, {"paint", "Paint"}};
  static constexpr Str initial[] = {"ui"};
  return MultiSelect({.options = {tags, IW_COUNT(tags)},
                          .default_value = {initial, IW_COUNT(initial)},
                          .creatable = true,
                          .placeholder = "Add tags...",
                          .label = "Tags"});
}
