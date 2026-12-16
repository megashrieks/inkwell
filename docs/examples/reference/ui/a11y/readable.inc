#include "ui/a11y.h"

using namespace iw;
using namespace iw::ui;

void example(const Document* doc, const Element* node, String* name, String* hint, String* value, String* content) {
  access_name(doc, node, name);
  access_description(doc, node, hint);
  access_value(doc, node, value);
  access_content(doc, node, content);
}
