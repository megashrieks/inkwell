#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

void example(Window* parent, Fn<void(const FileDialogResult&)> finish) {
  file_dialog({.kind = FileDialogKind::Open, .parent = parent}, finish);
}
