// platform: the OS-independent helpers of the backends (platform_util.h) on every OS, and the
// clipboard round trip through the public API where the OS allows it headless.
#include "test.h"
#include "platform/platform.h"
#include "platform/cocoa_titlebar_internal.h"
#include "platform/platform_util.h"

#include <stdio.h>
#include <stdlib.h>

namespace iw::test_platform {

using namespace iw::platform;
namespace pu = iw::platform::util;

Slice<const u8> bytes(Str s) { return {(const u8*)s.ptr, s.len()}; }
Str as_str(Slice<const u8> b) { return Str((const char*)b.data, b.len); }

TEST(platform_cocoa_titlebar_fullscreen_requests) {
  cocoa_detail::FullscreenRequest request;
  bool full = false;
  int toggles = 0;
  auto dispatch = [&] { if (request.take_toggle(full, true, 0)) ++toggles; };
  EXPECT(request.request(true));
  EXPECT(!request.request(false));
  dispatch();
  EXPECT_EQ(toggles, 0);  // both requests arrived before the posted command ran
  EXPECT(request.request(true));
  dispatch();
  EXPECT_EQ(toggles, 1);
  EXPECT(!request.request(false));
  EXPECT(!request.finished(false));  // a stale exit must not release an in-flight entry
  dispatch();  // the style bit is still clear during entry
  EXPECT_EQ(toggles, 1);
  full = true;
  EXPECT(request.finished(true));
  dispatch();
  EXPECT_EQ(toggles, 2);
  full = false;
  EXPECT(!request.finished(false));
  dispatch();
  EXPECT_EQ(toggles, 2);

  request.started(true);  // the native green button started an entry
  EXPECT(!request.request(false));
  EXPECT(!request.request(true));  // a newer, explicit request supersedes the first
  EXPECT(request.finished(true));  // entry failed; still windowed
  dispatch();
  EXPECT_EQ(toggles, 3);
  EXPECT(!request.finished(true));  // a second failure without a new request must not spin
  dispatch();
  EXPECT_EQ(toggles, 3);
}

struct CaptionClickRecorder {
  HitRegion regions[2] = {{{0, 0, 400, 40}, HitArea::Caption}, {{120, 0, 200, 40}, HitArea::Client}};
  cocoa_detail::CaptionPress press;
  int downs = 0, ups = 0, drags = 0, queued = 0, minimizes = 0;
  void down(f32 x, int clicks, bool windowed_caption = true) {
    press.down(windowed_caption && press.hit({regions, 2}, {x, 8}, 0), clicks, [&] { ++downs; }, [&] { ++drags; });
  }
  void up(f32 x, int clicks) {
    press.up(press.hit({regions, 2}, {x, 8}, 0), clicks, [&] { ++ups; }, [&] { ++queued; });
  }
  void drain() { minimizes += queued; queued = 0; }
};

TEST(platform_cocoa_titlebar_private_pointer_route) {
  CaptionClickRecorder r;
  r.down(150, 1);
  r.up(100, 1);  // the client owns the release, even over the caption
  EXPECT(r.downs == 1 && r.ups == 1 && r.drags == 0);
  r.down(100, 1);
  r.up(150, 1);
  EXPECT(r.downs == 1 && r.ups == 1 && r.drags == 1);
  r.down(100, 2);
  r.up(100, 2);
  r.drain();
  EXPECT_EQ(r.minimizes, 0);  // the first release didn't qualify
  r.down(100, 1);  // AppKit may not deliver the up after a native drag handoff
  int drags = r.drags;
  r.down(100, 2);
  r.up(100, 2);
  r.drain();
  EXPECT(r.drags == drags && r.minimizes == 1);
  r.down(100, 1);
  r.up(100, 1);
  r.down(100, 2);
  r.up(150, 2);
  r.down(100, 1);
  r.up(100, 1);
  r.down(100, 2);
  r.press.cancel();  // drag or focus loss while held
  r.up(100, 2);
  r.drain();
  EXPECT(r.downs == 1 && r.ups == 1 && r.minimizes == 1);
}

TEST(platform_cocoa_titlebar_second_release) {
  const int releases[] = {0, 2};
  for (int release : releases) {
    CaptionClickRecorder r;
    r.down(100, 1);
    r.up(100, 1);
    r.down(100, 2);
    r.drain();
    EXPECT_EQ(r.minimizes, 0);
    r.up(100, release);
    r.drain();
    EXPECT_EQ(r.minimizes, release == 2 ? 1 : 0);
  }
}

TEST(platform_cocoa_titlebar_first_owner) {
  CaptionClickRecorder r;
  r.down(150, 1);
  r.regions[1].area = HitArea::Caption;  // the first client press dismisses its control
  r.up(150, 1);
  r.down(150, 2);
  r.up(150, 2);
  r.drain();
  EXPECT(r.downs == 1 && r.ups == 1);
  EXPECT_EQ(r.minimizes, 0);
}

TEST(platform_cocoa_titlebar_ignored_fullscreen) {
  cocoa_detail::FullscreenRequest request;
  bool eligible = false, full = false;
  int toggles = 0;
  auto dispatch = [&] {
    if (!request.take_toggle(full, eligible, 0)) return;
    ++toggles;
    request.started(true);
    full = true;
    EXPECT(!request.finished(true));
  };
  if (request.request(true)) dispatch();
  CaptionClickRecorder r;
  r.down(100, 1, request.allows_caption(full));
  EXPECT_EQ(r.drags, 1);
  EXPECT_EQ(toggles, 0);
  eligible = true;
  if (request.request(true)) dispatch();
  dispatch();
  EXPECT_EQ(toggles, 1);
  EXPECT(full);
}

TEST(platform_cocoa_titlebar_unacknowledged_fullscreen) {
  cocoa_detail::FullscreenRequest request;
  CaptionClickRecorder r;
  REQUIRE(request.request(true) && request.take_toggle(false, true, 0));
  // No notification: an ignored toggle and an accepted one with a delayed will look identical.
  r.down(100, 1, request.allows_caption(false));
  EXPECT_EQ(r.drags, 1);
  EXPECT(!request.request(true) && !request.take_toggle(false, true, 0));
  request.started(true);
  r.down(100, 1, request.allows_caption(false));
  EXPECT(r.drags == 1 && r.downs == 1);
  EXPECT(!request.request(false));
  EXPECT(request.finished(true) && request.take_toggle(true, true, 0));  // reconcile the later exit
  EXPECT(!request.finished(false));
}

struct FullscreenClockRecorder {
  cocoa_detail::FullscreenRequest request;
  u64 now = 0;
  bool full = false;
  int toggles = 0, deadline_reads = 0;
  void drain() { if (request.take_toggle(full, true, now)) ++toggles; }
  void press(bool target) { if (request.request(target)) drain(); }
  void advance(u64 ms) {
    now = ms * 1'000'000;
    if (request.expire_if_ignored(now, [&] { ++deadline_reads; return full; }) && request.pending) drain();
  }
  void observe_bit(bool bit) {
    full = bit;
    request.observe(full);
  }
};

TEST(platform_cocoa_titlebar_timeout_new_press) {
  FullscreenClockRecorder r;
  r.press(true);
  CaptionClickRecorder caption;
  caption.down(100, 1, r.request.allows_caption(r.full));
  EXPECT_EQ(caption.drags, 1);
  r.advance(1999);
  EXPECT(r.request.transitioning());
  EXPECT_EQ(r.deadline_reads, 0);
  r.advance(2000);
  EXPECT(!r.request.transitioning());
  EXPECT_EQ(r.toggles, 1);  // the ignored attempt is not a new intent
  r.advance(3000);
  r.press(true);
  EXPECT_EQ(r.toggles, 2);
  r.advance(5000);
  r.advance(10000);
  EXPECT_EQ(r.toggles, 2);
  EXPECT_EQ(r.deadline_reads, 2);  // one check per silent send; no recurring wake
}

TEST(platform_cocoa_titlebar_timeout_latest_intent) {
  const bool targets[] = {false, true};
  for (bool target : targets) {
    FullscreenClockRecorder r;
    r.full = true;  // unchanged on exit is the set bit, not the clear bit
    r.press(false);
    r.advance(1800);
    r.press(!target);
    r.press(target);
    r.advance(1999);
    EXPECT_EQ(r.toggles, 1);
    r.advance(2000);
    EXPECT_EQ(r.toggles, target ? 1 : 2);  // only a newer, still-unsatisfied exit
    r.advance(4000);
    EXPECT_EQ(r.toggles, target ? 1 : 2);
  }
}

TEST(platform_cocoa_titlebar_timeout_late_will) {
  FullscreenClockRecorder r;
  r.press(true);
  r.advance(1900);
  r.request.started(true);
  r.press(true);
  r.advance(3000);
  r.press(false);
  EXPECT(r.request.transitioning() && !r.request.allows_caption(r.full));
  EXPECT_EQ(r.toggles, 1);
  EXPECT_EQ(r.deadline_reads, 0);
  r.full = true;
  REQUIRE(r.request.finished(true));
  r.drain();
  EXPECT_EQ(r.toggles, 2);  // exit only after did-enter
}

TEST(platform_cocoa_titlebar_timeout_changed_bit) {
  for (int reverted = 0; reverted < 2; ++reverted) {
    FullscreenClockRecorder r;
    r.press(true);
    r.advance(1900);
    if (reverted) {
      r.observe_bit(true);  // a frame read saw the bit change before the deadline
      r.full = false;
    } else {
      r.full = true;  // first seen when the deadline fires
    }
    r.press(!r.full);
    r.advance(3000);
    r.advance(6000);
    EXPECT(r.request.transitioning());
    EXPECT_EQ(r.toggles, 1);
    EXPECT_EQ(r.deadline_reads, reverted ? 0 : 1);
    r.full = true;
    REQUIRE(r.request.finished(true));
    r.drain();
    EXPECT_EQ(r.toggles, reverted ? 1 : 2);
  }
}

TEST(platform_maintenance_wakes_do_not_count_as_frames) {
  struct Probe : App {
    bool maintenance = true;
    u32 callbacks = 0;
    void on_event(Window*, const Event&) override {}
    bool handle_wake(Window*) override { return maintenance; }
    void on_frame(Window*) override { callbacks++; }
  } app;
  pu::FrameCounts counts;
  App* owner = &app;
  bool dead = false;
  counts.dispatch(nullptr, true, owner, dead);  // trim a covered window, without running a frame
  EXPECT_EQ(counts.frames, 0u);
  EXPECT_EQ(counts.wakes, 1u);
  EXPECT_EQ(app.callbacks, 0u);
  app.maintenance = false;
  counts.dispatch(nullptr, true, owner, dead);  // a timer needs a content frame
  EXPECT_EQ(counts.frames, 1u);
  EXPECT_EQ(counts.wakes, 2u);
  EXPECT_EQ(app.callbacks, 1u);
  counts.dispatch(nullptr, false, owner, dead);  // an explicit frame, not a timed wake
  EXPECT_EQ(counts.frames, 2u);
  EXPECT_EQ(counts.wakes, 2u);
  EXPECT_EQ(app.callbacks, 2u);
}

TEST(platform_timed_wake_revalidates_window_and_owner) {
  struct Probe : App {
    bool dead = false;
    App* owner = this;
    App* next = this;
    u32 callbacks = 0;
    void on_event(Window*, const Event&) override {}
    bool handle_wake(Window*) override {
      if (next == this) dead = true;  // window_destroy marks the window dead before the loop frees it
      else owner = next;
      return false;
    }
    void on_frame(Window*) override { callbacks++; }
  } app, replacement;
  pu::FrameCounts counts;
  counts.dispatch(nullptr, true, app.owner, app.dead);
  EXPECT_EQ(counts.wakes, 1u);
  EXPECT_EQ(counts.frames, 0u);
  EXPECT_EQ(app.callbacks, 0u);

  app.dead = false;
  app.next = &replacement;  // neither owner should receive the other one's wake
  counts.dispatch(nullptr, true, app.owner, app.dead);
  EXPECT_EQ(counts.wakes, 2u);
  EXPECT_EQ(counts.frames, 0u);
  EXPECT_EQ(app.callbacks, 0u);
  EXPECT_EQ(replacement.callbacks, 0u);
}

TEST(platform_utf16_conversions) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  // "aé€😀": 1, 2, 3 and 4 UTF-8 bytes; the emoji is a surrogate pair.
  const u16 s[] = {'a', 0xE9, 0x20AC, 0xD83D, 0xDE00};
  Str u = pu::utf16_to_utf8(a, s, 5);
  EXPECT_EQ(u, "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");
  usize n = 0;
  u16* back = pu::utf8_to_utf16(a, u, &n);
  REQUIRE_EQ(n, 5);
  for (usize i = 0; i < 5; i++) EXPECTF(back[i] == s[i], "unit %zu: %04x", i, back[i]);
  EXPECT_EQ(back[5], 0);
  // Unpaired surrogates become U+FFFD; a NUL ends the text.
  const u16 bad[] = {0xD83D, 'x', 0xDE00, 0xD800};
  EXPECT_EQ(pu::utf16_to_utf8(a, bad, 4), "\xEF\xBF\xBDx\xEF\xBF\xBD\xEF\xBF\xBD");
  const u16 nul[] = {'a', 'b', 0, 'c'};
  EXPECT_EQ(pu::utf16_to_utf8(a, nul, 4), "ab");
  EXPECT_EQ(pu::utf16_to_utf8(a, s, 0), "");
  // Invalid UTF-8 becomes U+FFFD.
  u16* w = pu::utf8_to_utf16(a, Str("a\xFF" "b"), &n);
  REQUIRE_EQ(n, 3);
  EXPECT_EQ(w[1], 0xFFFD);
  // Offsets: UTF-16 units to UTF-8 bytes and back.
  EXPECT_EQ(pu::utf8_offset_of_utf16(s, 5, 0), 0);
  EXPECT_EQ(pu::utf8_offset_of_utf16(s, 5, 2), 3);
  EXPECT_EQ(pu::utf8_offset_of_utf16(s, 5, 3), 6);
  EXPECT_EQ(pu::utf8_offset_of_utf16(s, 5, 4), 6);  // inside the pair: before it
  EXPECT_EQ(pu::utf8_offset_of_utf16(s, 5, 5), 10);
  EXPECT_EQ(pu::utf8_offset_of_utf16(s, 5, 99), 10);
  EXPECT_EQ(pu::utf16_offset_of_utf8(u, 3), 2);
  EXPECT_EQ(pu::utf16_offset_of_utf8(u, 10), 5);
  EXPECT_EQ(pu::utf16_offset_of_utf8(u, 6), 3);
}

