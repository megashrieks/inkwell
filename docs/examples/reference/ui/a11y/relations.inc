#include "ui/a11y.h"

using namespace iw;
using namespace iw::ui;

void example(const Document* doc, Element* root, Array<Element*>* labels) {
  if (Element* field = access_by_id(doc, root, "title")) access_id_list(doc, field, "aria-labelledby", labels);
}
bool presents_label(Role role) { return role_named_from_content(role) && role_children_presentational(role); }
