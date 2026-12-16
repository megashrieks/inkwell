#include "platform/platform.h"

using namespace iw::platform;

bool ends_pointer_gesture(EventKind kind) {
  return kind == EventKind::MouseUp || kind == EventKind::MouseCancel;
}
