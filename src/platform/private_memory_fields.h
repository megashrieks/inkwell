#pragma once
#include "platform/platform.h"

namespace iw::platform::detail {

// Names of the measurements actually returned in MemoryUsage. A null name means
// the source field was unavailable, not that it measured zero bytes.
struct PrivateMemoryFields {
  const char* resident = nullptr;  // private_working_set
  const char* other = nullptr;     // private_bytes

  static PrivateMemoryFields windows(bool ex2) { return {ex2 ? "private resident" : nullptr, "commit"}; }
  static PrivateMemoryFields footprint() { return {"physical footprint", nullptr}; }
  static PrivateMemoryFields proc(bool rss, bool swap) {
    return {rss ? "RssAnon" : nullptr, swap ? (rss ? "RssAnon + VmSwap" : "VmSwap") : nullptr};
  }
};

MemoryUsage read_memory_usage(PrivateMemoryFields* fields);

}  // namespace iw::platform::detail
