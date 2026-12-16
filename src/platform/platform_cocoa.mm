// Cocoa platform backend (macOS). Objective-C++, compiled with ARC.
//
// Event loop: nextEventMatchingMask waits for an event, a timed frame or a fullscreen deadline.
// post() wakes it with an application-defined event (postEvent is safe from any thread).
// Live resizing runs AppKit's own tracking loop: the view renders from
// setFrameSize, so resized content is never stale. Views are layer-backed and flipped (y down, in
// points = logical pixels). The first frame becomes the layer's contents before the window is
// ordered front, so the window never appears blank.
//
// Text input goes through NSTextInputClient (marked text is the composition), the clipboard
// through NSPasteboard, drops through NSDraggingDestination on the view, file dialogs through
// NSOpenPanel and NSSavePanel (sheets). The system theme is NSApp's effectiveAppearance (observed
// with KVO), the accent color and NSWorkspace's accessibility display options; a window's chrome
// is its NSAppearance and background color.
#include "platform/platform.h"
#include "platform/private_memory_fields.h"
#include "platform/native.h"
#include "platform/cocoa_pointer_internal.h"
#include "platform/cocoa_titlebar_internal.h"
#include "platform/platform_util.cpp"

#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <mach/mach.h>
#include <pthread.h>
#include <sys/sysctl.h>
#include <sys/time.h>

namespace iw::platform {
struct Window;
}

@interface IWView : NSView <NSTextInputClient, NSDraggingDestination>
@property(nonatomic) iw::platform::Window* owner;
@end

@interface IWWindowDelegate : NSObject <NSWindowDelegate>
@property(nonatomic) iw::platform::Window* owner;
@end

@interface IWAppDelegate : NSObject <NSApplicationDelegate>
@end

// The source of a drag the app starts (drag_start): reports how it ended.
@interface IWDragSource : NSObject <NSDraggingSource>
@end

// Hears the system theme change (NSApp's effectiveAppearance, the accent color, the accessibility
// display options).
@interface IWThemeObserver : NSObject
- (void)changed:(NSNotification*)note;
@end

namespace iw::platform {

struct CocoaLight {
  NSButton* original = nil;
  NSButton* button = nil;