TEST(platform_text_normalization) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  Str plain = "no carriage returns\n";
  EXPECT(pu::normalize_newlines(a, plain).ptr == plain.ptr);
  EXPECT_EQ(pu::normalize_newlines(a, "a\r\nb\rc\nd\r"), "a\nb\nc\nd\n");
  EXPECT_EQ(pu::normalize_newlines(a, "\r\r\n"), "\n\n");
  EXPECT_EQ(pu::lf_to_crlf(a, "a\nb\r\nc\n"), "a\r\nb\r\nc\r\n");
  EXPECT_EQ(pu::lf_to_crlf(a, "\n"), "\r\n");
  EXPECT(pu::lf_to_crlf(a, plain).len() == plain.len() + 1);
  Str valid = "caf\xC3\xA9";
  EXPECT(pu::sanitize_utf8(a, valid).ptr == valid.ptr);
  EXPECT_EQ(pu::sanitize_utf8(a, Str("ok\0\0", 4)), "ok");
  EXPECT_EQ(pu::sanitize_utf8(a, Str("a\xC3(b\xF0\x9F")), "a\xEF\xBF\xBD(b\xEF\xBF\xBD\xEF\xBF\xBD");
  EXPECT_EQ(pu::latin1_to_utf8(a, Str("caf\xE9 \xFF")), "caf\xC3\xA9 \xC3\xBF");
}

TEST(platform_html_charsets) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  EXPECT_EQ(pu::html_to_utf8(a, bytes("\xEF\xBB\xBF<b>x</b>")), "<b>x</b>");
  EXPECT_EQ(pu::html_to_utf8(a, bytes(Str("\xFF\xFE<\0b\0>\0\xE9\0", 10))), "<b>\xC3\xA9");
  EXPECT_EQ(pu::html_to_utf8(a, bytes(Str("\xFE\xFF\0<\0i\0>", 8))), "<i>");
  EXPECT_EQ(pu::html_to_utf8(a, bytes(Str("<\0p\0>\0", 6))), "<p>");  // UTF-16LE without a BOM
  EXPECT_EQ(pu::html_to_utf8(a, bytes("<meta charset=\"utf-8\"><p>\xE6\x97\xA5</p>")), "<meta charset=\"utf-8\"><p>\xE6\x97\xA5</p>");
  EXPECT_EQ(pu::strip_meta_charset("<meta charset=\"utf-8\"><p>x</p>"), "<p>x</p>");
  EXPECT_EQ(pu::strip_meta_charset("  <META CHARSET='utf-8'><b>y</b>"), "<b>y</b>");
  EXPECT_EQ(pu::strip_meta_charset("<p>no meta</p>"), "<p>no meta</p>");
  EXPECT_EQ(pu::strip_meta_charset("<meta name=\"x\"><p>z</p>"), "<meta name=\"x\"><p>z</p>");
}

TEST(platform_url_schemes) {
  EXPECT(pu::has_url_scheme("https://example.com") && pu::has_url_scheme("mailto:a@b.c") && pu::has_url_scheme("x-app+1.0:z"));
  EXPECT(pu::has_url_scheme("file:///tmp/x"));
  EXPECT(!pu::has_url_scheme("1http://x") && !pu::has_url_scheme("c:/x") && !pu::has_url_scheme("C:\\Windows\\notepad.exe"));
  EXPECT(!pu::has_url_scheme("http") && !pu::has_url_scheme("") && !pu::has_url_scheme("/usr/bin/env") && !pu::has_url_scheme(":x"));
}

