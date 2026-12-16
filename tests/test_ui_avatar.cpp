#include "test.h"
#include "ui/components/avatar.h"
#include "ui/testing.h"

namespace iw::ui::test_avatar {
using namespace components;
using namespace testing;

inline Node* Picture(const AvatarImage& image) {
  return div("flex", Avatar(AvatarProps{.image = image, .size = AvatarSize::Lg, .fallback_delay_ms = 80,
                       .fallback = AvatarFallback({}, "EF")}, AvatarBadge({})->test_id("badge")));
}

TEST(ui_avatar_loading_delay_error_and_paint) {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"
  static constexpr u8 picture[] = {
#embed "data/images/base444.jpg"
  };
#pragma clang diagnostic pop
  static constexpr u8 bad[] = {'n', 'o'};
  image_register("test:avatar-picture", {picture, sizeof picture});
  image_register("test:avatar-error", {bad, sizeof bad});
  {
    Screen s({.viewport = {80, 80}, .pixels = true});
    s.hold_images = true;
    s.mount(Picture, {"test:avatar-picture", "Erin"});
    EXPECT(!s.query_by_text("EF"));
    s.advance(79);
    EXPECT(!s.query_by_text("EF"));
    s.advance(1);
    EXPECT(s.query_by_text("EF"));
    s.load_images();
    auto* image = s.get_by_role(Role::Img, "Erin");
    REQUIRE(image);
    EXPECT(!s.query_by_text("EF"));
    EXPECT_NEAR(image->rect.w(), 40, 0.01);
    EXPECT_NEAR(image->rect.h(), 40, 0.01);
    EXPECT(s.get_by_test_id("badge"));
    EXPECT(image_stats(&s.doc).uploads > 0 && image_stats(&s.doc).hits > 0);
    s.rt.repaint(); s.act();
    u64 before = heap_alloc_count();
    s.rt.repaint(); s.act();
    EXPECT_EQ(heap_alloc_count() - before, 0u);
    u64 frame = s.doc.frame;
    s.advance(1000);
    EXPECT_EQ(s.doc.frame, frame);
  }
  {
    Screen s({.viewport = {80, 80}, .pixels = true});
    u64 start = time_ns();
    s.mount(Picture, {"test:avatar-picture", "Erin"});
    f64 ms = ms_since(start);
    EXPECT(s.get_by_role(Role::Img, "Erin"));
    EXPECT(image_stats(&s.doc).uploads && image_stats(&s.doc).hits);
    if (test::verbose()) printf("  avatar: %.3f ms from cold mount to decoded image painted (CPU canvas)\n", ms);
  }
  {
    Screen s;
    s.mount(Picture, {"test:avatar-error", "Erin"});
    EXPECT(s.query_by_text("EF"));
    EXPECT(!s.query_by_role(Role::Img));
    EXPECT_EQ(s.rt.wake_at(), 0u);
  }
  image_unregister("test:avatar-picture");
  image_unregister("test:avatar-error");
}

TEST(ui_avatar_group_overlaps_without_changing_member_sizes) {
  Screen s;
  s.mount([]() {
    return AvatarGroup({}, Avatar(AvatarProps{.size = AvatarSize::Sm, .fallback = AvatarFallback({}, "AB")->test_id("a")}),
        Avatar(AvatarProps{.fallback = AvatarFallback({}, "CD")->test_id("b")}),
        AvatarGroupCount({}, "+4")->aria("label", "4 more people"));
  });
  Rect a = s.box(s.get_by_test_id("a")), b = s.box(s.get_by_test_id("b"));
  EXPECT_NEAR(a.w(), 24, 0.01);
  EXPECT_NEAR(b.w(), 32, 0.01);
  EXPECT_NEAR(a.x1 - b.x0, 8, 0.01);
  EXPECT(s.get_by_role(Role::Group));
}

template<typename A> concept CanDeferAvatar = requires(A a, AvatarProps p) { component(a,p); };
static_assert(!CanDeferAvatar<decltype(Avatar)>, "Call Avatar(props), not component(Avatar, props): strings are copied immediately");

TEST(ui_avatar_local_strings_and_one_visible_decode) {
  static constexpr u8 bytes[] = {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"
#embed "data/images/opt420.jpg"
#pragma clang diagnostic pop
  };
  image_register("avatar:local-source", {bytes,sizeof bytes});
  {
    Screen s({.viewport = {80,80}, .pixels = true});
    s.mount([]() {
      String path("avatar:local-source"), name("Locally constructed alternative text");
      return Avatar({.image={path.str(),name.str()}, .fallback=AvatarFallback({}, "LC")});
    });
    EXPECT(s.get_by_role(Role::Img,"Locally constructed alternative text"));
    EXPECT_EQ(image_stats(&s.doc).decodes, 1u);
    EXPECT_EQ(image_stats(&s.doc).uploads, 1u);
  }
  image_unregister("avatar:local-source");
}
TEST(ui_avatar_portrait_tile_clip_and_initials_in_both_themes) {
  static constexpr u8 photo[] = {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
#pragma clang diagnostic ignored "-Wc++11-narrowing"
#embed "data/images/opt420.jpg"
#pragma clang diagnostic pop
  };
  image_register("avatar:portrait-tile", {photo, sizeof photo});
  for (int dark = 0; dark < 2; dark++) {
    Screen s({.viewport = {136, 56}, .pixels = true});
    s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
    s.mount(+[]() {
      return div("flex size-full items-center gap-2 bg-background p-2",
          Avatar({.image = {"avatar:portrait-tile", "Coast"}, .size = AvatarSize::Lg}),
          Avatar({.fallback = AvatarFallback({}, "KR")->test_id("initials")}),
          Avatar({.size = AvatarSize::Sm, .fallback = AvatarFallback({}, "JG")->test_id("small")}));
    });
    auto* image = s.get_by_role(Role::Img, "Coast");
    auto* initials = s.get_by_test_id("initials");
    auto* small = s.get_by_test_id("small");
    REQUIRE(image && initials && small);
    EXPECT(s.get_by_text("KR") && s.get_by_text("JG"));
    Color page = s.pixel(0, 0);
    Element* faces[] = {image, initials, small};
    for (auto* item : faces) {
      Rect r = s.box(item);
      i32 x = (i32)r.x0, y = (i32)r.y0;
      EXPECT_EQ(r.w(), item == image ? 40 : item == initials ? 32 : 24);
      EXPECT_EQ(r.w(), r.h());
      EXPECT_EQ(s.pixel(x, y), page);
      EXPECT(s.pixel(x + (i32)r.w() / 2, y + 3) != page);
      if (item != image) {
        EXPECT_EQ(s.pixel(x + (i32)r.w() / 2, y + 3), dark ? rgb(0x27272a) : rgb(0xf4f4f5));
        EXPECT_EQ(item->style->text.color, dark ? rgb(0xa1a1aa) : rgb(0x71717a));
      }
    }
  }
  image_unregister("avatar:portrait-tile");
}
}  // namespace iw::ui::test_avatar