  void reset() {
    [button removeFromSuperview];
    original.hidden = NO;
    original = button = nil;
  }
};

struct Window {
  NSWindow* nswindow = nil;
  IWView* view = nil;
  IWWindowDelegate* delegate = nil;
  App* app = nullptr;
  Window* next = nullptr;
  MacNative native;
  V2i size_px;
  f32 scale = 1;
  util::FrameRequests requests;
  util::FrameCounts counts;
  bool shown = false;  // events and frames flow only after window_show (the app is ready then)
  bool minimized = false;
  bool occlusion_visible = true;  // NSWindowOcclusionStateVisible (windowDidChangeOcclusionState)
  bool rendering = false;
  bool dead = false;
  u64 serial = 0;
  TitleBar bar = TitleBar::System;
  Array<HitRegion> regions;
  CGFloat caption_height = 0;
  CocoaLight lights[3];
  cocoa_detail::CaptionPress caption_press;
  cocoa_detail::FullscreenRequest full;
  NSRect before_fill = NSZeroRect, filled_frame = NSZeroRect;
  WindowFrame reported;
  Cursor cursor = Cursor::Arrow;
  NSEventModifierFlags flags = 0;  // last modifier state: flagsChanged reports changes only
  V2 mouse;
  cocoa_detail::ButtonGesture buttons;
  // The last button press or drag while a button is down (nil once all are up): drag_start from a
  // posted task has no mouse event of its own to start the session from.
  NSEvent* press = nil;
  // Input methods: the marked text is the composition.
  bool composing = false;
  bool ime_enabled = true;
  bool ime_rect_set = false;
  Rect ime_rect;  // logical px (points), view coordinates
  NSString* marked = nil;
  NSRange marked_selection = {0, 0};
  // While keyDown runs the input method: whether it took the key, and the text it inserted
  // (sent after the KeyDown when the key was not the input method's).
  bool in_key = false;
  bool key_taken = false;
  String key_text;
  // Drag and drop.
  bool drop_enabled = false;
  Array<String> drop_custom;
  DropEffect drop_effect = DropNone;
  DropEffect drag_answer = DropNone;
  NSPoint drag_at = {-1, -1};
  u8 drag_mods = 0, drag_allowed = 0;
  bool dragging = false;
  // The frame's look (window_set_chrome; none until the first call) and WindowDesc::background,
  // which an unset caption shows again.
  WindowChrome chrome;
  bool chrome_set = false;
  Color background;
};

static struct {
  Window* windows;
  u64 serial;
  bool quit;
  i32 exit_code;
  pthread_mutex_t post_lock;
  Array<Fn<void()>> posted;  // guarded by post_lock
  Array<Fn<void()>> running;
  bool wake_pending;  // guarded by post_lock: an application-defined event is queued
  IWAppDelegate* app_delegate;
  NSPasteboard* test_pasteboard;  // util::test_private_clipboard
  IWDragSource* drag_source;      // the drag the app started, until it ends
  // System theme: read at the first system_theme() call, then again on each change notification.
  SystemTheme theme;
  bool theme_read;
  SystemTheme (*read_theme)();  // tests replace it
  IWThemeObserver* theme_observer;
} g;

static u8 mods_of(NSEventModifierFlags f) {
  u8 m = 0;
  if (f & NSEventModifierFlagShift) m |= ModShift;
  if (f & NSEventModifierFlagControl) m |= ModCtrl;
  if (f & NSEventModifierFlagOption) m |= ModAlt;
  if (f & NSEventModifierFlagCommand) m |= ModSuper;
  return m;
}

// Hardware key codes (kVK_* in Carbon's Events.h): the key's position, whatever the layout.
static Key map_keycode(unsigned short code) {
  static const Key letters[] = {Key::A, Key::S, Key::D, Key::F, Key::H, Key::G, Key::Z, Key::X, Key::C, Key::V};
  if (code <= 0x09) return letters[code];
  switch (code) {
    case 0x0B: return Key::B;
    case 0x0C: return Key::Q;
    case 0x0D: return Key::W;
    case 0x0E: return Key::E;
    case 0x0F: return Key::R;
    case 0x10: return Key::Y;
    case 0x11: return Key::T;
    case 0x12: return Key::Num1;
    case 0x13: return Key::Num2;
    case 0x14: return Key::Num3;
    case 0x15: return Key::Num4;
    case 0x16: return Key::Num6;
    case 0x17: return Key::Num5;
    case 0x18: return Key::Equal;
    case 0x19: return Key::Num9;
    case 0x1A: return Key::Num7;
    case 0x1B: return Key::Minus;
    case 0x1C: return Key::Num8;
    case 0x1D: return Key::Num0;
    case 0x1E: return Key::RightBracket;
    case 0x1F: return Key::O;
    case 0x20: return Key::U;
    case 0x21: return Key::LeftBracket;
    case 0x22: return Key::I;
    case 0x23: return Key::P;
    case 0x24: return Key::Enter;
    case 0x25: return Key::L;
    case 0x26: return Key::J;
    case 0x27: return Key::Apostrophe;
    case 0x28: return Key::K;
    case 0x29: return Key::Semicolon;
    case 0x2A: return Key::Backslash;
    case 0x2B: return Key::Comma;
    case 0x2C: return Key::Slash;
    case 0x2D: return Key::N;
    case 0x2E: return Key::M;
    case 0x2F: return Key::Period;
    case 0x30: return Key::Tab;
    case 0x31: return Key::Space;
    case 0x32: return Key::Grave;
    case 0x33: return Key::Backspace;
    case 0x35: return Key::Escape;
    case 0x36:
    case 0x37: return Key::Super;
    case 0x38:
    case 0x3C: return Key::Shift;
    case 0x39: return Key::CapsLock;
    case 0x3A:
    case 0x3D: return Key::Alt;
    case 0x3B:
    case 0x3E: return Key::Control;
    case 0x41: return Key::KpDecimal;
    case 0x43: return Key::KpMultiply;
    case 0x45: return Key::KpAdd;
    case 0x4B: return Key::KpDivide;
    case 0x4C: return Key::KpEnter;
    case 0x4E: return Key::KpSubtract;
    case 0x52: return Key::Kp0;
    case 0x53: return Key::Kp1;
    case 0x54: return Key::Kp2;
    case 0x55: return Key::Kp3;
    case 0x56: return Key::Kp4;
    case 0x57: return Key::Kp5;
    case 0x58: return Key::Kp6;
    case 0x59: return Key::Kp7;
    case 0x5B: return Key::Kp8;
    case 0x5C: return Key::Kp9;
    case 0x60: return Key::F5;
    case 0x61: return Key::F6;
    case 0x62: return Key::F7;
    case 0x63: return Key::F3;
    case 0x64: return Key::F8;
    case 0x65: return Key::F9;
    case 0x67: return Key::F11;
    case 0x69: return Key::F13;
    case 0x6A: return Key::F16;
    case 0x6B: return Key::F14;
    case 0x6D: return Key::F10;
    case 0x6E: return Key::Menu;
    case 0x6F: return Key::F12;
    case 0x71: return Key::F15;
    case 0x72: return Key::Insert;  // Help
    case 0x73: return Key::Home;
    case 0x74: return Key::PageUp;
    case 0x75: return Key::Delete;
    case 0x76: return Key::F4;
    case 0x77: return Key::End;
    case 0x78: return Key::F2;
    case 0x79: return Key::PageDown;
    case 0x7A: return Key::F1;
    case 0x7B: return Key::Left;
    case 0x7C: return Key::Right;
    case 0x7D: return Key::Down;
    case 0x7E: return Key::Up;
    default: return Key::Unknown;
  }
}

static void emit(Window* w, Event e) {
  if (w->dead || !w->shown) return;
  e.time = time_ns();
  w->app->on_event(w, e);
}

static bool cocoa_fullscreen(Window* w) {
  bool full = (w->nswindow.styleMask & NSWindowStyleMaskFullScreen) != 0;
  w->full.observe(full);
  return full;
}

static Rect cocoa_buttons(Window* w, bool position) {
  if (w->bar == TitleBar::System || cocoa_fullscreen(w)) return {};
  Rect bounds;
  const NSWindowButton buttons[] = {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton};
  for (int i = 0; i < 3; ++i) {
    CocoaLight& light = w->lights[i];
    NSButton* system = [w->nswindow standardWindowButton:buttons[i]];
    if (position) {
      bool place = w->caption_height > 0 && !w->full.transitioning() && system.superview;
      if (light.button && (!place || light.original != system)) light.reset();
      if (place && !light.button && !system.hidden) {
        // AppKit's public factory supplies the native control and its action. The content
        // view owns its layout and hit area; leave AppKit's frame views and constraints alone.
        NSButton* b = [NSWindow standardWindowButton:buttons[i] forStyleMask:w->nswindow.styleMask];
        if (b) {
          b.target = w->nswindow;
          light.button = b;
          light.original = system;
          [w->view addSubview:b];
        }
      }
      if (light.button) {
        NSRect rect = [w->view convertRect:system.bounds fromView:system];
        NSRect client = w->view.bounds;
        rect.origin.y = clamp((w->caption_height - NSHeight(rect)) / 2, NSMinY(client),
                              max(NSMinY(client), NSMaxY(client) - NSHeight(rect)));
        if (!NSEqualRects(light.button.frame, rect)) light.button.frame = rect;
        if (light.button.enabled != system.enabled) light.button.enabled = system.enabled;
        if (!system.hidden) system.hidden = YES;
      }
    }
    NSButton* button = light.button ? light.button : system;
    if (!button.superview || button.hiddenOrHasHiddenAncestor) continue;
    NSRect rect = [w->view convertRect:button.bounds fromView:button];
    bounds = unite(bounds, rect_xywh((f32)NSMinX(rect), (f32)NSMinY(rect), (f32)NSWidth(rect), (f32)NSHeight(rect)));
  }
  return bounds;
}

static WindowFrame cocoa_window_frame(Window* w, bool position) {
  NSWindow* n = w->nswindow;
  return {.title_bar = w->bar, .active = (bool)n.keyWindow, .maximized = (bool)n.zoomed,
          .minimized = (bool)n.miniaturized, .fullscreen = cocoa_fullscreen(w),
          .system_buttons = cocoa_buttons(w, position)};
}

WindowFrame window_frame(Window* w) { return cocoa_window_frame(w, false); }

static void cocoa_frame_changed(Window* w, bool position = true) {
  if (!w || w->dead) return;
  WindowFrame current = cocoa_window_frame(w, position);
  if (current == w->reported) return;
  w->reported = current;
  emit(w, {.kind = EventKind::WindowState});
}

enum class CocoaCommand : u64 { State, Minimize, Maximize, Zoom, Fill, Restore, Fullscreen, Close, Custom, System };
static void cocoa_post(Window* w, CocoaCommand command);

static void cocoa_full_timeout(Window* w, u64 now) {
  auto read_full = [&] { return (w->nswindow.styleMask & NSWindowStyleMaskFullScreen) != 0; };
  if (w->dead || !w->full.expire_if_ignored(now, read_full)) return;
  cocoa_post(w, CocoaCommand::State);  // restore caption buttons even without a newer intent
  if (w->full.pending) cocoa_post(w, CocoaCommand::Fullscreen);
}

static void cocoa_full_start(Window* w, bool entering) {
  if (!w || w->dead) return;
  w->full.started(entering);
  w->caption_press.cancel();
  for (auto& light : w->lights) light.reset();  // return the traffic lights to AppKit for its animation
}

static void cocoa_full_finished(Window* w, bool entering) {
  if (!w || w->dead) return;
  if (w->full.finished(entering)) cocoa_post(w, CocoaCommand::Fullscreen);
  cocoa_frame_changed(w);
}

static void frame(Window* w, u64 due_time = 0) {
  if (w->rendering || w->dead || !w->shown || w->minimized) return;
  bool wake = w->requests.take_wake(due_time);
  w->rendering = true;
  {
    PostedHold hold;  // a loop pumped inside the frame runs no posted task
    w->counts.dispatch(w, wake, w->app, w->dead);
  }
  w->rendering = false;
}

static void update_size(Window* w, bool notify) {
  NSRect b = w->view.bounds;
  f32 scale = (f32)w->nswindow.backingScaleFactor;
  V2i s = {(i32)lround(b.size.width * scale), (i32)lround(b.size.height * scale)};
  bool scaled = scale != w->scale;
  if (scaled) {
    w->scale = scale;
    w->native.scale = scale;
    w->view.layer.contentsScale = scale;
  }
  bool resized = !(s == w->size_px);
  w->size_px = s;
  if (!notify) return;
  if (scaled) emit(w, {.kind = EventKind::Scale});
  if (resized || scaled) emit(w, {.kind = EventKind::Resize});
}

// CPU backend presents: the canvas as the layer's image. Copied, since Core Animation reads it later.
static void put_image(const MacNative* n, const u32* pixels, i32 stride, i32 w, i32 h) {
  CFDataRef data = CFDataCreate(nullptr, (const UInt8*)pixels, (CFIndex)stride * 4 * h);
  CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
  CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGImageRef image = CGImageCreate((size_t)w, (size_t)h, 8, 32, (size_t)stride * 4, srgb,
                                   (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little, provider,
                                   nullptr, false, kCGRenderingIntentDefault);
  CALayer* layer = (__bridge CALayer*)n->layer;
  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  layer.contents = (__bridge id)image;
  [CATransaction commit];
  CGImageRelease(image);
  CGColorSpaceRelease(srgb);
  CGDataProviderRelease(provider);
  CFRelease(data);
}

static void wake() {
  @autoreleasepool {
    NSEvent* e = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                    location:NSZeroPoint
                               modifierFlags:0
                                   timestamp:0
                                windowNumber:0
                                     context:nil
                                     subtype:0
                                       data1:0
                                       data2:0];
    [NSApp postEvent:e atStart:NO];
  }
}

// ---------------------------------------------------------------------------------------------
// Strings and data

static NSString* ns(Str s) {
  NSString* r = [[NSString alloc] initWithBytes:s.ptr length:s.len() encoding:NSUTF8StringEncoding];
  return r ? r : @"";
}

static Str copy_utf8(Arena& a, NSString* s) {
  const char* c = s.UTF8String;
  if (!c) return {};
  usize n = strlen(c);
  return Str(util::cstr_dup(a, Str(c, n)), n);
}

static Slice<const u8> copy_data(Arena& a, NSData* d) {
  if (!d.length) return {};
  u8* p = (u8*)arena_alloc(a, d.length + 2, 16);
  memcpy(p, d.bytes, d.length);
  p[d.length] = p[d.length + 1] = 0;
  return {p, (usize)d.length};
}

static void emit_text(Window* w, u32 cp, u8 mods) {
  char buf[4];
  u32 n = utf8_encode(cp, buf);
  emit(w, {.kind = EventKind::Text, .mods = mods, .codepoint = cp, .text = Str(buf, n)});
}

// Committed text: a Text event per code point (control characters arrive as keys only).
static void emit_committed(Window* w, Str s) {
  for (usize i = 0; i < s.len() && !w->dead;) {
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    if (cp >= 32 && cp != 127) emit_text(w, cp, mods_of(w->flags));
  }
}

// ---------------------------------------------------------------------------------------------
// Input methods

// committed: the text the Text events after it carry (empty: the composition was cancelled).
static void ime_end(Window* w, Str committed = {}) {
  w->marked = nil;
  w->marked_selection = NSMakeRange(0, 0);
  if (!w->composing) return;
  w->composing = false;
  emit(w, {.kind = EventKind::CompositionEnd, .text = util::ime_committed(scratch(), committed)});
}

// Commits text from the input method: it ends a composition first. Inside keyDown, before the
// app knows whether the key was the input method's, the text waits for the KeyDown.
static void ime_commit(Window* w, NSString* s) {
  bool was_composing = w->composing;
  ArenaScope scope(scratch());
  Str text = copy_utf8(scratch(), s);
  ime_end(w, text);
  if (w->in_key && !was_composing && !w->key_taken) {
    w->key_text.append(text);
    return;
  }
  emit_committed(w, text);
}

// The marked text as a composition update: clause styles from the underline attributes (thick:
// the target clause), else the selected range as the target.
static void ime_update(Window* w, id string, NSRange selected) {
  NSString* s = [string isKindOfClass:[NSAttributedString class]] ? [(NSAttributedString*)string string] : (NSString*)string;
  w->marked = [s copy];
  w->marked_selection = selected;
  NSUInteger n = s.length;
  if (!n) {
    ime_end(w);
    return;
  }
  ArenaScope scope(scratch());
  u16* units = arena_array<u16>(scratch(), n + 1);
  [s getCharacters:(unichar*)units range:NSMakeRange(0, n)];
  ImeStyle* styles = arena_array<ImeStyle>(scratch(), n);
  for (NSUInteger i = 0; i < n; i++) styles[i] = ImeStyle::Input;
  __block bool underlines = false;
  if ([string isKindOfClass:[NSAttributedString class]]) {
    [(NSAttributedString*)string enumerateAttribute:NSUnderlineStyleAttributeName
                                            inRange:NSMakeRange(0, n)
                                            options:0
                                         usingBlock:^(id value, NSRange range, BOOL*) {
                                           if (!value) return;
                                           underlines = true;
                                           NSInteger style = [value integerValue];
                                           ImeStyle st = (style & 0xFF) >= NSUnderlineStyleThick ? ImeStyle::Target : ImeStyle::Converted;
                                           for (NSUInteger i = range.location; i < NSMaxRange(range) && i < n; i++) styles[i] = st;
                                         }];
  }
  if (!underlines && selected.length)
    for (NSUInteger i = selected.location; i < NSMaxRange(selected) && i < n; i++) styles[i] = ImeStyle::Target;
  util::ImeText t = util::ime_text_utf16(scratch(), units, styles, n, min<NSUInteger>(NSMaxRange(selected), n));
  if (!w->composing) {
    w->composing = true;
    emit(w, {.kind = EventKind::CompositionStart});
  }
  if (!w->dead) emit(w, {.kind = EventKind::CompositionUpdate, .text = t.text, .caret = t.caret, .segments = t.segments});
}

// ---------------------------------------------------------------------------------------------
// Pasteboards: the clipboard and drags read through the same code.

// The pasteboard type of an app format: MIME types map to their (dynamic) UTI, the same in every
// app; reverse-DNS names are UTIs already.
static NSString* pasteboard_type(Str type) {
  NSString* s = ns(type);
  if (find(type, '/') < 0) return s;
  UTType* t = [UTType typeWithMIMEType:s];
  return t ? t.identifier : s;
}

static NSPasteboard* clipboard() { return g.test_pasteboard ? g.test_pasteboard : [NSPasteboard generalPasteboard]; }

// Marks files on the pasteboard as cut, for inkwell apps: macOS has no convention (Finder cuts
// nothing; it pastes these as copies).
static NSPasteboardType const kCutFilesType = @"org.inkwell.cut-files";

// One pasteboard item with the text, HTML, PNG and custom formats of d (files go as URLs of their
// own); empty when d has none of them.
static NSPasteboardItem* pasteboard_item(const TransferData& d) {
  NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
  if (d.text.len()) [item setString:ns(d.text) forType:NSPasteboardTypeString];
  if (d.html.len()) {
    static const char kMeta[] = "<meta charset=\"utf-8\">";  // readers otherwise guess the charset
    NSMutableData* html = [NSMutableData dataWithBytes:kMeta length:sizeof kMeta - 1];
    [html appendBytes:d.html.ptr length:d.html.len()];
    [item setData:html forType:NSPasteboardTypeHTML];
  }
  if (d.png.len) [item setData:[NSData dataWithBytes:d.png.data length:d.png.len] forType:NSPasteboardTypePNG];
  for (const CustomData& c : d.custom)
    [item setData:[NSData dataWithBytes:c.bytes.data length:c.bytes.len] forType:pasteboard_type(c.type)];
  return item;
}

static NSArray<NSPasteboardType>* standard_types() {
  return @[ NSPasteboardTypeFileURL, NSPasteboardTypeURL, NSPasteboardTypeString, NSPasteboardTypeHTML, NSPasteboardTypePNG,
            NSPasteboardTypeTIFF, NSPasteboardTypeRTF, @"com.apple.webarchive" ];
}

static u8 pasteboard_formats(NSPasteboard* pb) {
  u8 f = 0;
  if ([pb availableTypeFromArray:@[ NSPasteboardTypeString ]]) f |= FormatText;
  if ([pb availableTypeFromArray:@[ NSPasteboardTypeHTML, @"com.apple.webarchive", NSPasteboardTypeRTF ]]) f |= FormatHtml;
  if ([pb availableTypeFromArray:@[ NSPasteboardTypePNG, NSPasteboardTypeTIFF ]]) f |= FormatPng;
  if ([pb canReadObjectForClasses:@[ [NSURL class] ] options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}]) f |= FormatFiles;
  return f;
}

