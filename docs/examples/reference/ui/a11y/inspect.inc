#include "ui/a11y.h"

using namespace iw;
using namespace iw::ui;

String example(const Document* doc, Element* root) { return access_dump(doc, root); }
