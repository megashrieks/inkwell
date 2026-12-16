// platform (macOS): compositions through NSTextInputClient driven the way input methods drive it,
// keys through interpretKeyEvents, drops with a dragging info object written here, pasteboard
// fallbacks (TIFF, RTF, web archives) on a private pasteboard, known folders, the system theme's
// change notifications and the window chrome. Included after platform_cocoa.mm (same translation
// unit: the tests reach its internals).
#include "test.h"

// What a drop destination asks of a drag (the subset IWView uses).
@interface IWTestDrag : NSObject
@property NSPoint location;  // window coordinates
@property NSDragOperation mask;
@property(strong) NSPasteboard* pasteboard;
@end

@implementation IWTestDrag
- (NSPoint)draggingLocation {
  return self.location;
}
- (NSDragOperation)draggingSourceOperationMask {
  return self.mask;
}
- (NSPasteboard*)draggingPasteboard {
  return self.pasteboard;
}
@end

// Only the public window messages used by these event paths. No NSWindow, Space, drag loop,
// display change or defaults domain participates in the recording.
@interface IWTestCaptionWindow : NSObject
@property NSRect frame;
@property NSWindowStyleMask styleMask;
@property(getter=isZoomed) BOOL zoomed;
@property int drags;
@property int zooms;
@property int minimizes;
@property int frames;
@property int toggles;
@property BOOL declineFullscreen;
@end

@implementation IWTestCaptionWindow
- (void)performWindowDragWithEvent:(NSEvent*)e { ++_drags; }
- (void)zoom:(id)sender { ++_zooms; }
- (void)miniaturize:(id)sender { ++_minimizes; }
- (void)toggleFullScreen:(id)sender { ++_toggles; }
- (BOOL)validateMenuItem:(NSMenuItem*)item {
  return item.target == self && item.action == @selector(toggleFullScreen:) && !self.declineFullscreen;
}
- (BOOL)isMiniaturized { return NO; }
- (BOOL)isKeyWindow { return NO; }
- (NSButton*)standardWindowButton:(NSWindowButton)type { return nil; }
- (NSScreen*)screen { return (NSScreen*)(id)self; }
- (NSRect)visibleFrame { return NSMakeRect(32, 24, 960, 600); }
- (NSSize)minSize { return NSMakeSize(80, 60); }
- (NSSize)maxSize { return NSMakeSize(2000, 1200); }
- (NSSize)contentMinSize { return self.minSize; }
- (NSSize)contentMaxSize { return self.maxSize; }
- (NSRect)contentRectForFrameRect:(NSRect)r { return r; }
- (void)setFrame:(NSRect)frame display:(BOOL)display { _frame = frame; ++_frames; }
@end

@interface IWTestCaptionView : IWView
@property(copy) NSString* setting;
@end

@implementation IWTestCaptionView
- (NSString*)captionPreference { return self.setting; }
- (iw::V2)position:(NSEvent*)e { return {(iw::f32)e.locationInWindow.x, (iw::f32)e.locationInWindow.y}; }
@end