// HTML when the source offers none: Safari's web archives carry it, native apps offer RTF.
static NSData* html_fallback(NSPasteboard* pb) {
  if (NSData* archive = [pb dataForType:@"com.apple.webarchive"]) {
    id plist = [NSPropertyListSerialization propertyListWithData:archive options:0 format:nil error:nil];
    if ([plist isKindOfClass:[NSDictionary class]]) {
      id main = ((NSDictionary*)plist)[@"WebMainResource"];
      id html = [main isKindOfClass:[NSDictionary class]] ? ((NSDictionary*)main)[@"WebResourceData"] : nil;
      if ([html isKindOfClass:[NSData class]]) return html;
    }
  }
  if (NSData* rtf = [pb dataForType:NSPasteboardTypeRTF]) {
    NSAttributedString* text = [[NSAttributedString alloc] initWithRTF:rtf documentAttributes:nil];
    if (text)
      return [text dataFromRange:NSMakeRange(0, text.length)
              documentAttributes:@{NSDocumentTypeDocumentAttribute : NSHTMLTextDocumentType,
                                   NSCharacterEncodingDocumentAttribute : @(NSUTF8StringEncoding)}
                           error:nil];
  }
  return nil;
}

static bool read_pasteboard(NSPasteboard* pb, Arena& a, TransferData* out, u8 formats, Slice<const Str> custom) {
  *out = {};
  bool any = false;
  if (formats & FormatText) {
    if (NSString* s = [pb stringForType:NSPasteboardTypeString])
      out->text = util::normalize_newlines(a, util::sanitize_utf8(a, copy_utf8(a, s)));
    any |= out->text.len() > 0;
  }
  if (formats & FormatHtml) {
    NSData* html = [pb dataForType:NSPasteboardTypeHTML];
    if (!html) html = html_fallback(pb);
    if (html) out->html = util::strip_meta_charset(util::html_to_utf8(a, copy_data(a, html)));
    any |= out->html.len() > 0;
  }
  if (formats & FormatPng) {
    NSData* png = [pb dataForType:NSPasteboardTypePNG];
    if (!png)
      if (NSData* tiff = [pb dataForType:NSPasteboardTypeTIFF])
        png = [[NSBitmapImageRep imageRepWithData:tiff] representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
    if (png) out->png = copy_data(a, png);
    any |= out->png.len > 0;
  }
  if (formats & FormatFiles) {
    NSArray* urls = [pb readObjectsForClasses:@[ [NSURL class] ] options:@{NSPasteboardURLReadingFileURLsOnlyKey : @YES}];
    if (urls.count) {
      Str* paths = arena_array<Str>(a, urls.count);
      usize n = 0;
      for (NSURL* url in urls)
        if (url.path) paths[n++] = copy_utf8(a, url.path);
      out->files = {paths, n};
      if (n) out->files_effect = [pb availableTypeFromArray:@[ kCutFilesType ]] ? DropMove : DropCopy;
    }
    any |= out->files.len > 0;
  }
  if (custom.len) {
    CustomData* cd = arena_array<CustomData>(a, custom.len);
    u32 n = 0;
    for (Str type : custom)
      if (NSData* d = [pb dataForType:pasteboard_type(type)]) cd[n++] = {Str(util::cstr_dup(a, type), type.len()), copy_data(a, d)};
    out->custom = {cd, n};
    any |= n > 0;
  }
  return any;
}

// ---------------------------------------------------------------------------------------------
// Drag and drop

static u8 effects_of(NSDragOperation op) {
  u8 e = 0;
  if (op & (NSDragOperationCopy | NSDragOperationGeneric)) e |= DropCopy;
  if (op & NSDragOperationMove) e |= DropMove;
  if (op & NSDragOperationLink) e |= DropLink;
  return e;
}

static NSDragOperation operation_of(DropEffect e) {
  return e == DropCopy ? NSDragOperationCopy : e == DropMove ? NSDragOperationMove : e == DropLink ? NSDragOperationLink : NSDragOperationNone;
}

// The app's answer made one the source allows (copy, else move, else link).
static DropEffect resolve_effect(u8 want, u8 allowed) {
  if (!want) return DropNone;
  u8 both = want & allowed;
  if (both & DropCopy) return DropCopy;
  if (both & DropMove) return DropMove;
  if (both & DropLink) return DropLink;
  return allowed & DropCopy ? DropCopy : allowed & DropMove ? DropMove : allowed & DropLink ? DropLink : DropNone;
}

// What the target of a drag the app started did. Finder moves files itself (to another folder or
// to the Trash, which takes NSDragOperationDelete): only other data is the app's to delete.
static DragResult drag_result_of(NSDragOperation op, bool files) {
  DragResult r;
  if (op & (NSDragOperationMove | NSDragOperationDelete)) {
    r.effect = DropMove;
    r.delete_source = !files;
  } else if (op & (NSDragOperationCopy | NSDragOperationGeneric)) {
    r.effect = DropCopy;
  } else if (op & NSDragOperationLink) {
    r.effect = DropLink;
  }
  return r;
}

// The drag image from the app's straight-alpha RGBA, in points; nil without one.
static NSImage* drag_image(const DragImage& img, f32 scale) {
  if (!img.rgba || !img.width || !img.height || img.stride < (usize)img.width * 4) return nil;
  CFDataRef data = CFDataCreate(nullptr, img.rgba, (CFIndex)(img.stride * img.height));
  CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
  CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
  CGImageRef cg = CGImageCreate(img.width, img.height, 8, 32, img.stride, srgb,
                                (CGBitmapInfo)kCGImageAlphaLast | kCGBitmapByteOrderDefault, provider, nullptr, false,
                                kCGRenderingIntentDefault);
  NSImage* out = cg ? [[NSImage alloc] initWithCGImage:cg size:NSMakeSize(img.width / scale, img.height / scale)] : nil;
  if (cg) CGImageRelease(cg);
  CGColorSpaceRelease(srgb);
  CGDataProviderRelease(provider);
  CFRelease(data);
  return out;
}

// ---------------------------------------------------------------------------------------------
// System theme

static NSColor* ns_color(Color c) { return [NSColor colorWithSRGBRed:c.r / 255.0 green:c.g / 255.0 blue:c.b / 255.0 alpha:1]; }

static u8 accent_byte(CGFloat v) { return (u8)lround(min(max((f64)v, 0.0), 1.0) * 255); }

static SystemTheme read_system_theme() {
  SystemTheme t;
  @autoreleasepool {
    NSAppearanceName name =
        [NSApp.effectiveAppearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
    t.dark = t.shell_dark = [name isEqualToString:NSAppearanceNameDarkAqua];
    NSColor* accent = [NSColor.controlAccentColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
    if (accent) t.accent = {accent_byte(accent.redComponent), accent_byte(accent.greenComponent), accent_byte(accent.blueComponent), 255};
    NSWorkspace* ws = NSWorkspace.sharedWorkspace;
    t.high_contrast = ws.accessibilityDisplayShouldIncreaseContrast;
    t.reduced_motion = ws.accessibilityDisplayShouldReduceMotion;
  }
  return t;
}

// A notification said the theme may have changed (from the loop: the observer posts it, which also
// wakes the loop for the frames that follow): read it again and tell every window when it did.
static void theme_changed() {
  if (!g.theme_read) return;
  SystemTheme t = g.read_theme();
  if (t == g.theme) return;
  g.theme = t;
  for (Window* w = g.windows; w; w = w->next) emit(w, {.kind = EventKind::SystemTheme});
}

}  // namespace iw::platform

using namespace iw;
using namespace iw::platform;

@implementation IWView {
  NSTrackingArea* _tracking;
}

- (BOOL)isFlipped {
  return YES;
}
- (BOOL)acceptsFirstResponder {
  return YES;
}
- (BOOL)acceptsFirstMouse:(NSEvent*)event {
  return YES;
}
- (BOOL)wantsUpdateLayer {
  return YES;
}
- (void)updateLayer {
}
- (CALayer*)makeBackingLayer {
  CALayer* layer = [CALayer layer];
  layer.contentsGravity = kCAGravityResize;  // the canvas matches the view: no scaling in practice
  layer.opaque = YES;
  return layer;
}

- (void)setFrameSize:(NSSize)size {
  [super setFrameSize:size];
  Window* w = self.owner;
  if (!w || w->dead) return;
  update_size(w, true);
  frame(w);  // synchronous, so live resizing never shows stale or stretched content
}

- (void)viewDidChangeBackingProperties {
  [super viewDidChangeBackingProperties];
  Window* w = self.owner;
  if (!w || w->dead) return;
  update_size(w, true);
  cocoa_frame_changed(w);
  frame(w);
}

- (void)updateTrackingAreas {
  if (_tracking) [self removeTrackingArea:_tracking];
  _tracking = [[NSTrackingArea alloc]
      initWithRect:NSZeroRect
           options:NSTrackingMouseEnteredAndExited | NSTrackingMouseMoved | NSTrackingActiveInKeyWindow |
                   NSTrackingCursorUpdate | NSTrackingInVisibleRect
             owner:self
          userInfo:nil];
  [self addTrackingArea:_tracking];
  [super updateTrackingAreas];
}

- (V2)position:(NSEvent*)event {
  NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
  return {(f32)p.x, (f32)p.y};
}

- (void)mouseMoved:(NSEvent*)event {
  Window* w = self.owner;
  if (!w) return;
  w->mouse = [self position:event];
  emit(w, {.kind = EventKind::MouseMove, .mods = mods_of(event.modifierFlags), .pos = w->mouse});
}
- (void)dragged:(NSEvent*)event {
  if (Window* w = self.owner) w->press = event;
  [self mouseMoved:event];
}
- (void)mouseDragged:(NSEvent*)event {
  Window* w = self.owner;
  if (w && w->caption_press.phase != cocoa_detail::CaptionPress::Client) {
    w->caption_press.cancel();
    return;
  }
  [self dragged:event];
}
- (void)rightMouseDragged:(NSEvent*)event {
  [self dragged:event];
}
- (void)otherMouseDragged:(NSEvent*)event {
  [self dragged:event];
}
- (void)mouseExited:(NSEvent*)event {
  Window* w = self.owner;
  if (!w) return;
  w->caption_press.cancel();
  emit(w, {.kind = EventKind::MouseLeave, .mods = mods_of(event.modifierFlags), .pos = w->mouse});
}
- (void)cursorUpdate:(NSEvent*)event {
  Window* w = self.owner;
  if (w) window_set_cursor(w, w->cursor);
}

- (void)button:(NSEvent*)event button:(MouseButton)b down:(bool)down {
  Window* w = self.owner;
  if (!w) return;
  w->mouse = [self position:event];
  u8 mods = mods_of(event.modifierFlags);
  b = w->buttons.translate(b, down, mods);
  w->press = down || NSEvent.pressedMouseButtons ? event : nil;
  if (down)
    emit(w, {.kind = EventKind::MouseDown, .mods = mods, .button = b,
             .clicks = (u8)min<NSInteger>(event.clickCount, 255), .pos = w->mouse});
  else
    emit(w, {.kind = EventKind::MouseUp, .mods = mods, .button = b, .pos = w->mouse});
}
- (bool)captionHit:(NSEvent*)event window:(Window*)w {
  if (w->bar != TitleBar::Custom || !w->full.allows_caption(cocoa_fullscreen(w))) return false;
  return cocoa_detail::CaptionPress::hit(w->regions.slice(), [self position:event], mods_of(event.modifierFlags));
}
- (NSString*)captionPreference {
  return [NSUserDefaults.standardUserDefaults stringForKey:@"AppleActionOnDoubleClick"];
}
- (void)mouseDown:(NSEvent*)event {
  Window* w = self.owner;
  if (!w) return;
  w->caption_press.down([self captionHit:event window:w], event.clickCount,
                        [&] { [self button:event button:MouseButton::Left down:true]; },
                        [&] { [w->nswindow performWindowDragWithEvent:event]; });
}
- (void)mouseUp:(NSEvent*)event {
  Window* w = self.owner;
  if (!w) return;
  bool caption = w->caption_press.phase != cocoa_detail::CaptionPress::Client && [self captionHit:event window:w];
  w->caption_press.up(caption, event.clickCount, [&] { [self button:event button:MouseButton::Left down:false]; }, [&] {
    NSString* action = [self captionPreference];
    if ([action isEqualToString:@"Minimize"]) cocoa_post(w, CocoaCommand::Minimize);
    else if ([action isEqualToString:@"Fill"]) cocoa_post(w, CocoaCommand::Fill);
    else if (!action || [action isEqualToString:@"Maximize"] || [action isEqualToString:@"Zoom"]) cocoa_post(w, CocoaCommand::Zoom);
  });
}
- (void)rightMouseDown:(NSEvent*)event {
  [self button:event button:MouseButton::Right down:true];
}
- (void)rightMouseUp:(NSEvent*)event {
  [self button:event button:MouseButton::Right down:false];
}
- (MouseButton)other:(NSEvent*)event {
  return event.buttonNumber == 2 ? MouseButton::Middle : event.buttonNumber == 3 ? MouseButton::X1 : MouseButton::X2;
}
- (void)otherMouseDown:(NSEvent*)event {
  [self button:event button:[self other:event] down:true];
}
- (void)otherMouseUp:(NSEvent*)event {
  [self button:event button:[self other:event] down:false];
}

- (void)scrollWheel:(NSEvent*)event {
  Window* w = self.owner;
  if (!w) return;
  // Precise deltas (touchpads, Magic Mouse) are points: about 10 per notch of a line-based wheel.
  bool precise = event.hasPreciseScrollingDeltas;
  f32 k = precise ? 0.1f : 1.0f;
  emit(w, {.kind = EventKind::Wheel,
           .mods = mods_of(event.modifierFlags),
           .precise = precise,
           .pos = [self position:event],
           .wheel = {(f32)event.scrollingDeltaX * k, (f32)event.scrollingDeltaY * k}});
}

// The input method sees the key first (interpretKeyEvents). A key it takes (a composition starts,
// goes on or commits) sends no KeyDown: Enter commits, it is not a line break. Other keys send
// KeyDown, then the text they typed.
- (void)keyDown:(NSEvent*)event {
  Window* w = self.owner;
  if (!w) return;
  if (event.keyCode == 0x35) w->caption_press.cancel();  // Escape
  w->in_key = true;
  w->key_taken = w->composing;
  w->key_text.clear();
  [self interpretKeyEvents:@[ event ]];  // text through NSTextInputClient (input methods included)
  w->in_key = false;
  if (w->dead) return;
  if (!w->key_taken)
    emit(w, {.kind = EventKind::KeyDown, .mods = mods_of(event.modifierFlags), .key = map_keycode(event.keyCode),
             .repeat = (bool)event.isARepeat});
  if (w->dead) return;
  if (w->key_text.len()) emit_committed(w, w->key_text.str());
  w->key_text.clear();
}
- (void)keyUp:(NSEvent*)event {
  Window* w = self.owner;
  if (w) emit(w, {.kind = EventKind::KeyUp, .mods = mods_of(event.modifierFlags), .key = map_keycode(event.keyCode)});
}
- (void)flagsChanged:(NSEvent*)event {
  Window* w = self.owner;
  if (!w) return;
  struct Bit {
    NSEventModifierFlags flag;
    Key key;
  };
  static const Bit bits[] = {{NSEventModifierFlagShift, Key::Shift},
                             {NSEventModifierFlagControl, Key::Control},
                             {NSEventModifierFlagOption, Key::Alt},
                             {NSEventModifierFlagCommand, Key::Super},
                             {NSEventModifierFlagCapsLock, Key::CapsLock}};
  NSEventModifierFlags now = event.modifierFlags;
  for (const Bit& b : bits) {
    bool was = (w->flags & b.flag) != 0, is = (now & b.flag) != 0;
    if (was != is) emit(w, {.kind = is ? EventKind::KeyDown : EventKind::KeyUp, .mods = mods_of(now), .key = b.key});
  }
  w->flags = now;
}

// Input methods off (window_set_ime_enabled): no input context, so keys go straight to the key
// bindings (insertText and doCommandBySelector, no composition).
- (NSTextInputContext*)inputContext {
  Window* w = self.owner;
  return w && !w->ime_enabled ? nil : [super inputContext];
}

// NSTextInputClient. The document the input method sees is the marked text alone (ranges start
// at its beginning); the app keeps the real text.
- (void)insertText:(id)string replacementRange:(NSRange)range {
  Window* w = self.owner;
  if (!w) return;
  NSString* s = [string isKindOfClass:[NSAttributedString class]] ? [(NSAttributedString*)string string] : (NSString*)string;
  ime_commit(w, s);
}
- (void)doCommandBySelector:(SEL)selector {
  // Keys like arrows map to commands (moveLeft:); the app handles them as KeyDown. No beep.
}
- (void)setMarkedText:(id)string selectedRange:(NSRange)selected replacementRange:(NSRange)replacement {
  Window* w = self.owner;
  if (!w) return;
  if (w->in_key) w->key_taken = true;
  ime_update(w, string, selected);
}
- (void)unmarkText {
  Window* w = self.owner;
  if (!w || !w->composing) return;
  NSString* s = w->marked;  // accepted as it is
  if (w->in_key) w->key_taken = true;
  ime_commit(w, s ? s : @"");
}
- (NSRange)selectedRange {
  Window* w = self.owner;
  return w && w->composing ? w->marked_selection : NSMakeRange(0, 0);
}
- (NSRange)markedRange {
  Window* w = self.owner;
  return w && w->composing ? NSMakeRange(0, w->marked.length) : NSMakeRange(NSNotFound, 0);
}
- (BOOL)hasMarkedText {
  Window* w = self.owner;
  return w && w->composing;
}
- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actual {
  Window* w = self.owner;
  if (!w || !w->composing || range.location >= w->marked.length) return nil;
  NSRange r = NSIntersectionRange(range, NSMakeRange(0, w->marked.length));
  if (actual) *actual = r;
  return [[NSAttributedString alloc] initWithString:[w->marked substringWithRange:r]];
}
- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText {
  return @[ NSUnderlineStyleAttributeName, NSMarkedClauseSegmentAttributeName ];
}
// Where the candidate list goes: the caret window_set_ime_rect gave, in screen coordinates.
- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actual {
  Window* w = self.owner;
  if (actual) *actual = range;
  if (!w || !w->ime_rect_set || !self.window) return NSZeroRect;
  iw::Rect r = w->ime_rect;  // Carbon has a Rect too
  NSRect in_view = NSMakeRect(r.x0, r.y0, max(r.w(), 1.0f), max(r.h(), 1.0f));
  return [self.window convertRectToScreen:[self convertRect:in_view toView:nil]];
}
- (NSUInteger)characterIndexForPoint:(NSPoint)point {
  return NSNotFound;
}

// NSDraggingDestination. DragOver only when something changed (no periodic updates).
- (NSDragOperation)drag:(id<NSDraggingInfo>)info entering:(bool)entering {
  Window* w = self.owner;
  if (!w || !w->drop_enabled) return NSDragOperationNone;
  NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
  u8 mods = mods_of(NSEvent.modifierFlags), allowed = effects_of(info.draggingSourceOperationMask);
  if (entering || !NSEqualPoints(p, w->drag_at) || mods != w->drag_mods || allowed != w->drag_allowed) {
    w->dragging = true;
    w->drag_at = p;
    w->drag_mods = mods;
    w->drag_allowed = allowed;
    w->drop_effect = DropNone;
    emit(w, {.kind = entering ? EventKind::DragEnter : EventKind::DragOver,
             .mods = mods,
             .pos = {(f32)p.x, (f32)p.y},
             .formats = pasteboard_formats(info.draggingPasteboard),
             .effects = allowed});
    // A window that left the drag in its handler (closed, or drops turned off) refuses the rest.
    w->drag_answer = w->dead || !w->drop_enabled ? DropNone : resolve_effect(w->drop_effect, allowed);
  }
  return operation_of(w->drag_answer);
}
- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info {
  return [self drag:info entering:true];
}
- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info {
  return [self drag:info entering:false];
}
- (void)draggingExited:(id<NSDraggingInfo>)info {
  Window* w = self.owner;
  if (!w || !w->dragging) return;
  w->dragging = false;
  emit(w, {.kind = EventKind::DragLeave});
}
- (BOOL)wantsPeriodicDraggingUpdates {
  return NO;
}
- (BOOL)prepareForDragOperation:(id<NSDraggingInfo>)info {
  return YES;
}
- (BOOL)performDragOperation:(id<NSDraggingInfo>)info {
  Window* w = self.owner;
  if (!w || !w->drop_enabled) return NO;
  w->dragging = false;
  ArenaScope scope(scratch());
  Str* custom = arena_array<Str>(scratch(), w->drop_custom.len);
  for (u32 i = 0; i < w->drop_custom.len; i++) custom[i] = w->drop_custom[i].str();
  TransferData d;
  NSPasteboard* pb = info.draggingPasteboard;
  read_pasteboard(pb, scratch(), &d, FormatAll, {custom, w->drop_custom.len});
  NSPoint p = [self convertPoint:info.draggingLocation fromView:nil];
  u8 allowed = effects_of(info.draggingSourceOperationMask);
  w->drop_effect = w->drag_answer;
  emit(w, {.kind = EventKind::Drop,
           .mods = mods_of(NSEvent.modifierFlags),
           .pos = {(f32)p.x, (f32)p.y},
           .formats = (u8)(pasteboard_formats(pb) | d.formats()),
           .effects = allowed,
           .data = &d});
  // Taken, even if the handler then closed the window (w lives until the loop sweeps it).
  return resolve_effect(w->drop_effect, allowed) != DropNone;
}
@end

@implementation IWWindowDelegate
- (BOOL)windowShouldClose:(NSWindow*)sender {
  if (self.owner) emit(self.owner, {.kind = EventKind::Close});
  return NO;  // the app decides (window_destroy)
}
- (void)windowDidBecomeKey:(NSNotification*)note {
  if (self.owner) emit(self.owner, {.kind = EventKind::FocusIn});
  cocoa_frame_changed(self.owner);
}
- (void)windowDidResignKey:(NSNotification*)note {
  if (self.owner) self.owner->caption_press.cancel();
  if (self.owner) emit(self.owner, {.kind = EventKind::FocusOut});
  cocoa_frame_changed(self.owner);
}
- (void)windowDidResize:(NSNotification*)note { cocoa_frame_changed(self.owner); }
- (void)windowDidMove:(NSNotification*)note {
  Window* w = self.owner;
  if (w && w->reported.maximized != (bool)w->nswindow.zoomed) cocoa_frame_changed(w, false);
}
- (void)windowWillEnterFullScreen:(NSNotification*)note { cocoa_full_start(self.owner, true); }
- (void)windowWillExitFullScreen:(NSNotification*)note { cocoa_full_start(self.owner, false); }
- (void)windowDidEnterFullScreen:(NSNotification*)note { cocoa_full_finished(self.owner, true); }
- (void)windowDidExitFullScreen:(NSNotification*)note { cocoa_full_finished(self.owner, false); }
- (void)windowDidFailToEnterFullScreen:(NSWindow*)window { cocoa_full_finished(self.owner, true); }
- (void)windowDidFailToExitFullScreen:(NSWindow*)window { cocoa_full_finished(self.owner, false); }
- (void)windowDidMiniaturize:(NSNotification*)note {
  if (!self.owner) return;
  self.owner->minimized = true;  // no frames while minimized
  self.owner->requests = {};
  emit(self.owner, {.kind = EventKind::Visibility});
  cocoa_frame_changed(self.owner);
}
- (void)windowDidDeminiaturize:(NSNotification*)note {
  if (!self.owner) return;
  self.owner->minimized = false;
  emit(self.owner, {.kind = EventKind::Visibility});  // (whatever order AppKit reports occlusion in)
  cocoa_frame_changed(self.owner);
  if (!self.owner) return;
  emit(self.owner, {.kind = EventKind::Expose});
  if (self.owner) frame(self.owner);
}
// Covered by other windows, uncovered, minimized, on another Space (window_visible).
- (void)windowDidChangeOcclusionState:(NSNotification*)note {
  iw::platform::Window* w = self.owner;
  if (!w) return;
  bool visible = (w->nswindow.occlusionState & NSWindowOcclusionStateVisible) != 0;
  if (visible == w->occlusion_visible) return;
  w->occlusion_visible = visible;
  emit(w, {.kind = EventKind::Visibility});
}
@end

@implementation IWAppDelegate
// Cmd+Q asks every window to close; the app decides, like for the close button.
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender {
  for (Window* w = g.windows; w; w = w->next) emit(w, {.kind = EventKind::Close});
  return NSTerminateCancel;
}
@end

// The theme is read again from the loop: posting also wakes the loop, which may be waiting for the
// next event while a notification runs.
@implementation IWThemeObserver
- (void)observeValueForKeyPath:(NSString*)path
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id>*)change
                       context:(void*)context {
  post([] { theme_changed(); });
}
- (void)changed:(NSNotification*)note {
  post([] { theme_changed(); });
}
@end

@implementation IWDragSource {
 @public
  NSDragOperation _allowed;
  bool _files;
  Fn<void(const DragResult&)> _done;
}
- (NSDragOperation)draggingSession:(NSDraggingSession*)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
  return _allowed;
}
- (void)draggingSession:(NSDraggingSession*)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)op {
  DragResult r = drag_result_of(op, _files);
  Fn<void(const DragResult&)> done = _done;
  _done = {};
  if (g.drag_source == self) g.drag_source = nil;  // self may be gone after this: only locals below
  if (done) done(r);
}
@end