TEST(platform_cf_html_round_trip) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  Str frag = "<p>K\xC3\xA4se <b>\xE6\x97\xA5\xE6\x9C\xAC</b> \xF0\x9F\x98\x80</p>";
  Str enc = pu::cf_html_encode(a, frag);
  EXPECT(starts_with(enc, "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:"));
  // The offsets are byte offsets into the UTF-8 data.
  isize sf = find(enc, Str("StartFragment:")), ef = find(enc, Str("EndFragment:"));
  REQUIRE(sf > 0 && ef > 0);
  usize start = (usize)strtoull(enc.ptr + sf + 14, nullptr, 10), end = (usize)strtoull(enc.ptr + ef + 12, nullptr, 10);
  EXPECT_EQ(sub(enc, start, end - start), frag);
  EXPECT(ends_with(sub(enc, 0, start), "<!--StartFragment-->"));
  EXPECT(starts_with(sub(enc, end), "<!--EndFragment-->"));
  isize eh = find(enc, Str("EndHTML:"));
  EXPECT_EQ((usize)strtoull(enc.ptr + eh + 8, nullptr, 10), enc.len());
  pu::CfHtml d;
  REQUIRE(pu::cf_html_decode(enc, &d));
  EXPECT_EQ(d.fragment, frag);
  EXPECT(starts_with(d.html, "<html>") && ends_with(d.html, "</html>"));
  // With a source URL and the NUL the clipboard data ends with.
  Str with_url = pu::cf_html_encode(a, "x", "https://example.com/a?b=c");
  String z(with_url);
  z.append(Str("\0\0", 2));
  EXPECT(pu::cf_html_decode(Str(z.c_str(), z.len()), &d));
  EXPECT_EQ(d.fragment, "x");
  EXPECT_EQ(d.source_url, "https://example.com/a?b=c");
  EXPECT_EQ(pu::cf_html_encode(a, "").len(), 105 + 36 + 36);
}

TEST(platform_cf_html_encode_rejects_header_injection) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  pu::CfHtml d;
  // CRLF attempting to forge StartFragment or StartHTML/EndHTML headers.
  {
    Str enc = pu::cf_html_encode(a, "<b>hi</b>", "https://example.com/\r\nStartFragment:0000000000");
    EXPECT(starts_with(enc, "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:"));
    EXPECT(find(enc, Str("SourceURL:")) < 0);
    isize sf = find(enc, Str("StartFragment:"));
    REQUIRE(sf > 0);
    EXPECT(find(enc, Str("StartFragment:"), (usize)sf + 1) < 0);
    REQUIRE(pu::cf_html_decode(enc, &d));
    EXPECT_EQ(d.fragment, "<b>hi</b>");
    EXPECT_EQ(d.source_url, "");
    EXPECT(starts_with(d.html, "<html>") && ends_with(d.html, "</html>"));
  }
  {
    Str enc = pu::cf_html_encode(a, "<p>ok</p>", "https://example.com/\r\nStartHTML:0000000000\r\nEndHTML:0000000011");
    EXPECT(find(enc, Str("SourceURL:")) < 0);
    REQUIRE(pu::cf_html_decode(enc, &d));
    EXPECT_EQ(d.fragment, "<p>ok</p>");
    EXPECT_EQ(d.source_url, "");
    EXPECT(starts_with(d.html, "<html>") && ends_with(d.html, "</html>"));
  }
  // Lone CR and lone LF in source_url.
  const Str bad_urls[] = {
      "https://example.com/a\rStartFragment:0000000000",
      "https://example.com/a\nStartFragment:0000000000",
  };
  for (Str bad : bad_urls) {
    Str enc = pu::cf_html_encode(a, "a", bad);
    EXPECT(find(enc, Str("SourceURL:")) < 0);
    REQUIRE(pu::cf_html_decode(enc, &d));
    EXPECT_EQ(d.fragment, "a");
    EXPECT_EQ(d.source_url, "");
  }
  // Embedded NUL must not truncate the encoded CF_HTML envelope or smuggle bytes after NUL.
  {
    Str nul_url("https://example.com/\0.evil.com", 30);
    Str enc = pu::cf_html_encode(a, "<i>ok</i>", nul_url);
    EXPECT(find(enc, '\0') < 0);
    EXPECT(find(enc, Str("SourceURL:")) < 0);
    REQUIRE(pu::cf_html_decode(enc, &d));
    EXPECT_EQ(d.fragment, "<i>ok</i>");
    EXPECT_EQ(d.source_url, "");
    EXPECT(starts_with(d.html, "<html>") && ends_with(d.html, "</html>"));
  }
}

TEST(platform_cf_html_decode_variants) {
  pu::CfHtml d;
  // Chrome: a document with the fragment between markers.
  Str chrome =
      "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:0000000194\r\nStartFragment:0000000141\r\nEndFragment:0000000158\r\n"
      "<html>\r\n<body>\r\n<!--StartFragment--><b>bold</b> plain<!--EndFragment-->\r\n</body>\r\n</html>";
  REQUIRE_EQ(chrome.len(), 194);
  REQUIRE(pu::cf_html_decode(chrome, &d));
  EXPECT_EQ(d.fragment, "<b>bold</b> plain");
  EXPECT(starts_with(d.html, "<html>") && ends_with(d.html, "</html>"));
  // Word: extra headers (StartSelection), a context document, markers with spaces and other case.
  Str word =
      "Version:1.0\r\nStartHTML:-1\r\nEndHTML:-1\r\nStartFragment:0000000999\r\nEndFragment:0000001999\r\n"
      "StartSelection:0000000999\r\nEndSelection:0000001999\r\n"
      "<html><body><!-- startfragment  --><p class=MsoNormal>Hello</p><!--EndFragment --></body></html>";
  REQUIRE(pu::cf_html_decode(word, &d));
  EXPECT_EQ(d.fragment, "<p class=MsoNormal>Hello</p>");
  EXPECT(starts_with(d.html, "<html><body>"));
  // Offsets counted in UTF-16 units by a buggy writer: the markers win.
  Str utf16_offsets =
      "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:0000000180\r\nStartFragment:0000000141\r\nEndFragment:0000000144\r\n"
      "<html>\r\n<body>\r\n<!--StartFragment-->\xC3\xA9\xC3\xA9\xC3\xA9<!--EndFragment-->\r\n</body>\r\n</html>";
  REQUIRE(pu::cf_html_decode(utf16_offsets, &d));
  EXPECT_EQ(d.fragment, "\xC3\xA9\xC3\xA9\xC3\xA9");
  // Valid offsets and no markers: the offsets.
  Str no_markers = "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:0000000119\r\nStartFragment:0000000111\r\nEndFragment:0000000112\r\n<html>X</html>";
  REQUIRE(pu::cf_html_decode(no_markers, &d));
  EXPECT_EQ(d.fragment, "X");
  EXPECT_EQ(d.html, "<html>X</html>");
  // Offsets past the end and no markers: the whole HTML after the header.
  Str broken = "Version:0.9\r\nStartHTML:0000000105\r\nEndHTML:0000099999\r\nStartFragment:0000090000\r\nEndFragment:0000099999\r\n<p>y</p>";
  REQUIRE(pu::cf_html_decode(broken, &d));
  EXPECT_EQ(d.fragment, "<p>y</p>");
  // Not CF_HTML.
  EXPECT(!pu::cf_html_decode("<p>just html</p>", &d));
  EXPECT(!pu::cf_html_decode("", &d));
}

TEST(platform_hdrop) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  Str paths[] = {"C:\\Users\\me\\a b.txt", "D:\\\xE6\x97\xA5\xE6\x9C\xAC\\\xF0\x9F\x98\x80.md"};
  Slice<const u8> enc = pu::hdrop_encode(a, {paths, 2});
  REQUIRE(enc.len > 20);
  EXPECT_EQ(enc[0], 20);   // pFiles
  EXPECT_EQ(enc[16], 1);   // fWide
  EXPECT_EQ(enc[enc.len - 1], 0);
  EXPECT_EQ(enc[enc.len - 2], 0);
  Slice<const Str> dec = pu::hdrop_paths(a, enc);
  REQUIRE_EQ(dec.len, 2);
  EXPECT_EQ(dec[0], paths[0]);
  EXPECT_EQ(dec[1], paths[1]);
  // ANSI lists (fWide = 0) and garbage.
  u8 ansi[20 + 12] = {20};
  memcpy(ansi + 20, "C:\\x\0D:\\\xE9\0\0", 11);
  dec = pu::hdrop_paths(a, {ansi, sizeof ansi});
  REQUIRE_EQ(dec.len, 2);
  EXPECT_EQ(dec[0], "C:\\x");
  EXPECT_EQ(dec[1], "D:\\\xC3\xA9");
  EXPECT_EQ(pu::hdrop_paths(a, {ansi, 10}).len, 0);
  u8 bad_offset[24] = {200};
  EXPECT_EQ(pu::hdrop_paths(a, {bad_offset, sizeof bad_offset}).len, 0);
}

TEST(platform_checksums) {
  Str s = "123456789";
  EXPECT_EQ(pu::crc32((const u8*)s.ptr, s.len()), 0xCBF43926u);
  Str w = "Wikipedia";
  EXPECT_EQ(pu::adler32((const u8*)w.ptr, w.len()), 0x11E60398u);
  // Incremental use matches one pass.
  EXPECT_EQ(pu::crc32((const u8*)s.ptr + 4, 5, pu::crc32((const u8*)s.ptr, 4)), 0xCBF43926u);
  EXPECT_EQ(pu::adler32((const u8*)w.ptr + 3, 6, pu::adler32((const u8*)w.ptr, 3)), 0x11E60398u);
}

u32 be32(const u8* p) { return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3]; }

