#include "test.h"
#include "platform/platform_util.h"
#include "ui/components/attachment.h"
#include "ui/testing.h"
#include <stdlib.h>

namespace iw::ui::test_attachment {
using namespace components;
using namespace testing;

TEST(ui_attachment_local_strings_and_decorative_preview) {
  {
    ArenaScope scope(scratch());
    static constexpr u8 pixel[] = {18, 152, 62, 255};
    image_register("test:attachment-pixel", platform::util::png_encode_rgba(scratch(), pixel, 1, 1, 4));
  }
  {
    Screen s({.viewport = {240, 100}, .pixels = true});
    s.hold_images = true;
    s.mount([]() {
      String name("Caller-owned image filename.png"), key("test:attachment-pixel");
      return Attachment({.name = name.str(), .preview_src = key.str()});
    });
    EXPECT(s.query_by_text("Caller-owned image filename.png"));
    EXPECT(!s.query_by_role(Role::Img));
    s.load_images();
    EXPECT(s.query_by_text("Caller-owned image filename.png"));
    EXPECT(!s.query_by_role(Role::Img));
    EXPECT_EQ(image_stats(&s.doc).uploads, 1u);
    EXPECT(image_stats(&s.doc).hits > 0);
    s.tab();
    EXPECT(!s.doc.focus);
  }
  image_unregister("test:attachment-pixel");
}

TEST(ui_attachment_name_is_not_an_image_source) {
  Screen s;
  s.mount([]() { return Attachment({.name = "Looks-like-an-image.png"}); });
  EXPECT(s.query_by_text("Looks-like-an-image.png"));
  EXPECT_EQ(image_stats(&s.doc).probes, 0u);
}

TEST(ui_attachment_failed_preview_keeps_name) {
  static constexpr u8 corrupt[] = {'n', 'o'};
  image_register("test:attachment-corrupt", {corrupt, sizeof corrupt});
  {
    Screen s;
    s.mount([]() { return Attachment({.name = "Damaged.png", .preview_src = "test:attachment-corrupt"}); });
    EXPECT_EQ(image_stats(&s.doc).errors, 1u);
    EXPECT(s.query_by_text("Damaged.png"));
    EXPECT(!s.query_by_role(Role::Img));
  }
  image_unregister("test:attachment-corrupt");
}

#if IW_DEBUG
ISOLATED_TEST(ui_attachment_empty_name_diagnostic) {
  Screen s;
  set_panic_hook([](const char* msg) { _Exit(strstr(msg, "Attachment: name is empty; provide a display name") ? 0 : 1); });
  s.mount([]() { return Attachment({}); });
  EXPECT(false);
}
#endif

}  // namespace iw::ui::test_attachment
