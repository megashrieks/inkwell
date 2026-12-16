#include "ui/components/native_select.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  static constexpr NativeSelectOption choices[] = {
      {.value = "draft", .label = "Draft", .group = "Workflow"},
      {.value = "review", .label = "In review", .group = "Workflow"},
      {.value = "ready", .label = "Ready", .group = "Workflow"},
      {.value = "published", .label = "Published", .group = "Archive"},
      {.value = "deprecated", .label = "Deprecated", .group = "Archive", .disabled = true},
  };
  auto status = use_state(String("review"));
  return div("pt-4 pl-6",
      NativeSelect({
          .options = {choices, IW_COUNT(choices)},
          .value = status.get().str(),
          .label = "Status",
          .on_value_change = [status](Str v) { status.set(String(v)); },
      }));
}
