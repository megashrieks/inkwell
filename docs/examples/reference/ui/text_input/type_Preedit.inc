#include "ui/text_input.h"

using namespace iw;
using namespace iw::ui;

// The preedit is lent for the call: keep a copy to draw it after the callback returns.
void example(Composition* shown, const Preedit& p) {
  composition_update(shown, p);
  shown->active = p.text.len() != 0;
}
