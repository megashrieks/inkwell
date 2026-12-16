#include "base/hash.h"

using namespace iw;

void example(HashMap<u32, Str>& self) { self.each([](u32 key, Str name) { log_info("%u: %.*s", key, (int)name.len(), name.ptr); }); }