// Decodes the PNGs png_encode_rgba writes (RGBA8, stored deflate blocks, filter 0), checking
// every CRC and the Adler-32.
bool decode_png(Slice<const u8> png, u32* w, u32* h, Array<u8>* rgba) {
  static const u8 kSig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  if (png.len < 8 || memcmp(png.data, kSig, 8) != 0) return false;
  Array<u8> z;
  usize i = 8;
  bool end = false;
  while (i + 12 <= png.len && !end) {
    u32 len = be32(png.data + i);
    if (i + 12 + len > png.len) return false;
    const u8* type = png.data + i + 4;
    if (pu::crc32(type, 4 + len) != be32(type + 4 + len)) return false;
    if (memcmp(type, "IHDR", 4) == 0) {
      *w = be32(type + 4);
      *h = be32(type + 8);
      if (type[12] != 8 || type[13] != 6) return false;
    } else if (memcmp(type, "IDAT", 4) == 0) {
      z.append(type + 4, len);
    } else if (memcmp(type, "IEND", 4) == 0) {
      end = true;
    }
    i += 12 + len;
  }
  if (!end || z.len < 6 || z[0] != 0x78 || (z[0] * 256 + z[1]) % 31 != 0) return false;
  Array<u8> raw;
  usize p = 2;
  for (bool final = false; !final;) {
    if (p + 5 > z.len) return false;
    final = z[p] & 1;
    if ((z[p] >> 1) & 3) return false;  // stored blocks only
    u32 n = z[p + 1] | (z[p + 2] << 8), nn = z[p + 3] | (z[p + 4] << 8);
    if ((n ^ 0xFFFF) != nn || p + 5 + n > z.len) return false;
    raw.append(z.data + p + 5, n);
    p += 5 + n;
  }
  if (p + 4 != z.len || be32(z.data + p) != pu::adler32(raw.data, raw.len)) return false;
  usize row = 1 + (usize)*w * 4;
  if (raw.len != row * *h) return false;
  rgba->clear();
  for (u32 y = 0; y < *h; y++) {
    if (raw[y * row] != 0) return false;
    rgba->append(raw.data + y * row + 1, *w * 4);
  }
  return true;
}

TEST(platform_png_encode) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  // 150 x 120: more than one stored block (65535 bytes), rows of a wider stride.
  u32 w = 150, h = 120;
  usize stride = w * 4 + 8;
  Array<u8> px;
  px.resize((u32)(stride * h));
  for (u32 y = 0; y < h; y++)
    for (u32 x = 0; x < w; x++) {
      u8* p = px.data + y * stride + x * 4;
      p[0] = (u8)x, p[1] = (u8)y, p[2] = (u8)(x ^ y), p[3] = (u8)(255 - x);
    }
  Slice<const u8> png = pu::png_encode_rgba(a, px.data, w, h, stride);
  u32 dw = 0, dh = 0;
  Array<u8> out;
  REQUIRE(decode_png(png, &dw, &dh, &out));
  REQUIRE(dw == w && dh == h);
  bool same = true;
  for (u32 y = 0; y < h && same; y++) same = memcmp(out.data + y * w * 4, px.data + y * stride, w * 4) == 0;
  EXPECT(same);
  // A 1 x 1 image.
  u8 one[4] = {1, 2, 3, 4};
  REQUIRE(decode_png(pu::png_encode_rgba(a, one, 1, 1, 4), &dw, &dh, &out));
  EXPECT(dw == 1 && dh == 1 && memcmp(out.data, one, 4) == 0);
}

// Builds a DIB: a header of hsize bytes (40, 108 or 124), extra bytes (masks, palette), pixels.
struct DibBuilder {
  Array<u8> b;
  void u16le(u32 v) {
    u8 t[2] = {(u8)v, (u8)(v >> 8)};
    b.append(t, 2);
  }
  void u32le(u32 v) {
    u8 t[4] = {(u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24)};
    b.append(t, 4);
  }
  void header(u32 hsize, i32 w, i32 h, u32 bpp, u32 comp, u32 clr_used = 0, const u32* masks = nullptr) {
    u32 start = b.len;
    u32le(hsize);
    u32le((u32)w);
    u32le((u32)h);
    u16le(1);
    u16le(bpp);
    u32le(comp);
    u32le(0);  // image size
    u32le(2835);
    u32le(2835);
    u32le(clr_used);
    u32le(0);
    if (hsize > 40)
      for (u32 i = 0; i < 4; i++) u32le(masks ? masks[i] : 0);
    while (b.len < start + hsize) b.push(0);
  }
  void raw(const u8* p, u32 n) { b.append(p, n); }
  Slice<const u8> slice() const { return {b.data, b.len}; }
};

// Decodes png and compares it with the expected RGBA pixels (top-down rows).
bool png_is(Slice<const u8> png, u32 w, u32 h, const u8* expected) {
  u32 dw = 0, dh = 0;
  Array<u8> out;
  if (!decode_png(png, &dw, &dh, &out) || dw != w || dh != h) return false;
  return memcmp(out.data, expected, (usize)w * h * 4) == 0;
}

TEST(platform_dib_to_png) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  // 24-bit, bottom-up, 3 x 2: rows padded to 12 bytes. Pixels are BGR.
  {
    DibBuilder d;
    d.header(40, 3, 2, 24, 0);
    const u8 rows[] = {/* bottom row */ 0, 0, 255, 0, 255, 0, 255, 0, 0, 0, 0, 0,
                       /* top row */ 255, 255, 255, 0, 0, 0, 128, 128, 128, 0, 0, 0};
    d.raw(rows, sizeof rows);
    const u8 want[] = {255, 255, 255, 255, 0, 0, 0, 255, 128, 128, 128, 255, 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255};
    EXPECT(png_is(pu::dib_to_png(a, d.slice()), 3, 2, want));
  }
  // 32-bit BI_RGB with all-zero alpha (what most apps write): opaque. Top-down (negative height).
  {
    DibBuilder d;
    d.header(40, 2, -1, 32, 0);
    const u8 px[] = {10, 20, 30, 0, 40, 50, 60, 0};
    d.raw(px, sizeof px);
    const u8 want[] = {30, 20, 10, 255, 60, 50, 40, 255};
    EXPECT(png_is(pu::dib_to_png(a, d.slice()), 2, 1, want));
  }
  // CF_DIBV5: BI_BITFIELDS with an alpha mask in the header, straight alpha kept.
  {
    DibBuilder d;
    const u32 masks[] = {0x00FF0000, 0x0000FF00, 0x000000FF, 0xFF000000};
    d.header(124, 2, 1, 32, 3, 0, masks);
    const u8 px[] = {0, 0, 255, 128, 255, 0, 0, 0};
    d.raw(px, sizeof px);
    const u8 want[] = {255, 0, 0, 128, 0, 0, 255, 0};
    EXPECT(png_is(pu::dib_to_png(a, d.slice()), 2, 1, want));
    // The same with the masks repeated after the V5 header, as some writers do.
    DibBuilder q;
    q.header(124, 2, 1, 32, 3, 0, masks);
    q.u32le(masks[0]);
    q.u32le(masks[1]);
    q.u32le(masks[2]);
    q.raw(px, sizeof px);
    EXPECT(png_is(pu::dib_to_png(a, q.slice()), 2, 1, want));
  }
  // 16-bit 5-6-5 with the masks after a 40-byte header.
  {
    DibBuilder d;
    d.header(40, 2, 1, 16, 3);
    d.u32le(0xF800);
    d.u32le(0x07E0);
    d.u32le(0x001F);
    const u8 px[] = {0x00, 0xF8, 0x1F, 0x00};  // red, blue
    d.raw(px, sizeof px);
    const u8 want[] = {255, 0, 0, 255, 0, 0, 255, 255};
    EXPECT(png_is(pu::dib_to_png(a, d.slice()), 2, 1, want));
  }
  // 8-bit and 1-bit palettes.
  {
    DibBuilder d;
    d.header(40, 3, 1, 8, 0, 2);
    const u8 pal[] = {0, 0, 255, 0, 255, 0, 0, 0};  // red, blue (BGRX)
    d.raw(pal, sizeof pal);
    const u8 px[] = {1, 0, 1, 0};
    d.raw(px, sizeof px);
    const u8 want[] = {0, 0, 255, 255, 255, 0, 0, 255, 0, 0, 255, 255};
    EXPECT(png_is(pu::dib_to_png(a, d.slice()), 3, 1, want));
    DibBuilder m;
    m.header(40, 10, 1, 1, 0);
    const u8 bw[] = {0, 0, 0, 0, 255, 255, 255, 0};
    m.raw(bw, sizeof bw);
    const u8 bits[] = {0xA0, 0x40, 0, 0};  // 1010 0000 01
    m.raw(bits, sizeof bits);
    u8 want_bits[40];
    const u8 on[10] = {1, 0, 1, 0, 0, 0, 0, 0, 0, 1};
    for (u32 i = 0; i < 10; i++) {
      memset(want_bits + i * 4, on[i] ? 255 : 0, 3);
      want_bits[i * 4 + 3] = 255;
    }
    EXPECT(png_is(pu::dib_to_png(a, m.slice()), 10, 1, want_bits));
  }
  // A BMP file: the same DIB after a 14-byte file header with the pixel offset.
  {
    DibBuilder f;
    const u8 file_header[14] = {'B', 'M', 0, 0, 0, 0, 0, 0, 0, 0, 14 + 40 + 2, 0, 0, 0};
    f.raw(file_header, 14);
    f.header(40, 1, 1, 24, 0);
    f.u16le(0xBEEF);  // a gap before the pixels
    const u8 px[] = {1, 2, 3, 0};
    f.raw(px, sizeof px);
    const u8 want[] = {3, 2, 1, 255};
    EXPECT(png_is(pu::bmp_to_png(a, f.slice()), 1, 1, want));
  }
  // BI_PNG carries a PNG; RLE and truncated data give nothing.
  {
    u8 one[4] = {9, 8, 7, 6};
    Slice<const u8> png = pu::png_encode_rgba(a, one, 1, 1, 4);
    DibBuilder d;
    d.header(40, 1, 1, 0, 5);
    d.raw(png.data, (u32)png.len);
    Slice<const u8> got = pu::dib_to_png(a, d.slice());
    EXPECT(got.len == png.len && memcmp(got.data, png.data, png.len) == 0);
    DibBuilder r;
    r.header(40, 4, 4, 8, 1);
    EXPECT_EQ(pu::dib_to_png(a, r.slice()).len, 0);
    DibBuilder t;
    t.header(40, 100, 100, 24, 0);
    const u8 few[10] = {};
    t.raw(few, sizeof few);
    EXPECT_EQ(pu::dib_to_png(a, t.slice()).len, 0);
    EXPECT_EQ(pu::dib_to_png(a, {few, 4}).len, 0);
  }
}

