// Include after the portable sources in unity builds: SDK headers export conflicting macros.
#include "text/native_shape_internal.h"
#if IW_OS_WINDOWS
#include "text/native_shape_win.inc"
#elif IW_OS_MACOS
#include "text/native_shape_mac.inc"
#else
#include "text/native_shape_linux.inc"
#endif
