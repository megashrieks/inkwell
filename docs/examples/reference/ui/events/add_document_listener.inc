#include "ui/events.h"

using namespace iw;
using namespace iw::ui;

auto example(Document* doc, Fn<void(Event&)> fn) {
  return add_document_listener(doc, EventType::PointerDown, fn);
}