TEST(platform_dib_rejects_noncontiguous_bitfields) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  // 32-bit BI_BITFIELDS (40-byte header) with non-contiguous red mask 0x80000001 (v * 255 overflows u32).
  {
    DibBuilder d;
    d.header(40, 1, 1, 32, 3);
    d.u32le(0x80000001u);
    d.u32le(0x0000FF00u);
    d.u32le(0x000000FFu);
    d.u32le(0x80000001u);
    EXPECT_EQ(pu::dib_to_png(a, d.slice()).len, 0);
  }
  // 32-bit BI_BITFIELDS with non-contiguous green mask 0x00000101 (v = 257 -> truncated channel).
  {
    DibBuilder d;
    d.header(40, 1, 1, 32, 3);
    d.u32le(0x00FF0000u);
    d.u32le(0x00000101u);
    d.u32le(0x000000FFu);
    d.u32le(0x00000101u);
    EXPECT_EQ(pu::dib_to_png(a, d.slice()).len, 0);
  }
  // 16-bit BI_BITFIELDS with non-contiguous blue mask 0x0101.
  {
    DibBuilder d;
    d.header(40, 1, 1, 16, 3);
    d.u32le(0xF800u);
    d.u32le(0x0600u);
    d.u32le(0x0101u);
    const u8 px[4] = {0x01, 0x01, 0, 0};
    d.raw(px, sizeof px);
    EXPECT_EQ(pu::dib_to_png(a, d.slice()).len, 0);
  }
  // CF_DIBV5 (124-byte header) with non-contiguous alpha mask.
  {
    DibBuilder d;
    const u32 masks[] = {0x00FF0000u, 0x0000FF00u, 0x000000FFu, 0x80000001u};
    d.header(124, 1, 1, 32, 3, 0, masks);
    d.u32le(0x80000001u);
    EXPECT_EQ(pu::dib_to_png(a, d.slice()).len, 0);
  }
  // BI_ALPHABITFIELDS (comp = 6, 40-byte header) with non-contiguous alpha mask.
  {
    DibBuilder d;
    d.header(40, 1, 1, 32, 6);
    d.u32le(0x00FF0000u);
    d.u32le(0x0000FF00u);
    d.u32le(0x000000FFu);
    d.u32le(0x05000000u);
    d.u32le(0x05000000u);
    EXPECT_EQ(pu::dib_to_png(a, d.slice()).len, 0);
  }
  // BMP file carrying a non-contiguous BI_BITFIELDS DIB is also rejected.
  {
    DibBuilder f;
    const u8 file_header[14] = {'B', 'M', 0, 0, 0, 0, 0, 0, 0, 0, 14 + 40 + 12, 0, 0, 0};
    f.raw(file_header, 14);
    f.header(40, 1, 1, 32, 3);
    f.u32le(0x80000001u);
    f.u32le(0x0000FF00u);
    f.u32le(0x000000FFu);
    f.u32le(0x80000001u);
    EXPECT_EQ(pu::bmp_to_png(a, f.slice()).len, 0);
  }
  // Valid contiguous extreme masks (32-bit full mask, 1-bit high mask, zero mask) still decode cleanly.
  {
    DibBuilder d;
    d.header(40, 1, 1, 32, 3);
    d.u32le(0xFFFFFFFFu);
    d.u32le(0x80000000u);
    d.u32le(0u);
    d.u32le(0x80000000u);
    const u8 want[] = {128, 255, 0, 255};
    EXPECT(png_is(pu::dib_to_png(a, d.slice()), 1, 1, want));
  }
}

TEST(platform_uris) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  EXPECT_EQ(pu::percent_decode(a, "a%20b%2Fc%zz%4"), "a b/c%zz%4");
  EXPECT_EQ(pu::file_uri(a, "/home/me/a b#\xC3\xA9.txt"), "file:///home/me/a%20b%23%C3%A9.txt");
  EXPECT_EQ(pu::file_uri(a, "C:\\Users\\me\\x.md"), "file:///C:/Users/me/x.md");
  EXPECT_EQ(pu::file_uri_path(a, "file:///home/me/a%20b%23%C3%A9.txt"), "/home/me/a b#\xC3\xA9.txt");
  EXPECT_EQ(pu::file_uri_path(a, "FILE://localhost/tmp/x"), "/tmp/x");
  EXPECT_EQ(pu::file_uri_path(a, "file:/tmp/y"), "/tmp/y");
  EXPECT_EQ(pu::file_uri_path(a, "file://otherhost/tmp/x"), "");
  EXPECT_EQ(pu::file_uri_path(a, "https://example.com/"), "");
  EXPECT_EQ(pu::file_uri_path(a, "file:///C:/Users/me/x.md"), "C:/Users/me/x.md");
  EXPECT_EQ(pu::file_uri_path(a, "file:///tmp/frag#x"), "/tmp/frag");
  Str list = "# comment\r\nfile:///a/1.txt\r\nhttps://example.com/\r\n\r\nfile:///b/two%20words\nfile:///c";
  Slice<const Str> paths = pu::uri_list_paths(a, list);
  REQUIRE_EQ(paths.len, 3);
  EXPECT_EQ(paths[0], "/a/1.txt");
  EXPECT_EQ(paths[1], "/b/two words");
  EXPECT_EQ(paths[2], "/c");
  Str enc = pu::uri_list_encode(a, paths);
  EXPECT_EQ(enc, "file:///a/1.txt\r\nfile:///b/two%20words\r\nfile:///c\r\n");
  Slice<const Str> again = pu::uri_list_paths(a, enc);
  REQUIRE_EQ(again.len, 3);
  EXPECT_EQ(again[1], "/b/two words");
}

TEST(platform_uris_nul_and_edge_cases) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  // Embedded NUL via %00 or literal NUL byte must be rejected.
  EXPECT_EQ(pu::file_uri_path(a, "file:///tmp/safe%00.txt"), "");
  EXPECT_EQ(pu::file_uri_path(a, "file://localhost/tmp/a%00b"), "");
  EXPECT_EQ(pu::file_uri_path(a, "file:////server/share/a%00b"), "");
  EXPECT_EQ(pu::file_uri_path(a, "file:///C:/dir/%00x.txt"), "");
  EXPECT_EQ(pu::file_uri_path(a, Str("file:///tmp/safe\0.txt", 21)), "");
  // Percent-encoded "%00" (%2500) decodes to literal "%00" with no NUL byte and stays valid.
  EXPECT_EQ(pu::file_uri_path(a, "file:///tmp/ok%2500.txt"), "/tmp/ok%00.txt");
  // Non-drive colon filename under root stays absolute; Windows drive root and subpath still normalize.
  EXPECT_EQ(pu::file_uri_path(a, "file:///a:b"), "/a:b");
  EXPECT_EQ(pu::file_uri_path(a, "file:///C:"), "C:");
  EXPECT_EQ(pu::file_uri_path(a, "file:///C:/dir/a.txt"), "C:/dir/a.txt");
  // RFC 8089 E.3.2 4-slash UNC form round-trips while non-local authorities remain rejected.
  Str unc = pu::file_uri(a, "\\\\server\\share\\a b");
  EXPECT_EQ(unc, "file:////server/share/a%20b");
  EXPECT_EQ(pu::file_uri_path(a, unc), "//server/share/a b");
  EXPECT_EQ(pu::file_uri_path(a, "file://otherhost/tmp/x"), "");
  // uri_list_paths drops entries containing %00 while keeping valid neighbors.
  Slice<const Str> paths = pu::uri_list_paths(a, "file:///a/ok.txt\r\nfile:///a/bad%00.txt\r\nfile:///b/ok.txt\r\n");
  REQUIRE_EQ(paths.len, 2);
  EXPECT_EQ(paths[0], "/a/ok.txt");
  EXPECT_EQ(paths[1], "/b/ok.txt");
}

