#include "platform/platform.h"

using namespace iw;
using namespace iw::platform;

auto example(Arena& a) {
  return known_folder(a, Folder::Home);
}
