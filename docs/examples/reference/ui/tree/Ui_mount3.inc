#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

static Node* Page() { return txt("", "Notes"); }

void example(Ui& ui, Document* doc) { ui.mount<Page>(doc); }