namespace iw::test_platform_cocoa {

using namespace iw::platform;
namespace pu = iw::platform::util;

bool ready() { return iw::test_platform::platform_ready(); }

// Records a window's events, strings copied.
struct Recorder final : App {
  struct Rec {
    EventKind kind;
    String text;
    u32 caret = 0;
    Array<ImeSegment> segments;
    u8 formats = 0, effects = 0;
    Key key = Key::Unknown;
    V2 pos;
    TransferData data;
  };
  Array<Rec> events;
  Arena arena;
  DropEffect answer = DropCopy;
  ~Recorder() { arena_destroy(arena); }
  void on_event(Window* w, const Event& e) override {
    Rec& r = events.emplace();
    r.kind = e.kind;
    r.text.append(e.text);
    r.caret = e.caret;
    for (const ImeSegment& s : e.segments) r.segments.push(s);
    r.formats = e.formats;
    r.effects = e.effects;
    r.key = e.key;
    r.pos = e.pos;
    if (e.data) r.data = pu::transfer_copy(arena, *e.data);
    if (e.kind == EventKind::DragEnter || e.kind == EventKind::DragOver) window_set_drop_effect(w, answer);
  }
  void on_frame(Window*) override {}
};

// A window that is never shown but emits events as if it were.
Window* hidden_window(App* app) {
  Window* w = window_create({.title = "inkwell platform test", .width = 320, .height = 200}, app);
  if (w) w->shown = true;
  return w;
}

void close(Window* w) {
  window_destroy(w);
  sweep_dead_windows();
}

const NSRange kNoRange = {NSNotFound, 0};

TEST(platform_cocoa_marked_text) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  IWView* v = w->view;
  // Converting "日本語": the first clause (thick underline) is the target.
  NSDictionary* thin = @{NSUnderlineStyleAttributeName : @(NSUnderlineStyleSingle)};
  NSDictionary* thick = @{NSUnderlineStyleAttributeName : @(NSUnderlineStyleThick)};
  NSMutableAttributedString* s = [[NSMutableAttributedString alloc] initWithString:@"\u65E5\u672C\u8A9E" attributes:thin];
  [s setAttributes:thick range:NSMakeRange(0, 2)];
  [v setMarkedText:s selectedRange:NSMakeRange(0, 2) replacementRange:kNoRange];
  REQUIRE_EQ(app.events.len, 2);
  EXPECT(app.events[0].kind == EventKind::CompositionStart);
  const Recorder::Rec& u = app.events[1];
  EXPECT(u.kind == EventKind::CompositionUpdate && u.text.str() == "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E");
  EXPECT_EQ(u.caret, 6);
  REQUIRE_EQ(u.segments.len, 2);
  EXPECT(u.segments[0].style == ImeStyle::Target && u.segments[0].end == 6);
  EXPECT(u.segments[1].style == ImeStyle::Converted && u.segments[1].end == 9);
  EXPECT([v hasMarkedText]);
  EXPECT(NSEqualRanges([v markedRange], NSMakeRange(0, 3)));
  EXPECT(NSEqualRanges([v selectedRange], NSMakeRange(0, 2)));
  EXPECT([[[v attributedSubstringForProposedRange:NSMakeRange(1, 1) actualRange:nullptr] string] isEqualToString:@"\u672C"]);

  // The commit replaces the marked text: End, then the text.
  [v insertText:@"\u65E5\u672C\u8A9E" replacementRange:kNoRange];
  REQUIRE_EQ(app.events.len, 6);
  EXPECT(app.events[2].kind == EventKind::CompositionEnd);
  EXPECT(app.events[3].kind == EventKind::Text && app.events[3].text.str() == "\xE6\x97\xA5");
  EXPECT(app.events[5].kind == EventKind::Text && app.events[5].text.str() == "\xE8\xAA\x9E");
  EXPECT(![v hasMarkedText]);
  EXPECT_EQ([v markedRange].location, NSNotFound);

  // unmarkText accepts the marked text as it is; empty marked text ends without text.
  app.events.clear();
  [v setMarkedText:@"x" selectedRange:NSMakeRange(1, 0) replacementRange:kNoRange];
  [v unmarkText];
  REQUIRE_EQ(app.events.len, 4);
  EXPECT(app.events[1].kind == EventKind::CompositionUpdate && app.events[1].caret == 1);
  EXPECT(app.events[2].kind == EventKind::CompositionEnd);
  EXPECT(app.events[3].kind == EventKind::Text && app.events[3].text.str() == "x");
  app.events.clear();
  [v setMarkedText:@"y" selectedRange:NSMakeRange(1, 0) replacementRange:kNoRange];
  [v setMarkedText:@"" selectedRange:NSMakeRange(0, 0) replacementRange:kNoRange];
  REQUIRE_EQ(app.events.len, 3);
  EXPECT(app.events[2].kind == EventKind::CompositionEnd);
  // Finishing without committing drops the text.
  app.events.clear();
  [v setMarkedText:@"z" selectedRange:NSMakeRange(1, 0) replacementRange:kNoRange];
  window_ime_finish(w, false);
  REQUIRE_EQ(app.events.len, 3);
  EXPECT(app.events[2].kind == EventKind::CompositionEnd);

  // The candidate list goes to the caret the app gave, in screen coordinates.
  window_set_ime_rect(w, {10, 20, 11, 40});
  NSRect r = [v firstRectForCharacterRange:NSMakeRange(0, 0) actualRange:nullptr];
  NSRect expect = [w->nswindow convertRectToScreen:[v convertRect:NSMakeRect(10, 20, 1, 20) toView:nil]];
  EXPECT(NSEqualRects(r, expect));
  // Input methods off: no input context, so keys skip them.
  window_set_ime_enabled(w, false);
  EXPECT(v.inputContext == nil);
  window_set_ime_enabled(w, true);
  close(w);
}

