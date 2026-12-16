#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

// In on_event, consume borrowed text and drop data before the callback returns.
usize preedit_bytes(const Event& event) {
  return event.kind == EventKind::CompositionUpdate ? event.text.len() : 0;
}

// CompositionEnd carries what the composition committed (empty: cancelled); the same code points
// follow as Text events.
bool composition_committed(const Event& event) {
  return event.kind == EventKind::CompositionEnd && event.text.len();
}
