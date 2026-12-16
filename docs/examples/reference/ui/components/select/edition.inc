#include "ui/components/select.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  constexpr NativeSelectOption editions[] = {{"paper", "Paperback"}, {"cloth", "Hardcover"}};
  auto edition = use_state_with([] { return String(); });
  // v is valid only during the call: copy it into a String to keep it.
  return Select({.options = {editions, 2}, .value = edition.get().str(),
                     .required = true, .invalid = edition.get().str().empty(), .name = "edition",
                     .label = "Book edition", .placeholder = "Choose an edition",
                     .on_value_change = [edition](Str v) { edition.set(String(v)); },
                     .content = {.position = SelectPosition::Anchored}});
}