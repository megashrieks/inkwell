#pragma once
#include "platform/platform_util.h"

namespace iw::platform {

// XSETTINGS stores its own byte order, lengths and four-byte padding, independent of Xlib.
// Return -1 for no preference or an incomplete snapshot; never publish a partially read list.
static i32 xsettings_dark(const u8* p, usize n) {
  if (n < 12 || p[0] > 1) return -1;
  bool big = p[0] == 1;
  auto word = [big](const u8* b, unsigned bytes) {
    u32 value = 0;
    for (unsigned i = 0; i < bytes; ++i) value = (value << 8) | b[big ? i : bytes - 1 - i];
    return value;
  };
  u32 count = word(p + 8, 4);
  p += 12;
  n -= 12;
  auto take = [&](u32 size) -> const u8* {
    usize pad = (0u - size) & 3u;
    if (size > n || pad > n - size) return nullptr;
    const u8* start = p;
    p += size;
    p += pad;
    n -= size;
    n -= pad;
    return start;
  };
  i32 theme = -1, prefer = -1;
  while (count--) {
    const u8* head = take(4);
    if (!head) return -1;
    u32 len = word(head + 2, 2);
    const u8* key = take(len);
    if (!key || !take(4)) return -1;  // last-change serial
    Str name((const char*)key, len);
    const u8* value = take(head[0] == 2 ? 8 : 4);
    if (!value) return -1;
    switch (head[0]) {
      case 0:
        if (name == "Gtk/ApplicationPreferDarkTheme") {
          u32 flag = word(value, 4);
          if (flag <= 1) prefer = (i32)flag;
        }
        break;
      case 1: {
        u32 size = word(value, 4);
        const u8* bytes = take(size);
        if (!bytes) return -1;
        if (name == "Net/ThemeName" && size) {
          // A dark variant, not a light theme whose base name happens to contain "dark".
          bool variant = size == 4 || (size > 4 && (bytes[size - 5] == '-' || bytes[size - 5] == ':'));
          theme = variant && util::gtk_theme_dark({(const char*)bytes + size - 4, 4}) == 1;
        }
        break;
      }
      case 2: break;  // four 16-bit color channels
      default: return -1;
    }
  }
  return prefer == 1 || theme == 1 ? 1 : prefer == 0 || theme == 0 ? 0 : -1;
}

}  // namespace iw::platform