namespace iw::platform {

bool init() {
  @autoreleasepool {
    [NSApplication sharedApplication];
    [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
    g.app_delegate = [IWAppDelegate new];
    NSApp.delegate = g.app_delegate;
    NSMenu* bar = [NSMenu new];
    NSMenuItem* app_item = [NSMenuItem new];
    [bar addItem:app_item];
    NSMenu* app_menu = [NSMenu new];
    [app_menu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
    app_item.submenu = app_menu;
    NSApp.mainMenu = bar;
    [NSApp finishLaunching];
  }
  pthread_mutex_init(&g.post_lock, nullptr);
  util::record_loop_owner();
  return true;
}

Window* window_create(const WindowDesc& d, App* app) {
  @autoreleasepool {
    Window* w = heap_new<Window>();
    w->app = app;
    w->serial = ++g.serial;
    w->bar = d.title_bar == TitleBar::System ? TitleBar::System : TitleBar::Custom;
    NSString* title = [[NSString alloc] initWithBytes:d.title.ptr length:d.title.len() encoding:NSUTF8StringEncoding];
    NSRect rect = NSMakeRect(0, 0, d.width, d.height);  // points = logical pixels
    w->nswindow = [[NSWindow alloc]
        initWithContentRect:rect
                  styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable |
                            NSWindowStyleMaskResizable | (w->bar == TitleBar::Custom ? NSWindowStyleMaskFullSizeContentView : 0)
                    backing:NSBackingStoreBuffered
                      defer:NO];
    w->nswindow.title = title ? title : @"";
    if (w->bar == TitleBar::Custom) {
      w->nswindow.titleVisibility = NSWindowTitleHidden;
      w->nswindow.titlebarAppearsTransparent = YES;
    }
    w->nswindow.releasedWhenClosed = NO;
    w->background = d.background;
    w->nswindow.backgroundColor = ns_color(d.background);
    if (d.min_width > 0 || d.min_height > 0) w->nswindow.contentMinSize = NSMakeSize(d.min_width, d.min_height);
    w->view = [[IWView alloc] initWithFrame:rect];
    w->view.wantsLayer = YES;
    w->view.layerContentsRedrawPolicy = NSViewLayerContentsRedrawNever;
    w->nswindow.contentView = w->view;
    w->delegate = [IWWindowDelegate new];
    w->delegate.owner = w;
    w->nswindow.delegate = w->delegate;
    [w->nswindow center];
    w->native = {.view = (__bridge void*)w->view, .layer = (__bridge void*)w->view.layer, .put_image = put_image};
    update_size(w, false);
    w->view.owner = w;  // events from here on
    [w->nswindow makeFirstResponder:w->view];
    w->next = g.windows;
    g.windows = w;
    return w;
  }
}

void window_destroy(Window* w) {
  if (w->dead) return;
  w->dead = true;
  w->press = nil;
  w->view.owner = nullptr;
  w->delegate.owner = nullptr;
  w->nswindow.delegate = nil;
  [w->nswindow orderOut:nil];
  [w->nswindow close];
}

// The first frame becomes the layer's contents while the window is still off screen.
void window_show(Window* w, ShowTiming* timing) {
  ShowTiming t;
  if (!w->dead) {
    w->shown = true;
    frame(w);
    [w->nswindow makeKeyAndOrderFront:nil];
    t.shown = time_ns();
    if (@available(macOS 14.0, *)) {
      [NSApp activate];
    } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
      [NSApp activateIgnoringOtherApps:YES];
#pragma clang diagnostic pop
    }
    t.activated = time_ns();
  }
  if (timing) *timing = t;
}

void window_request_frame(Window* w) { w->requests.requested = true; }

void window_request_frame_at(Window* w, u64 t) {
  if (!w->requests.content_at || t < w->requests.content_at) w->requests.content_at = t;
}

u64* util::runtime_wake_slot(Window* w) { return &w->requests.runtime_at; }
void util::posted_wake() { wake(); }

void window_request_wake_at(Window* w, u64 t) {
  if (!w->requests.wake_at || t < w->requests.wake_at) w->requests.wake_at = t;
}

bool window_visible(Window* w) { return w->occlusion_visible && !w->minimized; }

// AppKit reports the occlusion state at no cost: always followed.
void window_track_occlusion(Window*, bool) {}

V2i window_size_px(Window* w) { return w->size_px; }

// The window manager places windows (WindowDesc::placement is Windows' only).
bool window_placement(Window*, RectI*, bool*) { return false; }
f32 window_scale(Window* w) { return w->scale; }

void window_set_cursor(Window* w, Cursor c) {
  bool was_hidden = w->cursor == Cursor::Hidden;
  w->cursor = c;
  if (c == Cursor::Hidden) {
    if (!was_hidden) [NSCursor hide];
    return;
  }
  if (was_hidden) [NSCursor unhide];
  NSCursor* cur;
  switch (c) {
    case Cursor::IBeam: cur = [NSCursor IBeamCursor]; break;
    case Cursor::Hand: cur = [NSCursor pointingHandCursor]; break;
    case Cursor::Crosshair: cur = [NSCursor crosshairCursor]; break;
    case Cursor::ResizeH: cur = [NSCursor resizeLeftRightCursor]; break;
    case Cursor::ResizeV: cur = [NSCursor resizeUpDownCursor]; break;
    case Cursor::Move: cur = [NSCursor openHandCursor]; break;
    case Cursor::NotAllowed: cur = [NSCursor operationNotAllowedCursor]; break;
    default: cur = [NSCursor arrowCursor]; break;  // no public diagonal resize or busy cursors
  }
  [cur set];
}

void window_set_title(Window* w, Str title) {
  if (w->dead) return;
  @autoreleasepool {
    NSString* s = [[NSString alloc] initWithBytes:title.ptr length:title.len() encoding:NSUTF8StringEncoding];
    w->nswindow.title = s ? s : @"";
  }
}

// Accessibility (NSAccessibility) is not written yet: nothing asks.
void window_set_access_handler(Window*, Fn<bool(usize wparam, isize lparam, isize* result)>) {}

SystemTheme system_theme() {
  if (!g.read_theme) g.read_theme = read_system_theme;
  if (g.theme_read) return g.theme;
  g.theme = g.read_theme();
  g.theme_read = true;
  @autoreleasepool {
    IWThemeObserver* o = [IWThemeObserver new];
    g.theme_observer = o;
    [NSApp addObserver:o forKeyPath:@"effectiveAppearance" options:0 context:nullptr];
    [NSNotificationCenter.defaultCenter addObserver:o
                                           selector:@selector(changed:)
                                               name:NSSystemColorsDidChangeNotification
                                             object:nil];
    [NSWorkspace.sharedWorkspace.notificationCenter addObserver:o
                                                       selector:@selector(changed:)
                                                           name:NSWorkspaceAccessibilityDisplayOptionsDidChangeNotification
                                                         object:nil];
  }
  return g.theme;
}

// The appearance picks the title text, buttons and border; a transparent title bar shows the
// window's background color, which takes the caption.
void window_set_chrome(Window* w, const WindowChrome& c) {
  if (w->dead) return;
  bool first = !w->chrome_set;
  @autoreleasepool {
    if (first || c.dark != w->chrome.dark)
      w->nswindow.appearance = [NSAppearance appearanceNamed:c.dark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua];
    if (first || !(c.caption == w->chrome.caption)) {
      w->nswindow.titlebarAppearsTransparent = w->bar == TitleBar::Custom || c.caption.a != 0;
      w->nswindow.backgroundColor = ns_color(c.caption.a ? c.caption : w->background);
    }
  }
  w->chrome = c;
  w->chrome_set = true;
}

void* window_native(Window* w) { return &w->native; }

static void cocoa_fill(Window* w) {
  NSWindow* n = w->nswindow;
  if (w->full.transitioning() || (n.styleMask & NSWindowStyleMaskFullScreen)) return;
  NSScreen* screen = n.screen;
  if (!screen) return;
  NSRect frame = n.frame, target = screen.visibleFrame;
  if (NSIsEmptyRect(target)) return;
  if (NSEqualRects(frame, w->filled_frame)) {
    target = w->before_fill;
    w->filled_frame = NSZeroRect;
  } else {
    CGFloat top = NSMaxY(target);
    // setFrame:display: does not enforce size limits. Include the content minimum the
    // app set at creation, not just the frame minimum.
    NSSize content = [n contentRectForFrameRect:target].size;
    CGFloat dx = NSWidth(target) - content.width, dy = NSHeight(target) - content.height;
    target.size.width = clamp(target.size.width, max(n.minSize.width, n.contentMinSize.width + dx),
                              min(n.maxSize.width, n.contentMaxSize.width + dx));
    target.size.height = clamp(target.size.height, max(n.minSize.height, n.contentMinSize.height + dy),
                               min(n.maxSize.height, n.contentMaxSize.height + dy));
    target.origin.y = top - NSHeight(target);
    if (NSEqualRects(frame, target)) return;
    w->before_fill = frame;
    w->filled_frame = target;
  }
  [n setFrame:target display:YES];
}

// A queued task can outlive the window, even if its address is reused on the next loop pass.
static void cocoa_post(Window* w, CocoaCommand command) {
  if (w->dead) return;
  post([serial = w->serial, command] {
    Window* w = g.windows;
    while (w && w->serial != serial) w = w->next;
    if (!w || w->dead) return;
    NSWindow* n = w->nswindow;
    switch (command) {
      case CocoaCommand::State: cocoa_frame_changed(w); break;
      case CocoaCommand::Minimize: if (!n.miniaturized) [n miniaturize:nil]; break;
      case CocoaCommand::Maximize: if (!n.zoomed) [n zoom:nil]; break;
      case CocoaCommand::Zoom: [n zoom:nil]; break;
      case CocoaCommand::Fill: cocoa_fill(w); break;
      case CocoaCommand::Restore:
        if (n.miniaturized) [n deminiaturize:nil];
        else if (n.zoomed) [n zoom:nil];
        break;
      case CocoaCommand::Fullscreen: {
        bool full = cocoa_fullscreen(w);
        bool enabled = false;
        if (!w->full.transitioning() && w->full.target != full) {
          NSMenuItem* item = [[NSMenuItem alloc] initWithTitle:@"" action:@selector(toggleFullScreen:) keyEquivalent:@""];
          item.target = n;
          enabled = [n validateMenuItem:item];
        }
        if (w->dead) break;
        if (enabled) full = cocoa_fullscreen(w);  // sample the pre-send bit after native validation
        if (w->full.take_toggle(full, enabled, enabled ? time_ns() : 0)) [n toggleFullScreen:nil];
        break;
      }
      case CocoaCommand::Close: [n performClose:nil]; break;
      case CocoaCommand::System:
      case CocoaCommand::Custom: {
        bool custom = command == CocoaCommand::Custom;
        if (custom == (w->bar == TitleBar::Custom)) break;
        NSRect outer = n.frame;
        w->caption_press.cancel();
        w->bar = custom ? TitleBar::Custom : TitleBar::System;
        if (!custom) {
          for (auto& light : w->lights) light.reset();
        }
        n.styleMask = custom ? n.styleMask | NSWindowStyleMaskFullSizeContentView :
                               n.styleMask & ~NSWindowStyleMaskFullSizeContentView;
        if (w->dead) break;  // changing style can synchronously deliver Resize
        n.titleVisibility = custom ? NSWindowTitleHidden : NSWindowTitleVisible;
        n.titlebarAppearsTransparent = custom || w->chrome.caption.a != 0;
        if (!NSEqualRects(outer, n.frame)) [n setFrame:outer display:YES];
        cocoa_frame_changed(w);
        break;
      }
    }
  });
}

void window_set_hit_regions(Window* w, Slice<const HitRegion> regions) {
  if (w->dead) return;
  if (w->regions.len == regions.len) {
    usize i = 0;
    while (i < regions.len && w->regions[i] == regions[i]) ++i;
    if (i == regions.len) return;
  }
  w->regions.clear();
  if (regions.len) w->regions.append(regions.data, (u32)regions.len);
  CGFloat h = 0;
  for (const HitRegion& r : regions)
    if (r.area == HitArea::Caption && r.rect.y0 <= 0) h = max<CGFloat>(h, r.rect.y1);
  if (h != w->caption_height) {
    w->caption_height = h;
    if (w->bar == TitleBar::Custom) cocoa_post(w, CocoaCommand::State);
  }
}
void window_minimize(Window* w) { cocoa_post(w, CocoaCommand::Minimize); }
void window_maximize(Window* w) { cocoa_post(w, CocoaCommand::Maximize); }
void window_restore(Window* w) { cocoa_post(w, CocoaCommand::Restore); }
void window_set_fullscreen(Window* w, bool on) {
  if (!w->dead && w->full.request(on)) cocoa_post(w, CocoaCommand::Fullscreen);
}
void window_request_close(Window* w) { cocoa_post(w, CocoaCommand::Close); }
void window_show_system_menu(Window*, V2) {}
void window_set_title_bar(Window* w, TitleBar t) {
  cocoa_post(w, t == TitleBar::System ? CocoaCommand::System : CocoaCommand::Custom);
}

void quit(i32 code) {
  g.quit = true;
  g.exit_code = code;
  wake();
}

void post(Fn<void()> task) {
  pthread_mutex_lock(&g.post_lock);
  g.posted.push(task);
  bool send = !g.wake_pending;
  g.wake_pending = true;
  pthread_mutex_unlock(&g.post_lock);
  if (send) wake();
}

// Tasks run outside the lock, so a task may post more (they run on the next pass). A task that
// pumps events does not run tasks recursively, and neither does a loop inside a frame (they run
// once its PostedHold goes).
static void run_posted() {
  static bool active = false;
  if (active) return;
  if (util::posted_holds) {
    util::posted_deferred = true;
    return;
  }
  active = true;
  pthread_mutex_lock(&g.post_lock);
  swap(g.posted, g.running);
  g.wake_pending = false;
  pthread_mutex_unlock(&g.post_lock);
  for (Fn<void()>& task : g.running) task();
  g.running.clear();
  active = false;
}

static void sweep_dead_windows() {
  Window** link = &g.windows;
  while (*link) {
    Window* w = *link;
    if (w->dead) {
      *link = w->next;
      heap_delete(w);
    } else {
      link = &w->next;
    }
  }
}

static void dispatch(NSEvent* e) {
  if (e.type != NSEventTypeApplicationDefined) [NSApp sendEvent:e];
}

static i32 run_loop() {
  for (;;) {
    @autoreleasepool {
      NSEvent* e;
      while ((e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES]))
        dispatch(e);
      run_posted();
      sweep_dead_windows();
      if (g.quit) return g.exit_code;
      if (!g.windows) return 0;

      u64 now = time_ns();
      for (Window* w = g.windows; w; w = w->next) {
        cocoa_full_timeout(w, now);
        if (w->requests.due(now)) frame(w, now);
      }
      sweep_dead_windows();
      if (g.quit) return g.exit_code;

      // The fullscreen deadline also applies to a minimized or not-yet-shown window.
      NSDate* until = [NSDate distantFuture];
      now = time_ns();
      for (Window* w = g.windows; w; w = w->next) {
        u64 at = w->full.ack_deadline;
        if (!w->minimized && w->shown) {
          if (w->requests.requested) {
            until = [NSDate distantPast];
            break;
          }
          u64 frame_at = w->requests.next_at();
          if (frame_at && (!at || frame_at < at)) at = frame_at;
        }
        if (at) {
          f64 secs = at <= now ? 0 : (f64)(at - now) * 1e-9;
          NSDate* date = [NSDate dateWithTimeIntervalSinceNow:secs];
          until = [until earlierDate:date];
        }
      }
      e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
      if (e) dispatch(e);
    }
  }
}

i32 run() {
  i32 code = run_loop();
  shutdown();
  return code;
}

// Nothing to hand over: the pasteboard server keeps what the app wrote after it exits.
void shutdown() {}

bool pump() {
  @autoreleasepool {
    NSEvent* e;
    while (!g.quit && (e = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:nil inMode:NSDefaultRunLoopMode dequeue:YES]))
      dispatch(e);
  }
  if (!g.quit) {
    u64 now = 0;
    for (Window* w = g.windows; w; w = w->next) {
      if (!w->full.ack_deadline) continue;
      if (!now) now = time_ns();
      cocoa_full_timeout(w, now);
    }
    run_posted();
  }
  return !g.quit;
}

