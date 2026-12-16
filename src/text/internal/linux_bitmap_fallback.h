#pragma once
#include "text/fonts.h"

#if IW_OS_LINUX
namespace iw::text::bitmap_discovery {

// Cold enumeration for a requested code point. The path is borrowed during the callback.
// Directory tags and cmap coverage identify candidates, not validated or drawable strikes.
using Visit = void (*)(void* context, Str path, u32 face_index);
void enumerate(FontCollection* c, u32 codepoint, Visit visit, void* context);

}  // namespace iw::text::bitmap_discovery
#endif
