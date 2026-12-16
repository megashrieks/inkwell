#include "ui/components/accordion.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Accordion({.collapsible = true, .default_value = "notes"},
      AccordionItem({.value = "notes"},
          AccordionTrigger({}, "Notes"),
          AccordionContent({}, "Three drafts and a shopping list.")),
      AccordionItem({.value = "photos"},
          AccordionTrigger({}, "Photos"),
          AccordionContent({}, "Forty photos from the trip.")));
}
