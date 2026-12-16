#pragma once
#include "test_text_data.h"
#include "text/fonts.h"
#include "ui/components/menu.h"
#include "ui/testing.h"

namespace iw::test_menu_ellipsis {

struct Fonts {
  u8 fallback[sizeof(test_text::kCffFont)];
  text::FontCollection* collection = text::fonts_create();
  ~Fonts() { text::fonts_destroy(collection); }

  bool init() {
    memcpy(fallback, test_text::kCffFont, sizeof fallback);
    text::Font probe;
    if (!text::font_init(&probe, fallback, sizeof fallback)) return false;
    // Format 4: map only U+2026 to glyph 2, the private fixture's circle.
    constexpr u8 cmap[] = {0, 4, 0, 32, 0, 0, 0, 4, 0, 4, 0, 1, 0, 0, 0x20, 0x26, 0xff, 0xff, 0, 0,
                           0x20, 0x26, 0xff, 0xff, 0xdf, 0xdc, 0, 1, 0, 0, 0, 0};
    bool fits = sizeof cmap <= probe.cmap_sub_len;
    if (fits) memcpy(fallback + probe.cmap_sub, cmap, sizeof cmap);
    text::font_unload(&probe);
    return fits && text::fonts_add(collection, text::Generic::Sans, false, {}, test_text::kCffFont, sizeof fallback) &&
           text::fonts_add(collection, text::Generic::Sans, true, {}, fallback, sizeof fallback);
  }
};

inline ui::Node* page() {
  using namespace iw::ui;
  using namespace components;
  auto row = [&](Str label) { return DropdownMenuItem({}, label); };
  Node* clip = txt("block w-10 truncate", "ASOSASOSASOS")->test_id("clip");
  return DropdownMenu({},
                      DropdownMenuTrigger({}, el(Tag::Button, "h-10 w-24", "A")->test_id("trigger")),
                      DropdownMenuContent({}, DropdownMenuItem({}, clip),
                                          row("A"), row("O"), row("S"), row("OS"), row("AS")));
}

}  // namespace iw::test_menu_ellipsis