u64 process_start_time_ns() {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, getpid()};
  struct kinfo_proc info = {};
  size_t len = sizeof info;
  if (sysctl(mib, 4, &info, &len, nullptr, 0) != 0) return time_ns();
  timeval start = info.kp_proc.p_starttime, now;
  gettimeofday(&now, nullptr);
  i64 ago_us = ((i64)now.tv_sec - (i64)start.tv_sec) * 1000000 + ((i64)now.tv_usec - (i64)start.tv_usec);
  u64 t = time_ns();
  u64 ago = ago_us > 0 ? (u64)ago_us * 1000 : 0;
  return t > ago ? t - ago : 0;
}

// phys_footprint is what Activity Monitor shows as Memory.
MemoryUsage detail::read_memory_usage(PrivateMemoryFields* fields) {
  if (fields) *fields = {};
  task_vm_info_data_t info = {};
  mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
  if (task_info(mach_task_self(), TASK_VM_INFO, (task_info_t)&info, &count) != KERN_SUCCESS) return {};
  if (fields && count >= TASK_VM_INFO_REV1_COUNT) *fields = PrivateMemoryFields::footprint();
  return {.private_bytes = info.phys_footprint,
          .private_working_set = info.phys_footprint,
          .working_set = info.resident_size,
          .peak_working_set = info.resident_size_peak};
}

