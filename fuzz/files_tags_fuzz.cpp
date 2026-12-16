// A damaged app tag index must not expose a path outside the mapping.
#include "../apps/files/tags.h"
#include "base/base.cpp"

extern "C" int LLVMFuzzerTestOneInput(const unsigned char* data, size_t size) {
  files::TagSnapshot s{{data, size}};
  for (iw::u32 i = 0; i < s.count(); i++) {
    files::TagRow r = s.row(i);
    if (!r.mask) continue;
    IW_CHECK(r.mask <= files::kAllTags && r.path.len() && (const iw::u8*)r.path.ptr >= data &&
             (const iw::u8*)r.path.ptr + r.path.len() <= data + size);
  }
  IW_CHECK(!s.row(s.count()).mask);
  return 0;
}
