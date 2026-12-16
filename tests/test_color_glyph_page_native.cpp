// Included after the native backend in the test unity build. No display, context
// or hardware: exercise the native allocation, slot and subrect upload code.
#include "test.h"
#include "text/internal/color_glyph_page.h"

#if !IW_OS_MACOS
namespace iw::test_color_glyph_page {

ISOLATED_TEST(color_glyph_page_gl_rejects_partial_storage_and_retries) {
  using namespace gl;
  gpu::GLBackend backend;
  backend.util_fbo = 7;
  enum Refusal { Storage, Incomplete, ZeroFill, NoName, Accept };
  static struct {
    Refusal refuse = Storage;
    GLuint next = 0, bound = 0, attachment = 0, fbo = 0;
    u32 deleted = 0, clears = 0, uploads = 0;
    GLenum error = GL_NO_ERROR;
    const bool* checking = nullptr;
    i32 stride = 0;
    RectI glyph;
    Color received;
  } driver;
  driver.checking = &backend.checking_texture;

  // This child owns the GL dispatch table; no function reaches a real driver.
  GenTextures = [](GLsizei, GLuint* id) { *id = driver.refuse == NoName ? 0 : ++driver.next; };
  BindTexture = [](GLenum, GLuint id) { driver.bound = id; };
  DeleteTextures = [](GLsizei n, const GLuint* ids) {
    EXPECT(n == 1 && *ids && !driver.attachment);
    ++driver.deleted;
  };
  TexParameteri = [](GLenum, GLenum, GLint) {};
  TexImage2D = [](GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*) {
    if (driver.refuse == Storage) {
      driver.error = 0x0505;  // GL_OUT_OF_MEMORY
      gpu::on_gl_debug(0, GL_DEBUG_TYPE_ERROR, 0, GL_DEBUG_SEVERITY_HIGH, 0, "injected texture refusal", driver.checking);
    }
  };
  GetError = []() { GLenum e = driver.error; driver.error = GL_NO_ERROR; return e; };
  BindFramebuffer = [](GLenum, GLuint id) { driver.fbo = id; };
  FramebufferTexture2D = [](GLenum, GLenum, GLenum, GLuint id, GLint) { driver.attachment = id; };
  CheckFramebufferStatus = [](GLenum) -> GLenum {
    EXPECT(driver.fbo == 7 && driver.attachment == driver.bound);
    return driver.refuse == Incomplete ? 0x8cd6 : GL_FRAMEBUFFER_COMPLETE;
  };
  Disable = [](GLenum) {};
  ClearColor = [](GLfloat, GLfloat, GLfloat, GLfloat) {};
  Clear = [](GLbitfield) {
    if (driver.refuse == ZeroFill) driver.error = 0x0505;
    else ++driver.clears;
  };
  PixelStorei = [](GLenum, GLint stride) { driver.stride = stride; };
  TexSubImage2D = [](GLenum, GLint, GLint x, GLint y, GLsizei w, GLsizei h, GLenum, GLenum, const void* src) {
    ++driver.uploads;
    const RectI g = driver.glyph;
    if (g.x0 >= x && g.x0 < x + w && g.y0 >= y && g.y0 < y + h) {
      const u8* p = (const u8*)src + ((g.y0 - y) * driver.stride + g.x0 - x) * 4;
      driver.received = {p[0], p[1], p[2], p[3]};
    }
  };
  {
    text::ColorGlyphPage page(backend);
    const u8 pixel[] = {17, 61, 43, 127};
    driver.glyph = page.insert(1, {1, 1}, {pixel, sizeof pixel});
    REQUIRE(!driver.glyph.empty());
    const Refusal failures[] = {Storage, Incomplete, ZeroFill, NoName};
    for (Refusal f : failures) {
      driver.refuse = f;
      REQUIRE_EQ(page.upload(), 0u);
      EXPECT_EQ(backend.textures.len, 0u);
      EXPECT_EQ(driver.deleted, driver.next);
      EXPECT_EQ(driver.attachment, 0u);
      EXPECT_EQ(driver.fbo, 0u);
      EXPECT_EQ(driver.clears, 0u);
      EXPECT_EQ(driver.uploads, 0u);
      EXPECT(!backend.checking_texture);
    }
    driver.refuse = Accept;
    driver.error = 0x0502;  // unrelated, pre-existing GL_INVALID_OPERATION
    REQUIRE_EQ(page.upload(), 1u);
    EXPECT_EQ(page.upload(), 1u);
    EXPECT_EQ(driver.clears, 1u);
    EXPECT_EQ(driver.uploads, 1u);
    EXPECT_EQ(driver.received, rgba(0x113d2b7f));
  }
  EXPECT_EQ(driver.deleted, driver.next);
}

}  // namespace iw::test_color_glyph_page
#else
// The same object stands in for device and texture. The real Metal backend
// still builds its descriptor, owns the slot and calls replaceRegion.
@interface IWColorPageTestDevice : NSObject {
 @public
  bool refuse;
  unsigned writes;
  iw::RectI glyph;
  iw::Color received;
}
@end
@implementation IWColorPageTestDevice
- (BOOL)hasUnifiedMemory { return YES; }
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor*)descriptor {
  EXPECT_EQ(descriptor.width, (NSUInteger)iw::text::ColorGlyphPage::side);
  return refuse ? nil : (id<MTLTexture>)self;
}
- (void)replaceRegion:(MTLRegion)region mipmapLevel:(NSUInteger)level
            withBytes:(const void*)bytes bytesPerRow:(NSUInteger)stride {
  ++writes;
  EXPECT_EQ(level, 0u);
  const NSUInteger x = (NSUInteger)glyph.x0, y = (NSUInteger)glyph.y0;
  if (x >= region.origin.x && x < region.origin.x + region.size.width &&
      y >= region.origin.y && y < region.origin.y + region.size.height) {
    const iw::u8* p = (const iw::u8*)bytes + (y - region.origin.y) * stride + (x - region.origin.x) * 4;
    received = {p[0], p[1], p[2], p[3]};
  }
}
@end

namespace iw::test_color_glyph_page {
TEST(color_glyph_page_metal_rejects_nil_and_retries) {
  IWColorPageTestDevice* device = [IWColorPageTestDevice new];
  gpu::MetalBackend backend;
  backend.mtl = (id<MTLDevice>)device;
  {
    text::ColorGlyphPage page(backend);
    const u8 pixel[] = {17, 61, 43, 127};
    device->glyph = page.insert(1, {1, 1}, {pixel, sizeof pixel});
    REQUIRE(!device->glyph.empty());
    device->refuse = true;
    REQUIRE_EQ(page.upload(), 0u);
    EXPECT_EQ(backend.textures.len, 0u);
    EXPECT_EQ(device->writes, 0u);
    device->refuse = false;
    REQUIRE_EQ(page.upload(), 1u);
    EXPECT_EQ(page.upload(), 1u);
    EXPECT_EQ(device->writes, 2u);  // zero initialization, then dirty glyph texels
    EXPECT_EQ(device->received, rgba(0x113d2b7f));
  }
  EXPECT(!backend.textures[0].tex);
}
}  // namespace iw::test_color_glyph_page
#endif