// How file managers mark cut files: Explorer's Preferred DropEffect, GNOME's copied-files, KDE's.
TEST(platform_cut_files_formats) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  EXPECT_EQ(pu::preferred_effect_encode(DropCopy), 5u);  // DROPEFFECT_COPY | DROPEFFECT_LINK, as Explorer
  EXPECT_EQ(pu::preferred_effect_encode(DropMove), 2u);
  EXPECT_EQ(pu::preferred_effect_encode(DropLink), 4u);
  auto parse = [&](u32 v, usize n = 4) { return pu::preferred_effect_parse({(const u8*)&v, n}); };
  EXPECT_EQ(parse(5), DropCopy);
  EXPECT_EQ(parse(2), DropMove);
  EXPECT_EQ(parse(3), DropCopy);  // a copy when allowed
  EXPECT_EQ(parse(6), DropMove);
  EXPECT_EQ(parse(4), DropLink);
  EXPECT_EQ(parse(0), DropCopy);
  EXPECT_EQ(parse(2, 2), DropCopy);  // short data

  Str paths[] = {"/a/1.txt", "/b/two words"};
  Str cut = pu::gnome_copied_files_encode(a, {paths, 2}, DropMove);
  EXPECT_EQ(cut, "cut\nfile:///a/1.txt\nfile:///b/two%20words");
  EXPECT_EQ(pu::gnome_copied_files_encode(a, {paths, 1}, DropCopy), "copy\nfile:///a/1.txt");
  EXPECT_EQ(pu::gnome_copied_files_encode(a, {paths, 1}, DropLink), "copy\nfile:///a/1.txt");
  DropEffect e = DropNone;
  Slice<const Str> back = pu::gnome_copied_files_parse(a, cut, &e);
  EXPECT_EQ(e, DropMove);
  REQUIRE_EQ(back.len, 2);
  EXPECT_EQ(back[1], "/b/two words");
  back = pu::gnome_copied_files_parse(a, Str("copy\r\nfile:///x\r\n\0", 19), &e);
  EXPECT_EQ(e, DropCopy);
  REQUIRE_EQ(back.len, 1);
  EXPECT_EQ(back[0], "/x");
  back = pu::gnome_copied_files_parse(a, "cut", &e);
  EXPECT(e == DropMove && !back.len);
  back = pu::gnome_copied_files_parse(a, "move\nfile:///x", &e);
  EXPECT(e == DropCopy && back.len == 1);
  back = pu::gnome_copied_files_parse(a, "", &e);
  EXPECT(e == DropCopy && !back.len);

  EXPECT(pu::kde_cut_selection({(const u8*)"1", 1}));
  EXPECT(!pu::kde_cut_selection({(const u8*)"0", 1}));
  EXPECT(!pu::kde_cut_selection({}));
}

TEST(platform_ime_text) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  // "にほんご" as two clauses: the first converted, the second the target; caret after it.
  const u32 cps[] = {0x65E5, 0x672C, 0x8A9E, 0x3054};
  const ImeStyle st[] = {ImeStyle::Converted, ImeStyle::Converted, ImeStyle::Target, ImeStyle::Target};
  pu::ImeText t = pu::ime_text(a, cps, st, 4, 2);
  EXPECT_EQ(t.text, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\x94");
  EXPECT_EQ(t.caret, 6);
  REQUIRE_EQ(t.segments.len, 2);
  EXPECT(t.segments[0].start == 0 && t.segments[0].end == 6 && t.segments[0].style == ImeStyle::Converted);
  EXPECT(t.segments[1].start == 6 && t.segments[1].end == 12 && t.segments[1].style == ImeStyle::Target);
  t = pu::ime_text(a, cps, nullptr, 4, 99);
  EXPECT_EQ(t.caret, 12);
  REQUIRE_EQ(t.segments.len, 1);
  EXPECT(t.segments[0].end == 12 && t.segments[0].style == ImeStyle::Input);
  t = pu::ime_text(a, cps, nullptr, 0, 0);
  EXPECT(t.text.len() == 0 && t.caret == 0 && t.segments.len == 0);
  // UTF-16 with a surrogate pair: styles per unit, the caret as a UTF-16 offset.
  const u16 s[] = {'k', 0xD83D, 0xDE00, 'a'};
  const ImeStyle s16[] = {ImeStyle::Input, ImeStyle::Target, ImeStyle::Target, ImeStyle::Input};
  t = pu::ime_text_utf16(a, s, s16, 4, 3);
  EXPECT_EQ(t.text, "k\xF0\x9F\x98\x80" "a");
  EXPECT_EQ(t.caret, 5);
  REQUIRE_EQ(t.segments.len, 3);
  EXPECT(t.segments[1].start == 1 && t.segments[1].end == 5 && t.segments[1].style == ImeStyle::Target);
  // IMM attributes and XIM feedback.
  EXPECT(pu::ime_style_of_imm_attr(0) == ImeStyle::Input);
  EXPECT(pu::ime_style_of_imm_attr(1) == ImeStyle::Target);
  EXPECT(pu::ime_style_of_imm_attr(2) == ImeStyle::Converted);
  EXPECT(pu::ime_style_of_imm_attr(3) == ImeStyle::Target);
  EXPECT(pu::ime_style_of_imm_attr(5) == ImeStyle::Converted);
  EXPECT(pu::ime_style_of_xim_feedback(1) == ImeStyle::Target);       // XIMReverse
  EXPECT(pu::ime_style_of_xim_feedback(2) == ImeStyle::Input);        // XIMUnderline
  EXPECT(pu::ime_style_of_xim_feedback(2 | 4) == ImeStyle::Target);   // XIMHighlight
  EXPECT(pu::ime_style_of_xim_feedback(0) == ImeStyle::Input);
}

TEST(platform_ime_committed_filters_controls) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  // Text without control characters is the argument itself: no copy.
  Str nihon = "\xE6\x97\xA5\xE6\x9C\xAC";  // 日本
  EXPECT(pu::ime_committed(a, nihon).ptr == nihon.ptr);
  EXPECT(pu::ime_committed(a, Str()).len() == 0);
  // The code points the Text events skip (below 32, and 127) leave; multibyte ones stay.
  EXPECT_EQ(pu::ime_committed(a, "a\tb\r\n\x7F" "\xE6\x97\xA5"), "ab\xE6\x97\xA5");
  EXPECT_EQ(pu::ime_committed(a, "\x01"), "");
}

TEST(platform_xim_preedit) {
  ArenaScope scope(scratch());
  pu::XimPreedit p;
  const u32 ka[] = {0x304B};  // か
  const unsigned long ul[] = {2, 2, 2};
  p.draw(1, 0, 0, ka, ul, 1);
  EXPECT_EQ(p.text(scratch()).text, "\xE3\x81\x8B");
  EXPECT_EQ(p.caret, 1);
  const u32 kana[] = {0x304B, 0x306A};  // かな replaces か
  p.draw(2, 0, 1, kana, ul, 2);
  EXPECT_EQ(p.chars.len, 2);
  // Highlight only: the second character becomes the target (XIMReverse).
  const unsigned long rev[] = {1};
  p.draw(2, 1, 0, nullptr, rev, 1);
  pu::ImeText t = p.text(scratch());
  REQUIRE_EQ(t.segments.len, 2);
  EXPECT(t.segments[1].style == ImeStyle::Target && t.segments[1].start == 3);
  EXPECT_EQ(t.caret, 6);
  // Deletion (no text), caret moves, clamping.
  p.draw(5, 0, 1, nullptr, nullptr, 0);
  EXPECT_EQ(p.chars.len, 1);
  EXPECT_EQ(p.caret, 1);
  EXPECT_EQ(p.move_caret(0, 1), 0);   // XIMBackwardChar
  EXPECT_EQ(p.move_caret(0, 1), 0);
  EXPECT_EQ(p.move_caret(0, 9), 1);   // XIMLineEnd
  EXPECT_EQ(p.move_caret(0, 10), 0);  // XIMAbsolutePosition
  EXPECT_EQ(p.move_caret(7, 10), 1);
  p.draw(0, 9, 9, nullptr, nullptr, 0);  // out of range: nothing to delete
  EXPECT_EQ(p.chars.len, 1);
  p.clear();
  EXPECT(p.chars.len == 0 && p.caret == 0);
}

TEST(platform_xdnd_messages) {
  long enter[5] = {0x1234, (5L << 24) | 1, 11, 12, 13};
  pu::XdndEnter e = pu::xdnd_parse_enter(enter);
  EXPECT_EQ(e.source, 0x1234);
  EXPECT_EQ(e.version, 5);
  EXPECT(e.more_types);
  EXPECT(e.types[0] == 11 && e.types[2] == 13);
  enter[1] = 3L << 24;
  EXPECT(!pu::xdnd_parse_enter(enter).more_types);
  long pos[5] = {0x99, 0, (1919L << 16) | 1079, 4242, 77};
  pu::XdndPosition p = pu::xdnd_parse_position(pos);
  EXPECT(p.source == 0x99 && p.x == 1919 && p.y == 1079 && p.time == 4242 && p.action == 77);
  long st[5];
  pu::xdnd_status(st, 0x55, true, 77);
  EXPECT(st[0] == 0x55 && (st[1] & 1) && (st[1] & 2) && st[2] == 0 && st[3] == 0 && st[4] == 77);
  pu::xdnd_status(st, 0x55, false, 77);
  EXPECT(!(st[1] & 1) && st[4] == 0);
  long fin[5];
  pu::xdnd_finished(fin, 0x55, true, 78);
  EXPECT(fin[0] == 0x55 && fin[1] == 1 && fin[2] == 78);
  pu::xdnd_finished(fin, 0x55, false, 78);
  EXPECT(fin[1] == 0 && fin[2] == 0);
}

