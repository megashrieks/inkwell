#pragma once
#include "base/core.h"

namespace iw::test_markdown {

inline thread_local u64 bulk_bytes;
const void* counted_memchr(const void* src, int byte, usize n);
void* counted_memcpy(void* dst, const void* src, usize n);
int counted_memcmp(const void* a, const void* b, usize n);
u32 counted_utf8_encode(u32 cp, char* out);

}  // namespace iw::test_markdown