MemoryUsage memory_usage() { return detail::read_memory_usage(nullptr); }

// ---------------------------------------------------------------------------------------------
// Input methods

void window_set_ime_rect(Window* w, Rect caret) {
  if (w->dead) return;
  w->ime_rect = caret;
  w->ime_rect_set = true;
  [w->view.inputContext invalidateCharacterCoordinates];  // the candidate list follows the caret
}

void window_ime_finish(Window* w, bool commit) {
  if (w->dead || !w->composing) return;
  NSString* s = w->marked;
  if (commit) ime_commit(w, s ? s : @"");
  else ime_end(w);
  if (!w->dead) [w->view.inputContext discardMarkedText];  // the input method forgets it too
}

void window_set_ime_enabled(Window* w, bool enabled) {
  if (w->dead || enabled == w->ime_enabled) return;
  if (!enabled) window_ime_finish(w, true);
  w->ime_enabled = enabled;
}

// ---------------------------------------------------------------------------------------------
// Drag and drop

void window_set_drop_target(Window* w, bool enabled, Slice<const Str> custom) {
  if (w->dead) return;
  w->drop_custom.clear();
  for (Str s : custom) w->drop_custom.push(String(s));
  w->drop_enabled = enabled;
  @autoreleasepool {
    if (!enabled) {
      w->dragging = false;  // no DragLeave for a drag the window left
      [w->view unregisterDraggedTypes];
      return;
    }
    NSMutableArray<NSPasteboardType>* types = [standard_types() mutableCopy];
    for (Str s : custom) [types addObject:pasteboard_type(s)];
    [w->view registerForDraggedTypes:types];
  }
}

