// libFuzzer target: what other apps put on the clipboard or drop on a window is untrusted input.
// The first byte picks the parser, the rest is the data: CF_HTML, HTML bytes (UTF-8 or UTF-16),
// CF_HDROP file lists, DIB and BMP images (converted to PNG), text/uri-list, percent escapes and
// file:// URIs, UTF-8 and UTF-16 text, file dialog output and user-dirs.dirs entries.
#include "base/base.h"
#include "platform/platform_util.h"

using namespace iw;
namespace util = iw::platform::util;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  u8 sel = data[0];
  Slice<const u8> bytes(data + 1, size - 1);
  Str text((const char*)data + 1, size - 1);
  Arena& a = scratch();
  ArenaScope scope(a);
  switch (sel % 10) {
    case 0: {
      util::CfHtml h;
      (void)util::cf_html_decode(text, &h);
      break;
    }
    case 1: (void)util::strip_meta_charset(util::html_to_utf8(a, bytes)); break;
    case 2: (void)util::hdrop_paths(a, bytes); break;
    case 3: (void)util::dib_to_png(a, bytes); break;
    case 4: (void)util::bmp_to_png(a, bytes); break;
    case 5: (void)util::uri_list_paths(a, text); break;
    case 6:
      (void)util::file_uri_path(a, text);
      (void)util::has_url_scheme(util::percent_decode(a, text));
      break;
    case 7:
      (void)util::lf_to_crlf(a, util::normalize_newlines(a, util::sanitize_utf8(a, text)));
      (void)util::utf16_offset_of_utf8(text, text.len() / 2);
      break;
    case 8: {
      // UTF-16 from another app: copied so the code units are aligned.
      usize n = bytes.len / 2;
      u16* s = arena_array<u16>(a, n + 1);
      memcpy(s, bytes.data, n * 2);
      (void)util::utf16_to_utf8(a, s, n);
      (void)util::utf8_offset_of_utf16(s, n, n / 2);
      break;
    }
    case 9:
      (void)util::dialog_output_paths(a, text);
      (void)util::xdg_user_dir(a, text, "XDG_DOCUMENTS_DIR", "/home/user");
      break;
  }
  return 0;
}

#include "platform/platform_util.cpp"
#include "base/base.cpp"
