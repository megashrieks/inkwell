#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

// A key a capture handler held back (stopped and prevented), and its release, held while the key
// waited: the bubbling handlers and listeners hear both later, then each does what it would have
// done live (Tab moves the focus; Space presses a focused button, and its release clicks it).
void example(Document* doc, Element* target, platform::Key key, u8 mods) {
  Event down{.type = EventType::KeyDown, .target = target, .key = key, .mods = mods};
  dispatch_bubbling(doc, down);
  key_default(doc, down);
  Event up{.type = EventType::KeyUp, .target = target, .key = key, .mods = mods};
  dispatch_bubbling(doc, up);
  key_default(doc, up);
}