void window_set_drop_effect(Window* w, DropEffect e) { w->drop_effect = e; }

// ---------------------------------------------------------------------------------------------
// Clipboard

bool clipboard_write(const TransferData& d, Selection s) {
  if (s != Selection::Clipboard) return false;
  @autoreleasepool {
    NSPasteboard* pb = clipboard();
    [pb clearContents];
    NSMutableArray* objects = [NSMutableArray array];
    NSPasteboardItem* item = pasteboard_item(d);
    if (d.sensitive) [item setData:[NSData data] forType:@"org.nspasteboard.ConcealedType"];  // clipboard managers skip it
    if (d.files.len && d.files_effect == DropMove) [item setData:[NSData dataWithBytes:"1" length:1] forType:kCutFilesType];
    if (item.types.count) [objects addObject:item];
    for (Str f : d.files) [objects addObject:[NSURL fileURLWithPath:ns(f)]];
    return objects.count && [pb writeObjects:objects];
  }
}

bool clipboard_read(Arena& a, TransferData* out, u8 formats, Slice<const Str> custom, Selection s) {
  *out = {};
  if (s != Selection::Clipboard) return false;
  @autoreleasepool {
    return read_pasteboard(clipboard(), a, out, formats, custom);
  }
}

u8 clipboard_formats(Selection s) {
  if (s != Selection::Clipboard) return 0;
  @autoreleasepool {
    return pasteboard_formats(clipboard());
  }
}

