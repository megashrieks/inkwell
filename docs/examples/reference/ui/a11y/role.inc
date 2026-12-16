#include "ui/a11y.h"

using namespace iw;
using namespace iw::ui;

Str example(const Element* node) { return role_name(role_of(node)); }
bool exposed_as_textbox(const Element* node) { return access_role(node) == Role::Textbox; }
