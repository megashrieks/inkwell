#include <CoreText/CoreText.h>
#import <Foundation/Foundation.h>

namespace iw::text::native_shape {
namespace {
template<class T> struct Owned {
  T p;
  ~Owned() { if (p) CFRelease(p); }
};
}

bool run(FaceHandle& h, const ShapeChar* chars, u32 n, u32, bool rtl, const ShapeParams& p,
         Arena& a, Array<Glyph>* out) {
  if (!n) return false;
  @autoreleasepool {
    const Font& f = *h.font;
    auto desc = (CTFontDescriptorRef)h.object;
    if (!desc) {
      Owned<CFDataRef> data{CFDataCreate(nullptr, f.data, f.size)};
      if (!data.p) return false;
      Owned<CFArrayRef> descs{CTFontManagerCreateFontDescriptorsFromData(data.p)};
      if (!descs.p || h.index >= CFArrayGetCount(descs.p)) return false;
      desc = (CTFontDescriptorRef)CFArrayGetValueAtIndex(descs.p, h.index);
      h.object = const_cast<void*>(CFRetain(desc));
      h.release = [](void* obj) { CFRelease(obj); };
    }
    auto feature = [](NSString* name, bool enabled) {
      return @{(__bridge NSString*)kCTFontOpenTypeFeatureTag:name,
               (__bridge NSString*)kCTFontOpenTypeFeatureValue:@(enabled ? 1 : 0)};
    };
    NSDictionary* attrs = @{(__bridge NSString*)kCTFontFeatureSettingsAttribute:
        @[feature(@"kern", p.features & FeatureKern),
          feature(@"liga", (p.features & FeatureLiga) && !p.letter_spacing),
          feature(@"tnum", p.features & FeatureTnum)]};
    Owned<CTFontDescriptorRef> styled{CTFontDescriptorCreateCopyWithAttributes(desc, (__bridge CFDictionaryRef)attrs)};
    if (!styled.p) return false;
    Owned<CTFontRef> font{CTFontCreateWithFontDescriptor(styled.p, p.size, nullptr)};
    if (!font.p) return false;
    Utf16Run<UniChar> text(a, chars, n);
    NSString* str = [[NSString alloc] initWithCharacters:text.units length:text.len];
    // A right to left run gets a right to left paragraph, so the line is one right to left run.
    CTWritingDirection direction = rtl ? kCTWritingDirectionRightToLeft : kCTWritingDirectionLeftToRight;
    CTParagraphStyleSetting setting{kCTParagraphStyleSpecifierBaseWritingDirection, sizeof direction, &direction};
    Owned<CTParagraphStyleRef> para{CTParagraphStyleCreate(&setting, 1)};
    if (!para.p) return false;
    NSAttributedString* attributed = [[NSAttributedString alloc] initWithString:str
        attributes:@{(__bridge NSString*)kCTFontAttributeName:(__bridge id)font.p,
                     (__bridge NSString*)kCTParagraphStyleAttributeName:(__bridge id)para.p}];
    Owned<CTLineRef> line{CTLineCreateWithAttributedString((__bridge CFAttributedStringRef)attributed)};
    if (!line.p) return false;
    CFArrayRef runs = CTLineGetGlyphRuns(line.p);
    if (!runs) return false;
    CGFloat pen = 0;
    u32 g0 = out->len;
    for (CFIndex r = 0; r < CFArrayGetCount(runs); r++) {
      auto run = (CTRunRef)CFArrayGetValueAtIndex(runs, r);
      auto actual = (CTFontRef)CFDictionaryGetValue(CTRunGetAttributes(run), kCTFontAttributeName);
      bool run_rtl = (CTRunGetStatus(run) & kCTRunStatusRightToLeft) != 0;
      if (!actual || !CFEqual(font.p, actual) || run_rtl != rtl) {
        out->len = g0;
        return false;
      }
      CFIndex count = CTRunGetGlyphCount(run);
      if (count <= 0) continue;
      auto* ids = arena_array<CGGlyph>(a, count);
      auto* indices = arena_array<CFIndex>(a, count);
      auto* positions = arena_array<CGPoint>(a, count);
      auto* advances = arena_array<CGSize>(a, count);
      CFRange all{0, 0};
      CTRunGetGlyphs(run, all, ids);
      CTRunGetStringIndices(run, all, indices);
      CTRunGetPositions(run, all, positions);
      CTRunGetAdvances(run, all, advances);
      for (CFIndex j = 0; j < count; j++) {
        if (indices[j] < 0 || indices[j] >= text.len || ids[j] >= f.num_glyphs) {
          out->len = g0;
          return false;
        }
        Glyph g{.id = ids[j], .advance = (f32)advances[j].width, .ch = text.scalar_index((u32)indices[j])};
        glyph_offset_add(g, (f32)(positions[j].x - pen), -(f32)positions[j].y);
        out->push(g);
        pen += advances[j].width;
      }
    }
    // The glyphs of a right to left line are in visual order: reversed, logical order.
    if (rtl)
      for (u32 i = g0, j = out->len; i + 1 < j; i++, j--) {
        Glyph t = (*out)[i];
        (*out)[i] = (*out)[j - 1];
        (*out)[j - 1] = t;
      }
    return out->len > g0;
  }
}
}  // namespace iw::text::native_shape
