#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

Node* example() {
  return el(Tag::Button,
               "inline-flex items-center rounded-md bg-primary px-3 py-1.5 text-sm font-medium text-primary-foreground",
               "Save")
      ->aria("label", "Save changes");
}