// The source's side round-trips through the target's parsers, and the target's answers through the
// source's.
TEST(platform_xdnd_source_messages) {
  unsigned long types[4] = {21, 22, 23, 24};
  long l[5];
  pu::xdnd_pack_enter(l, 0x77, 5, types, 4);
  pu::XdndEnter e = pu::xdnd_parse_enter(l);
  EXPECT(e.source == 0x77 && e.version == 5 && e.more_types);
  EXPECT(e.types[0] == 21 && e.types[1] == 22 && e.types[2] == 23);
  pu::xdnd_pack_enter(l, 0x77, 4, types, 2);
  e = pu::xdnd_parse_enter(l);
  EXPECT(e.version == 4 && !e.more_types && e.types[1] == 22 && e.types[2] == 0);
  pu::xdnd_pack_position(l, 0x77, 2559, 1439, 9999, 31);
  pu::XdndPosition p = pu::xdnd_parse_position(l);
  EXPECT(p.source == 0x77 && p.x == 2559 && p.y == 1439 && p.time == 9999 && p.action == 31);
  pu::xdnd_pack_leave(l, 0x77);
  EXPECT(l[0] == 0x77 && l[1] == 0 && l[4] == 0);
  pu::xdnd_pack_drop(l, 0x77, 4321);
  EXPECT(l[0] == 0x77 && l[1] == 0 && l[2] == 4321);

  pu::xdnd_status(l, 0x55, true, 77);
  pu::XdndReply r = pu::xdnd_parse_status(l);
  EXPECT(r.target == 0x55 && r.accept && r.action == 77);
  pu::xdnd_status(l, 0x55, false, 77);
  r = pu::xdnd_parse_status(l);
  EXPECT(r.target == 0x55 && !r.accept && r.action == 0);
  pu::xdnd_finished(l, 0x55, true, 78);
  r = pu::xdnd_parse_finished(l, 5, {});
  EXPECT(r.target == 0x55 && r.accept && r.action == 78);
  pu::xdnd_finished(l, 0x55, false, 78);
  EXPECT(!pu::xdnd_parse_finished(l, 5, {}).accept);
  // Before version 5 the last status speaks for the drop.
  pu::XdndReply last;
  last.target = 0x55;
  last.accept = true;
  last.action = 79;
  long old[5] = {0x55, 0, 0, 0, 0};
  r = pu::xdnd_parse_finished(old, 4, last);
  EXPECT(r.target == 0x55 && r.accept && r.action == 79);

  u8 all = DropCopy | DropMove | DropLink;
  EXPECT_EQ(pu::xdnd_source_effect(0, all), DropCopy);
  EXPECT_EQ(pu::xdnd_source_effect(ModShift, all), DropMove);
  EXPECT_EQ(pu::xdnd_source_effect(ModCtrl, all), DropCopy);
  EXPECT_EQ(pu::xdnd_source_effect(ModShift | ModCtrl, all), DropLink);
  EXPECT_EQ(pu::xdnd_source_effect(0, DropMove), DropMove);
  EXPECT_EQ(pu::xdnd_source_effect(ModShift | ModCtrl, DropCopy | DropMove), DropCopy);
  EXPECT_EQ(pu::xdnd_source_effect(ModShift, DropLink), DropLink);
  EXPECT_EQ(pu::xdnd_source_effect(ModShift, 0), DropNone);
}

Str joined(const char* const* argv) {
  static String s;
  s.clear();
  for (const char* const* p = argv; *p; p++) {
    if (p != argv) s.append(Str(" | "));
    s.append(cstr(*p));
  }
  return s.str();
}

TEST(platform_dialog_helpers) {
  ArenaScope scope(scratch());
  Arena& a = scratch();
  Slice<const Str> pats = pu::filter_patterns(a, " *.md; *.markdown ,*.txt  ");
  REQUIRE_EQ(pats.len, 3);
  EXPECT(pats[0] == "*.md" && pats[1] == "*.markdown" && pats[2] == "*.txt");
  FileFilter filters[] = {{"Markdown", "*.md;*.markdown"}, {"All files", "*"}};
  FileDialogDesc open = {.title = "Open notes", .folder = "/home/me", .filters = {filters, 2}, .multiple = true};
  EXPECT_EQ(joined(pu::zenity_argv(a, open)),
            "zenity | --file-selection | --multiple | --separator=\n | --title=Open notes | --filename=/home/me/ | "
            "--file-filter=Markdown | *.md *.markdown | --file-filter=All files | *");
  FileDialogDesc save = {.kind = FileDialogKind::Save, .folder = "/tmp/", .name = "a b.md", .filters = {filters, 1}};
  EXPECT_EQ(joined(pu::zenity_argv(a, save)),
            "zenity | --file-selection | --save | --confirm-overwrite | --filename=/tmp/a b.md | --file-filter=Markdown | *.md *.markdown");
  FileDialogDesc folder = {.kind = FileDialogKind::Folder};
  EXPECT_EQ(joined(pu::zenity_argv(a, folder)), "zenity | --file-selection | --directory");
  EXPECT_EQ(joined(pu::kdialog_argv(a, open, 0x2a00007)),
            "kdialog | --title | Open notes | --attach | 0x2a00007 | --getopenfilename | /home/me | "
            "*.md *.markdown|Markdown\n*|All files | --multiple | --separate-output");
  EXPECT_EQ(joined(pu::kdialog_argv(a, save, 0)), "kdialog | --getsavefilename | /tmp/a b.md | *.md *.markdown|Markdown");
  EXPECT_EQ(joined(pu::kdialog_argv(a, folder, 0)), "kdialog | --getexistingdirectory | .");
  Slice<const Str> out = pu::dialog_output_paths(a, "/a/b c.md\n/d/\xC3\xA9.txt\r\n\n");
  REQUIRE_EQ(out.len, 2);
  EXPECT(out[0] == "/a/b c.md" && out[1] == "/d/\xC3\xA9.txt");
  EXPECT_EQ(pu::dialog_output_paths(a, "").len, 0);
  Str dirs = "# comment\nXDG_DESKTOP_DIR=\"$HOME/Desktop\"\nXDG_DOCUMENTS_DIR=\"$HOME/My Docs/\"\nXDG_DOWNLOAD_DIR=\"/data/dl\"\n"
             "XDG_MUSIC_DIR=\"relative\"\n";
  EXPECT_EQ(pu::xdg_user_dir(a, dirs, "XDG_DOCUMENTS_DIR", "/home/me"), "/home/me/My Docs");
  EXPECT_EQ(pu::xdg_user_dir(a, dirs, "XDG_DOWNLOAD_DIR", "/home/me"), "/data/dl");
  EXPECT_EQ(pu::xdg_user_dir(a, dirs, "XDG_MUSIC_DIR", "/home/me"), "");
  EXPECT_EQ(pu::xdg_user_dir(a, dirs, "XDG_VIDEOS_DIR", "/home/me"), "");
  EXPECT_EQ(pu::pattern_extension("*.md"), "md");
  EXPECT_EQ(pu::pattern_extension("*.tar.gz"), "tar.gz");
  EXPECT_EQ(pu::pattern_extension("*.*"), "");
  EXPECT_EQ(pu::pattern_extension("*"), "");
}

TEST(platform_transfer_copy) {
  ArenaScope scope(scratch());
  Str files[] = {"/a", "/b"};
  u8 png[] = {1, 2, 3};
  u8 blob[] = {4, 5};
  CustomData custom[] = {{"application/x-test", {blob, 2}}};
  TransferData d = {.text = "t", .html = "<b>h</b>", .png = {png, 3}, .files = {files, 2}, .custom = {custom, 1}, .sensitive = true};
  EXPECT_EQ(d.formats(), FormatAll);
  EXPECT_EQ(TransferData{}.formats(), 0);
  TransferData c = pu::transfer_copy(scratch(), d);
  EXPECT(c.text == "t" && c.text.ptr != d.text.ptr);
  EXPECT(c.html == "<b>h</b>" && c.png.len == 3 && c.png.data != png && c.png[2] == 3);
  REQUIRE_EQ(c.files.len, 2);
  EXPECT(c.files[1] == "/b" && c.files[1].ptr != files[1].ptr);
  REQUIRE_EQ(c.custom.len, 1);
  EXPECT(c.custom[0].type == "application/x-test" && c.custom[0].bytes.len == 2 && c.custom[0].bytes[1] == 5);
  EXPECT(c.sensitive);
}