TEST(platform_cocoa_key_events) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  IWView* v = w->view;
  auto key = [&](NSString* chars, unsigned short code) {
    return [NSEvent keyEventWithType:NSEventTypeKeyDown
                            location:NSZeroPoint
                       modifierFlags:0
                           timestamp:0
                        windowNumber:w->nswindow.windowNumber
                             context:nil
                          characters:chars
         charactersIgnoringModifiers:chars
                           isARepeat:NO
                             keyCode:code];
  };
  // Outside a composition: KeyDown first, then the text it typed (if the input context typed it).
  [v keyDown:key(@"a", 0x00)];
  REQUIRE(app.events.len >= 1);
  EXPECT(app.events[0].kind == EventKind::KeyDown && app.events[0].key == Key::A);
  for (u32 i = 1; i < app.events.len; i++)
    EXPECT(app.events[i].kind == EventKind::Text && app.events[i].text.str() == "a");
  app.events.clear();
  [v keyDown:key(@"", 0x6E)];
  REQUIRE(app.events.len >= 1);
  EXPECT(app.events[0].kind == EventKind::KeyDown && app.events[0].key == Key::Menu);
  // While composing, keys belong to the input method: no KeyDown (Enter commits, no line break).
  [v setMarkedText:@"k" selectedRange:NSMakeRange(1, 0) replacementRange:kNoRange];
  app.events.clear();
  [v keyDown:key(@"\r", 0x24)];
  for (const Recorder::Rec& e : app.events) EXPECT(e.kind != EventKind::KeyDown);
  window_ime_finish(w, false);
  close(w);
}

TEST(platform_cocoa_drop) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  Str custom[] = {"application/x-inkwell-test"};
  window_set_drop_target(w, true, {custom, 1});
  NSPasteboard* pb = [NSPasteboard pasteboardWithUniqueName];
  [pb clearContents];
  NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
  [item setString:@"dropped" forType:NSPasteboardTypeString];
  [item setData:[@"<i>d</i>" dataUsingEncoding:NSUTF8StringEncoding] forType:NSPasteboardTypeHTML];
  [item setData:[@"abc" dataUsingEncoding:NSUTF8StringEncoding] forType:pasteboard_type("application/x-inkwell-test")];
  [pb writeObjects:@[ item, [NSURL fileURLWithPath:@"/tmp/x.md"] ]];
  IWTestDrag* drag = [[IWTestDrag alloc] init];
  drag.pasteboard = pb;
  drag.mask = NSDragOperationCopy | NSDragOperationMove;
  drag.location = [w->view convertPoint:NSMakePoint(30, 40) toView:nil];
  id<NSDraggingInfo> info = (id<NSDraggingInfo>)drag;

  app.answer = DropMove;
  EXPECT_EQ([w->view draggingEntered:info], NSDragOperationMove);
  REQUIRE_EQ(app.events.len, 1);
  EXPECT(app.events[0].kind == EventKind::DragEnter);
  EXPECT_EQ(app.events[0].formats, FormatText | FormatHtml | FormatFiles);
  EXPECT_EQ(app.events[0].effects, DropCopy | DropMove);
  EXPECT_NEAR(app.events[0].pos.x, 30, 0.01);
  EXPECT_NEAR(app.events[0].pos.y, 40, 0.01);
  // The same place again: no event, the same answer.
  EXPECT_EQ([w->view draggingUpdated:info], NSDragOperationMove);
  EXPECT_EQ(app.events.len, 1);
  // Moved, and an answer the source does not allow: copy instead.
  app.answer = DropLink;
  drag.location = [w->view convertPoint:NSMakePoint(50, 40) toView:nil];
  EXPECT_EQ([w->view draggingUpdated:info], NSDragOperationCopy);
  EXPECT_EQ(app.events.len, 2);
  EXPECT([w->view performDragOperation:info]);
  const Recorder::Rec& drop = app.events.last();
  EXPECT(drop.kind == EventKind::Drop);
  EXPECT_EQ(drop.data.text, "dropped");
  EXPECT_EQ(drop.data.html, "<i>d</i>");
  REQUIRE_EQ(drop.data.files.len, 1);
  EXPECT_EQ(drop.data.files[0], "/tmp/x.md");
  REQUIRE_EQ(drop.data.custom.len, 1);
  EXPECT(drop.data.custom[0].bytes.len == 3);
  // A drag that leaves.
  [w->view draggingEntered:info];
  [w->view draggingExited:info];
  EXPECT(app.events.last().kind == EventKind::DragLeave);
  [pb releaseGlobally];
  close(w);
}

// Closes its window, or stops taking drops, from inside one kind of drag event (a file dropped on
// an empty window opens in a new one, and the empty one closes).
struct Closer final : App {
  EventKind on = EventKind::Drop;
  bool destroy = true;  // else window_set_drop_target(w, false)
  u32 events = 0;
  void on_event(Window* w, const Event& e) override {
    events++;
    if (e.kind == EventKind::DragEnter || e.kind == EventKind::DragOver || e.kind == EventKind::Drop)
      window_set_drop_effect(w, DropCopy);
    if (e.kind != on) return;
    if (destroy) window_destroy(w);
    else window_set_drop_target(w, false);
  }
  void on_frame(Window*) override {}
};

