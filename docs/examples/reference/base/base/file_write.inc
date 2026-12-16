#include "base/base.h"

using namespace iw;

bool example(Str path) { constexpr char text[] = "Notes"; return file_write(path, text, sizeof(text) - 1); }