// The stored forms of the system theme: Windows' color layouts, GTK's and KDE's settings files,
// and the portal's values over what the files say.
TEST(platform_system_theme_values) {
  EXPECT_EQ(pu::color_from_abgr(0xFFD77800), rgb(0x0078D7));  // the DWM AccentColor of Windows blue
  EXPECT_EQ(pu::color_from_argb(0xC40078D7), rgb(0x0078D7));
  EXPECT_EQ(pu::gtk_theme_dark("Adwaita-dark"), 1);
  EXPECT_EQ(pu::gtk_theme_dark("Adwaita:dark"), 1);  // GTK_THEME's syntax
  EXPECT_EQ(pu::gtk_theme_dark("\"Yaru\""), 0);
  EXPECT_EQ(pu::gtk_theme_dark(" "), -1);

  // GTK: preferring dark wins and the first file that says something wins; not preferring dark
  // keeps a dark theme dark.
  pu::DesktopSettings s;
  pu::gtk_settings_ini("[Settings]\r\ngtk-theme-name=Adwaita\r\ngtk-application-prefer-dark-theme=true\r\n"
                       "gtk-enable-animations=0\r\n",
                       &s);
  EXPECT(s.dark == 1 && s.reduced_motion == 1);
  pu::gtk_settings_ini("[Settings]\ngtk-application-prefer-dark-theme=0\ngtk-enable-animations=1\n", &s);
  EXPECT(s.dark == 1 && s.reduced_motion == 1);
  pu::DesktopSettings t;
  pu::gtk_settings_ini("# comment\n[Other]\ngtk-theme-name=Adwaita\n[Settings]\ngtk-application-prefer-dark-theme=false\n"
                       "gtk-theme-name = Arc-Dark \n",
                       &t);
  EXPECT(t.dark == 1 && t.reduced_motion == -1);
  pu::DesktopSettings none;
  pu::gtk_settings_ini("[Settings]\ngtk-font-name=Cantarell 11\n", &none);
  EXPECT(none.dark == -1 && none.reduced_motion == -1);

  // KDE: the color scheme's window background, else its name; the accent; animations off.
  pu::DesktopSettings k;
  pu::kde_globals_ini("[General]\nColorScheme=BreezeLight\nAccentColor=61,174,233\n\n[Colors:Window]\n"
                      "BackgroundNormal=32,35,38\n[KDE]\nAnimationDurationFactor=0\n",
                      &k);
  EXPECT(k.dark == 1 && k.reduced_motion == 1);
  EXPECT_EQ(k.accent, rgb(0x3DAEE9));
  pu::DesktopSettings k2;
  pu::kde_globals_ini("[General]\nColorScheme=BreezeDark\nAccentColor=300,1,1\n[KDE]\nAnimationDurationFactor=0.5\n", &k2);
  EXPECT(k2.dark == 1 && k2.reduced_motion == 0 && !k2.accent.a);
  pu::DesktopSettings k3;
  pu::kde_globals_ini("[Colors:Window]\nBackgroundNormal=239,240,241,255\n", &k3);  // an alpha after the color
  EXPECT_EQ(k3.dark, 0);

  SystemTheme files = pu::theme_from_desktop(k);
  EXPECT(files.dark && files.shell_dark && files.reduced_motion && !files.high_contrast);
  EXPECT_EQ(files.accent, rgb(0x3DAEE9));
  EXPECT(pu::theme_from_desktop({}) == SystemTheme{});

  // The portal over the files: no preference keeps the files' dark, an unset accent their accent.
  pu::PortalAppearance p;
  EXPECT(pu::theme_from_portal(p, files) == files);
  p.color_scheme = 2;  // prefer light
  p.contrast = 1;
  p.accent[0] = 0.2;
  p.accent[1] = 0.4;
  p.accent[2] = 1;
  SystemTheme light = pu::theme_from_portal(p, files);
  EXPECT(!light.dark && !light.shell_dark && light.high_contrast && light.reduced_motion);
  EXPECT_EQ(light.accent, rgb(0x3366FF));
  p.color_scheme = 0;    // no preference
  p.accent[1] = 1.5;     // out of range: unset
  p.reduced_motion = 0;  // the portal has no preference...
  SystemTheme t3 = pu::theme_from_portal(p, files);
  EXPECT(t3.dark && !t3.reduced_motion);
  EXPECT_EQ(t3.accent, rgb(0x3DAEE9));
  p.animations = 0;  // ... but GNOME's animations are off
  EXPECT(pu::theme_from_portal(p, files).reduced_motion);
  p.color_scheme = 1;
  p.contrast = 7;  // unknown values mean no preference
  SystemTheme dark = pu::theme_from_portal(p, pu::theme_from_desktop({}));
  EXPECT(dark.dark && dark.shell_dark && !dark.high_contrast && dark.reduced_motion && !dark.accent.a);
}

// The platform layer, for the tests that need it (once per process). False without a display
// (Linux without X): those tests report a skip.
bool platform_ready(bool skip_without_display = true) {
  static int state = 0;  // 0: not tried, 1: ready, 2: unavailable
  if (!state) {
    state = platform::init() ? 1 : 2;
  }
  if (state == 2 && skip_without_display) test::skip("platform initialization unavailable: no display");
  return state == 1;
}

// The private clipboard (util::test_private_clipboard) for the length of a test, however it ends
// (a failed REQUIRE returns early): the user's clipboard comes back as it was, and other test
// processes waiting for theirs get their turn. A test returns at once when ok is false: the guard
// has reported why (a failure, or a skip while no app can use the clipboard).
struct PrivateClipboard {
  bool ok = false;
  PrivateClipboard() {
    if (!pu::test_clipboard_usable()) {
      test::skip("the locked session keeps applications off the clipboard");
      return;
    }
    ok = pu::test_private_clipboard(true);
    EXPECTF(ok, "no private clipboard: another test process kept it (Local\\inkwell-test-clipboard on Windows) or another "
                "app kept the clipboard open; the platform's log line says which");
  }
  ~PrivateClipboard() {
    if (ok) EXPECTF(pu::test_private_clipboard(false), "the clipboard was not put back as it was: another app kept it open");
  }
  PrivateClipboard(const PrivateClipboard&) = delete;
  PrivateClipboard& operator=(const PrivateClipboard&) = delete;
};

// The clipboard round trip through the public API, on a private clipboard where the OS has one
// (Windows saves and restores the user's clipboard around it).
CLIPBOARD_TEST(platform_clipboard_round_trip) {
  if (!platform_ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  ArenaScope scope(scratch());
  Arena& a = scratch();
  u8 px[16] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 128};
  Slice<const u8> png = pu::png_encode_rgba(a, px, 2, 2, 8);
#if IW_OS_WINDOWS
  Str files[] = {"C:\\Windows\\notepad.exe", "C:\\Users\\Public\\\xE6\x97\xA5\xE6\x9C\xAC.txt"};
#else
  Str files[] = {"/usr/bin/env", "/tmp/a b/\xE6\x97\xA5\xE6\x9C\xAC.txt"};
#endif
  u8 blob[5] = {0, 1, 2, 0xFE, 0xFF};
  CustomData custom[] = {{"application/x-inkwell-test", {blob, 5}}};
  Str text = "Caf\xC3\xA9 \xF0\x9F\x98\x80\nsecond line\n";
  Str html = "<p>Caf\xC3\xA9 <b>\xE6\x97\xA5\xE6\x9C\xAC</b></p>";
  TransferData d = {.text = text, .html = html, .png = png, .files = {files, 2}, .custom = {custom, 1}};
  REQUIRE(clipboard_write(d));
  u64 count = clipboard_change_count();
  EXPECT_EQ(clipboard_formats(), FormatAll);
  EXPECT(clipboard_has("application/x-inkwell-test"));
  EXPECT(!clipboard_has("application/x-inkwell-missing"));

  TransferData in;
  Str types[] = {"application/x-inkwell-test", "application/x-inkwell-missing"};
  REQUIRE(clipboard_read(a, &in, FormatAll, {types, 2}));
  EXPECT_EQ(in.text, text);
  EXPECT_EQ(in.html, html);
  EXPECT(in.png.len == png.len && memcmp(in.png.data, png.data, png.len) == 0);
  REQUIRE_EQ(in.files.len, 2);
  EXPECT_EQ(in.files[0], files[0]);
  EXPECT_EQ(in.files[1], files[1]);
  REQUIRE_EQ(in.custom.len, 1);
  EXPECT_EQ(in.custom[0].type, "application/x-inkwell-test");
  EXPECT(in.custom[0].bytes.len == 5 && memcmp(in.custom[0].bytes.data, blob, 5) == 0);

  // Only the formats asked for; text alone replaces everything.
  REQUIRE(clipboard_read(a, &in, FormatText));
  EXPECT(in.text == text && !in.html.len() && !in.png.len && !in.files.len);
  REQUIRE(clipboard_write({.text = "only text"}));
  EXPECT(clipboard_change_count() != count);
  EXPECT_EQ(clipboard_formats(), FormatText);
  REQUIRE(clipboard_read(a, &in));
  EXPECT(in.text == "only text" && !in.html.len() && !in.png.len && !in.files.len && !in.custom.len);
  EXPECT(!clipboard_read(a, &in, FormatHtml));
}

// Cut files: the clipboard says they are to be moved, and pasting them empties it unless it
// changed since the paste read it.
CLIPBOARD_TEST(platform_clipboard_cut_files) {
  if (!platform_ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  ArenaScope scope(scratch());
  Arena& a = scratch();
#if IW_OS_WINDOWS
  Str files[] = {"C:\\Windows\\notepad.exe", "C:\\Users\\Public\\a b.txt"};
#else
  Str files[] = {"/usr/bin/env", "/tmp/a b.txt"};
#endif
  REQUIRE(clipboard_write({.files = {files, 2}, .files_effect = DropMove}));
  TransferData in;
  REQUIRE(clipboard_read(a, &in, FormatFiles));
  REQUIRE_EQ(in.files.len, 2);
  EXPECT_EQ(in.files[1], files[1]);
  EXPECT(in.files_effect == DropMove);

  // A stale count (the clipboard changed after the paste read it) leaves the new contents alone.
  u64 stale = clipboard_change_count();
  REQUIRE(clipboard_write({.text = "later", .files = {files, 1}, .files_effect = DropMove}));
  clipboard_cut_pasted(stale);
  REQUIRE(clipboard_read(a, &in));
  EXPECT(in.text == "later" && in.files.len == 1 && in.files_effect == DropMove);

  clipboard_cut_pasted(clipboard_change_count());
  EXPECT_EQ(clipboard_formats(), 0);
  EXPECT(!clipboard_read(a, &in, FormatFiles));

  // Copied files read as copies.
  REQUIRE(clipboard_write({.files = {files, 2}}));
  REQUIRE(clipboard_read(a, &in, FormatFiles));
  EXPECT(in.files.len == 2 && in.files_effect == DropCopy);
}

}  // namespace iw::test_platform