// The rest of a drag the window left gets no events and no acceptance; a drop the app took counts.
TEST(platform_cocoa_drop_target_revoked_by_handler) {
  if (!ready()) return;
  NSPasteboard* pb = [NSPasteboard pasteboardWithUniqueName];
  [pb clearContents];
  [pb setString:@"dropped" forType:NSPasteboardTypeString];
  IWTestDrag* drag = [[IWTestDrag alloc] init];
  drag.pasteboard = pb;
  drag.mask = NSDragOperationCopy;
  id<NSDraggingInfo> info = (id<NSDraggingInfo>)drag;
  const EventKind kinds[] = {EventKind::DragEnter, EventKind::DragOver, EventKind::Drop};
  for (EventKind kind : kinds) {
    for (int destroy = 0; destroy < 2; destroy++) {
      Closer app;
      app.on = kind;
      app.destroy = destroy;
      Window* w = hidden_window(&app);
      REQUIRE(w);
      window_set_drop_target(w, true);
      IWView* v = w->view;
      drag.location = [v convertPoint:NSMakePoint(30, 40) toView:nil];
      NSDragOperation op = [v draggingEntered:info];
      if (kind == EventKind::DragEnter) {
        EXPECT_EQ(op, NSDragOperationNone);
      } else {
        EXPECT_EQ(op, NSDragOperationCopy);
        if (kind == EventKind::DragOver) {
          drag.location = [v convertPoint:NSMakePoint(50, 40) toView:nil];
          EXPECT_EQ([v draggingUpdated:info], NSDragOperationNone);
        } else {
          EXPECT([v performDragOperation:info]);  // the app took the data, then closed
        }
      }
      u32 n = app.events;
      [v draggingExited:info];
      EXPECT_EQ(app.events, n);
      EXPECTF(destroy ? w->dead : !w->dead && !w->drop_enabled, "event %d, destroy %d", (int)kind, destroy);
      close(w);
    }
  }
  [pb releaseGlobally];
}

TEST(platform_cocoa_pasteboard_fallbacks) {
  if (!ready()) return;
  iw::test_platform::PrivateClipboard clip;
  if (!clip.ok) return;
  ArenaScope scope(scratch());
  NSPasteboard* pb = g.test_pasteboard;
  TransferData d;
  // An image as TIFF only (what some apps copy): PNG out.
  NSBitmapImageRep* rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nullptr
                                                                  pixelsWide:3
                                                                  pixelsHigh:2
                                                               bitsPerSample:8
                                                             samplesPerPixel:4
                                                                    hasAlpha:YES
                                                                    isPlanar:NO
                                                              colorSpaceName:NSDeviceRGBColorSpace
                                                                 bytesPerRow:0
                                                                bitsPerPixel:0];
  [pb clearContents];
  [pb setData:[rep TIFFRepresentation] forType:NSPasteboardTypeTIFF];
  EXPECT_EQ(clipboard_formats(), FormatPng);
  REQUIRE(clipboard_read(scratch(), &d, FormatPng));
  REQUIRE(d.png.len > 24);
  EXPECT(memcmp(d.png.data, "\x89PNG", 4) == 0);
  EXPECT(d.png[19] == 3 && d.png[23] == 2);  // IHDR width and height
  // Rich text as RTF only (TextEdit, Notes): HTML out.
  NSAttributedString* bold = [[NSAttributedString alloc] initWithString:@"Bold text"
                                                             attributes:@{NSFontAttributeName : [NSFont boldSystemFontOfSize:12]}];
  [pb clearContents];
  [pb setData:[bold RTFFromRange:NSMakeRange(0, bold.length) documentAttributes:@{}] forType:NSPasteboardTypeRTF];
  EXPECT_EQ(clipboard_formats() & FormatHtml, FormatHtml);
  REQUIRE(clipboard_read(scratch(), &d, FormatHtml));
  EXPECT(find(d.html, Str("Bold text")) >= 0);
  // A web archive (Safari): its main resource's HTML.
  NSDictionary* archive = @{
    @"WebMainResource" : @{
      @"WebResourceData" : [@"<p>from safari</p>" dataUsingEncoding:NSUTF8StringEncoding],
      @"WebResourceMIMEType" : @"text/html",
      @"WebResourceURL" : @"https://example.com/",
      @"WebResourceTextEncodingName" : @"UTF-8"
    }
  };
  [pb clearContents];
  [pb setData:[NSPropertyListSerialization dataWithPropertyList:archive format:NSPropertyListBinaryFormat_v1_0 options:0 error:nil]
      forType:@"com.apple.webarchive"];
  REQUIRE(clipboard_read(scratch(), &d, FormatHtml));
  EXPECT(find(d.html, Str("from safari")) >= 0);
  // Sensitive data carries the type clipboard managers skip.
  REQUIRE(clipboard_write({.text = "secret", .sensitive = true}));
  EXPECT([pb availableTypeFromArray:@[ @"org.nspasteboard.ConcealedType" ]] != nil);
}

