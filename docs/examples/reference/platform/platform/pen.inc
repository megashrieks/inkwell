#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

bool example(const Event& e) {
  return e.pointer.type == PointerType::Pen && (e.pointer.pen & PenEraser) != 0;
}
