#include "base/base.h"

using namespace iw;

auto example(Str path, Array<u8>* out) {
  return file_read(path, out);
}
