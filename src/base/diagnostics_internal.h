#pragma once
#include "base/core.h"

#if IW_DEBUG
namespace iw::diagnostics_internal {
// Writes an already formatted, null-terminated message without a fixed-size formatting buffer.
void write_log(const char* msg);
}
#endif