TEST(platform_cocoa_shell) {
  if (!ready()) return;
  ArenaScope scope(scratch());
  Folder all[] = {Folder::Home, Folder::Documents, Folder::Desktop, Folder::Downloads, Folder::Config, Folder::Data, Folder::Cache,
                  Folder::Temp};
  for (Folder f : all) {
    Str p = known_folder(scratch(), f);
    EXPECTF(p.len() > 1 && p[0] == '/' && p[p.len() - 1] != '/', "folder %d: %.*s", (int)f, (int)p.len(), p.ptr);
  }
  EXPECT(!open_url("/Applications/Calculator.app"));
  EXPECT(!open_url(""));
}

// ---------------------------------------------------------------------------------------------
// System theme and window chrome

SystemTheme g_fake_theme;
SystemTheme fake_read_theme() { return g_fake_theme; }

u32 count(const Recorder& r, EventKind k) {
  u32 n = 0;
  for (const Recorder::Rec& e : r.events) n += e.kind == k;
  return n;
}

// The observer's notifications read the theme again from the loop (posted): every window hears of
// a change, once.
TEST(platform_cocoa_system_theme) {
  if (!ready()) return;
  SystemTheme real = system_theme();  // starts observing
  EXPECT_EQ(real.accent.a, 255);      // macOS always has an accent color
  EXPECT(g.theme_observer != nil);
  SystemTheme (*saved_read)() = g.read_theme;
  SystemTheme saved = g.theme;
  g.read_theme = fake_read_theme;
  g_fake_theme = saved;
  Recorder a, b;
  Window* wa = hidden_window(&a);
  Window* wb = hidden_window(&b);
  REQUIRE(wa && wb);
  [g.theme_observer changed:nil];
  run_posted();
  EXPECT_EQ(count(a, EventKind::SystemTheme), 0);  // nothing changed
  g_fake_theme.dark = !saved.dark;
  [g.theme_observer observeValueForKeyPath:@"effectiveAppearance" ofObject:NSApp change:@{} context:nullptr];
  run_posted();
  EXPECT_EQ(count(a, EventKind::SystemTheme), 1);
  EXPECT_EQ(count(b, EventKind::SystemTheme), 1);
  g_fake_theme.reduced_motion = !saved.reduced_motion;
  [g.theme_observer changed:nil];
  run_posted();
  EXPECT_EQ(count(a, EventKind::SystemTheme), 2);
  EXPECT(system_theme() == g_fake_theme);
  close(wa);
  close(wb);
  g.read_theme = saved_read;
  g.theme = saved;
}

