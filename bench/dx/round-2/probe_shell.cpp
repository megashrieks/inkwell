#include "ui/tree.h"
using namespace iw;
using namespace iw::ui;
// 18. app component named like an OS shell type
static Node* Shell() { return txt("", "shell"); }
int main() { Ui ui; (void)Shell; return 0; }

