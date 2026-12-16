#include "ui/tree.h"
using namespace iw;
using namespace iw::ui;
// 12. owning String in props
struct CardProps {
  String title;
};
static Node* Card(const CardProps& p) { return txt("", p.title.str()); }
static Node* App() { return component(Card, CardProps{String(Str("T"))}); }
int main() { return 0; }

