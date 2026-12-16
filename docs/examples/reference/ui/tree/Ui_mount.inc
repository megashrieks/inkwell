#include "ui/tree.h"

using namespace iw;
using namespace iw::ui;

void example(Ui& ui, Document* doc) { ui.mount(doc, +[](const int& page) { return txt("", fmt("%d", page)); }, 3); }
