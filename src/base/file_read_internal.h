#pragma once
#include "base/base.h"

namespace iw::file_read_detail {
// A versioned file thumbnail: use listing path semantics and reject a nonlocal or redirected
// leaf on the opened handle. Does not change the ordinary file_read policy.
bool read_listed_local(Str path, Array<u8>* out);
}