// The appearance (title text, buttons) and the title bar's color follow the chrome; an unset
// caption gives the window its own background back.
TEST(platform_cocoa_window_chrome) {
  if (!ready()) return;
  Recorder app;
  Window* w = window_create({.title = "inkwell chrome test", .width = 320, .height = 200, .background = rgb(0x123456)}, &app);
  REQUIRE(w);
  window_set_chrome(w, {.dark = true, .caption = rgb(0x0A0A0A), .text = rgb(0xFAFAFA)});
  EXPECT([w->nswindow.appearance.name isEqualToString:NSAppearanceNameDarkAqua]);
  EXPECT(w->nswindow.titlebarAppearsTransparent);
  NSColor* bg = [w->nswindow.backgroundColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
  EXPECT(bg && lround(bg.redComponent * 255) == 0x0A && lround(bg.blueComponent * 255) == 0x0A);
  window_set_chrome(w, {.caption = rgb(0xFFFFFF)});
  EXPECT([w->nswindow.appearance.name isEqualToString:NSAppearanceNameAqua]);
  window_set_chrome(w, {});
  EXPECT(!w->nswindow.titlebarAppearsTransparent);
  bg = [w->nswindow.backgroundColor colorUsingColorSpace:NSColorSpace.sRGBColorSpace];
  EXPECT(bg && lround(bg.redComponent * 255) == 0x12 && lround(bg.blueComponent * 255) == 0x56);
  close(w);
}

struct CaptionFixture {
  Recorder app;
  Window w;
  IWTestCaptionWindow* native = [IWTestCaptionWindow new];
  IWTestCaptionView* view = [[IWTestCaptionView alloc] initWithFrame:NSMakeRect(0, 0, 400, 200)];

  CaptionFixture() {
    w.app = &app;
    w.bar = TitleBar::Custom;
    w.shown = true;
    w.nswindow = (NSWindow*)(id)native;
    w.view = view;
    w.view.owner = &w;
    w.delegate = [IWWindowDelegate new];
    w.delegate.owner = &w;
    w.serial = ++g.serial;
    w.next = g.windows;
    g.windows = &w;  // queued commands resolve the same serial as in production
  }
  ~CaptionFixture() {
    g.windows = w.next;
    w.view.owner = w.delegate.owner = nullptr;
  }
  NSNotification* note(NSNotificationName name) {
    return [NSNotification notificationWithName:name object:native];
  }
  void mouse(NSEventType type, CGFloat x, NSInteger clicks) {
    NSEvent* e = [NSEvent mouseEventWithType:type location:NSMakePoint(x, 8) modifierFlags:0 timestamp:0
                                windowNumber:0 context:nil eventNumber:1 clickCount:clicks pressure:0];
    if (type == NSEventTypeLeftMouseDown) [view mouseDown:e];
    else if (type == NSEventTypeLeftMouseDragged) [view mouseDragged:e];
    else [view mouseUp:e];
  }
  void click(CGFloat x, NSInteger clicks) {
    mouse(NSEventTypeLeftMouseDown, x, clicks);
    mouse(NSEventTypeLeftMouseUp, x, clicks);
  }
};

TEST(platform_cocoa_titlebar_recorded_mouse_events) {
  if (!ready()) return;
  CaptionFixture f;
  HitRegion regions[] = {{{0, 0, 400, 40}, HitArea::Caption}, {{120, 0, 200, 40}, HitArea::Client}};
  window_set_hit_regions(&f.w, {regions, 2});
  regions[1].area = HitArea::Caption;  // event delivery must use the copy
  run_posted();
  f.app.events.clear();
  f.click(150, 1);
  REQUIRE_EQ(f.app.events.len, 2);
  EXPECT(f.app.events[0].kind == EventKind::MouseDown && f.app.events[0].pos.x == 150);
  EXPECT(f.app.events[1].kind == EventKind::MouseUp && f.native.drags == 0);
  f.view.setting = @"Minimize";
  window_set_hit_regions(&f.w, {regions, 1});  // the first client click dismissed the control
  f.click(150, 2);
  run_posted();
  EXPECT(f.native.minimizes == 0 && f.app.events.len == 2);
  int drags = f.native.drags;
  f.click(100, 1);
  EXPECT(f.app.events.len == 2 && f.native.drags == drags + 1);
  f.mouse(NSEventTypeLeftMouseDown, 100, 2);
  run_posted();
  EXPECT_EQ(f.native.minimizes, 0);
  f.mouse(NSEventTypeLeftMouseUp, 100, 0);
  run_posted();
  EXPECT_EQ(f.native.minimizes, 0);
  f.click(100, 1);
  f.mouse(NSEventTypeLeftMouseDown, 100, 2);
  run_posted();
  EXPECT_EQ(f.native.minimizes, 0);
  f.mouse(NSEventTypeLeftMouseUp, 100, 2);
  EXPECT_EQ(f.native.minimizes, 0);
  run_posted();
  EXPECT_EQ(f.native.minimizes, 1);
  f.click(100, 1);
  f.mouse(NSEventTypeLeftMouseDown, 100, 2);
  f.mouse(NSEventTypeLeftMouseDragged, 103, 2);
  f.mouse(NSEventTypeLeftMouseUp, 100, 2);
  f.click(100, 1);
  f.mouse(NSEventTypeLeftMouseDown, 100, 2);
  [f.w.delegate windowDidResignKey:f.note(NSWindowDidResignKeyNotification)];
  f.mouse(NSEventTypeLeftMouseUp, 100, 2);
  run_posted();
  EXPECT(f.native.minimizes == 1 && count(f.app, EventKind::MouseUp) == 1);

  auto twice = [&](NSString* setting) {
    f.view.setting = setting;
    f.click(100, 1);
    f.click(100, 2);
    run_posted();
  };
  NSRect before = NSMakeRect(100, 80, 400, 200);
  f.native.frame = before;
  twice(@"Fill");
  EXPECT(NSEqualRects(f.native.frame, f.native.visibleFrame) && f.native.zooms == 0);
  twice(@"Fill");
  EXPECT(NSEqualRects(f.native.frame, before));
  twice(@"Maximize");
  EXPECT_EQ(f.native.zooms, 1);
  twice(@"Zoom");
  EXPECT_EQ(f.native.zooms, 2);
  twice(@"None");
  EXPECT(f.native.zooms == 2 && f.native.minimizes == 1 && f.native.frames == 2);
}

TEST(platform_cocoa_titlebar_recorded_transitions_and_move) {
  if (!ready()) return;
  CaptionFixture f;
  HitRegion caption{{0, 0, 400, 40}, HitArea::Caption};
  window_set_hit_regions(&f.w, {&caption, 1});
  f.native.declineFullscreen = YES;
  window_set_fullscreen(&f.w, true);
  run_posted();
  EXPECT_EQ(f.native.toggles, 0);
  f.click(100, 1);
  EXPECT_EQ(f.native.drags, 1);

  f.native.declineFullscreen = NO;
  window_set_fullscreen(&f.w, true);
  run_posted();
  EXPECT_EQ(f.native.toggles, 1);
  f.click(100, 1);  // the void toggle returned, but AppKit has not announced a transition
  EXPECT_EQ(f.native.drags, 2);
  [f.w.delegate windowWillEnterFullScreen:f.note(NSWindowWillEnterFullScreenNotification)];
  window_set_fullscreen(&f.w, false);
  run_posted();
  EXPECT_EQ(f.native.toggles, 1);
  f.native.styleMask = NSWindowStyleMaskFullScreen;
  [f.w.delegate windowDidEnterFullScreen:f.note(NSWindowDidEnterFullScreenNotification)];
  EXPECT_EQ(f.native.toggles, 1);  // not from inside AppKit's completion
  run_posted();
  EXPECT_EQ(f.native.toggles, 2);
  [f.w.delegate windowWillExitFullScreen:f.note(NSWindowWillExitFullScreenNotification)];
  f.native.styleMask = 0;
  [f.w.delegate windowDidExitFullScreen:f.note(NSWindowDidExitFullScreenNotification)];
  run_posted();
  EXPECT(!window_frame(&f.w).fullscreen && f.native.toggles == 2);
  [f.w.delegate windowWillEnterFullScreen:f.note(NSWindowWillEnterFullScreenNotification)];  // native entry rather than an app request
  window_set_fullscreen(&f.w, true);
  [f.w.delegate windowDidFailToEnterFullScreen:f.w.nswindow];
  run_posted();
  EXPECT_EQ(f.native.toggles, 3);
  [f.w.delegate windowDidFailToEnterFullScreen:f.w.nswindow];
  run_posted();
  EXPECT_EQ(f.native.toggles, 3);

  f.native.zoomed = YES;
  [f.w.delegate windowDidResize:f.note(NSWindowDidResizeNotification)];
  f.app.events.clear();
  f.native.frame = NSOffsetRect(f.native.frame, 40, 0);
  f.native.zoomed = NO;
  [f.w.delegate windowDidMove:f.note(NSWindowDidMoveNotification)];
  [f.w.delegate windowDidMove:f.note(NSWindowDidMoveNotification)];
  EXPECT(!f.w.reported.maximized && count(f.app, EventKind::WindowState) == 1);
}

TEST(platform_cocoa_titlebar_recorded_fullscreen_timeout) {
  if (!ready()) return;
  CaptionFixture f;
  window_set_fullscreen(&f.w, true);
  run_posted();
  REQUIRE_EQ(f.native.toggles, 1);
  u64 deadline = f.w.full.ack_deadline;
  REQUIRE(deadline);
  window_set_fullscreen(&f.w, true);  // newer intent waiting behind the silent toggle
  cocoa_full_timeout(&f.w, deadline - 1);
  run_posted();
  EXPECT_EQ(f.native.toggles, 1);
  cocoa_full_timeout(&f.w, deadline);
  EXPECT_EQ(f.native.toggles, 1);  // never from the timeout itself
  run_posted();
  EXPECT_EQ(f.native.toggles, 2);

  deadline = f.w.full.ack_deadline;
  cocoa_full_timeout(&f.w, deadline - 100'000'000);
  [f.w.delegate windowWillEnterFullScreen:f.note(NSWindowWillEnterFullScreenNotification)];
  window_set_fullscreen(&f.w, true);
  cocoa_full_timeout(&f.w, deadline + 1'000'000'000);
  run_posted();
  EXPECT_EQ(f.native.toggles, 2);
  f.native.styleMask = NSWindowStyleMaskFullScreen;
  [f.w.delegate windowDidEnterFullScreen:f.note(NSWindowDidEnterFullScreenNotification)];
  run_posted();
  EXPECT_EQ(f.native.toggles, 2);
}

static bool caption_hierarchy_hits(NSButton* button) {
  if (!button) return false;
  NSView* root = button;
  while (root.superview) root = root.superview;
  NSRect r = button.bounds;
  CGFloat bottom = button.isFlipped ? NSMaxY(r) - 1 : NSMinY(r) + 1;
  const CGFloat ys[] = {NSMidY(r), bottom};
  for (CGFloat y : ys) {
    NSPoint p = [button convertPoint:NSMakePoint(NSMidX(r), y) toView:root.superview];
    NSView* hit = [root hitTest:p];  // hitTest: takes its superview's coordinates
    if (hit != button && ![hit isDescendantOf:button]) return false;
  }
  return true;
}

static NSRect caption_button_from_top(NSButton* button) {
  NSRect rect = [button convertRect:button.bounds toView:nil];
  rect.origin.y = NSHeight(button.window.frame) - NSMaxY(rect);
  return rect;
}

TEST(platform_cocoa_title_bar_switch_and_regions) {
  if (!ready()) return;
  Recorder app;
  Window* w = window_create({.width = 400, .height = 200, .title_bar = TitleBar::Auto}, &app);
  REQUIRE(w);
  w->shown = true;  // deliver notifications without ordering the window on screen
  EXPECT(window_frame(w).title_bar == TitleBar::Custom);
  NSRect outer = w->nswindow.frame;
  const int heights[] = {40, 80};
  for (int h : heights) {
    HitRegion region{{0, 0, 400, (f32)h}, HitArea::Caption};
    window_set_hit_regions(w, {&region, 1});
    run_posted();
    [w->nswindow layoutIfNeeded];
    for (const auto& light : w->lights) {
      EXPECT(light.button && light.original.hidden);
      if (!light.button) continue;
      EXPECT(light.button.target == w->nswindow && caption_hierarchy_hits(light.button));
      NSRect r = [w->view convertRect:light.button.bounds fromView:light.button];
      EXPECT_NEAR(NSMidY(r), h / 2, 1);
    }
    iw::Rect buttons = window_frame(w).system_buttons;
    EXPECT(!buttons.empty() && fabsf((buttons.y0 + buttons.y1) / 2 - h / 2) < 1);
  }
  iw::Rect buttons = window_frame(w).system_buttons;
  app.events.clear();
  window_set_title_bar(w, TitleBar::System);
  EXPECT(window_frame(w).title_bar == TitleBar::Custom && app.events.empty());
  run_posted();
  EXPECT(NSEqualRects(outer, w->nswindow.frame));
  EXPECT(window_frame(w).system_buttons.empty() && window_frame(w).title_bar == TitleBar::System);
  Window* system = window_create({.width = 400, .height = 200, .title_bar = TitleBar::System}, &app);
  if (!system) {
    close(w);
    REQUIRE(system);
  }
  [w->nswindow layoutIfNeeded];
  [system->nswindow layoutIfNeeded];
  EXPECT(w->nswindow.titleVisibility == system->nswindow.titleVisibility);
  EXPECT(w->nswindow.titlebarAppearsTransparent == system->nswindow.titlebarAppearsTransparent);
  EXPECT_EQ(w->view.subviews.count, system->view.subviews.count);
  const NSWindowButton types[] = {NSWindowCloseButton, NSWindowMiniaturizeButton, NSWindowZoomButton};
  for (auto type : types) {
    NSButton* restored = [w->nswindow standardWindowButton:type];
    NSButton* untouched = [system->nswindow standardWindowButton:type];
    EXPECT(restored && untouched);
    EXPECT(!restored.hidden && caption_hierarchy_hits(restored));
    EXPECT(NSEqualRects(caption_button_from_top(restored), caption_button_from_top(untouched)));
  }
  close(system);
  bool resized = false, changed = false;
  for (const auto& event : app.events) {
    resized |= event.kind == EventKind::Resize;
    changed |= event.kind == EventKind::WindowState;
  }
  EXPECT(resized && changed);
  window_set_title_bar(w, TitleBar::Custom);
  run_posted();
  EXPECT(NSEqualRects(outer, w->nswindow.frame));
  EXPECT(window_frame(w).system_buttons == buttons);
  window_set_title_bar(w, TitleBar::System);
  close(w);
  run_posted();  // the queued command must not address the retired window
}

}  // namespace iw::test_platform_cocoa