bool clipboard_has(Str type, Selection s) {
  if (s != Selection::Clipboard) return false;
  @autoreleasepool {
    return [clipboard() availableTypeFromArray:@[ pasteboard_type(type) ]] != nil;
  }
}

u64 clipboard_change_count() { return (u64)clipboard().changeCount; }

// Finder has no cut of files to tell: emptying the pasteboard ends the cut for inkwell apps.
void clipboard_cut_pasted(u64 change_count) {
  @autoreleasepool {
    NSPasteboard* pb = clipboard();
    if ((u64)pb.changeCount == change_count) [pb clearContents];
  }
}

// ---------------------------------------------------------------------------------------------
// Drag and drop: the source (an NSDraggingSession: AppKit tracks the drag in the app's loop)

bool drag_start(Window* w, const DragDesc& d, Fn<void(const DragResult&)> done) {
  if (w->dead || !w->view || g.drag_source) return false;
  @autoreleasepool {
    // AppKit starts a session from a mouse event while its button is down: the one being handled,
    // else (a task posted from its handler) the window's last press or drag.
    NSEvent* ev = NSApp.currentEvent;
    if (!ev || ev.window != w->nswindow ||
        (ev.type != NSEventTypeLeftMouseDown && ev.type != NSEventTypeLeftMouseDragged && ev.type != NSEventTypeRightMouseDown &&
         ev.type != NSEventTypeRightMouseDragged && ev.type != NSEventTypeOtherMouseDown && ev.type != NSEventTypeOtherMouseDragged))
      ev = w->press;
    if (!ev || ev.window != w->nswindow || !NSEvent.pressedMouseButtons) return false;
    switch (ev.type) {
      case NSEventTypeLeftMouseDown:
      case NSEventTypeLeftMouseDragged:
      case NSEventTypeRightMouseDown:
      case NSEventTypeRightMouseDragged:
      case NSEventTypeOtherMouseDown:
      case NSEventTypeOtherMouseDragged: break;
      default: return false;
    }
    NSPoint at = [w->view convertPoint:ev.locationInWindow fromView:nil];  // flipped: y down
    NSImage* image = drag_image(d.image, w->scale);
    NSRect frame = image ? NSMakeRect(at.x - d.image.offset.x / w->scale, at.y - d.image.offset.y / w->scale,
                                      image.size.width, image.size.height)
                         : NSMakeRect(at.x, at.y, 1, 1);
    NSMutableArray<NSDraggingItem*>* items = [NSMutableArray array];
    NSPasteboardItem* item = pasteboard_item(d.data);
    if (item.types.count) [items addObject:[[NSDraggingItem alloc] initWithPasteboardWriter:item]];
    for (Str f : d.data.files) [items addObject:[[NSDraggingItem alloc] initWithPasteboardWriter:[NSURL fileURLWithPath:ns(f)]]];
    if (!items.count) return false;
    for (NSUInteger i = 0; i < items.count; i++) [items[i] setDraggingFrame:frame contents:i == 0 ? image : nil];
    IWDragSource* src = [[IWDragSource alloc] init];
    src->_allowed = ((d.effects & DropCopy) ? NSDragOperationCopy : 0) |
                    ((d.effects & DropMove) ? NSDragOperationMove | NSDragOperationDelete : 0) |
                    ((d.effects & DropLink) ? NSDragOperationLink : 0);
    src->_files = d.data.files.len > 0;
    src->_done = done;
    NSDraggingSession* session = [w->view beginDraggingSessionWithItems:items event:ev source:src];
    if (!session) return false;
    session.animatesToStartingPositionsOnCancelOrFail = YES;
    session.draggingFormation = NSDraggingFormationNone;
    g.drag_source = src;
    return true;
  }
}

bool util::test_private_clipboard(bool on) {
  if (on == (g.test_pasteboard != nil)) return true;
  if (on) {
    g.test_pasteboard = [NSPasteboard pasteboardWithUniqueName];
  } else {
    [g.test_pasteboard releaseGlobally];
    g.test_pasteboard = nil;
  }
  return true;
}

bool util::test_clipboard_usable() { return true; }

// ---------------------------------------------------------------------------------------------
// File dialogs: NSOpenPanel and NSSavePanel, a sheet on the parent window. The filters' patterns
// together restrict what can be chosen (AppKit panels have no type menu); "*" allows everything.

void file_dialog(const FileDialogDesc& d, Fn<void(const FileDialogResult&)> done) {
  @autoreleasepool {
    NSSavePanel* panel;
    if (d.kind == FileDialogKind::Save) {
      NSSavePanel* save = [NSSavePanel savePanel];
      if (d.name.len()) save.nameFieldStringValue = ns(d.name);
      panel = save;
    } else {
      NSOpenPanel* open = [NSOpenPanel openPanel];
      open.canChooseFiles = d.kind == FileDialogKind::Open;
      open.canChooseDirectories = d.kind == FileDialogKind::Folder;
      open.canCreateDirectories = d.kind == FileDialogKind::Folder;
      open.allowsMultipleSelection = d.kind == FileDialogKind::Open && d.multiple;
      panel = open;
    }
    if (d.title.len()) {
      panel.title = ns(d.title);
      panel.message = ns(d.title);  // open panels show the message, not the title
    }
    if (d.folder.len()) panel.directoryURL = [NSURL fileURLWithPath:ns(d.folder) isDirectory:YES];
    if (d.kind != FileDialogKind::Folder && d.filters.len) {
      NSMutableArray<UTType*>* types = [NSMutableArray array];
      bool all = false;
      ArenaScope scope(scratch());
      usize count = d.kind == FileDialogKind::Save ? 1 : d.filters.len;  // Save: the first filter's types
      for (usize i = 0; i < count; i++) {
        for (Str p : util::filter_patterns(scratch(), d.filters[i].patterns)) {
          Str ext = util::pattern_extension(p);
          if (!ext.len()) all = true;
          else if (UTType* t = [UTType typeWithFilenameExtension:ns(ext)]) [types addObject:t];
        }
      }
      if (!all && types.count) panel.allowedContentTypes = types;
    }
    NSWindow* parent = d.parent && !d.parent->dead ? d.parent->nswindow : nil;
    void (^finished)(NSModalResponse) = ^(NSModalResponse response) {
      ArenaScope scope(scratch());
      Array<Str> paths;
      if (response == NSModalResponseOK) {
        if ([panel isKindOfClass:[NSOpenPanel class]]) {
          for (NSURL* url in ((NSOpenPanel*)panel).URLs)
            if (url.path) paths.push(copy_utf8(scratch(), url.path));
        } else if (panel.URL.path) {
          paths.push(copy_utf8(scratch(), panel.URL.path));
        }
      }
      FileDialogResult r = {.paths = {paths.data, paths.len}};
      done(r);
    };
    if (parent) [panel beginSheetModalForWindow:parent completionHandler:finished];
    else [panel beginWithCompletionHandler:finished];
  }
}

// ---------------------------------------------------------------------------------------------
// Shell

bool open_url(Str url) {
  if (!util::has_url_scheme(url)) return false;
  @autoreleasepool {
    NSURL* u = [NSURL URLWithString:ns(url)];
    return u && [[NSWorkspace sharedWorkspace] openURL:u];
  }
}

bool reveal_path(Str path) {
  if (!path.len()) return false;
  @autoreleasepool {
    [[NSWorkspace sharedWorkspace] activateFileViewerSelectingURLs:@[ [NSURL fileURLWithPath:ns(path)] ]];
  }
  return true;
}

Str known_folder(Arena& a, Folder f) {
  @autoreleasepool {
    NSString* path = nil;
    if (f == Folder::Home) {
      path = NSHomeDirectory();
    } else if (f == Folder::Temp) {
      path = NSTemporaryDirectory();
    } else {
      NSSearchPathDirectory dir = f == Folder::Documents   ? NSDocumentDirectory
                                  : f == Folder::Desktop   ? NSDesktopDirectory
                                  : f == Folder::Downloads ? NSDownloadsDirectory
                                  : f == Folder::Cache     ? NSCachesDirectory
                                                           : NSApplicationSupportDirectory;
      path = [[NSFileManager defaultManager] URLsForDirectory:dir inDomains:NSUserDomainMask].firstObject.path;
    }
    if (!path.length) return {};
    Str s = copy_utf8(a, path);
    while (s.len() > 1 && s[s.len() - 1] == '/') s = {s.ptr, s.len() - 1};
    return s;
  }
}

}  // namespace iw::platform
