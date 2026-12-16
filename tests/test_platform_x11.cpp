// platform (X11): the selection protocol against a second X connection playing the other app
// (owner and requestor sides, INCR, MULTIPLE, the clipboard manager hand-off), XDND drops from a
// source written here, the XIM preedit callbacks, D-Bus calls and the system theme's portal
// messages on a played bus, and the window chrome's property. Included after platform_x11.cpp
// (same translation unit: the tests reach its internals). Needs a display (WSLg, Xvfb in CI).
#include "test.h"

#include <signal.h>
#include <sys/time.h>

namespace iw::test_platform_x11 {

using namespace iw::platform;
namespace pu = iw::platform::util;

bool ready() {
  if (!iw::test_platform::platform_ready()) return false;
  bool ok = ensure_helper();
  EXPECTF(ok, "could not initialize the X11 platform helper");
  return ok;
}

using iw::test_platform::PrivateClipboard;

struct XiRecorder final : App {
  Array<Event> input;
  Array<Event> all;
  Fn<void(const Event&)> hook;
  void on_frame(Window*) override {}
  void on_event(Window*, const Event& e) override {
    all.push(e);
    if (e.kind == EventKind::MouseDown || e.kind == EventKind::MouseMove || e.kind == EventKind::MouseUp ||
        e.kind == EventKind::MouseLeave || e.kind == EventKind::MouseCancel || e.kind == EventKind::Wheel)
      input.push(e);
    if (hook) hook(e);
  }
};

struct XiFixture {
  XiRecorder app;
  Window w;
  Time saved_time = 0;
  XiFixture() {
    saved_time = g.last_time;
    w.app = &app;
    w.xwin = 123;
    w.xi_events = w.shown = true;
    w.scale = 2;
    w.next = g.windows;
    g.windows = &w;
  }
  ~XiFixture() {
    g.windows = w.next;
    g.last_time = saved_time;
  }
  XiDeviceEvent event(int source) {
    XiDeviceEvent e = {};
    e.event = w.xwin;
    e.deviceid = 2;
    e.sourceid = source;
    e.event_x = 17;
    e.event_y = 9;
    e.mods.effective = ControlMask;
    return e;
  }
  void send(int type, XiDeviceEvent& e) {
    e.evtype = type;
    xi_dispatch(type, &e);
  }
};

ISOLATED_TEST(platform_x11_xi2_touch_sequences) {
  XiFixture f;
  xi.devices.push({.source = 7, .touch = true});
  auto e = f.event(7);
  e.detail = 0;
  f.send(XI_TouchBegin, e);
  xi.next_touch = 0x7fffffffu;
  e.detail = -1;
  f.send(XI_TouchBegin, e);
  e.flags = XIPointerEmulated;
  e.detail = 1;
  f.send(XI_ButtonPress, e);
  f.send(XI_Motion, e);
  f.send(XI_ButtonRelease, e);
  e.detail = 0;
  f.send(XI_TouchUpdate, e);
  f.send(XI_TouchEnd, e);
  REQUIRE_EQ(f.app.input.len, 5);
  auto& v = f.app.input;
  EXPECT(v[0].pointer.id && v[1].pointer.id && v[0].pointer.id != v[1].pointer.id);
  EXPECT(v[0].kind == EventKind::MouseDown && v[0].button == MouseButton::Left && v[0].mods == ModCtrl);
  EXPECT(v[0].pointer.type == PointerType::Touch && v[0].pointer.pressure == 0.5f);
  EXPECT(v[2].kind == EventKind::MouseMove && v[2].pointer.id == v[0].pointer.id && v[2].pos.x == 8.5f);
  EXPECT(v[3].kind == EventKind::MouseUp && v[4].kind == EventKind::MouseLeave && v[4].pointer.id == v[0].pointer.id);
  XiLeaveEvent leave = {};
  leave.event = f.w.xwin;
  leave.deviceid = 4;
  leave.sourceid = 7;
  leave.mode = XINotifyGrab;
  xi_dispatch(XI_Leave, &leave);
  EXPECT_EQ(v.len, 5);
  leave.deviceid = 2;
  xi_dispatch(XI_Leave, &leave);
  e.detail = -1;
  f.send(XI_TouchEnd, e);
  REQUIRE_EQ(v.len, 7);
  EXPECT(v[5].kind == EventKind::MouseCancel && v[5].pointer.id == v[1].pointer.id);
  EXPECT(v[6].kind == EventKind::MouseLeave && v[6].pointer.id == v[1].pointer.id);
}

ISOLATED_TEST(platform_x11_xi2_pen_valuators_and_removal) {
  XiFixture f;
  xi.pressure = 11;
  xi.tx = 12;
  xi.ty = 13;
  XiValuatorClassInfo axes[3] = {};
  XiAnyClassInfo* classes[3];
  for (int i = 0; i < 3; i++) {
    axes[i].type = XIValuatorClass;
    axes[i].mode = XIModeAbsolute;
    axes[i].number = 4 + 2 * i;
    axes[i].label = 11 + i;
    axes[i].min = i ? -64 : 100;
    axes[i].max = i ? 64 : 500;
    classes[i] = (XiAnyClassInfo*)&axes[i];
  }
  XiDeviceInfo device = {.deviceid = 9, .name = (char*)"Tablet ERASER", .num_classes = 3, .classes = classes};
  xi.devices.push(xi_describe(device));
  auto e = f.event(9);
  e.detail = 1;
  unsigned char bits[] = {0x51, 1};
  double values[] = {1012, 200, -32, 24};
  e.valuators = {2, bits, values};
  f.send(XI_ButtonPress, e);
  bits[0] = 0x10;
  bits[1] = 0;
  values[0] = 900;
  f.send(XI_Motion, e);
  e.detail = 3;
  f.send(XI_ButtonPress, e);
  f.send(XI_ButtonRelease, e);
  REQUIRE_EQ(f.app.input.len, 4);
  auto& v = f.app.input;
  auto pen = v[0].pointer;
  EXPECT(pen.type == PointerType::Pen && pen.id && pen.pressure == 0.25f && pen.tilt.x == -32 && pen.tilt.y == 24);
  EXPECT(pen.pen == (PenEraser | PenInverted));
  EXPECT(v[1].pointer.pressure == 1 && v[1].pointer.tilt == pen.tilt);
  EXPECT(v[2].button == MouseButton::Right && (v[2].pointer.pen & PenBarrel) && !(v[3].pointer.pen & PenBarrel));
  XiHierarchyInfo removed = {.deviceid = 9, .flags = XISlaveRemoved};
  XiHierarchyEvent hierarchy = {.num_info = 1, .info = &removed};
  xi.query = [](Display*, int, int*) -> XiDeviceInfo* { return nullptr; };
  xi_dispatch(XI_HierarchyChanged, &hierarchy);
  e.detail = 1;
  f.send(XI_ButtonRelease, e);
  REQUIRE_EQ(v.len, 6);
  EXPECT(v[4].kind == EventKind::MouseCancel && v[4].pointer.id == pen.id && v[4].pos == v[1].pos);
  EXPECT(v[5].kind == EventKind::MouseLeave && v[5].pointer.id == pen.id && v[5].pos == v[1].pos);
}

ISOLATED_TEST(platform_x11_xi2_mouse_with_tablet) {
  XiFixture f;
  auto e = f.event(10);
  e.detail = 1;
  f.send(XI_ButtonPress, e);
  f.send(XI_ButtonRelease, e);
  f.send(XI_ButtonPress, e);
  f.send(XI_ButtonRelease, e);
  e.flags = XIPointerEmulated;
  e.detail = 4;
  f.send(XI_ButtonPress, e);
  f.send(XI_ButtonRelease, e);
  auto& v = f.app.input;
  REQUIRE_EQ(v.len, 5);
  EXPECT(v[0].clicks == 1 && v[2].clicks == 2 && v[0].button == MouseButton::Left);
  EXPECT(v[1].kind == EventKind::MouseUp && v[3].kind == EventKind::MouseUp);
  EXPECT(v[4].kind == EventKind::Wheel && v[4].wheel.y == 1);
  for (const Event& input : v) EXPECT(input.pointer.type == PointerType::Mouse && !input.pointer.id);
}

// Review HIGH #1 + Round-2 #2: hierarchy transitions defer xi_select while a button or contact
// is held, flush on release, and still settle presses that were already queued across the boundary.
ISOLATED_TEST(platform_x11_xi2_hierarchy_transition_settles_queued_mouse_release) {
  // Initialize display before linking synthetic XiFixture (w.xwin = 123) on g.windows, and clear
  // any real hardware devices discovered by xi_init() so synthetic sourceid = 10 stays a mouse.
  bool has_display = ready();
  xi.devices.clear();
  xi.retired_sources.clear();

  XiFixture f;
  xi.opcode = 131;
  xi.devices.push({.source = 9, .eraser = true});
  xi.query = [](Display*, int, int* count) -> XiDeviceInfo* {
    static XiDeviceInfo mouse = {.deviceid = 10, .name = (char*)"USB Mouse", .use = XISlavePointer, .enabled = True};
    *count = 1;
    return &mouse;
  };
  xi.release = [](XiDeviceInfo*) {};
  xi.select = [](Display*, XWindow, XiEventMask*, int) -> int { return Success; };

  auto mouse = f.event(10);
  mouse.serial = 101;
  mouse.detail = 1;
  f.send(XI_ButtonPress, mouse);
  REQUIRE_EQ(f.w.buttons, button_bit(MouseButton::Left));

  XiHierarchyInfo removed = {.deviceid = 9, .flags = XISlaveRemoved};
  XiHierarchyEvent hierarchy = {.num_info = 1, .info = &removed};
  xi_dispatch(XI_HierarchyChanged, &hierarchy);
  // Selection change is deferred until the held button releases.
  REQUIRE(f.w.xi_events);
  REQUIRE(f.w.xi_select_pending);

  // Stale queued release from the removed tablet must NOT release the physical mouse button.
  auto stale_pen = f.event(9);
  stale_pen.serial = 101;
  stale_pen.detail = 1;
  f.send(XI_ButtonRelease, stale_pen);
  EXPECT_EQ(f.w.buttons, button_bit(MouseButton::Left));
  EXPECT(f.w.xi_select_pending);

  // Physical mouse release settles the held button and applies the deferred xi_select.
  mouse.serial = 150;
  f.send(XI_ButtonRelease, mouse);
  EXPECT_EQ(f.w.buttons, 0);
  EXPECT(!f.w.xi_events);
  EXPECT(!f.w.xi_select_pending);
  REQUIRE_EQ(f.app.input.len, 2);
  EXPECT(f.app.input[1].kind == EventKind::MouseUp && f.app.input[1].button == MouseButton::Left);
  EXPECT(f.app.input[1].pointer.type == PointerType::Mouse && !f.app.input[1].pointer.id);

  // Socket-queue race (false -> true): xi_select flipped while idle before a pre-transition core
  // press was read; both the press (serial < xi_serial) and its post-transition release (serial >=
  // xi_serial) must still settle w->buttons, and once idle post-transition core motion is ignored.
  if (has_display) {
    xi.devices.clear();
    xi.retired_sources.clear();
    f.app.input.clear();
    f.w.xi_events = true;
    f.w.xi_prev_events = false;
    f.w.xi_serial = 210;
    XEvent down = {};
    down.xany.display = g.dpy;
    down.xbutton.type = kXButtonPress;
    down.xbutton.window = f.w.xwin;
    down.xbutton.serial = 200;
    down.xbutton.button = 1;
    handle(down);
    REQUIRE_EQ(f.w.buttons, button_bit(MouseButton::Left));
    EXPECT_EQ(f.w.xi_buttons, 0);

    XEvent up = down;
    up.xbutton.type = kXButtonRelease;
    up.xbutton.serial = 220;
    handle(up);
    EXPECT_EQ(f.w.buttons, 0);
    REQUIRE_EQ(f.app.input.len, 2);
    EXPECT(f.app.input[1].kind == EventKind::MouseUp && f.app.input[1].button == MouseButton::Left);

    // Now idle with xi_events == true: post-transition core motion is ignored.
    XEvent late_move = {};
    late_move.xany.display = g.dpy;
    late_move.xmotion.type = kXMotionNotify;
    late_move.xmotion.window = f.w.xwin;
    late_move.xmotion.serial = 225;
    handle(late_move);
    EXPECT_EQ(f.app.input.len, 2);

    // Mirror socket-queue race (true -> false): pre-transition XI press and post-transition XI release.
    f.app.input.clear();
    f.w.xi_events = false;
    f.w.xi_prev_events = true;
    f.w.xi_serial = 310;
    mouse.serial = 300;
    f.send(XI_ButtonPress, mouse);
    REQUIRE_EQ(f.w.buttons, button_bit(MouseButton::Left));
    EXPECT_EQ(f.w.xi_buttons, button_bit(MouseButton::Left));
    mouse.serial = 320;
    f.send(XI_ButtonRelease, mouse);
    EXPECT_EQ(f.w.buttons, 0);
    EXPECT_EQ(f.w.xi_buttons, 0);
    REQUIRE_EQ(f.app.input.len, 2);
    EXPECT(f.app.input[1].kind == EventKind::MouseUp && f.app.input[1].button == MouseButton::Left);
  }
}

// Review HIGH #2: pen and touch taps count multi-clicks under the distance/time rules while
// excluding concurrent contacts and unrelated devices.
ISOLATED_TEST(platform_x11_xi2_pen_and_touch_multiclick) {
  XiFixture f;
  xi.devices.push({.source = 9, .pressure = {0, 0, 1024}});
  xi.devices.push({.source = 11, .eraser = true});
  xi.devices.push({.source = 7, .touch = true});

  auto tap_pen = [&](int src, int detail, Time t, double x, double y) -> u8 {
    auto e = f.event(src);
    e.time = t;
    e.detail = detail;
    e.event_x = x;
    e.event_y = y;
    f.send(XI_ButtonPress, e);
    u8 clicks = f.app.input.last().clicks;
    e.time = t + 10;
    f.send(XI_ButtonRelease, e);
    return clicks;
  };

  // Two pen taps 100 ms apart on the same word double-click; third and fourth keep incrementing.
  EXPECT_EQ(tap_pen(9, 1, 1000, 40, 40), 1);
  EXPECT_EQ(tap_pen(9, 1, 1100, 44, 40), 2);
  EXPECT_EQ(tap_pen(9, 1, 1200, 42, 42), 3);
  EXPECT_EQ(tap_pen(9, 1, 1300, 42, 42), 4);

  // Exceeding 500 ms resets to 1.
  EXPECT_EQ(tap_pen(9, 1, 1900, 42, 42), 1);
  // Exceeding 4 logical px distance (scale=2 -> 20 device px = 10 logical px) resets to 1.
  EXPECT_EQ(tap_pen(9, 1, 2000, 62, 42), 1);
  // Unrelated device (eraser) 100 ms later at the same point resets to 1.
  EXPECT_EQ(tap_pen(11, 1, 2100, 62, 42), 1);

  // Concurrent touch contacts do not multi-click.
  auto t1 = f.event(7);
  t1.time = 3000;
  t1.detail = 1;
  t1.event_x = 80;
  t1.event_y = 80;
  f.send(XI_TouchBegin, t1);
  EXPECT_EQ(f.app.input.last().clicks, 1);
  auto t2 = t1;
  t2.time = 3080;
  t2.detail = 2;
  f.send(XI_TouchBegin, t2);
  EXPECT_EQ(f.app.input.last().clicks, 1);
  t1.time = 3100;
  t2.time = 3100;
  f.send(XI_TouchEnd, t1);
  f.send(XI_TouchEnd, t2);

  // Two sequential touch taps 100 ms apart double-tap, independent of mouse click history.
  t1.time = 4000;
  t1.detail = 3;
  f.send(XI_TouchBegin, t1);
  EXPECT_EQ(f.app.input.last().clicks, 1);
  t1.time = 4020;
  f.send(XI_TouchEnd, t1);
  auto mouse = f.event(10);
  mouse.time = 4050;
  mouse.detail = 1;
  mouse.event_x = 80;
  mouse.event_y = 80;
  f.send(XI_ButtonPress, mouse);
  EXPECT_EQ(f.app.input.last().clicks, 1);
  mouse.time = 4060;
  f.send(XI_ButtonRelease, mouse);
  t1.time = 4100;
  t1.detail = 4;
  f.send(XI_TouchBegin, t1);
  EXPECT_EQ(f.app.input.last().clicks, 2);
  t1.time = 4120;
  f.send(XI_TouchEnd, t1);
}

// Review HIGH #3: pen-only press can initiate native XDND drag_start, settling the pen contact.
ISOLATED_TEST(platform_x11_xi2_pen_drag_start_and_settle) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  XiRecorder app;
  Window* w = window_create({.width = 64, .height = 64}, &app);
  REQUIRE(w);
  window_show(w);
  XSync(g.dpy, False);
  drain_events();

  xi.devices.push({.source = 9001, .pressure = {0, 0, 1024}});
  w->xi_events = true;

  auto pen_ev = [&](int type, int detail) {
    XiDeviceEvent e = {};
    e.event = w->xwin;
    e.deviceid = 2;
    e.sourceid = 9001;
    e.detail = detail;
    e.event_x = 16;
    e.event_y = 16;
    e.time = CurrentTime;
    e.evtype = type;
    xi_dispatch(type, &e);
  };

  // Pen tip press (button 1): no mouse buttons held; core release finishes drag.
  pen_ev(XI_ButtonPress, 1);
  REQUIRE_EQ(w->buttons, 0);
  REQUIRE_EQ(w->contacts.len, 1);
  bool done = false;
  REQUIRE(drag_start(w, {.data = {.text = "pen drag"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
  EXPECT(drag.active);
  EXPECT_EQ(w->contacts.len, 0);  // initiating pen contact settled

  XEvent rel = {};
  rel.xbutton.type = kXButtonRelease;
  rel.xany.display = g.dpy;
  rel.xbutton.window = w->xwin;
  rel.xbutton.button = 1;
  handle(rel);
  run_posted();
  EXPECT(done);
  EXPECT(!drag.active);

  // Pen barrel button 2 (logical Right) initiates drag and settles on XI_ButtonRelease(2).
  pen_ev(XI_ButtonPress, 2);
  REQUIRE_EQ(w->contacts.len, 1);
  done = false;
  REQUIRE(drag_start(w, {.data = {.text = "barrel"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
  EXPECT_EQ(w->contacts.len, 0);
  pen_ev(XI_ButtonRelease, 2);
  run_posted();
  EXPECT(done);
  EXPECT(!drag.active);

  // Dual barrel buttons 2 and 3 both held: drag finishes only when both physical buttons release.
  pen_ev(XI_ButtonPress, 2);
  pen_ev(XI_ButtonPress, 3);
  done = false;
  REQUIRE(drag_start(w, {.data = {.text = "dual"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
  EXPECT_EQ(w->contacts.len, 0);
  rel.xbutton.button = 2;
  handle(rel);
  run_posted();
  EXPECT(!done);
  EXPECT(drag.active);
  rel.xbutton.button = 3;
  handle(rel);
  run_posted();
  EXPECT(done);
  EXPECT(!drag.active);

  // Device removal cancels an active pen-initiated drag.
  pen_ev(XI_ButtonPress, 1);
  done = false;
  REQUIRE(drag_start(w, {.data = {.text = "gone"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
  XiHierarchyInfo removed = {.deviceid = 9001, .flags = XISlaveRemoved};
  XiHierarchyEvent hierarchy = {.num_info = 1, .info = &removed};
  xi.query = [](Display*, int, int*) -> XiDeviceInfo* { return nullptr; };
  xi_dispatch(XI_HierarchyChanged, &hierarchy);
  run_posted();
  EXPECT(done);
  EXPECT(!drag.active);

  window_destroy(w);
}

// Review MEDIUM #4: hovering pen clears hover on proximity loss, device removal, slave switch, unmap.
ISOLATED_TEST(platform_x11_xi2_pen_hover_clears_on_proximity_and_removal) {
  if (!ready()) return;
  XiFixture f;
  xi.devices.push({.source = 9, .pressure = {0, 0, 1024}});
  xi.prox_devices.push({.source = 9, .handle = nullptr, .out_type = 88, .out_class = 0});
  auto e = f.event(9);
  auto hover_pen = [&] {
    f.app.input.clear();
    f.send(XI_Motion, e);
    REQUIRE_EQ(f.app.input.len, 1);
    REQUIRE(f.app.input[0].kind == EventKind::MouseMove && f.app.input[0].pointer.type == PointerType::Pen);
  };

  // XInput 1.x ProximityOut while hovering emits MouseLeave once; later XI_Leave does not duplicate.
  hover_pen();
  XEvent prox = {};
  auto& pe = *(XiProximityNotifyEvent*)&prox;
  pe.type = 88;
  pe.display = g.dpy;
  pe.window = f.w.xwin;
  pe.deviceid = 9;
  handle(prox);
  REQUIRE_EQ(f.app.input.len, 2);
  EXPECT(f.app.input[1].kind == EventKind::MouseLeave && f.app.input[1].pointer.type == PointerType::Pen);
  XiLeaveEvent leave = {};
  leave.event = f.w.xwin;
  leave.deviceid = 2;
  leave.sourceid = 9;
  leave.mode = XINotifyNormal;
  xi_dispatch(XI_Leave, &leave);
  EXPECT_EQ(f.app.input.len, 2);

  // Master slave switch (another device taking over master 2) clears pen hover.
  hover_pen();
  XiDeviceChangedEvent sw = {};
  sw.deviceid = 2;
  sw.sourceid = 10;
  sw.reason = XISlaveSwitch;
  xi_dispatch(XI_DeviceChanged, &sw);
  REQUIRE_EQ(f.app.input.len, 2);
  EXPECT(f.app.input[1].kind == EventKind::MouseLeave && f.app.input[1].pointer.type == PointerType::Pen);

  // UnmapNotify clears pen hover.
  hover_pen();
  XEvent unmap = {};
  unmap.type = kXUnmapNotify;
  unmap.xany.display = g.dpy;
  unmap.xunmap.event = f.w.xwin;
  unmap.xunmap.window = f.w.xwin;
  handle(unmap);
  REQUIRE_EQ(f.app.input.len, 2);
  EXPECT(f.app.input[1].kind == EventKind::MouseLeave && f.app.input[1].pointer.type == PointerType::Pen);

  // Device removal while hovering (not pressed) clears hover; subsequent XI_Leave does not duplicate.
  hover_pen();
  XiHierarchyInfo removed = {.deviceid = 9, .flags = XISlaveRemoved};
  XiHierarchyEvent hierarchy = {.num_info = 1, .info = &removed};
  xi.query = [](Display*, int, int*) -> XiDeviceInfo* { return nullptr; };
  xi_dispatch(XI_HierarchyChanged, &hierarchy);
  REQUIRE_EQ(f.app.input.len, 2);
  EXPECT(f.app.input[1].kind == EventKind::MouseLeave && f.app.input[1].pointer.type == PointerType::Pen);
  xi_dispatch(XI_Leave, &leave);
  EXPECT_EQ(f.app.input.len, 2);
}

// Review MEDIUM #5: cancellation callback pumping FocusIn + fresh contact B must not cancel B
// or overwrite the newer focused state.
ISOLATED_TEST(platform_x11_xi2_cancel_reentrancy_preserves_fresh_contact_and_focus) {
  if (!ready()) return;
  XiFixture f;
  g.im_tried = true;
  g.im = nullptr;
  f.w.focused = true;
  xi.devices.push({.source = 7, .touch = true});

  auto a = f.event(7);
  a.detail = 1;
  f.send(XI_TouchBegin, a);
  u32 id_a = f.app.input[0].pointer.id;
  u32 id_b = 0;
  bool pumped = false;

  f.app.hook = [&](const Event& ev) {
    if (pumped || ev.kind != EventKind::MouseCancel || ev.pointer.id != id_a) return;
    pumped = true;
    XEvent fi = {};
    fi.type = kXFocusIn;
    fi.xany.display = g.dpy;
    fi.xfocus.window = f.w.xwin;
    handle(fi);
    auto b = f.event(7);
    b.detail = 2;
    f.send(XI_TouchBegin, b);
    id_b = f.app.input.last().pointer.id;
  };

  XEvent fo = {};
  fo.type = kXFocusOut;
  fo.xany.display = g.dpy;
  fo.xfocus.window = f.w.xwin;
  handle(fo);

  REQUIRE(pumped);
  REQUIRE(id_b && id_b != id_a);
  EXPECT(f.w.focused);  // newer FocusIn must not be overwritten by the outer FocusOut
  REQUIRE_EQ(f.w.contacts.len, 1);
  EXPECT_EQ(f.w.contacts[0].pointer.id, id_b);  // fresh contact B must survive
  for (const Event& ev : f.app.input)
    if (ev.kind == EventKind::MouseCancel) EXPECT(ev.pointer.id != id_b);
  // Stale FocusOut must not be emitted after the newer FocusIn.
  EventKind last_focus = EventKind::Close;
  for (const Event& ev : f.app.all)
    if (ev.kind == EventKind::FocusIn || ev.kind == EventKind::FocusOut) last_focus = ev.kind;
  EXPECT(last_focus == EventKind::FocusIn);

  // UnmapNotify reentrancy: callback pumping MapNotify + fresh contact C preserves mapped state and C.
  f.w.mapped = true;
  u32 id_c = 0;
  bool unmap_pumped = false;
  f.app.hook = [&](const Event& ev) {
    if (unmap_pumped || ev.kind != EventKind::MouseCancel || ev.pointer.id != id_b) return;
    unmap_pumped = true;
    XEvent mp = {};
    mp.type = kXMapNotify;
    mp.xany.display = g.dpy;
    mp.xmap.event = f.w.xwin;
    mp.xmap.window = f.w.xwin;
    handle(mp);
    auto c = f.event(7);
    c.detail = 3;
    f.send(XI_TouchBegin, c);
    id_c = f.app.input.last().pointer.id;
  };
  XEvent um = {};
  um.type = kXUnmapNotify;
  um.xany.display = g.dpy;
  um.xunmap.event = f.w.xwin;
  um.xunmap.window = f.w.xwin;
  handle(um);
  REQUIRE(unmap_pumped);
  REQUIRE(id_c && id_c != id_b);
  EXPECT(f.w.mapped);
  REQUIRE_EQ(f.w.contacts.len, 1);
  EXPECT_EQ(f.w.contacts[0].pointer.id, id_c);
}

// Review MEDIUM #6: touchscreen exposing Abs MT Pressure (alone or alongside Abs Pressure)
// reports the per-contact pressure rather than fallback 0.5.
ISOLATED_TEST(platform_x11_xi2_touch_abs_mt_pressure) {
  if (!ready()) return;
  Atom abs_mt = XInternAtom(g.dpy, "Abs MT Pressure", False);
  Atom abs_p = XInternAtom(g.dpy, "Abs Pressure", False);
  REQUIRE(abs_mt && abs_p);
  if (xi.opcode) {
    EXPECT_EQ(xi.mt_pressure, abs_mt);
    EXPECT_EQ(xi.pressure, abs_p);
  } else {
    xi.mt_pressure = abs_mt;
    xi.pressure = abs_p;
  }

  // Case 1: touchscreen exposes ONLY Abs MT Pressure (768/1024 = 0.75).
  XiFixture f;
  XiTouchClassInfo touch_cls = {XITouchClass, 8, XIDirectTouch, 10};
  XiValuatorClassInfo mt_cls = {};
  mt_cls.type = XIValuatorClass;
  mt_cls.mode = XIModeAbsolute;
  mt_cls.number = 3;
  mt_cls.label = abs_mt;
  mt_cls.min = 0;
  mt_cls.max = 1024;
  XiAnyClassInfo* classes1[] = {(XiAnyClassInfo*)&touch_cls, (XiAnyClassInfo*)&mt_cls};
  XiDeviceInfo dev1 = {.deviceid = 8, .name = (char*)"Touchscreen", .num_classes = 2, .classes = classes1};
  xi.devices.push(xi_describe(dev1));

  auto e = f.event(8);
  e.detail = 1;
  unsigned char bits[] = {0x08};  // valuator 3
  double val = 768.0;
  e.valuators = {1, bits, &val};
  f.send(XI_TouchBegin, e);
  REQUIRE_EQ(f.app.input.len, 1);
  EXPECT(f.app.input[0].pointer.pressure == 0.75f);

  // Case 2: touchscreen exposes BOTH Abs MT Pressure (axis 3) and Abs Pressure (axis 5, later):
  // per-contact Abs MT Pressure must win.
  XiValuatorClassInfo p_cls = {};
  p_cls.type = XIValuatorClass;
  p_cls.mode = XIModeAbsolute;
  p_cls.number = 5;
  p_cls.label = abs_p;
  p_cls.min = 0;
  p_cls.max = 1024;
  XiAnyClassInfo* classes2[] = {(XiAnyClassInfo*)&touch_cls, (XiAnyClassInfo*)&mt_cls, (XiAnyClassInfo*)&p_cls};
  XiDeviceInfo dev2 = {.deviceid = 12, .name = (char*)"Dual Pressure Touch", .num_classes = 3, .classes = classes2};
  xi.devices.push(xi_describe(dev2));

  auto e2 = f.event(12);
  e2.detail = 2;
  unsigned char bits2[] = {0x28};  // valuators 3 and 5
  double vals2[] = {768.0, 256.0};
  e2.valuators = {1, bits2, vals2};
  f.send(XI_TouchBegin, e2);
  REQUIRE_EQ(f.app.input.len, 2);
  EXPECT(f.app.input[1].pointer.pressure == 0.75f);
}

// Review MEDIUM #7: physical pen buttons 2 and 3 both map to logical Right; emit only the
// first logical down and last logical up.
ISOLATED_TEST(platform_x11_xi2_pen_dual_barrel_logical_right) {
  XiFixture f;
  xi.devices.push({.source = 9, .pressure = {0, 0, 1024}});
  auto e = f.event(9);

  e.detail = 2;
  f.send(XI_ButtonPress, e);
  e.detail = 3;
  f.send(XI_ButtonPress, e);
  e.detail = 2;
  f.send(XI_ButtonRelease, e);
  e.detail = 3;
  f.send(XI_ButtonRelease, e);

  auto& v = f.app.input;
  REQUIRE_EQ(v.len, 2);
  EXPECT(v[0].kind == EventKind::MouseDown && v[0].button == MouseButton::Right && (v[0].pointer.pen & PenBarrel));
  EXPECT(v[1].kind == EventKind::MouseUp && v[1].button == MouseButton::Right && !(v[1].pointer.pen & PenBarrel));
  EXPECT_EQ(f.w.contacts.len, 0);
}

// Verify core mouse fallback when libXi is absent (xi.opcode == 0).
ISOLATED_TEST(platform_x11_xi2_fallback_without_libxi) {
  if (!ready()) return;
  xi.opcode = 0;
  xi.devices.clear();
  XiFixture f;
  f.w.xi_events = false;
  xi_select(&f.w);
  EXPECT(!f.w.xi_events);

  XEvent ev = {};
  ev.xany.display = g.dpy;
  ev.xbutton.type = kXButtonPress;
  ev.xbutton.window = f.w.xwin;
  ev.xbutton.button = 1;
  ev.xbutton.x = 20;
  ev.xbutton.y = 10;
  handle(ev);
  ev.xmotion.type = kXMotionNotify;
  ev.xmotion.x = 24;
  ev.xmotion.y = 12;
  handle(ev);
  ev.xbutton.type = kXButtonRelease;
  ev.xbutton.button = 1;
  handle(ev);
  REQUIRE_EQ(f.app.input.len, 3);
  EXPECT(f.app.input[0].kind == EventKind::MouseDown && f.app.input[0].pointer.type == PointerType::Mouse);
  EXPECT(f.app.input[1].kind == EventKind::MouseMove && f.app.input[1].pos.x == 12.0f);
  EXPECT(f.app.input[2].kind == EventKind::MouseUp && f.w.buttons == 0);
}

ISOLATED_TEST(platform_x11_xi2_window_subscription) {
  if (!iw::test_platform::platform_ready()) return;
  if (!xi.opcode || !xi.touch) {
    test::skip("requires XI 2.2");
    return;
  }
  XiRecorder app;
  Window* w = window_create({.width = 64, .height = 64}, &app);
  REQUIRE(w);
  xi.devices.push({.source = 65534, .touch = true});
  xi_select(w);
  void* lib = dlopen("libXi.so.6", RTLD_NOW | RTLD_LOCAL);
  REQUIRE(lib);
  auto selected = (XiEventMask * (*)(Display*, XWindow, int*)) dlsym(lib, "XIGetSelectedEvents");
  REQUIRE(selected);
  int count = 0;
  XiEventMask* masks = selected(g.dpy, w->xwin, &count);
  bool found = false;
  for (int i = 0; i < count; ++i) {
    const auto& m = masks[i];
    if (m.deviceid == XIAllMasterDevices)
      found = xi_bit(m.mask, m.mask_len, XI_TouchBegin) && xi_bit(m.mask, m.mask_len, XI_TouchUpdate) &&
              xi_bit(m.mask, m.mask_len, XI_TouchEnd) && xi_bit(m.mask, m.mask_len, XI_ButtonPress) &&
              xi_bit(m.mask, m.mask_len, XI_Motion) && xi_bit(m.mask, m.mask_len, XI_ButtonRelease);
  }
  EXPECT(found);
  XFree(masks);
  dlclose(lib);
  xi.devices.pop();
  xi_select(w);
  EXPECT(w->xi_events == !xi.devices.empty());
  xi.devices.push({.source = 65534, .touch = true});
  xi_select(w);
  // Only an explicitly private X server may move its pointer. This checks cookie
  // acquisition, source lookup and core/XI arbitration through the real event queue.
  if (getenv("IW_TEST_PRIVATE_XI_DISPLAY")) {
    window_show(w);
    XWarpPointer(g.dpy, 0, w->xwin, 0, 0, 0, 0, 12, 12);
    XSync(g.dpy, False);
    drain_events();
    app.input.clear();
    XWarpPointer(g.dpy, 0, w->xwin, 0, 0, 0, 0, 28, 17);
    XSync(g.dpy, False);
    drain_events();
    REQUIRE_EQ(app.input.len, 1);
    EXPECT(app.input[0].kind == EventKind::MouseMove && app.input[0].pointer.type == PointerType::Mouse &&
           !app.input[0].pointer.id && app.input[0].pos.x == 28 / w->scale);
  }
  window_destroy(w);
}

struct XTestApi {
  void* lib = nullptr;
  Bool (*query)(Display*, int*, int*, int*, int*) = nullptr;
  int (*fake_button)(Display*, unsigned int, Bool, unsigned long) = nullptr;
  int (*fake_motion)(Display*, int, int, int, unsigned long) = nullptr;
  bool tried = false;
  bool ready = false;
};

static const XTestApi* xtest_api() {
  static XTestApi api;
  if (api.tried) return api.ready ? &api : nullptr;
  api.tried = true;
  api.lib = dlopen("libXtst.so.6", RTLD_NOW | RTLD_LOCAL);
  if (!api.lib) return nullptr;
  api.query = (Bool (*)(Display*, int*, int*, int*, int*))dlsym(api.lib, "XTestQueryExtension");
  api.fake_button = (int (*)(Display*, unsigned int, Bool, unsigned long))dlsym(api.lib, "XTestFakeButtonEvent");
  api.fake_motion = (int (*)(Display*, int, int, int, unsigned long))dlsym(api.lib, "XTestFakeMotionEvent");
  int ev = 0, err = 0, maj = 0, min = 0;
  api.ready = api.query && api.fake_button && api.fake_motion && api.query(g.dpy, &ev, &err, &maj, &min);
  return api.ready ? &api : nullptr;
}

static bool xi_server_selected(XWindow xwin) {
  static void* lib = dlopen("libXi.so.6", RTLD_NOW | RTLD_LOCAL);
  if (!lib) return false;
  static auto selected = (XiEventMask * (*)(Display*, XWindow, int*)) dlsym(lib, "XIGetSelectedEvents");
  if (!selected) return false;
  int count = 0;
  XiEventMask* masks = selected(g.dpy, xwin, &count);
  bool found = false;
  for (int i = 0; i < count; ++i) {
    const auto& m = masks[i];
    if (m.deviceid == XIAllMasterDevices)
      found = xi_bit(m.mask, m.mask_len, XI_ButtonPress) && xi_bit(m.mask, m.mask_len, XI_Motion) &&
              xi_bit(m.mask, m.mask_len, XI_ButtonRelease);
  }
  XFree(masks);
  return found;
}

struct XTestButtonGuard {
  int (*fake_button)(Display*, unsigned int, Bool, unsigned long) = nullptr;
  unsigned int button = 0;
  bool held = false;
  void press(unsigned int b) {
    button = b;
    held = true;
    fake_button(g.dpy, button, True, CurrentTime);
    XSync(g.dpy, False);
  }
  void release() {
    if (!held) return;
    held = false;
    fake_button(g.dpy, button, False, CurrentTime);
    XSync(g.dpy, False);
  }
  ~XTestButtonGuard() { release(); }
};

struct XTestWindowGuard {
  Window* w = nullptr;
  ~XTestWindowGuard() {
    if (drag.active) drag_end({});
    if (w) window_destroy(w);
  }
};

struct XiStateGuard {
  XiDeviceInfo* (*saved_query)(Display*, int, int*) = xi.query;
  void (*saved_release)(XiDeviceInfo*) = xi.release;
  ~XiStateGuard() {
    xi.query = saved_query;
    xi.release = saved_release;
    xi.devices.clear();
  }
};

static u32 count_event_kind(const Array<Event>& evs, EventKind kind) {
  u32 n = 0;
  for (const Event& ev : evs)
    if (ev.kind == kind) ++n;
  return n;
}

ISOLATED_TEST(platform_x11_xi2_xtest_drag_start_while_xi_selected) {
  if (!getenv("IW_TEST_PRIVATE_XI_DISPLAY")) {
    test::skip("requires private X display");
    return;
  }
  if (!ready()) return;
  if (!xi.opcode) {
    test::skip("requires XI2");
    return;
  }
  const XTestApi* xt = xtest_api();
  if (!xt) {
    test::skip("requires libXtst / XTest");
    return;
  }
  PrivateClipboard clip;
  if (!clip.ok) return;

  XiStateGuard xig;
  XiRecorder app;
  Window* w = window_create({.width = 128, .height = 128}, &app);
  REQUIRE(w);
  XTestWindowGuard wg{w};
  XTestButtonGuard btn{xt->fake_button};

  xi.devices.clear();
  xi.devices.push({.source = 65534, .pressure = {0, 0, 1024}});
  xi_select(w);
  REQUIRE(w->xi_events);
  REQUIRE(xi_server_selected(w->xwin));

  window_show(w);
  XSync(g.dpy, False);
  drain_events();
  REQUIRE(w->mapped);

  XWarpPointer(g.dpy, 0, w->xwin, 0, 0, 0, 0, 40, 40);
  XSync(g.dpy, False);
  drain_events();
  app.input.clear();

  btn.press(1);
  drain_events();
  REQUIRE_EQ(count_event_kind(app.input, EventKind::MouseDown), 1);
  REQUIRE_EQ(w->buttons, button_bit(MouseButton::Left));

  bool done = false;
  bool started =
      drag_start(w, {.data = {.text = "xi2 xtest drag"}, .effects = DropCopy}, [&](const DragResult&) { done = true; });
  REQUIRE(started);
  EXPECT(drag.active);
  EXPECT(drag.xi_grab_device > 0);
  EXPECT_EQ(w->buttons, 0);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseCancel), 0);

  XWindow child = 0;
  int rx = 0, ry = 0;
  if (XTranslateCoordinates(g.dpy, w->xwin, g.root, 64, 64, &rx, &ry, &child)) {
    xt->fake_motion(g.dpy, -1, rx, ry, CurrentTime);
    XSync(g.dpy, False);
    drain_events();
  }

  // Removing the last pen mid-drag defers xi_select until drag_end finishes.
  static XiDeviceInfo empty_sentinel = {};
  xi.query = [](Display*, int, int* n) -> XiDeviceInfo* {
    *n = 0;
    return &empty_sentinel;
  };
  xi.release = [](XiDeviceInfo*) {};
  XiHierarchyInfo removed = {.deviceid = 65534, .flags = XISlaveRemoved};
  XiHierarchyEvent hierarchy = {.num_info = 1, .info = &removed};
  xi_dispatch(XI_HierarchyChanged, &hierarchy);
  EXPECT(w->xi_events);
  EXPECT(w->xi_select_pending);

  btn.release();
  drain_events();
  run_posted();
  EXPECT(done);
  EXPECT(!drag.active);
  EXPECT_EQ(drag.xi_grab_device, 0);
  EXPECT(!w->xi_events);
  EXPECT(!w->xi_select_pending);
  EXPECT(!xi_server_selected(w->xwin));

  // Pointer must be cleanly ungrabbed after drag_end: a normal click flows through core.
  app.input.clear();
  btn.press(1);
  drain_events();
  btn.release();
  drain_events();
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseDown), 1);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseUp), 1);
  EXPECT_EQ(w->buttons, 0);

  // Core press still uses core XGrabPointer / XUngrabPointer.
  app.input.clear();
  btn.press(1);
  drain_events();
  REQUIRE_EQ(w->buttons, button_bit(MouseButton::Left));
  done = false;
  REQUIRE(drag_start(w, {.data = {.text = "core xtest drag"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
  EXPECT(drag.active);
  EXPECT_EQ(drag.xi_grab_device, 0);
  btn.release();
  drain_events();
  run_posted();
  EXPECT(done);
  EXPECT(!drag.active);
}

ISOLATED_TEST(platform_x11_xi2_xtest_transition_xi_to_core_mid_press) {
  if (!getenv("IW_TEST_PRIVATE_XI_DISPLAY")) {
    test::skip("requires private X display");
    return;
  }
  if (!ready()) return;
  if (!xi.opcode) {
    test::skip("requires XI2");
    return;
  }
  const XTestApi* xt = xtest_api();
  if (!xt) {
    test::skip("requires libXtst / XTest");
    return;
  }

  XiStateGuard xig;
  XiRecorder app;
  Window* w = window_create({.width = 128, .height = 128}, &app);
  REQUIRE(w);
  XTestWindowGuard wg{w};
  XTestButtonGuard btn{xt->fake_button};

  xi.devices.clear();
  xi.devices.push({.source = 65534, .pressure = {0, 0, 1024}});
  xi_select(w);
  REQUIRE(w->xi_events);
  REQUIRE(xi_server_selected(w->xwin));

  window_show(w);
  XSync(g.dpy, False);
  drain_events();
  REQUIRE(w->mapped);

  XWarpPointer(g.dpy, 0, w->xwin, 0, 0, 0, 0, 40, 40);
  XSync(g.dpy, False);
  drain_events();
  app.input.clear();

  btn.press(1);
  drain_events();
  REQUIRE_EQ(count_event_kind(app.input, EventKind::MouseDown), 1);
  REQUIRE_EQ(w->buttons, button_bit(MouseButton::Left));

  // Hierarchy removes the last pen while the real XI2 implicit grab is still held.
  static XiDeviceInfo empty_sentinel = {};
  xi.query = [](Display*, int, int* n) -> XiDeviceInfo* {
    *n = 0;
    return &empty_sentinel;
  };
  xi.release = [](XiDeviceInfo*) {};
  XiHierarchyInfo removed = {.deviceid = 65534, .flags = XISlaveRemoved};
  XiHierarchyEvent hierarchy = {.num_info = 1, .info = &removed};
  xi_dispatch(XI_HierarchyChanged, &hierarchy);
  XSync(g.dpy, False);
  EXPECT(w->xi_events);
  EXPECT(w->xi_select_pending);

  btn.release();
  drain_events();
  REQUIRE_EQ(count_event_kind(app.input, EventKind::MouseUp), 1);
  EXPECT_EQ(w->buttons, 0);
  EXPECT(!w->xi_events);
  EXPECT(!w->xi_select_pending);
  EXPECT(!xi_server_selected(w->xwin));

  // Subsequent click works cleanly at the core level.
  app.input.clear();
  btn.press(1);
  drain_events();
  btn.release();
  drain_events();
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseDown), 1);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseUp), 1);
  EXPECT_EQ(w->buttons, 0);
}

ISOLATED_TEST(platform_x11_xi2_xtest_transition_core_to_xi_mid_press) {
  if (!getenv("IW_TEST_PRIVATE_XI_DISPLAY")) {
    test::skip("requires private X display");
    return;
  }
  if (!ready()) return;
  if (!xi.opcode) {
    test::skip("requires XI2");
    return;
  }
  const XTestApi* xt = xtest_api();
  if (!xt) {
    test::skip("requires libXtst / XTest");
    return;
  }

  XiStateGuard xig;
  XiRecorder app;
  Window* w = window_create({.width = 128, .height = 128}, &app);
  REQUIRE(w);
  XTestWindowGuard wg{w};
  XTestButtonGuard btn{xt->fake_button};

  xi.devices.clear();
  xi_select(w);
  REQUIRE(!w->xi_events);
  REQUIRE(!xi_server_selected(w->xwin));

  window_show(w);
  XSync(g.dpy, False);
  drain_events();
  REQUIRE(w->mapped);

  XWarpPointer(g.dpy, 0, w->xwin, 0, 0, 0, 0, 40, 40);
  XSync(g.dpy, False);
  drain_events();
  app.input.clear();

  btn.press(1);
  drain_events();
  REQUIRE_EQ(count_event_kind(app.input, EventKind::MouseDown), 1);
  REQUIRE_EQ(w->buttons, button_bit(MouseButton::Left));

  // Hierarchy adds a pen while the real core implicit grab is still held.
  static XiValuatorClassInfo pen_pressure = {};
  pen_pressure.type = XIValuatorClass;
  pen_pressure.sourceid = 65534;
  pen_pressure.number = 0;
  pen_pressure.label = xi.pressure;
  pen_pressure.min = 0;
  pen_pressure.max = 1024;
  pen_pressure.mode = XIModeAbsolute;
  static XiAnyClassInfo* pen_classes[] = {(XiAnyClassInfo*)&pen_pressure};
  static XiDeviceInfo fake_pen = {};
  fake_pen.deviceid = 65534;
  fake_pen.name = (char*)"Fake Pen";
  fake_pen.use = XISlavePointer;
  fake_pen.enabled = True;
  fake_pen.num_classes = 1;
  fake_pen.classes = pen_classes;
  xi.query = [](Display*, int, int* n) -> XiDeviceInfo* {
    *n = 1;
    return &fake_pen;
  };
  xi.release = [](XiDeviceInfo*) {};
  XiHierarchyInfo added = {.deviceid = 65534, .flags = XISlaveAdded};
  XiHierarchyEvent hierarchy = {.num_info = 1, .info = &added};
  xi_dispatch(XI_HierarchyChanged, &hierarchy);
  XSync(g.dpy, False);
  EXPECT(!w->xi_events);
  EXPECT(w->xi_select_pending);

  btn.release();
  drain_events();
  REQUIRE_EQ(count_event_kind(app.input, EventKind::MouseUp), 1);
  EXPECT_EQ(w->buttons, 0);
  EXPECT(w->xi_events);
  EXPECT(!w->xi_select_pending);
  EXPECT(xi_server_selected(w->xwin));

  // Subsequent click works cleanly at the XI2 level.
  app.input.clear();
  btn.press(1);
  drain_events();
  btn.release();
  drain_events();
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseDown), 1);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseUp), 1);
  EXPECT_EQ(w->buttons, 0);
}

// Lost releases (pressed mouse unplugged, unmap, grab loss, focus-out on touch) must clear held
// state and apply any deferred xi_select so the old level is never pinned.
ISOLATED_TEST(platform_x11_xi2_pending_select_flushes_on_cancel_and_removal) {
  if (!ready()) return;
  XiFixture f;
  xi.opcode = 131;
  xi.select = [](Display*, XWindow, XiEventMask*, int) -> int { return Success; };
  xi.query = [](Display*, int, int* count) -> XiDeviceInfo* {
    static XiDeviceInfo sentinel = {};
    *count = 0;
    return &sentinel;
  };
  xi.release = [](XiDeviceInfo*) {};

  // 1) Pressed XI2 mouse removed while transition to core is pending.
  xi.devices.clear();
  xi.devices.push({.source = 9, .eraser = true});
  f.w.xi_events = true;
  auto mouse = f.event(10);
  mouse.detail = 1;
  f.send(XI_ButtonPress, mouse);
  REQUIRE_EQ(f.w.buttons, button_bit(MouseButton::Left));
  xi.devices.clear();
  xi_select(&f.w);
  REQUIRE(f.w.xi_events && f.w.xi_select_pending);

  XiHierarchyInfo mouse_gone = {.deviceid = 10, .flags = XISlaveRemoved};
  XiHierarchyEvent h = {.num_info = 1, .info = &mouse_gone};
  xi_dispatch(XI_HierarchyChanged, &h);
  EXPECT_EQ(f.w.buttons, 0);
  EXPECT(!f.w.xi_events);
  EXPECT(!f.w.xi_select_pending);
  EXPECT_EQ(count_event_kind(f.app.input, EventKind::MouseCancel), 1);

  // 2) Core press + pending transition to XI2 -> UnmapNotify clears buttons and flushes xi_select.
  f.app.input.clear();
  XEvent down = {};
  down.xany.display = g.dpy;
  down.xbutton.type = kXButtonPress;
  down.xbutton.window = f.w.xwin;
  down.xbutton.button = 1;
  handle(down);
  REQUIRE_EQ(f.w.buttons, button_bit(MouseButton::Left));
  xi.devices.push({.source = 9, .eraser = true});
  xi_select(&f.w);
  REQUIRE(!f.w.xi_events && f.w.xi_select_pending);

  XEvent unmap = {};
  unmap.type = kXUnmapNotify;
  unmap.xany.display = g.dpy;
  unmap.xunmap.event = f.w.xwin;
  unmap.xunmap.window = f.w.xwin;
  handle(unmap);
  EXPECT_EQ(f.w.buttons, 0);
  EXPECT(f.w.xi_events);
  EXPECT(!f.w.xi_select_pending);
  EXPECT_EQ(count_event_kind(f.app.input, EventKind::MouseCancel), 1);

  // 3) XI2 press + pending transition to core -> XI_Leave(XINotifyGrab) flushes xi_select.
  f.app.input.clear();
  f.send(XI_ButtonPress, mouse);
  REQUIRE_EQ(f.w.buttons, button_bit(MouseButton::Left));
  xi.devices.clear();
  xi_select(&f.w);
  REQUIRE(f.w.xi_events && f.w.xi_select_pending);

  XiLeaveEvent leave = {};
  leave.event = f.w.xwin;
  leave.deviceid = 2;
  leave.sourceid = 10;
  leave.mode = XINotifyGrab;
  xi_dispatch(XI_Leave, &leave);
  EXPECT_EQ(f.w.buttons, 0);
  EXPECT(!f.w.xi_events);
  EXPECT(!f.w.xi_select_pending);
  EXPECT_EQ(count_event_kind(f.app.input, EventKind::MouseCancel), 1);

  // 4) Core press + pending transition to XI2 -> core LeaveNotify(NotifyGrab) flushes xi_select.
  f.app.input.clear();
  handle(down);
  REQUIRE_EQ(f.w.buttons, button_bit(MouseButton::Left));
  xi.devices.push({.source = 9, .eraser = true});
  xi_select(&f.w);
  REQUIRE(!f.w.xi_events && f.w.xi_select_pending);

  XEvent core_leave = {};
  core_leave.type = kXLeaveNotify;
  core_leave.xany.display = g.dpy;
  core_leave.xcrossing.window = f.w.xwin;
  core_leave.xcrossing.mode = NotifyGrab;
  handle(core_leave);
  EXPECT_EQ(f.w.buttons, 0);
  EXPECT(f.w.xi_events);
  EXPECT(!f.w.xi_select_pending);
  EXPECT_EQ(count_event_kind(f.app.input, EventKind::MouseCancel), 1);

  // 5) Touch contact + pending transition to core -> FocusOut cancels contact and flushes xi_select.
  f.app.input.clear();
  xi.devices.push({.source = 7, .touch = true});
  auto touch = f.event(7);
  touch.detail = 1;
  f.send(XI_TouchBegin, touch);
  REQUIRE_EQ(f.w.contacts.len, 1);
  xi.devices.clear();
  xi_select(&f.w);
  REQUIRE(f.w.xi_events && f.w.xi_select_pending);

  XEvent fo = {};
  fo.type = kXFocusOut;
  fo.xany.display = g.dpy;
  fo.xfocus.window = f.w.xwin;
  handle(fo);
  EXPECT_EQ(f.w.contacts.len, 0);
  EXPECT(!f.w.xi_events);
  EXPECT(!f.w.xi_select_pending);

  // 6) Master removed clears both contacts and buttons on that master and flushes xi_select.
  f.app.input.clear();
  xi.devices.push({.source = 7, .touch = true});
  xi_select(&f.w);
  REQUIRE(f.w.xi_events);
  f.send(XI_TouchBegin, touch);
  f.send(XI_ButtonPress, mouse);
  REQUIRE_EQ(f.w.contacts.len, 1);
  REQUIRE_EQ(f.w.buttons, button_bit(MouseButton::Left));
  xi.devices.clear();
  xi_select(&f.w);
  REQUIRE(f.w.xi_events && f.w.xi_select_pending);

  XiHierarchyInfo master_gone = {.deviceid = 2, .flags = XIMasterRemoved};
  XiHierarchyEvent hm = {.num_info = 1, .info = &master_gone};
  xi_dispatch(XI_HierarchyChanged, &hm);
  EXPECT_EQ(f.w.contacts.len, 0);
  EXPECT_EQ(f.w.buttons, 0);
  EXPECT(!f.w.xi_events);
  EXPECT(!f.w.xi_select_pending);
  EXPECT_EQ(count_event_kind(f.app.input, EventKind::MouseCancel), 2);
}

// Review R3 MEDIUM: non-initiating mouse buttons (core + XI2) and pen barrel/tip chords held
// across drag_start must cancel so swallowed releases never stick buttons/contacts or pin
// xi_select_pending, while concurrent touch contacts stay active for XI_TouchEnd.
ISOLATED_TEST(platform_x11_xi2_drag_start_cancels_mouse_and_pen_chords) {
  if (!ready()) return;
  if (!xi.opcode) {
    test::skip("requires XI2");
    return;
  }
  PrivateClipboard clip;
  if (!clip.ok) return;

  XiStateGuard xig;
  static XiValuatorClassInfo pen_pressure = {};
  pen_pressure.type = XIValuatorClass;
  pen_pressure.sourceid = 9001;
  pen_pressure.number = 0;
  pen_pressure.label = xi.pressure;
  pen_pressure.min = 0;
  pen_pressure.max = 1024;
  pen_pressure.mode = XIModeAbsolute;
  static XiAnyClassInfo* pen_classes[] = {(XiAnyClassInfo*)&pen_pressure};
  static XiDeviceInfo fake_pen = {};
  fake_pen.deviceid = 9001;
  fake_pen.name = (char*)"Fake Pen";
  fake_pen.use = XISlavePointer;
  fake_pen.enabled = True;
  fake_pen.num_classes = 1;
  fake_pen.classes = pen_classes;
  static XiDeviceInfo empty_sentinel = {};

  auto set_query_pen = [] {
    xi.query = [](Display*, int, int* n) -> XiDeviceInfo* {
      *n = 1;
      return &fake_pen;
    };
    xi.release = [](XiDeviceInfo*) {};
  };
  auto set_query_empty = [] {
    xi.query = [](Display*, int, int* n) -> XiDeviceInfo* {
      *n = 0;
      return &empty_sentinel;
    };
    xi.release = [](XiDeviceInfo*) {};
  };

  auto send_core = [](Window* w, int type, unsigned int button, unsigned long serial = 0) {
    XEvent ev = {};
    ev.xany.display = g.dpy;
    ev.xbutton.type = type;
    ev.xbutton.window = w->xwin;
    ev.xbutton.button = button;
    ev.xbutton.serial = serial;
    ev.xbutton.x = 16;
    ev.xbutton.y = 16;
    handle(ev);
  };
  auto send_xi = [](Window* w, int type, int source, int detail) {
    XiDeviceEvent e = {};
    e.event = w->xwin;
    e.deviceid = 2;
    e.sourceid = source;
    e.detail = detail;
    e.event_x = 16;
    e.event_y = 16;
    e.time = CurrentTime;
    e.evtype = type;
    xi_dispatch(type, &e);
  };

  // 1) Core mouse chord (Right + X1 held, Left initiates drag) + mid-drag pen plug (core -> XI2).
  {
    XiRecorder app;
    xi.devices.clear();
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    XTestWindowGuard wg{w};
    window_show(w);
    XSync(g.dpy, False);
    drain_events();
    REQUIRE(!w->xi_events);

    send_core(w, kXButtonPress, 3);  // Right
    send_core(w, kXButtonPress, 8);  // X1
    send_core(w, kXButtonPress, 1);  // Left (initiating)
    REQUIRE_EQ(w->buttons, (u8)(button_bit(MouseButton::Left) | button_bit(MouseButton::Right) | button_bit(MouseButton::X1)));
    app.input.clear();

    bool done = false;
    REQUIRE(drag_start(w, {.data = {.text = "core chord"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
    EXPECT(drag.active);
    EXPECT_EQ(w->buttons, 0);
    EXPECT_EQ(w->xi_buttons, 0);
    EXPECT(w->contacts.empty());
    EXPECT_EQ(count_event_kind(app.input, EventKind::MouseCancel), 1);

    // Pen plugs in mid-drag -> xi_select deferred while drag is active.
    set_query_pen();
    XiHierarchyInfo added = {.deviceid = 9001, .flags = XISlaveAdded};
    XiHierarchyEvent h = {.num_info = 1, .info = &added};
    xi_dispatch(XI_HierarchyChanged, &h);
    EXPECT(!w->xi_events);
    EXPECT(w->xi_select_pending);

    // Non-initiating releases are swallowed mid-drag; initiating release ends drag and flushes select.
    send_core(w, kXButtonRelease, 3);
    send_core(w, kXButtonRelease, 8);
    EXPECT(drag.active);
    send_core(w, kXButtonRelease, 1);
    run_posted();
    EXPECT(done);
    EXPECT(!drag.active);
    EXPECT_EQ(w->buttons, 0);
    EXPECT_EQ(w->xi_buttons, 0);
    EXPECT(w->contacts.empty());
    EXPECT(w->xi_events);
    EXPECT(!w->xi_select_pending);
  }

  // 2) XI2 mouse chord (Right held, Left initiates drag) + mid-drag pen unplug (XI2 -> core).
  {
    XiRecorder app;
    xi.devices.clear();
    xi.devices.push({.source = 9001, .pressure = {0, 0, 1024}});
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    XTestWindowGuard wg{w};
    window_show(w);
    XSync(g.dpy, False);
    drain_events();
    REQUIRE(w->xi_events);

    send_xi(w, XI_ButtonPress, 9002, 3);  // Right
    send_xi(w, XI_ButtonPress, 9002, 1);  // Left (initiating)
    REQUIRE_EQ(w->buttons, (u8)(button_bit(MouseButton::Left) | button_bit(MouseButton::Right)));
    REQUIRE_EQ(w->xi_buttons, w->buttons);
    app.input.clear();

    bool done = false;
    REQUIRE(drag_start(w, {.data = {.text = "xi2 chord"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
    EXPECT(drag.active);
    EXPECT_EQ(w->buttons, 0);
    EXPECT_EQ(w->xi_buttons, 0);
    EXPECT(w->contacts.empty());
    EXPECT_EQ(count_event_kind(app.input, EventKind::MouseCancel), 1);

    // Last pen unplugged mid-drag -> xi_select deferred until drag_end.
    set_query_empty();
    XiHierarchyInfo removed = {.deviceid = 9001, .flags = XISlaveRemoved};
    XiHierarchyEvent h = {.num_info = 1, .info = &removed};
    xi_dispatch(XI_HierarchyChanged, &h);
    EXPECT(w->xi_events);
    EXPECT(w->xi_select_pending);

    send_xi(w, XI_ButtonRelease, 9002, 3);
    EXPECT(drag.active);
    send_xi(w, XI_ButtonRelease, 9002, 1);
    run_posted();
    EXPECT(done);
    EXPECT(!drag.active);
    EXPECT_EQ(w->buttons, 0);
    EXPECT_EQ(w->xi_buttons, 0);
    EXPECT(w->contacts.empty());
    EXPECT(!w->xi_events);
    EXPECT(!w->xi_select_pending);

    // Core mouse delivery is no longer suppressed by xi_core_ignored.
    app.input.clear();
    unsigned long after_serial = w->xi_serial + 1;
    send_core(w, kXButtonPress, 1, after_serial);
    send_core(w, kXButtonRelease, 1, after_serial + 1);
    EXPECT_EQ(count_event_kind(app.input, EventKind::MouseDown), 1);
    EXPECT_EQ(count_event_kind(app.input, EventKind::MouseUp), 1);
    EXPECT_EQ(w->buttons, 0);
  }

  // 3) Pen chord (barrel detail=2 held, tip detail=1 initiates drag) with concurrent touch contact:
  // pen barrel cancels while touch contact survives and settles via XI_TouchEnd.
  {
    XiRecorder app;
    xi.devices.clear();
    xi.devices.push({.source = 9001, .pressure = {0, 0, 1024}});
    xi.devices.push({.source = 9003, .touch = true});
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    XTestWindowGuard wg{w};
    window_show(w);
    XSync(g.dpy, False);
    drain_events();
    REQUIRE(w->xi_events);

    send_xi(w, XI_TouchBegin, 9003, 42);
    send_xi(w, XI_ButtonPress, 9001, 2);  // barrel
    send_xi(w, XI_ButtonPress, 9001, 1);  // tip (initiating)
    REQUIRE_EQ(w->contacts.len, 2);
    app.input.clear();

    bool done = false;
    REQUIRE(drag_start(w, {.data = {.text = "pen chord"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
    EXPECT(drag.active);
    EXPECT_EQ(w->buttons, 0);
    EXPECT_EQ(w->xi_buttons, 0);
    EXPECT_EQ(w->contacts.len, 1);
    if (w->contacts.len == 1) EXPECT(w->contacts[0].pointer.type == PointerType::Touch);
    EXPECT_EQ(count_event_kind(app.input, EventKind::MouseCancel), 1);
    EXPECT_EQ(count_event_kind(app.input, EventKind::MouseLeave), 1);
    if (app.input.len >= 2) {
      EXPECT(app.input[0].kind == EventKind::MouseCancel && app.input[0].pointer.type == PointerType::Pen);
      EXPECT(app.input[1].kind == EventKind::MouseLeave && app.input[1].pointer.type == PointerType::Pen);
    }

    // Touch contact still receives XI_TouchEnd while drag.active is true.
    send_xi(w, XI_TouchEnd, 9003, 42);
    EXPECT(w->contacts.empty());
    EXPECT(drag.active);

    // Hierarchy removes devices mid-drag (without matching drag.xi_source) -> xi_select deferred.
    set_query_empty();
    XiHierarchyInfo removed = {.deviceid = 9003, .flags = XISlaveRemoved};
    XiHierarchyEvent h = {.num_info = 1, .info = &removed};
    xi_dispatch(XI_HierarchyChanged, &h);
    EXPECT(w->xi_events);
    EXPECT(w->xi_select_pending);

    // Barrel release is swallowed; tip release ends drag and flushes deferred xi_select.
    send_xi(w, XI_ButtonRelease, 9001, 2);
    EXPECT(drag.active);
    send_xi(w, XI_ButtonRelease, 9001, 1);
    run_posted();
    EXPECT(done);
    EXPECT(!drag.active);
    EXPECT_EQ(w->buttons, 0);
    EXPECT_EQ(w->xi_buttons, 0);
    EXPECT(w->contacts.empty());
    EXPECT(!w->xi_events);
    EXPECT(!w->xi_select_pending);
  }
}

// Review R3 MEDIUM: if a MouseCancel callback during drag_start destroys (and sweeps) w,
// drag_start aborts cleanly with drag_end({}), returns false without calling done, and avoids UAF.
ISOLATED_TEST(platform_x11_xi2_drag_start_cancel_reentrant_destroy) {
  if (!ready()) return;
  if (!xi.opcode) {
    test::skip("requires XI2");
    return;
  }
  PrivateClipboard clip;
  if (!clip.ok) return;

  XiStateGuard xig;

  // 1) Core mouse chord: MouseCancel destroys and sweeps w.
  {
    XiRecorder app;
    xi.devices.clear();
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    window_show(w);
    XSync(g.dpy, False);
    drain_events();

    bool destroyed = false;
    app.hook = [&](const Event& ev) {
      if (!destroyed && ev.kind == EventKind::MouseCancel) {
        destroyed = true;
        window_destroy(w);
        sweep_dead_windows();
      }
    };

    XEvent ev = {};
    ev.xany.display = g.dpy;
    ev.xbutton.type = kXButtonPress;
    ev.xbutton.window = w->xwin;
    ev.xbutton.button = 3;
    handle(ev);
    ev.xbutton.button = 1;
    handle(ev);

    bool done = false;
    bool started =
        drag_start(w, {.data = {.text = "reentrant mouse"}, .effects = DropCopy}, [&](const DragResult&) { done = true; });
    run_posted();
    EXPECT(destroyed);
    EXPECT(!started);
    EXPECT(!drag.active);
    EXPECT_EQ(drag.xi_grab_device, 0);
    EXPECT(!done);
    if (!destroyed) {
      if (drag.active) {
        drag_end({});
        run_posted();
      }
      window_destroy(w);
      sweep_dead_windows();
    }
  }

  // 2) XI2 pen chord: MouseCancel destroys and sweeps w.
  {
    XiRecorder app;
    xi.devices.clear();
    xi.devices.push({.source = 9001, .pressure = {0, 0, 1024}});
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    window_show(w);
    XSync(g.dpy, False);
    drain_events();

    bool destroyed = false;
    app.hook = [&](const Event& ev) {
      if (!destroyed && ev.kind == EventKind::MouseCancel) {
        destroyed = true;
        window_destroy(w);
        sweep_dead_windows();
      }
    };

    XiDeviceEvent e = {};
    e.event = w->xwin;
    e.deviceid = 2;
    e.sourceid = 9001;
    e.event_x = 16;
    e.event_y = 16;
    e.time = CurrentTime;
    e.evtype = XI_ButtonPress;
    e.detail = 2;
    xi_dispatch(XI_ButtonPress, &e);
    e.detail = 1;
    xi_dispatch(XI_ButtonPress, &e);

    bool done = false;
    bool started =
        drag_start(w, {.data = {.text = "reentrant pen"}, .effects = DropCopy}, [&](const DragResult&) { done = true; });
    run_posted();
    EXPECT(destroyed);
    EXPECT(!started);
    EXPECT(!drag.active);
    EXPECT_EQ(drag.xi_grab_device, 0);
    EXPECT(!done);
    if (!destroyed) {
      if (drag.active) {
        drag_end({});
        run_posted();
      }
      window_destroy(w);
      sweep_dead_windows();
    }
  }

  // 3) Neither aborted drag leaked a server pointer grab: a follow-up drag starts and finishes cleanly.
  {
    XiRecorder app;
    xi.devices.clear();
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    XTestWindowGuard wg{w};
    window_show(w);
    XSync(g.dpy, False);
    drain_events();

    XEvent ev = {};
    ev.xany.display = g.dpy;
    ev.xbutton.type = kXButtonPress;
    ev.xbutton.window = w->xwin;
    ev.xbutton.button = 1;
    handle(ev);
    bool done = false;
    REQUIRE(drag_start(w, {.data = {.text = "after abort"}, .effects = DropCopy}, [&](const DragResult&) { done = true; }));
    ev.xbutton.type = kXButtonRelease;
    handle(ev);
    run_posted();
    EXPECT(done);
    EXPECT(!drag.active);
  }
}

// Review R4/R5 MEDIUM: reentrant MouseCancel during drag_start must distinguish same-window drag
// replacement (ABA) via drag.generation, skip post-release drag_motion, send XdndLeave only when
// aborting a non-dropped target on window destroy, and asynchronously post done (returning true)
// when XdndFinished completes the drop during xi_cancel without disturbing any replacement drag.
ISOLATED_TEST(platform_x11_xi2_drag_start_cancel_reentrant_replace_and_release) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;

  XiStateGuard xig;
  KeyCode esc_code = XKeysymToKeycode(g.dpy, XK_Escape);
  REQUIRE(esc_code != 0);

  struct XdndTargetGuard {
    XWindow win = 0;
    int cx = 0;
    int cy = 0;
    bool create() {
      XWindowAttributes root_attr = {};
      XGetWindowAttributes(g.dpy, g.root, &root_attr);
      XWindow qroot = 0, qchild = 0;
      int rx = 0, ry = 0, wx = 0, wy = 0;
      unsigned qmask = 0;
      XQueryPointer(g.dpy, g.root, &qroot, &qchild, &rx, &ry, &wx, &wy, &qmask);
      int ox = rx < 120 && root_attr.width >= 200 ? 140 : 10;
      int oy = ry < 120 && root_attr.height >= 200 ? 140 : 10;
      XSetWindowAttributes a = {};
      a.override_redirect = True;
      win = XCreateWindow(g.dpy, g.root, ox, oy, 40, 40, 0, CopyFromParent, InputOnly, CopyFromParent, CWOverrideRedirect, &a);
      if (!win) return false;
      long version = 5;
      XChangeProperty(g.dpy, win, g.a.xdnd_aware, XA_ATOM, 32, PropModeReplace, (const unsigned char*)&version, 1);
      XMapRaised(g.dpy, win);
      XSync(g.dpy, False);
      cx = ox + 20;
      cy = oy + 20;
      return true;
    }
    void drain_messages(u32* enter, u32* pos, u32* drop, u32* leave) {
      XSync(g.dpy, False);
      XEvent cev = {};
      while (XCheckTypedWindowEvent(g.dpy, win, kXClientMessage, &cev)) {
        Atom t = cev.xclient.message_type;
        if (enter && t == g.a.xdnd_enter) ++(*enter);
        else if (pos && t == g.a.xdnd_position) ++(*pos);
        else if (drop && t == g.a.xdnd_drop) ++(*drop);
        else if (leave && t == g.a.xdnd_leave) ++(*leave);
      }
    }
    ~XdndTargetGuard() {
      if (win) {
        XDestroyWindow(g.dpy, win);
        XSync(g.dpy, False);
      }
    }
  };

  struct Ops {
    static void button(Window* w, int type, unsigned int button) {
      XEvent ev = {};
      ev.xany.display = g.dpy;
      ev.xbutton.type = type;
      ev.xbutton.window = w->xwin;
      ev.xbutton.button = button;
      ev.xbutton.x = 16;
      ev.xbutton.y = 16;
      handle(ev);
    }
    static void motion(Window* w, int rx, int ry) {
      XEvent ev = {};
      ev.xany.display = g.dpy;
      ev.xmotion.type = kXMotionNotify;
      ev.xmotion.window = w->xwin;
      ev.xmotion.x_root = rx;
      ev.xmotion.y_root = ry;
      handle(ev);
    }
    static void xdnd_status(XWindow target, Atom action) {
      XEvent ev = {};
      ev.xany.display = g.dpy;
      ev.xclient.type = kXClientMessage;
      ev.xclient.window = g.helper;
      ev.xclient.message_type = g.a.xdnd_status;
      ev.xclient.format = 32;
      ev.xclient.data.l[0] = (long)target;
      ev.xclient.data.l[1] = 1;
      ev.xclient.data.l[4] = (long)action;
      handle(ev);
    }
    static void xdnd_finished(XWindow target, Atom action) {
      XEvent ev = {};
      ev.xany.display = g.dpy;
      ev.xclient.type = kXClientMessage;
      ev.xclient.window = g.helper;
      ev.xclient.message_type = g.a.xdnd_finished;
      ev.xclient.format = 32;
      ev.xclient.data.l[0] = (long)target;
      ev.xclient.data.l[1] = 1;
      ev.xclient.data.l[2] = (long)action;
      handle(ev);
    }
  };

  // 1) Same-window drag replacement (ABA): MouseCancel ends drag 1 via Escape and starts drag 2
  // on the same window w. Outer drag_start must return false and preserve drag 2's done callback.
  {
    XiRecorder app;
    xi.devices.clear();
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    XTestWindowGuard wg{w};
    window_show(w);
    XSync(g.dpy, False);
    drain_events();

    struct State {
      Window* w;
      KeyCode esc;
      bool replaced = false;
      bool started2 = false;
      bool done2 = false;
    } st{w, esc_code};
    app.hook = [&st](const Event& ev) {
      if (!st.replaced && ev.kind == EventKind::MouseCancel) {
        st.replaced = true;
        XEvent esc = {};
        esc.xany.display = g.dpy;
        esc.xkey.type = kXKeyPress;
        esc.xkey.window = st.w->xwin;
        esc.xkey.keycode = st.esc;
        handle(esc);
        Ops::button(st.w, kXButtonPress, 1);
      } else if (st.replaced && !st.started2 && ev.kind == EventKind::MouseDown) {
        st.started2 =
            drag_start(st.w, {.data = {.text = "drag 2"}, .effects = DropCopy}, [&st](const DragResult&) { st.done2 = true; });
      }
    };

    Ops::button(w, kXButtonPress, 3);
    Ops::button(w, kXButtonPress, 1);
    bool done1 = false;
    bool started1 = drag_start(w, {.data = {.text = "drag 1"}, .effects = DropCopy}, [&](const DragResult&) { done1 = true; });
    EXPECT(st.replaced);
    EXPECT(st.started2);
    EXPECT(!started1);
    EXPECT(drag.active);
    EXPECT_EQ(drag.grab, w->xwin);

    Ops::button(w, kXButtonRelease, 1);
    run_posted();
    EXPECT(!drag.active);
    EXPECT(st.done2);
    EXPECT(!done1);
    if (drag.active) {
      drag_end({});
      run_posted();
    }
  }

  // 2) Reentrant move over an XdndAware target and release during MouseCancel (both waiting on
  // XdndStatus and post-drop waiting on XdndFinished): drag_start must not call drag_motion after
  // release or send a post-drop XdndLeave.
  for (int drop_during_cancel = 0; drop_during_cancel < 2; ++drop_during_cancel) {
    XiRecorder app;
    xi.devices.clear();
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    XTestWindowGuard wg{w};
    window_show(w);
    XSync(g.dpy, False);
    drain_events();

    XdndTargetGuard target;
    REQUIRE(target.create());
    XWindow dest = 0;
    u32 ver = 0;
    REQUIRE_EQ(drag_target_at(target.cx, target.cy, &dest, &ver), target.win);

    struct State {
      Window* w;
      XdndTargetGuard* target;
      int drop_during_cancel;
      bool pumped = false;
    } st{w, &target, drop_during_cancel};
    app.hook = [&st](const Event& ev) {
      if (!st.pumped && ev.kind == EventKind::MouseCancel) {
        st.pumped = true;
        Ops::motion(st.w, st.target->cx, st.target->cy);
        if (st.drop_during_cancel) Ops::xdnd_status(st.target->win, g.a.xdnd_copy);
        Ops::button(st.w, kXButtonRelease, 1);
      }
    };

    Ops::button(w, kXButtonPress, 3);
    Ops::button(w, kXButtonPress, 1);
    bool done = false;
    DropEffect got_effect = DropNone;
    bool started = drag_start(w, {.data = {.text = "released"}, .effects = DropCopy}, [&](const DragResult& r) {
      done = true;
      got_effect = r.effect;
    });
    u32 enter = 0, pos = 0, drop = 0, leave = 0;
    target.drain_messages(&enter, &pos, &drop, &leave);
    EXPECT(st.pumped);
    EXPECT(started);
    EXPECT(drag.active);
    EXPECT(drag.released);
    EXPECT_EQ(drag.target, target.win);
    EXPECT_EQ(enter, 1);
    EXPECT_EQ(pos, 1);
    EXPECT_EQ(leave, 0);
    EXPECT_EQ(drop, (u32)(drop_during_cancel ? 1 : 0));

    if (!drop_during_cancel) {
      Ops::xdnd_status(target.win, g.a.xdnd_copy);
      target.drain_messages(&enter, &pos, &drop, &leave);
      EXPECT_EQ(drop, 1);
      EXPECT_EQ(leave, 0);
    }
    Ops::xdnd_finished(target.win, g.a.xdnd_copy);
    run_posted();
    EXPECT(!drag.active);
    EXPECT(done);
    EXPECT_EQ(got_effect, DropCopy);
    if (drag.active) {
      drag_leave_target();
      drag_end({});
      run_posted();
    }
  }

  // 3) Reentrant move over an XdndAware target followed by window destroy during MouseCancel
  // (before drop and post-drop): drag_start must send XdndLeave only when !drag.dropped, return
  // false, skip done, and avoid UAF on the destroyed window.
  for (int drop_before_destroy = 0; drop_before_destroy < 2; ++drop_before_destroy) {
    XiRecorder app;
    xi.devices.clear();
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    XTestWindowGuard wg{w};
    window_show(w);
    XSync(g.dpy, False);
    drain_events();

    XdndTargetGuard target;
    REQUIRE(target.create());
    XWindow dest = 0;
    u32 ver = 0;
    REQUIRE_EQ(drag_target_at(target.cx, target.cy, &dest, &ver), target.win);

    struct State {
      Window* w;
      XTestWindowGuard* wg;
      XdndTargetGuard* target;
      int drop_before_destroy;
      bool destroyed = false;
    } st{w, &wg, &target, drop_before_destroy};
    app.hook = [&st](const Event& ev) {
      if (!st.destroyed && ev.kind == EventKind::MouseCancel) {
        st.destroyed = true;
        Ops::motion(st.w, st.target->cx, st.target->cy);
        if (st.drop_before_destroy) {
          Ops::xdnd_status(st.target->win, g.a.xdnd_copy);
          Ops::button(st.w, kXButtonRelease, 1);
        }
        st.wg->w = nullptr;
        window_destroy(st.w);
        sweep_dead_windows();
      }
    };

    Ops::button(w, kXButtonPress, 3);
    Ops::button(w, kXButtonPress, 1);
    bool done = false;
    bool started =
        drag_start(w, {.data = {.text = "destroy target"}, .effects = DropCopy}, [&](const DragResult&) { done = true; });
    u32 enter = 0, pos = 0, drop = 0, leave = 0;
    target.drain_messages(&enter, &pos, &drop, &leave);
    run_posted();
    EXPECT(st.destroyed);
    EXPECT(!started);
    EXPECT(!drag.active);
    EXPECT(!done);
    EXPECT_EQ(enter, 1);
    EXPECT_EQ(pos, 1);
    EXPECT_EQ(drop, (u32)(drop_before_destroy ? 1 : 0));
    EXPECT_EQ(leave, (u32)(drop_before_destroy ? 0 : 1));
    if (drag.active) {
      drag_leave_target();
      drag_end({});
      run_posted();
    }
  }

  // 4) Reentrant full drop completion (MotionNotify -> XdndStatus -> ButtonRelease -> XdndDrop ->
  // XdndFinished) during MouseCancel, both standalone and followed by a replacement drag: outer
  // drag_start must return true, defer done asynchronously until pump(), deliver DropMove with
  // delete_source, and leave any subsequent replacement drag untouched.
  for (int replace_after_finish = 0; replace_after_finish < 2; ++replace_after_finish) {
    XiRecorder app;
    xi.devices.clear();
    Window* w = window_create({.width = 64, .height = 64}, &app);
    REQUIRE(w);
    XTestWindowGuard wg{w};
    window_show(w);
    XSync(g.dpy, False);
    drain_events();

    XdndTargetGuard target;
    REQUIRE(target.create());
    XWindow dest = 0;
    u32 ver = 0;
    REQUIRE_EQ(drag_target_at(target.cx, target.cy, &dest, &ver), target.win);

    struct State {
      Window* w;
      XdndTargetGuard* target;
      int replace_after_finish;
      bool pumped = false;
      bool done = false;
      DragResult result;
      bool started2 = false;
      bool done2 = false;
      DragResult result2;
    } st{w, &target, replace_after_finish};
    app.hook = [&st](const Event& ev) {
      if (!st.pumped && ev.kind == EventKind::MouseCancel) {
        st.pumped = true;
        Ops::motion(st.w, st.target->cx, st.target->cy);
        Ops::xdnd_status(st.target->win, g.a.xdnd_move);
        Ops::button(st.w, kXButtonRelease, 1);
        Ops::xdnd_finished(st.target->win, g.a.xdnd_move);
        if (st.replace_after_finish) Ops::button(st.w, kXButtonPress, 1);
      } else if (st.replace_after_finish && st.pumped && !st.started2 && ev.kind == EventKind::MouseDown) {
        st.started2 = drag_start(st.w, {.data = {.text = "drag 2"}, .effects = DropCopy}, [&st](const DragResult& r) {
          st.done2 = true;
          st.result2 = r;
        });
      }
    };

    Ops::button(w, kXButtonPress, 3);
    Ops::button(w, kXButtonPress, 1);
    bool started = drag_start(w, {.data = {.text = "move"}, .effects = DropCopy | DropMove}, [&st](const DragResult& r) {
      st.done = true;
      st.result = r;
    });
    u32 enter = 0, pos = 0, drop = 0, leave = 0;
    target.drain_messages(&enter, &pos, &drop, &leave);
    EXPECT(st.pumped);
    EXPECT(started);
    EXPECT(!st.done);
    EXPECT_EQ(enter, 1);
    EXPECT_EQ(pos, 1);
    EXPECT_EQ(drop, 1);
    EXPECT_EQ(leave, 0);
    if (replace_after_finish) {
      EXPECT(st.started2);
      EXPECT(drag.active);
      EXPECT_EQ(drag.grab, w->xwin);
      EXPECT(!st.done2);
    } else {
      EXPECT(!drag.active);
    }

    pump();
    EXPECT(st.done);
    EXPECT_EQ(st.result.effect, DropMove);
    EXPECT(st.result.delete_source);
    if (replace_after_finish) {
      EXPECT(drag.active);
      EXPECT(!st.done2);
      Ops::button(w, kXButtonRelease, 1);
      pump();
      EXPECT(!drag.active);
      EXPECT(st.done2);
      EXPECT_EQ(st.result2.effect, DropNone);
    }
    if (drag.active) {
      drag_leave_target();
      drag_end({});
      run_posted();
    }
  }
}

#if __has_include("test_files.cpp")
TEST(x11_owned_cut_partial_retry) {
  // Only the authenticated disposable X server started by the fixture, never a desktop.
  if (!getenv("IW_PRIVATE_CUT_FIXTURE")) return test::skip("requires private X11 fixture");
  REQUIRE(ready());
  using namespace iw::test_files;
  ArenaScope scope(scratch());
  PrivateOpLoop loop;
  Str names[] = {"src/a", "src/b", "dst/a", "dst/b", "dst/b (2)", "src", "dst"};
  OwnedOpFolder d("cut-echo", {names, IW_COUNT(names)});
  REQUIRE(d.root.len());
  REQUIRE(make_dir(d.at("src")) && make_dir(d.at("dst")));
  REQUIRE(write_file(d.at("src/a"), "a") && write_file(d.at("src/b"), "b") && write_file(d.at("dst/b"), "keep"));
  Fixture f;
  f.m.host.clipboard_write = [](Slice<const Str> paths, bool cut) {
    TransferData data;
    data.files = paths;
    data.files_effect = cut ? DropMove : DropCopy;
    return clipboard_write(data);
  };
  f.m.host.clipboard_read = [](Arena& a, Slice<const Str>* paths, bool* cut) {
    TransferData data;
    if (!clipboard_read(a, &data, FormatFiles)) return false;
    *paths = data.files;
    *cut = data.files_effect == DropMove;
    return true;
  };
  f.m.host.clipboard_change_count = [] { return clipboard_change_count(); };
  clipboard_change_count();  // subscribe before the owner change
  REQUIRE(g.xfixes_event);
  files::tab_open(&f.m, d.at("src"));
  REQUIRE(f.wait_listed());
  files::click_row(&f.m, f.row_of("a"), 0);
  files::click_row(&f.m, f.row_of("b"), files::ClickToggle);
  files::copy_selection(&f.m, true);
  XSync(g.dpy, False);
  platform::pump();
  files::tab_open(&f.m, d.at("dst"));
  REQUIRE(f.wait_listed());
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len; }));
  files::resolve_conflict(&f.m, fs::Resolution::Skip, false);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  REQUIRE(!exists(d.at("src/a")) && write_file(d.at("src/a"), "new"));
  files::paste(&f.m);
  REQUIRE(wait_for([&] { return f.m.conflicts.len; }));
  EXPECT_EQ(f.m.ops[0]->sources.len, 1);
  files::resolve_conflict(&f.m, f.m.ops[0]->sources.len == 1 ? fs::Resolution::KeepBoth : fs::Resolution::Cancel, true);
  REQUIRE(wait_for([&] { return !f.m.ops.len; }));
  EXPECT(exists(d.at("src/a")) && !exists(d.at("src/b")));
}
#endif

// A thread playing the other app, stopped and joined however the test ends (a failed REQUIRE
// returns early): it never outlives the objects it uses or runs on into the next test. Declared
// after those objects, so it goes first.
struct Helper {
  Thread* thread = nullptr;
  test::ThreadFlag* stop = nullptr;  // the thread's loops end once it is set
  Helper() = default;
  Helper(Fn<void()> fn, const char* name, test::ThreadFlag* stop_flag) { start(fn, name, stop_flag); }
  ~Helper() { join(); }
  Helper(const Helper&) = delete;
  Helper& operator=(const Helper&) = delete;
  void start(Fn<void()> fn, const char* name, test::ThreadFlag* stop_flag) {
    stop = stop_flag;
    thread = thread_start(fn, name);
  }
  void join() {
    if (!thread) return;
    *stop = true;
    thread_join(thread);
    thread = nullptr;
  }
};

// A responsive peer should not lose to the production one-second step on a loaded runner.
// Only deliberately hung peers get the short step.
constexpr int kPeerStepMs = (int)(test::kWatchdogNs / 1'000'000);
struct StepMs {
  int saved = g.test_step_ms;
  explicit StepMs(int ms = kPeerStepMs) { g.test_step_ms = ms; }
  ~StepMs() { g.test_step_ms = saved; }
};

// Records a window's events, strings copied.
struct Recorder final : App {
  struct Rec {
    EventKind kind;
    u8 mods = 0;
    Key key = Key::Unknown;
    u32 codepoint = 0;
    String text;
    u32 caret = 0;
    Array<ImeSegment> segments;
    u8 formats = 0, effects = 0;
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
    r.mods = e.mods;
    r.key = e.key;
    r.codepoint = e.codepoint;
    r.text.append(e.text);
    r.caret = e.caret;
    for (const ImeSegment& s : e.segments) r.segments.push(s);
    r.formats = e.formats;
    r.effects = e.effects;
    r.pos = e.pos;
    if (e.data) r.data = pu::transfer_copy(arena, *e.data);
    if (e.kind == EventKind::DragEnter || e.kind == EventKind::DragOver) window_set_drop_effect(w, answer);
  }
  void on_frame(Window*) override {}
};

// The other app: its own connection and window.
struct Peer {
  Display* dpy = nullptr;
  XWindow win = 0;
  Atom prop = 0;
  bool open() {
    dpy = XOpenDisplay(nullptr);
    if (!dpy) return false;
    XSetWindowAttributes a = {};
    a.event_mask = PropertyChangeMask;
    win = XCreateWindow(dpy, DefaultRootWindow(dpy), 0, 0, 1, 1, 0, CopyFromParent, InputOnly, CopyFromParent, CWEventMask, &a);
    prop = XInternAtom(dpy, "PEER_PROPERTY", False);
    return win != 0;
  }
  ~Peer() {
    if (dpy) XCloseDisplay(dpy);
  }
  Atom atom(const char* name) { return XInternAtom(dpy, name, False); }
  // Reads and deletes a property of the peer's window (format 32 items are longs).
  bool read(Atom p, Array<u8>* out, Atom* type, int* format) {
    unsigned long count = 0, after = 0;
    unsigned char* data = nullptr;
    out->clear();
    if (XGetWindowProperty(dpy, win, p, 0, 0x1FFFFFFF, True, AnyPropertyType, type, format, &count, &after, &data) != Success)
      return false;
    usize unit = *format == 32 ? sizeof(long) : 1;
    if (data && count) out->append(data, (u32)(count * unit));
    if (data) XFree(data);
    return true;
  }
  // Waits for an event of a type on the peer's connection while the app's side runs.
  bool wait(int type, XEvent* ev, bool (*accept)(const XEvent&, void*) = nullptr, void* arg = nullptr) {
    for (u64 end = time_ns() + test::kWatchdogNs;;) {
      platform::pump();  // the app answers
      XFlush(dpy);
      while (XPending(dpy)) {
        XNextEvent(dpy, ev);
        if (ev->type == type && (!accept || accept(*ev, arg))) return true;
      }
      if (time_ns() >= end) break;
      usleep(1000);
    }
    return false;
  }
  // Converts selection to target, the app answering on this thread; INCR followed through.
  bool convert(Atom selection, Atom target, Array<u8>* out, Atom* type, bool* incr = nullptr) {
    XDeleteProperty(dpy, win, prop);
    XConvertSelection(dpy, selection, target, prop, win, CurrentTime);
    XEvent ev;
    if (!wait(kXSelectionNotify, &ev) || !ev.xselection.property) return false;
    int format = 0;
    if (!read(prop, out, type, &format)) return false;
    if (incr) *incr = *type == atom("INCR");
    if (*type != atom("INCR")) return true;
    out->clear();
    Array<u8> chunk;
    auto is_new = [](const XEvent& e, void* p) {
      return e.xproperty.state == PropertyNewValue && e.xproperty.atom == ((Peer*)p)->prop;
    };
    for (;;) {
      if (!wait(kXPropertyNotify, &ev, is_new, this)) return false;
      if (!read(prop, &chunk, type, &format)) return false;
      if (!chunk.len) return true;
      out->append(chunk.data, chunk.len);
    }
  }
};

Str as_str(const Array<u8>& b) { return Str((const char*)b.data, b.len); }

bool has_atom(const Array<u8>& list, Atom a) {
  for (u32 i = 0; i + sizeof(long) <= list.len; i += sizeof(long)) {
    long v;
    memcpy(&v, list.data + i, sizeof v);
    if ((Atom)v == a) return true;
  }
  return false;
}

TEST(platform_x11_selection_owner) {
  if (!ready()) return;
  Peer peer;
  REQUIRE(peer.open());
  PrivateClipboard clip;
  if (!clip.ok) return;
  // A large image goes out in INCR chunks.
  Array<u8> big;
  big.resize(700 * 1024);
  for (u32 i = 0; i < big.len; i++) big[i] = (u8)(i * 7 + (i >> 9));
  u8 blob[3] = {1, 2, 3};
  CustomData custom[] = {{"application/x-inkwell-test", {blob, 3}}};
  Str text = "caf\xC3\xA9 \xE6\x97\xA5\xE6\x9C\xAC";
  REQUIRE(clipboard_write({.text = text, .html = "<b>x</b>", .png = {big.data, big.len}, .custom = {custom, 1}}));
  Atom sel = g.test_clipboard_sel;
  EXPECT_EQ(XGetSelectionOwner(peer.dpy, sel), g.helper);

  Array<u8> out;
  Atom type = 0;
  REQUIRE(peer.convert(sel, peer.atom("TARGETS"), &out, &type));
  EXPECT(type == XA_ATOM);
  EXPECT(has_atom(out, peer.atom("UTF8_STRING")) && has_atom(out, peer.atom("text/html")) && has_atom(out, peer.atom("image/png")));
  EXPECT(has_atom(out, peer.atom("application/x-inkwell-test")) && has_atom(out, peer.atom("MULTIPLE")));
  EXPECT(!has_atom(out, peer.atom("text/uri-list")));
  REQUIRE(peer.convert(sel, peer.atom("UTF8_STRING"), &out, &type));
  EXPECT_EQ(as_str(out), text);
  REQUIRE(peer.convert(sel, XA_STRING, &out, &type));
  EXPECT_EQ(as_str(out), "caf\xE9 ??");  // Latin-1
  REQUIRE(peer.convert(sel, peer.atom("text/html"), &out, &type));
  EXPECT_EQ(as_str(out), "<meta charset=\"utf-8\"><b>x</b>");
  bool incr = false;
  REQUIRE(peer.convert(sel, peer.atom("image/png"), &out, &type, &incr));
  EXPECT(incr);
  EXPECT(out.len == big.len && memcmp(out.data, big.data, big.len) == 0);
  EXPECT_EQ(g.incr.len, 0);  // the transfer finished and was dropped
  REQUIRE(peer.convert(sel, peer.atom("application/x-inkwell-test"), &out, &type));
  EXPECT(out.len == 3 && out[2] == 3);
  EXPECT(!peer.convert(sel, peer.atom("text/uri-list"), &out, &type));  // refused: not offered

  // MULTIPLE: two conversions in one request, the unknown target's pair set to None.
  Atom p1 = peer.atom("PEER_P1"), p2 = peer.atom("PEER_P2");
  long pairs[4] = {(long)peer.atom("UTF8_STRING"), (long)p1, (long)peer.atom("bogus/target"), (long)p2};
  XChangeProperty(peer.dpy, peer.win, peer.prop, peer.atom("ATOM_PAIR"), 32, PropModeReplace, (unsigned char*)pairs, 4);
  XConvertSelection(peer.dpy, sel, peer.atom("MULTIPLE"), peer.prop, peer.win, CurrentTime);
  XEvent ev;
  REQUIRE(peer.wait(kXSelectionNotify, &ev));
  EXPECT_EQ(ev.xselection.property, peer.prop);
  int format = 0;
  REQUIRE(peer.read(peer.prop, &out, &type, &format));
  REQUIRE_EQ(out.len, 4 * sizeof(long));
  long got[4];
  memcpy(got, out.data, sizeof got);
  EXPECT(got[1] == (long)p1 && got[3] == 0);
  REQUIRE(peer.read(p1, &out, &type, &format));
  EXPECT_EQ(as_str(out), text);

  // Another app takes the selection: the app's copy goes.
  XSetSelectionOwner(peer.dpy, sel, peer.win, CurrentTime);
  XFlush(peer.dpy);
  for (u64 end = time_ns() + test::kWatchdogNs; g.owned[0].owned && time_ns() < end; usleep(1000)) platform::pump();
  EXPECT(!g.owned[0].owned);
}

// The other app owning a selection, answering from its own thread (the app blocks in
// clipboard_read meanwhile): text, UTF-16 HTML, a large PNG in INCR chunks, files, a custom type.
// INCR transfers may run several at once, as toolkits keep them.
struct Owner {
  Peer peer;
  Atom sel = 0;
  XWindow handoff = 0;
  bool handoff_during_html = false;
  bool ignore_clipboard = false;
  test::ThreadFlag stop, ready;
  test::ThreadFlag hung;        // requests wait in the queue, unanswered
  test::ThreadFlag no_targets;  // refuses TARGETS, as some old clients
  test::ThreadFlag hold_png, hold_chunk;
  test::ThreadFlag resumed_chunk;
  Array<u8> png, late_png;
  XPropertyEvent deferred = {};
  bool overlapped = false;
  struct Seen { XWindow window; Atom property; };
  Array<Seen> seen;
  struct Transfer {
    XWindow requestor;
    Atom property;
    usize pos;
    bool late;
  };
  Array<Transfer> transfers;  // INCR transfers under way
  u32 transfers_done = 0;
  u32 completed() const { return __atomic_load_n(&transfers_done, __ATOMIC_ACQUIRE); }

  void answer(const XSelectionRequestEvent& r) {
    seen.push({r.requestor, r.property});
    if (ignore_clipboard && r.selection == sel) return;
    Display* d = peer.dpy;
    XEvent reply = {};
    reply.xselection = {kXSelectionNotify, 0, True, d, r.requestor, r.selection, r.target, r.property, r.time};
    Atom t = r.target;
    auto put = [&](Atom type, const void* p, usize n) {
      XChangeProperty(d, r.requestor, r.property, type, 8, PropModeReplace, (const unsigned char*)p, (int)n);
    };
    if (t == peer.atom("TARGETS") && !no_targets) {
      Atom list[] = {peer.atom("TARGETS"), peer.atom("UTF8_STRING"), peer.atom("text/html"), peer.atom("image/png"),
                     peer.atom("text/uri-list"), peer.atom("application/x-inkwell-test")};
      XChangeProperty(d, r.requestor, r.property, XA_ATOM, 32, PropModeReplace, (unsigned char*)list, (int)IW_COUNT(list));
      if (handoff && !handoff_during_html && r.selection == sel) XSetSelectionOwner(d, sel, handoff, CurrentTime);
    } else if (t == peer.atom("UTF8_STRING")) {
      put(t, "line one\r\nline two \xC3\xA9", 21);
    } else if (t == peer.atom("text/html")) {
      if (handoff && handoff_during_html && r.selection == sel) {
        XSetSelectionOwner(d, sel, handoff, CurrentTime);
        XSync(d, False);
        return;
      }
      static const unsigned char html[] = {0xFF, 0xFE, '<', 0, 'i', 0, '>', 0, 0xE9, 0, '<', 0, '/', 0, 'i', 0, '>', 0};
      put(t, html, sizeof html);  // UTF-16 with a BOM, as Firefox writes it
    } else if (t == peer.atom("text/uri-list")) {
      Str s = "file:///tmp/a%20b.txt\r\nfile:///tmp/c.md\r\n";
      put(t, s.ptr, s.len());
    } else if (t == peer.atom("application/x-inkwell-test")) {
      put(t, "\x01\x02", 2);
    } else if (t == peer.atom("image/png")) {
      while (hold_png && !stop) usleep(1000);
      long size = (long)png.len;
      XSelectInput(d, r.requestor, PropertyChangeMask);
      XChangeProperty(d, r.requestor, r.property, peer.atom("INCR"), 32, PropModeReplace, (unsigned char*)&size, 1);
      bool late = late_png.len && !transfers.len && !completed();
      transfers.push({r.requestor, r.property, 0, late});
      if (late_png.len && transfers.len == 2) overlapped = true;
      if (deferred.window) {
        next_chunk(deferred);
        deferred = {};
      }
    } else {
      reply.xselection.property = 0;
    }
    XSendEvent(d, r.requestor, False, NoEventMask, &reply);
    XFlush(d);
  }
  // The requestor deleted a transfer's property: the next chunk, or the empty one that ends it.
  void next_chunk(const XPropertyEvent& e) {
    for (u32 i = 0; i < transfers.len; i++) {
      Transfer& t = transfers[i];
      if (t.requestor != e.window || t.property != e.atom) continue;
      if (t.late && transfers.len == 1 && !overlapped) {
        deferred = e;
        return;
      }
      const Array<u8>& payload = t.late ? late_png : png;
      bool second = t.pos == 100000;
      while (t.pos && hold_chunk && !stop) usleep(1000);
      usize n = min<usize>(100000, payload.len - t.pos);
      XChangeProperty(peer.dpy, t.requestor, t.property, peer.atom("image/png"), 8, PropModeReplace, payload.data + t.pos, (int)n);
      t.pos += n;
      XFlush(peer.dpy);
      if (second) {
        XSync(peer.dpy, False);
        resumed_chunk = true;
      }
      if (!n) {
        transfers.remove(i);
        __atomic_add_fetch(&transfers_done, 1, __ATOMIC_RELEASE);
      }
      return;
    }
  }
  void run() {
    Display* d = peer.dpy;
    XSetSelectionOwner(d, sel, peer.win, CurrentTime);
    XSync(d, False);
    ready = true;
    while (!stop) {
      while (!hung && XPending(d)) {
        XEvent ev;
        XNextEvent(d, &ev);
        if (ev.type == kXSelectionRequest) answer(ev.xselectionrequest);
        if (ev.type == kXPropertyNotify && ev.xproperty.state == PropertyDelete) next_chunk(ev.xproperty);
      }
      usleep(500);
    }
  }
};

TEST(platform_x11_selection_requestor) {
  StepMs step;
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  Owner owner;
  REQUIRE(owner.peer.open());
  owner.sel = g.test_clipboard_sel;
  owner.png.resize(512 * 1024 + 17);
  for (u32 i = 0; i < owner.png.len; i++) owner.png[i] = (u8)(i ^ (i >> 8));
  Helper thread([o = &owner] { o->run(); }, "x11 test owner", &owner.stop);
  while (!owner.ready) usleep(1000);

  ArenaScope scope(scratch());
  EXPECT_EQ(clipboard_formats(), FormatAll);
  EXPECT(clipboard_has("application/x-inkwell-test"));
  TransferData d;
  Str custom[] = {"application/x-inkwell-test"};
  REQUIRE(clipboard_read(scratch(), &d, FormatAll, {custom, 1}));
  EXPECT_EQ(d.text, "line one\nline two \xC3\xA9");
  EXPECT_EQ(d.html, "<i>\xC3\xA9</i>");
  EXPECT(d.png.len == owner.png.len && memcmp(d.png.data, owner.png.data, d.png.len) == 0);
  REQUIRE_EQ(d.files.len, 2);
  EXPECT_EQ(d.files[0], "/tmp/a b.txt");
  REQUIRE_EQ(d.custom.len, 1);
  EXPECT(d.custom[0].bytes.len == 2 && d.custom[0].bytes[1] == 2);
  thread.join();
  // No owner: nothing to read, and no long wait for it.
  XSetSelectionOwner(g.dpy, g.test_clipboard_sel, 0, CurrentTime);
  u32 asked = g.test_conversions, timeouts = g.test_timeouts;
  EXPECT(!clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(g.test_conversions, asked);
  EXPECT_EQ(g.test_timeouts, timeouts);
}

// Waits (pumping, as the loop would) until the app no longer counts owner as hung.
bool wait_unhung(XWindow owner) {
  for (u64 end = time_ns() + test::kWatchdogNs; is_hung(owner, g.test_clipboard_sel) && time_ns() < end; usleep(1000)) platform::pump();
  return !is_hung(owner, g.test_clipboard_sel);
}

// An owner that stops answering costs one step (not one per target), and is not asked again until
// it answers after all. One that refuses TARGETS (an old client) is still asked for text.
TEST(platform_x11_selection_owner_hung) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  Owner owner;
  REQUIRE(owner.peer.open());
  owner.sel = g.test_clipboard_sel;
  owner.hung = true;
  Helper thread([o = &owner] { o->run(); }, "x11 test owner", &owner.stop);
  while (!owner.ready) usleep(1000);
  REQUIRE_EQ(XGetSelectionOwner(g.dpy, owner.sel), owner.peer.win);
  XSelectInput(g.dpy, owner.peer.win, PropertyChangeMask);

  // One step: TARGETS goes unanswered, and no text target is asked after it.
  ArenaScope scope(scratch());
  TransferData d;
  u32 asked = g.test_conversions, timeouts = g.test_timeouts;
  u64 t0 = time_ns();
  EXPECT(!clipboard_read(scratch(), &d, FormatText));
  f64 ms = ms_since(t0);
  EXPECT_EQ(g.test_conversions - asked, 1);
  EXPECT_EQ(g.test_timeouts - timeouts, 1);
  EXPECTF(ms >= 150, "a read from a hung owner gave up after %.0f ms, before its step ran out", ms);
  EXPECT(is_hung(owner.peer.win, g.test_clipboard_sel));
  // Asking a known hung owner again: no request, so no wait.
  asked = g.test_conversions;
  EXPECT_EQ(clipboard_formats(), 0);
  EXPECT(!clipboard_has("application/x-inkwell-test"));
  EXPECT(!clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(g.test_conversions - asked, 0);

  // It answers the request that timed out: the loop hears it, and reads work again. They wait the
  // full step now: a loaded machine may keep the owner's thread from answering within 200 ms.
  g.test_step_ms = kPeerStepMs;
  owner.hung = false;
  EXPECT(wait_unhung(owner.peer.win));
  timeouts = g.test_timeouts;
  EXPECT(clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(d.text, "line one\nline two \xC3\xA9");
  owner.no_targets = true;
  EXPECT(clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(d.text, "line one\nline two \xC3\xA9");
  EXPECT_EQ(g.test_timeouts - timeouts, 0);
  XWindowAttributes attr = {};
  REQUIRE(XGetWindowAttributes(g.dpy, owner.peer.win, &attr));
  EXPECT_EQ(attr.your_event_mask, (long)PropertyChangeMask);
}

// Late answers free only the owners that sent them, however many hung in turn: each timed-out
// request keeps its property out of use, so no answer is taken for another's.
TEST(platform_x11_selection_owners_hung) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  constexpr u32 kOwners = 6;
  Owner owners[kOwners];
  Helper threads[kOwners];
  ArenaScope scope(scratch());
  TransferData d;
  // Each app takes the selection in turn, and does not answer.
  for (u32 i = 0; i < kOwners; i++) {
    Owner& o = owners[i];
    REQUIRE(o.peer.open());
    o.sel = g.test_clipboard_sel;
    o.hung = true;
    threads[i].start([p = &o] { p->run(); }, "x11 test owner", &o.stop);
    while (!o.ready) usleep(1000);
    REQUIRE_EQ(XGetSelectionOwner(g.dpy, o.sel), o.peer.win);
    EXPECT(!clipboard_read(scratch(), &d, FormatText));
  }
  for (u32 i = 0; i < kOwners; i++) EXPECTF(is_hung(owners[i].peer.win, g.test_clipboard_sel), "owner %u", i);

  // A refusal for an unrelated requestor cannot release anyone else's quarantine.
  XSelectionEvent refusal = {};
  refusal.requestor = g.helper;
  refusal.selection = owners[0].sel;
  refusal.target = g.a.targets;
  late_answer(refusal);
  for (const Owner& o : owners) EXPECT(is_hung(o.peer.win, g.test_clipboard_sel));

  // The first answers late: it is free again, and the others (the last owns the selection) still
  // cost no step.
  owners[0].hung = false;
  EXPECT(wait_unhung(owners[0].peer.win));
  for (u32 i = 1; i < kOwners; i++) EXPECTF(is_hung(owners[i].peer.win, g.test_clipboard_sel), "owner %u", i);
  u32 asked = g.test_conversions;
  EXPECT(!clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(g.test_conversions - asked, 0);

  // Then the last: reads work again (at the full step, as in the test above).
  g.test_step_ms = kPeerStepMs;
  owners[kOwners - 1].hung = false;
  EXPECT(wait_unhung(owners[kOwners - 1].peer.win));
  EXPECT(clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(d.text, "line one\nline two \xC3\xA9");
}

// The requests to owner that timed out and still wait for its traffic.
u32 pending_for(XWindow owner) {
  u32 n = 0;
  for (const Pending& p : g.pending) n += p.owner == owner;
  return n;
}

void fill_png(Array<u8>* png) {
  png->resize(300 * 1024);
  for (u32 i = 0; i < png->len; i++) (*png)[i] = (u8)(i * 7 + (i >> 11));
}

// An owner that answers an image request late, incrementally, and keeps its transfers open (as
// toolkits do): that transfer is followed to its end on the side, in its own property, so the next
// read gets the whole image and not chunks of both.
TEST(platform_x11_selection_late_incr) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  Owner owner;
  REQUIRE(owner.peer.open());
  owner.sel = g.test_clipboard_sel;
  fill_png(&owner.png);
  fill_png(&owner.late_png);
  for (u8& b : owner.late_png) b ^= 0xff;
  owner.hold_png = true;
  Helper thread([o = &owner] { o->run(); }, "x11 test owner", &owner.stop);
  while (!owner.ready) usleep(1000);

  ArenaScope scope(scratch());
  TransferData d;
  u32 timeouts = g.test_timeouts;
  EXPECT(!clipboard_read(scratch(), &d, FormatPng));
  EXPECT_EQ(g.test_timeouts - timeouts, 1);
  // It answers now: an INCR transfer the app does not want any more.
  g.test_step_ms = kPeerStepMs;
  owner.hold_png = false;
  EXPECT(wait_unhung(owner.peer.win));
  timeouts = g.test_timeouts;
  REQUIRE(clipboard_read(scratch(), &d, FormatPng));
  EXPECT(d.png.len == owner.png.len && memcmp(d.png.data, owner.png.data, d.png.len) == 0);
  EXPECT_EQ(g.test_timeouts - timeouts, 0);
  for (u64 end = time_ns() + 10000000000ull; (owner.completed() < 2 || pending_for(owner.peer.win)) && time_ns() < end;
       usleep(1000))
    platform::pump();
  EXPECT_EQ((u32)owner.completed(), 2);  // the late one ran to its end too
  thread.join();
  EXPECT(owner.overlapped);
  EXPECT_EQ(pending_for(owner.peer.win), 0);
}

// An owner that stalls in the middle of an incremental answer costs one step, like one that does
// not answer, and its late chunk shows it alive: it is asked again, and that transfer is followed
// to its end on the side.
TEST(platform_x11_selection_incr_stall) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  Owner owner;
  REQUIRE(owner.peer.open());
  owner.sel = g.test_clipboard_sel;
  fill_png(&owner.png);
  owner.hold_chunk = true;
  Helper thread([o = &owner] { o->run(); }, "x11 test owner", &owner.stop);
  while (!owner.ready) usleep(1000);

  ArenaScope scope(scratch());
  TransferData d;
  u32 timeouts = g.test_timeouts;
  EXPECT(!clipboard_read(scratch(), &d, FormatPng));
  EXPECT_EQ(g.test_timeouts - timeouts, 1);
  EXPECT(is_hung(owner.peer.win, g.test_clipboard_sel));
  g.test_step_ms = kPeerStepMs;
  owner.hold_chunk = false;
  for (u64 end = time_ns() + test::kWatchdogNs; !owner.resumed_chunk && time_ns() < end;) usleep(1000);
  REQUIRE(owner.resumed_chunk);  // the server received the late chunk; no intervening app pump
  u32 asked = g.test_conversions;
  timeouts = g.test_timeouts;
  EXPECT(clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(d.text, "line one\nline two \xC3\xA9");
  EXPECT(g.test_conversions > asked);
  EXPECT_EQ(g.test_timeouts - timeouts, 0);
  for (u64 end = time_ns() + 10000000000ull; (owner.completed() < 1 || pending_for(owner.peer.win)) && time_ns() < end;
       usleep(1000))
    platform::pump();
  EXPECT_EQ((u32)owner.completed(), 1);
  EXPECT_EQ(pending_for(owner.peer.win), 0);
}

// A hung owner whose app goes (a frozen app killed) is forgotten with its window, so the next app,
// which may well get the same window id, is asked like any other.
TEST(platform_x11_selection_hung_owner_gone) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  ArenaScope scope(scratch());
  TransferData d;
  XWindow gone = 0;
  {
    Owner frozen;
    REQUIRE(frozen.peer.open());
    frozen.sel = g.test_clipboard_sel;
    frozen.hung = true;
    Helper thread([o = &frozen] { o->run(); }, "x11 test owner", &frozen.stop);
    while (!frozen.ready) usleep(1000);
    EXPECT(!clipboard_read(scratch(), &d, FormatText));
    REQUIRE(is_hung(frozen.peer.win, g.test_clipboard_sel));
    gone = frozen.peer.win;
    // The same peer can request our other selection. Finishing that transfer must not
    // unsubscribe from the destruction of its owner window.
    thread.join();
    fill_png(&frozen.png);
    REQUIRE(clipboard_write({.png = frozen.png.slice()}, Selection::Primary));
    Array<u8> bytes;
    Atom type;
    bool incr = false;
    REQUIRE(frozen.peer.convert(g.test_primary_sel, g.a.image_png, &bytes, &type, &incr));
    EXPECT(incr && bytes.len == frozen.png.len);
  }  // killed: its connection closes, its window goes
  g.test_step_ms = kPeerStepMs;
  Owner next;
  REQUIRE(next.peer.open());
  next.sel = g.test_clipboard_sel;
  Helper thread([o = &next] { o->run(); }, "x11 test owner", &next.stop);
  while (!next.ready) usleep(1000);
  if (iw::test::verbose()) printf("  the next app's window %s the gone one's id\n", next.peer.win == gone ? "has" : "does not have");
  EXPECT(clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(d.text, "line one\nline two \xC3\xA9");
  EXPECT(wait_unhung(gone));
  EXPECT_EQ(pending_for(gone), 0);
}

TEST(platform_x11_publication_generation) {
  Owned slot;
  slot.owned = true;
  slot.generation = 3;
  auto request = bind_selection(&slot, 3);
  Incr transfer;
  transfer.binding = request;
  transfer.generation = 10;
  int replies = 0, chunks = 0;
  auto reply = [&] { ++replies; };
  auto chunk = [&] { ++chunks; };
  slot.generation = 4;
  EXPECT(!request.publish(true, reply));
  EXPECT(!bind_selection(&slot, 3).publish(true, reply));  // queued before the new copy
  EXPECT(!publish_chunk(transfer, true, 10, false, chunk));
  EXPECT_EQ(replies, 0);
  EXPECT_EQ(chunks, 0);
  request = bind_selection(&slot, 4);
  transfer.binding = request;
  EXPECT(!request.publish(false, reply));
  EXPECT(!publish_chunk(transfer, true, 11, false, chunk));
  EXPECT(!publish_chunk(transfer, true, 10, true, chunk));
  EXPECT(!publish_chunk(transfer, false, 10, false, chunk));
  EXPECT(request.publish(true, reply));
  EXPECT(publish_chunk(transfer, true, 10, false, chunk));
  EXPECT_EQ(replies, 1);
  EXPECT_EQ(chunks, 1);
}

TEST(platform_x11_selection_timeout_scope) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  Owner owner;
  REQUIRE(owner.peer.open());
  owner.sel = g.test_clipboard_sel;
  owner.ignore_clipboard = true;
  XSync(g.dpy, False);
  XSetSelectionOwner(owner.peer.dpy, g.test_primary_sel, owner.peer.win, CurrentTime);
  Helper thread([o = &owner] { o->run(); }, "x11 selection scope", &owner.stop);
  while (!owner.ready) usleep(1000);
  ArenaScope scope(scratch());
  TransferData data;
  EXPECT(!clipboard_read(scratch(), &data, FormatText));
  REQUIRE(is_hung(owner.peer.win, owner.sel));
  g.test_step_ms = kPeerStepMs;
  REQUIRE(clipboard_read(scratch(), &data, FormatText, {}, Selection::Primary));
  EXPECT_EQ(data.text, "line one\nline two \xC3\xA9");
  EXPECT(is_hung(owner.peer.win, owner.sel));
}

TEST(platform_x11_requestor_destroy_releases_transfer) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  Array<u8> bytes;
  fill_png(&bytes);
  REQUIRE(clipboard_write({.png = bytes.slice()}));
  Peer peer;
  REQUIRE(peer.open());
  XConvertSelection(peer.dpy, g.test_clipboard_sel, g.a.image_png, peer.prop, peer.win, CurrentTime);
  XEvent notify;
  REQUIRE(peer.wait(kXSelectionNotify, &notify));
  REQUIRE_EQ(notify.xselection.property, peer.prop);
  REQUIRE_EQ(g.incr.len, 1);
  XDestroyWindow(peer.dpy, peer.win);
  XSync(peer.dpy, False);
  XSync(g.dpy, False);
  platform::pump();
  EXPECT_EQ(g.incr.len, 0);
  EXPECT(subscription_index(peer.win) < 0);
  EXPECT(!send_bytes(bind_selection(&g.owned[0], g.owned[0].generation), peer.win, peer.prop, g.a.image_png, bytes.slice()));
  EXPECT_EQ(g.incr.len, 0);
}

TEST(platform_x11_selection_handoff_between_formats) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  Owner owner;
  Peer next;
  REQUIRE(owner.peer.open() && next.open());
  XSync(next.dpy, False);
  XSync(g.dpy, False);
  owner.sel = g.test_clipboard_sel;
  owner.handoff = next.win;
  XSetSelectionOwner(owner.peer.dpy, g.test_primary_sel, owner.peer.win, CurrentTime);
  ArenaScope scope(scratch());
  TransferData data;
  for (int pass = 0; pass < 2; pass++) {
    owner.handoff_during_html = pass == 1;
    owner.ready = false;
    owner.stop = false;
    Helper thread([o = &owner] { o->run(); }, "x11 handoff owner", &owner.stop);
    while (!owner.ready) usleep(1000);
    u32 asked = g.test_conversions, timeouts = g.test_timeouts;
    EXPECT(!clipboard_read(scratch(), &data, FormatText | FormatHtml));
    EXPECT_EQ(data.formats(), 0);
    EXPECT_EQ(g.test_conversions - asked, pass ? 3 : 1);
    EXPECT_EQ(g.test_timeouts - timeouts, pass ? 1 : 0);
    EXPECT(!is_hung(owner.peer.win, g.test_clipboard_sel));
    REQUIRE_EQ(XGetSelectionOwner(g.dpy, owner.sel), next.win);
    REQUIRE(clipboard_read(scratch(), &data, FormatText, {}, Selection::Primary));
    EXPECT_EQ(data.text, "line one\nline two \xC3\xA9");
  }
}

TEST(platform_x11_selection_owner_closes_during_read) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  Peer closing;
  REQUIRE(closing.open());
  Atom sel = g.test_clipboard_sel;
  XSetSelectionOwner(closing.dpy, sel, closing.win, CurrentTime);
  XSync(closing.dpy, False);
  Owner replacement;
  replacement.sel = sel;
  struct Closing {
    Peer* peer;
    Owner* replacement;
    test::ThreadFlag stop, closed, watched;
  } state{&closing, &replacement};
  Helper thread([s = &state] {
    Peer& closing = *s->peer;
    XEvent ev;
    while (!s->stop && !XCheckTypedWindowEvent(closing.dpy, closing.win, kXSelectionRequest, &ev)) usleep(500);
    if (!s->stop) {
      XWindowAttributes attr = {};
      s->watched = XGetWindowAttributes(closing.dpy, closing.win, &attr) && (attr.all_event_masks & StructureNotifyMask);
      XCloseDisplay(closing.dpy);
      closing.dpy = nullptr;
      s->closed = true;
      if (s->replacement->peer.open()) {
        XSetSelectionOwner(s->replacement->peer.dpy, s->replacement->sel, s->replacement->peer.win, CurrentTime);
        XSync(s->replacement->peer.dpy, False);
      }
    }
  }, "x11 closing owner", &state.stop);
  ArenaScope scope(scratch());
  TransferData d;
  EXPECT(!clipboard_read(scratch(), &d, FormatText));
  thread.join();
  REQUIRE(state.closed && state.watched);
  EXPECT(!is_hung(closing.win, g.test_clipboard_sel));
  EXPECT_EQ(pending_for(closing.win), 0);
  REQUIRE(replacement.peer.win);
  Helper responder([o = &replacement] { o->run(); }, "x11 replacement owner", &replacement.stop);
  while (!replacement.ready) usleep(1000);
  g.test_step_ms = kPeerStepMs;
  REQUIRE(read_selection(sel, CurrentTime, scratch(), &d, FormatText, {}));
  EXPECT_EQ(d.text, "line one\nline two \xC3\xA9");
}

// An owner still hung once its mark is older than kHungNs is asked again: one step per that long
// at worst, and an owner taken for hung by mistake is not shut out for good.
TEST(platform_x11_selection_hung_owner_retried) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step(200);
  Owner owner;
  REQUIRE(owner.peer.open());
  owner.sel = g.test_clipboard_sel;
  owner.hung = true;
  Helper thread([o = &owner] { o->run(); }, "x11 test owner", &owner.stop);
  while (!owner.ready) usleep(1000);

  ArenaScope scope(scratch());
  TransferData d;
  u32 asked = g.test_conversions;
  EXPECT(!clipboard_read(scratch(), &d, FormatText));
  EXPECT(!clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(g.test_conversions - asked, 1);
  for (Hung& h : g.hung)
    if (h.owner == owner.peer.win) h.since -= kHungNs;  // as if that long had passed
  EXPECT(!clipboard_read(scratch(), &d, FormatText));
  EXPECT_EQ(g.test_conversions - asked, 2);
  EXPECT(is_hung(owner.peer.win, g.test_clipboard_sel));  // hung again, for another kHungNs

  // Two unanswered retries use separate windows but the same property atom. Advance just the
  // fixture's ages: the next read must reclaim both windows on the server, not just its records.
  REQUIRE_EQ(pending_for(owner.peer.win), 2);
  XWindow retired[2];
  auto child = [](XWindow w) {
    XWindow root, parent, *children = nullptr;
    unsigned count = 0;
    if (!XQueryTree(g.dpy, g.helper, &root, &parent, &children, &count)) return false;
    bool found = false;
    for (unsigned i = 0; i < count; i++) found |= children[i] == w;
    if (children) XFree(children);
    return found;
  };
  u32 n = 0;
  for (Pending& p : g.pending) {
    if (p.owner != owner.peer.win) continue;
    retired[n++] = p.requestor;
    REQUIRE(child(p.requestor));
  }
  REQUIRE(retired[0] != retired[1]);
  for (Pending& p : g.pending)
    if (p.owner == owner.peer.win) p.since -= kPendingNs + 1;
  for (Hung& h : g.hung)
    if (h.owner == owner.peer.win) h.since -= kHungNs;
  Owner responsive;
  REQUIRE(responsive.peer.open());
  responsive.sel = owner.sel;
  Helper responder([o = &responsive] { o->run(); }, "x11 responsive owner", &responsive.stop);
  while (!responsive.ready) usleep(1000);
  g.test_step_ms = kPeerStepMs;
  REQUIRE(clipboard_read(scratch(), &d, FormatText));
  responder.join();
  REQUIRE_EQ(responsive.seen.len, 2);  // TARGETS, then UTF8_STRING
  EXPECT_EQ(responsive.seen[0].window, responsive.seen[1].window);
  EXPECT_EQ(responsive.seen[0].property, responsive.seen[1].property);
  EXPECT(child(responsive.seen[0].window));
  EXPECT(!child(retired[0]) && !child(retired[1]));
  XWindowAttributes attr = {};
  REQUIRE(XGetWindowAttributes(g.dpy, owner.peer.win, &attr));
  EXPECT(!(attr.your_event_mask & StructureNotifyMask));
  EXPECT_EQ(pending_for(owner.peer.win), 0);
}

// The clipboard manager asks for the app's targets when it exits (SAVE_TARGETS).
struct Manager {
  Peer peer;
  Atom manager = 0, sel = 0;
  test::ThreadFlag ready, done, stop;
  String saved;
  void run() {
    Display* d = peer.dpy;
    XSetSelectionOwner(d, manager, peer.win, CurrentTime);
    XSync(d, False);
    ready = true;
    for (; !done && !stop; usleep(500)) {
      while (XPending(d)) {
        XEvent ev;
        XNextEvent(d, &ev);
        if (ev.type != kXSelectionRequest || ev.xselectionrequest.target != peer.atom("SAVE_TARGETS")) continue;
        XSelectionRequestEvent r = ev.xselectionrequest;
        // Copy what the app offers, as a manager would, then confirm.
        XConvertSelection(d, sel, peer.atom("UTF8_STRING"), peer.prop, peer.win, CurrentTime);
        XFlush(d);
        while (!stop) {
          XEvent e;
          if (XCheckTypedWindowEvent(d, peer.win, kXSelectionNotify, &e)) {
            Array<u8> b;
            Atom type;
            int format;
            if (e.xselection.property && peer.read(peer.prop, &b, &type, &format)) saved.append(as_str(b));
            break;
          }
          usleep(500);
        }
        XEvent reply = {};
        reply.xselection = {kXSelectionNotify, 0, True, d, r.requestor, r.selection, r.target, r.property, r.time};
        XSendEvent(d, r.requestor, False, NoEventMask, &reply);
        XFlush(d);
        done = true;
      }
    }
  }
};

TEST(platform_x11_clipboard_manager) {
  StepMs step;
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  Manager m;
  REQUIRE(m.peer.open());
  m.manager = g.test_manager;
  m.sel = g.test_clipboard_sel;
  Helper thread([p = &m] { p->run(); }, "x11 test manager", &m.stop);
  while (!m.ready) usleep(1000);
  REQUIRE(clipboard_write({.text = "kept after exit"}));
  shutdown();  // hands the clipboard over, serving the manager's request meanwhile
  thread.join();
  EXPECT(m.done);
  EXPECT_EQ(m.saved.str(), "kept after exit");
}

// An XDND source: enters the app's window, moves, drops, serves the data, reads the answers.
struct Source {
  Peer peer;
  XWindow target = 0;
  Atom sel = 0;      // the drag selection: the test's own, standing for XdndSelection
  i32 x = 0, y = 0;  // root coordinates of the drop
  test::ThreadFlag done, stop;
  long status[5] = {};
  long finished[5] = {};
  bool got_status = false, got_finished = false;
  void send(Atom type, long a0, long a1, long a2, long a3, long a4) {
    XEvent ev = {};
    ev.xclient.type = kXClientMessage;
    ev.xclient.window = target;
    ev.xclient.message_type = type;
    ev.xclient.format = 32;
    long l[5] = {a0, a1, a2, a3, a4};
    for (int i = 0; i < 5; i++) ev.xclient.data.l[i] = l[i];
    XSendEvent(peer.dpy, target, False, NoEventMask, &ev);
    XFlush(peer.dpy);
  }
  bool pump_until(bool* flag) {
    Display* d = peer.dpy;
    for (; !*flag && !stop; usleep(500)) {
      while (XPending(d)) {
        XEvent ev;
        XNextEvent(d, &ev);
        if (ev.type == kXClientMessage && ev.xclient.message_type == peer.atom("XdndStatus")) {
          memcpy(status, ev.xclient.data.l, sizeof status);
          got_status = true;
        } else if (ev.type == kXClientMessage && ev.xclient.message_type == peer.atom("XdndFinished")) {
          memcpy(finished, ev.xclient.data.l, sizeof finished);
          got_finished = true;
        } else if (ev.type == kXSelectionRequest) {
          XSelectionRequestEvent r = ev.xselectionrequest;
          XEvent reply = {};
          reply.xselection = {kXSelectionNotify, 0, True, d, r.requestor, r.selection, r.target, r.property, r.time};
          Str s;
          if (r.target == peer.atom("text/uri-list")) s = "file:///home/me/notes.md\r\n";
          else if (r.target == peer.atom("UTF8_STRING")) s = "dragged text";
          else if (r.target == peer.atom("text/html")) s = "<b>dragged</b>";
          if (s.len()) XChangeProperty(d, r.requestor, r.property, r.target, 8, PropModeReplace, (const unsigned char*)s.ptr, (int)s.len());
          else reply.xselection.property = 0;
          XSendEvent(d, r.requestor, False, NoEventMask, &reply);
          XFlush(d);
        }
      }
    }
    return *flag;
  }
  void run() {
    XSetSelectionOwner(peer.dpy, sel, peer.win, CurrentTime);
    send(peer.atom("XdndEnter"), (long)peer.win, 5L << 24, (long)peer.atom("text/uri-list"), (long)peer.atom("UTF8_STRING"),
         (long)peer.atom("text/html"));
    send(peer.atom("XdndPosition"), (long)peer.win, 0, ((long)x << 16) | y, CurrentTime, (long)peer.atom("XdndActionCopy"));
    pump_until(&got_status);
    if (got_status && (status[1] & 1) && !stop) {
      send(peer.atom("XdndDrop"), (long)peer.win, 0, CurrentTime, 0, 0);
      pump_until(&got_finished);
    } else if (leave && !stop) {
      send(peer.atom("XdndLeave"), (long)peer.win, 0, 0, 0, 0);
    }
    done = true;
  }
  bool leave = true;  // after a refusal (not to a window that may be gone)
};

TEST(platform_x11_local_drop_then_external_paste) {
  if (!ready()) return;
  PrivateClipboard clip;
  if (!clip.ok) return;
  StepMs step;
  Owner external;
  REQUIRE(external.peer.open());
  external.sel = g.test_clipboard_sel;
  XSync(g.dpy, False);  // the preceding fixture may still have its ownership release buffered
  fill_png(&external.png);
  Helper thread([o = &external] { o->run(); }, "x11 external owner", &external.stop);
  while (!external.ready) usleep(1000);
  ArenaScope scope(scratch());
  TransferData paste;
  REQUIRE_EQ(XGetSelectionOwner(g.dpy, external.sel), external.peer.win);
  REQUIRE(clipboard_read(scratch(), &paste, FormatText));
  Recorder app;
  Window* w = window_create({.title = "local drop"}, &app);
  REQUIRE(w);
  Owned& local = g.owned[2];
  local.selection = g.test_xdnd_sel;
  Array<u8> image;
  fill_png(&image);
  for (u8& b : image) b ^= 0xff;
  CustomData offered[17];
  Str requested[17];
  char names[17][48];
  for (u32 i = 0; i < IW_COUNT(offered); i++) {
    snprintf(names[i], sizeof names[i], "application/x-local-test-%u", i);
    requested[i] = cstr(names[i]);
    offered[i] = {requested[i], {image.data + i, 1}};
  }
  window_set_drop_target(w, true, {requested, IW_COUNT(requested)});
  local.data = util::transfer_copy(local.arena, {.text = "local", .png = image.slice(), .custom = {offered, IW_COUNT(offered)}});
  XSetSelectionOwner(g.dpy, local.selection, g.helper, CurrentTime);
  local.owned = XGetSelectionOwner(g.dpy, local.selection) == g.helper;
  w->shown = true;
  w->dnd_source = g.helper;
  w->dnd_allowed = w->dnd_answer = DropCopy;
  w->dnd_types.push(g.utf8_string);
  w->dnd_types.push(g.a.image_png);
  long msg[5] = {(long)g.helper};
  u32 asked = g.test_conversions;
  xdnd_drop(w, msg);
  EXPECT_EQ(g.test_conversions, asked);
  REQUIRE(app.events.len);
  const TransferData& drop = app.events.last().data;
  EXPECT_EQ(drop.text, "local");
  REQUIRE_EQ(drop.custom.len, IW_COUNT(offered));
  for (u32 i = 0; i < drop.custom.len; i++) {
    EXPECT_EQ(drop.custom[i].type, requested[i]);
    REQUIRE_EQ(drop.custom[i].bytes.len, 1);
    EXPECT_EQ(drop.custom[i].bytes[0], image[i]);
  }
  EXPECT(drop.png.len == image.len && !memcmp(drop.png.data, image.data, image.len));
  REQUIRE(clipboard_read(scratch(), &paste, FormatPng));
  EXPECT(paste.png.len == external.png.len && !memcmp(paste.png.data, external.png.data, paste.png.len));
  window_destroy(w);
  sweep_dead_windows();
}

TEST(platform_x11_xdnd_drop) {
  StepMs step;
  if (!ready()) return;
  PrivateClipboard clip;  // and a drag selection of its own
  if (!clip.ok) return;
  Recorder app;
  Window* w = window_create({.title = "inkwell xdnd test", .width = 200, .height = 100}, &app);
  REQUIRE(w);
  w->shown = true;  // events without mapping the window
  Str custom[] = {"application/x-none"};
  window_set_drop_target(w, true, {custom, 1});
  // XdndAware says version 5.
  Atom type = 0;
  int format = 0;
  unsigned long count = 0, after = 0;
  unsigned char* data = nullptr;
  XGetWindowProperty(g.dpy, w->xwin, g.a.xdnd_aware, 0, 1, False, XA_ATOM, &type, &format, &count, &after, &data);
  EXPECT(data && count == 1 && *(long*)data == 5);
  if (data) XFree(data);

  Source src;
  REQUIRE(src.peer.open());
  src.target = w->xwin;
  src.sel = g.test_xdnd_sel;
  XWindow child;
  int ox = 0, oy = 0;
  XTranslateCoordinates(g.dpy, w->xwin, g.root, 0, 0, &ox, &oy, &child);
  src.x = ox + 30;
  src.y = oy + 20;
  Helper thread([s = &src] { s->run(); }, "x11 test dnd", &src.stop);
  for (u64 end = time_ns() + test::kWatchdogNs; !src.done && time_ns() < end; usleep(500)) platform::pump();
  thread.join();
  REQUIRE(src.got_status);
  EXPECT(src.status[1] & 1);
  EXPECT_EQ((Atom)src.status[4], src.peer.atom("XdndActionCopy"));
  REQUIRE(src.got_finished);
  EXPECT_EQ(src.finished[1] & 1, 1);
  EXPECT_EQ((Atom)src.finished[2], src.peer.atom("XdndActionCopy"));
  REQUIRE(app.events.len >= 2);
  const Recorder::Rec& enter = app.events[0];
  EXPECT(enter.kind == EventKind::DragEnter);
  EXPECT_EQ(enter.formats, FormatText | FormatHtml | FormatFiles);
  EXPECT_NEAR(enter.pos.x, 30 / w->scale, 0.01);
  EXPECT_NEAR(enter.pos.y, 20 / w->scale, 0.01);
  const Recorder::Rec& drop = app.events.last();
  EXPECT(drop.kind == EventKind::Drop);
  EXPECT_EQ(drop.data.text, "dragged text");
  EXPECT_EQ(drop.data.html, "<b>dragged</b>");
  REQUIRE_EQ(drop.data.files.len, 1);
  EXPECT_EQ(drop.data.files[0], "/home/me/notes.md");
  window_destroy(w);
  sweep_dead_windows();
}

// Closes its window, or stops taking drops, from inside one kind of drag event (a file dropped on
// an empty window opens in a new one, and the empty one closes).
struct Closer final : App {
  EventKind on = EventKind::Drop;
  bool destroy = true;  // else window_set_drop_target(w, false)
  void on_event(Window* w, const Event& e) override {
    if (e.kind == EventKind::DragEnter || e.kind == EventKind::DragOver || e.kind == EventKind::Drop)
      window_set_drop_effect(w, DropCopy);
    if (e.kind != on) return;
    if (destroy) window_destroy(w);
    else window_set_drop_target(w, false);
  }
  void on_frame(Window*) override {}
};

// The source hears the outcome even when the handler closed the window or turned drops off: a
// refusal for the rest of the drag, or (at Drop) the drop taken.
TEST(platform_x11_xdnd_target_revoked_by_handler) {
  StepMs step;
  if (!ready()) return;
  PrivateClipboard clip;  // and a drag selection of its own
  if (!clip.ok) return;
  const EventKind kinds[] = {EventKind::DragEnter, EventKind::Drop};
  for (EventKind kind : kinds) {
    for (int destroy = 0; destroy < 2; destroy++) {
      Closer app;
      app.on = kind;
      app.destroy = destroy;
      Window* w = window_create({.title = "inkwell xdnd test", .width = 200, .height = 100}, &app);
      REQUIRE(w);
      w->shown = true;
      window_set_drop_target(w, true);
      XWindow xwin = w->xwin;
      Source src;
      REQUIRE(src.peer.open());
      src.target = xwin;
      src.sel = g.test_xdnd_sel;
      src.leave = false;
      XWindow child;
      int ox = 0, oy = 0;
      XTranslateCoordinates(g.dpy, xwin, g.root, 0, 0, &ox, &oy, &child);
      src.x = ox + 30;
      src.y = oy + 20;
      Helper thread([s = &src] { s->run(); }, "x11 test dnd", &src.stop);
      for (u64 end = time_ns() + test::kWatchdogNs; !src.done && time_ns() < end; usleep(500)) platform::pump();
      thread.join();
      EXPECTF(src.got_status, "event %d, destroy %d: no XdndStatus", (int)kind, destroy);
      EXPECT_EQ((XWindow)src.status[0], xwin);
      if (kind == EventKind::Drop) {
        EXPECT(src.status[1] & 1);
        EXPECTF(src.got_finished, "destroy %d: no XdndFinished", destroy);
        EXPECT_EQ((XWindow)src.finished[0], xwin);
        EXPECT_EQ(src.finished[1] & 1, 1);  // taken
        EXPECT_EQ((Atom)src.finished[2], src.peer.atom("XdndActionCopy"));
      } else {
        EXPECT_EQ(src.status[1] & 1, 0);  // refused
      }
      EXPECTF(destroy ? w->dead : !w->dead && !w->drop_enabled, "event %d, destroy %d", (int)kind, destroy);
      window_destroy(w);
      sweep_dead_windows();
    }
  }
}

// ---------------------------------------------------------------------------------------------
// D-Bus

// Collects a message's strings and bytes, depth first.
void dbus_walk(DBusApi* d, DBusMessageIter* it, Array<String>* strings, Array<u8>* bytes) {
  for (int t; (t = d->iter_get_arg_type(it)) != 0; d->iter_next(it)) {
    if (t == kDBusString) {
      const char* s = nullptr;
      d->iter_get_basic(it, &s);
      strings->emplace().append(cstr(s));
    } else if (t == kDBusByte) {
      u8 b = 0;
      d->iter_get_basic(it, &b);
      bytes->push(b);
    } else if (t == kDBusArray || t == kDBusStruct || t == kDBusDictEntry || t == kDBusVariant) {
      DBusMessageIter sub;
      d->iter_recurse(it, &sub);
      dbus_walk(d, &sub, strings, bytes);
    }
  }
}

// The portal request carries valid UTF-8 whatever the app passed (libdbus aborts the process on
// anything else): an empty filter name, a Latin-1 file name, broken bytes in the title and a
// pattern. The folder goes as bytes, untouched.
TEST(platform_x11_portal_request_strings) {
  DBusApi* d = dbus_lib();
  if (!d) return test::skip("no libdbus, no portal");
  DialogJob job;
  arena_init(job.arena, 1 << 16);
  FileFilter filters[] = {{Str(), "*.md"}, {"Bad \xC3", "*.\xFF;*.txt"}};  // an empty name has no pointer
  job.desc = {.kind = FileDialogKind::Save,
              .title = "\xFF title",
              .folder = "/home/\xE9",
              .name = "caf\xE9.md",
              .filters = {filters, 2}};
  DBusMessage* m = portal_message(d, &job, "tok1");
  REQUIRE(m);
  Array<String> strings;
  Array<u8> bytes;
  DBusMessageIter it;
  if (d->iter_init(m, &it)) dbus_walk(d, &it, &strings, &bytes);
  const char* want[] = {"",
                        "\xEF\xBF\xBD title",
                        "handle_token",
                        "tok1",
                        "modal",
                        "current_name",
                        "caf\xEF\xBF\xBD.md",
                        "current_folder",
                        "filters",
                        "",
                        "*.md",
                        "Bad \xEF\xBF\xBD",
                        "*.\xEF\xBF\xBD",
                        "*.txt",
                        "current_filter",
                        "",
                        "*.md"};
  EXPECT_EQ(strings.len, IW_COUNT(want));
  for (u32 i = 0; i < strings.len && i < IW_COUNT(want); i++)
    EXPECTF(strings[i].str() == cstr(want[i]), "string %u: \"%s\"", i, strings[i].c_str());
  EXPECT(bytes.len == 8 && memcmp(bytes.data, "/home/\xE9", 8) == 0);
  d->unref(m);
  arena_destroy(job.arena);
}

// A session bus played here: libdbus builds the messages, the test answers them.
namespace bus {
DBusApi api;
Array<DBusMessage*> sent;
Array<DBusMessage*> incoming;
Array<String> matches_added;
Array<String> matches_removed;
const char* unique_name = ":1.77";
const char* add_match_error = nullptr;
bool send_fail = false;
u32 serial = 0;
void (*set_serial)(DBusMessage*, u32);
u32 (*set_sender)(DBusMessage*, const char*);
void (*set_error_const)(DBusError*, const char*, const char*);
DBusMessage* (*ref)(DBusMessage*);
DBusMessage* (*new_error)(DBusMessage*, const char*, const char*);
DBusMessage* (*new_return)(DBusMessage*);
DBusMessage* (*new_signal)(const char*, const char*, const char*);
const char* get_unique_name(DBusConnection*) { return unique_name; }
void add_match(DBusConnection*, const char* rule, DBusError* err) {
  if (add_match_error) {
    if (err) set_error_const(err, add_match_error, "match failed");
    return;
  }
  matches_added.push(String(cstr(rule)));
}
void remove_match(DBusConnection*, const char* rule, DBusError*) { matches_removed.push(String(cstr(rule))); }
u32 send(DBusConnection*, DBusMessage* m, u32* s) {
  if (send_fail) return 0;
  set_serial(m, ++serial);
  sent.push(ref(m));
  if (s) *s = serial;
  return 1;
}
void flush(DBusConnection*) {}
u32 read_write(DBusConnection*, int) { return 1; }
u32 no_output(DBusConnection*) { return 0; }
DBusMessage* pop(DBusConnection*) {
  if (!incoming.len) return nullptr;
  DBusMessage* m = incoming[0];
  incoming.remove(0);
  return m;
}
int dispatch_status(DBusConnection*) { return incoming.len ? 0 : 1; }
u32 connected = 1;  // what get_is_connected answers
u32 closed = 0;     // connection_close calls
u32 is_connected(DBusConnection*) { return connected; }
void close_connection(DBusConnection*) { closed++; }
void unref_connection(DBusConnection*) {}
Array<String> opened;
bool open(Str target) {
  opened.push(String(target));
  return true;
}
// Loads what playing the bus takes and makes api a connection over lib's functions that the fakes
// above answer. The handle goes to dlclose when done; null when libdbus lacks something.
void* play(DBusApi* lib) {
  void* so = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
  if (!so) return nullptr;
  set_serial = (decltype(set_serial))dlsym(so, "dbus_message_set_serial");
  set_sender = (decltype(set_sender))dlsym(so, "dbus_message_set_sender");
  set_error_const = (decltype(set_error_const))dlsym(so, "dbus_set_error_const");
  ref = (decltype(ref))dlsym(so, "dbus_message_ref");
  new_error = (decltype(new_error))dlsym(so, "dbus_message_new_error");
  new_return = (decltype(new_return))dlsym(so, "dbus_message_new_method_return");
  new_signal = (decltype(new_signal))dlsym(so, "dbus_message_new_signal");
  if (!set_serial || !set_sender || !set_error_const || !ref || !new_error || !new_return || !new_signal) {
    dlclose(so);
    return nullptr;
  }
  matches_added.clear();
  matches_removed.clear();
  opened.clear();
  unique_name = ":1.77";
  add_match_error = nullptr;
  send_fail = false;
  connected = 1;
  api = *lib;
  api.conn = (DBusConnection*)&api;  // the fakes never look at it
  api.fd = 1000;                      // never polled here
  api.bus_get_unique_name = get_unique_name;
  api.bus_add_match = add_match;
  api.bus_remove_match = remove_match;
  api.send = send;
  api.flush = flush;
  api.read_write = read_write;
  api.has_messages_to_send = no_output;
  api.pop_message = pop;
  api.get_dispatch_status = dispatch_status;
  api.get_is_connected = is_connected;
  api.connection_close = close_connection;
  api.connection_unref = unref_connection;
  return so;
}
}  // namespace bus

// ShowItems goes out without waiting for the file manager (D-Bus may have to start it first). The
// folder opens instead only when the bus answers that no file manager took the call, never on a
// timeout (a slow one may still show the file).
TEST(platform_x11_reveal_path_async) {
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);
  DBusApi* saved = g.dbus;
  bool saved_tried = g.dbus_tried;
  g.dbus = &bus::api;
  g.dbus_tried = true;
  g.test_open = bus::open;

  // Sent, not waited for; the loop listens to the bus meanwhile.
  EXPECT(reveal_path("/home/me/notes 1.md"));
  EXPECT_EQ(bus::sent.len, 1);
  EXPECT_EQ(g.reveals.len, 1);
  EXPECT_EQ(bus::opened.len, 0);
  pollfd fds[8];
  u32 n = dialog_fds(fds, IW_COUNT(fds));
  EXPECT(n == 1 && fds[0].fd == 1000);
  // A timeout: the file manager is slow, not missing.
  if (bus::sent.len == 1) bus::incoming.push(bus::new_error(bus::sent[0], "org.freedesktop.DBus.Error.NoReply", "slow"));
  bus_queued();
  EXPECT_EQ(g.reveals.len, 0);
  EXPECT_EQ(bus::opened.len, 0);
  // No file manager: the folder opens instead.
  EXPECT(reveal_path("/home/me/notes 1.md"));
  if (bus::sent.len == 2) bus::incoming.push(bus::new_error(bus::sent[1], "org.freedesktop.DBus.Error.ServiceUnknown", "none"));
  bus_queued();
  EXPECT_EQ(bus::opened.len, 1);
  if (bus::opened.len) EXPECT_EQ(bus::opened[0].str(), "/home/me");
  // The file manager shows it: nothing more.
  EXPECT(reveal_path("/x.md"));
  if (bus::sent.len == 3) bus::incoming.push(bus::new_return(bus::sent[2]));
  bus_queued();
  EXPECT_EQ(bus::opened.len, 1);
  EXPECT_EQ(g.reveals.len, 0);
  // The call: ShowItems(["file:///home/me/notes%201.md"], "").
  Array<String> strings;
  Array<u8> bytes;
  DBusMessageIter it;
  if (bus::sent.len && lib->iter_init(bus::sent[0], &it)) dbus_walk(lib, &it, &strings, &bytes);
  EXPECT(strings.len == 2 && strings[0].str() == "file:///home/me/notes%201.md" && strings[1].str() == "");

  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  g.dbus = saved;
  g.dbus_tried = saved_tried;
  g.test_open = nullptr;
  dlclose(so);
}

struct DialogCapture {
  u32 calls = 0;
  Array<String> paths;
  i32 filter = -2;
  String error;
  void record(const FileDialogResult& r) {
    calls++;
    paths.clear();
    for (Str p : r.paths) paths.push(String(p));
    filter = r.filter;
    error.clear();
    error.append(r.error);
  }
};

DialogJob* make_test_dialog_job(DialogCapture* cap, bool with_filter = true) {
  DialogJob* job = heap_new<DialogJob>();
  arena_init(job->arena, 1 << 16);
  job->done = [cap](const FileDialogResult& r) { cap->record(r); };
  job->desc.kind = FileDialogKind::Open;
  if (with_filter) {
    FileFilter* f = arena_array<FileFilter>(job->arena, 1);
    f[0] = {"Markdown", "*.md"};
    job->desc.filters = {f, 1};
  }
  g.dialogs.push(job);
  return job;
}

DBusMessage* make_portal_response(DBusApi* d, const char* path, const char* sender, u32 response, const char* uri,
                                  const char* filter_name) {
  ArenaScope scope(scratch());
  DBusMessage* m = bus::new_signal(path, "org.freedesktop.portal.Request", "Response");
  if (sender) bus::set_sender(m, sender);
  DBusMessageIter args, dict, e, v, arr, st, pats;
  d->iter_init_append(m, &args);
  d->iter_append_basic(&args, kDBusUint32, &response);
  d->iter_open_container(&args, kDBusArray, "{sv}", &dict);
  if (uri) {
    d->iter_open_container(&dict, kDBusDictEntry, nullptr, &e);
    dbus_string(d, &e, scratch(), "uris");
    d->iter_open_container(&e, kDBusVariant, "as", &v);
    d->iter_open_container(&v, kDBusArray, "s", &arr);
    d->iter_append_basic(&arr, kDBusString, &uri);
    d->iter_close_container(&v, &arr);
    d->iter_close_container(&e, &v);
    d->iter_close_container(&dict, &e);
  }
  if (filter_name) {
    d->iter_open_container(&dict, kDBusDictEntry, nullptr, &e);
    dbus_string(d, &e, scratch(), "current_filter");
    d->iter_open_container(&e, kDBusVariant, "(sa(us))", &v);
    d->iter_open_container(&v, kDBusStruct, nullptr, &st);
    d->iter_append_basic(&st, kDBusString, &filter_name);
    d->iter_open_container(&st, kDBusArray, "(us)", &pats);
    d->iter_close_container(&st, &pats);
    d->iter_close_container(&v, &st);
    d->iter_close_container(&e, &v);
    d->iter_close_container(&dict, &e);
  }
  d->iter_close_container(&args, &dict);
  return m;
}

DBusMessage* make_portal_handle_return(DBusApi* d, DBusMessage* call, const char* sender, const char* handle) {
  DBusMessage* m = bus::new_return(call);
  if (sender) bus::set_sender(m, sender);
  if (handle) {
    DBusMessageIter args;
    d->iter_init_append(m, &args);
    d->iter_append_basic(&args, kDBusObjectPath, &handle);
  }
  return m;
}

// Malformed portal Response dict entries (non-string keys or non-variant values) must be skipped
// instead of passing mismatched types to libdbus iter_get_basic / iter_recurse.
ISOLATED_TEST(platform_x11_portal_response_malformed_dict_entries) {
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);
  g.dbus = &bus::api;
  g.dbus_tried = true;

  // Non-string key: (u 0, a{uv}).
  {
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    DBusMessage* m =
        bus::new_signal("/org/freedesktop/portal/desktop/request/1_77/t1", "org.freedesktop.portal.Request", "Response");
    DBusMessageIter args, dict, e, v;
    lib->iter_init_append(m, &args);
    u32 ok = 0, bad_key = 7, val = 1;
    lib->iter_append_basic(&args, kDBusUint32, &ok);
    lib->iter_open_container(&args, kDBusArray, "{uv}", &dict);
    lib->iter_open_container(&dict, kDBusDictEntry, nullptr, &e);
    lib->iter_append_basic(&e, kDBusUint32, &bad_key);
    lib->iter_open_container(&e, kDBusVariant, "u", &v);
    lib->iter_append_basic(&v, kDBusUint32, &val);
    lib->iter_close_container(&e, &v);
    lib->iter_close_container(&dict, &e);
    lib->iter_close_container(&args, &dict);
    portal_response(job, m);
    lib->unref(m);
    EXPECT_EQ(cap.calls, 1u);
    EXPECT_EQ(cap.paths.len, 0u);
    EXPECT_EQ(cap.filter, -1);
  }

  // Non-variant value: (u 0, a{su}).
  {
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    DBusMessage* m =
        bus::new_signal("/org/freedesktop/portal/desktop/request/1_77/t2", "org.freedesktop.portal.Request", "Response");
    DBusMessageIter args, dict, e;
    lib->iter_init_append(m, &args);
    u32 ok = 0, val = 42;
    const char* key = "uris";
    lib->iter_append_basic(&args, kDBusUint32, &ok);
    lib->iter_open_container(&args, kDBusArray, "{su}", &dict);
    lib->iter_open_container(&dict, kDBusDictEntry, nullptr, &e);
    lib->iter_append_basic(&e, kDBusString, &key);
    lib->iter_append_basic(&e, kDBusUint32, &val);
    lib->iter_close_container(&dict, &e);
    lib->iter_close_container(&args, &dict);
    portal_response(job, m);
    lib->unref(m);
    EXPECT_EQ(cap.calls, 1u);
    EXPECT_EQ(cap.paths.len, 0u);
    EXPECT_EQ(cap.filter, -1);
  }

  g.dbus = nullptr;
  g.dbus_tried = false;
  dlclose(so);
}

// Portal match rules restrict sender='org.freedesktop.portal.Desktop'; dbus_dispatch captures the
// portal unique sender and returned handle path from kDBusMethodReturn and rejects spoofed signals.
ISOLATED_TEST(platform_x11_portal_sender_and_handle_path) {
  setenv("PATH", "", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);
  g.dbus = &bus::api;
  g.dbus_tried = true;

  DialogCapture cap;
  DialogJob* job = make_test_dialog_job(&cap);
  job->stage = 1;
  REQUIRE(portal_start(job));
  REQUIRE_EQ(bus::matches_added.len, 1u);
  EXPECT(find(bus::matches_added[0].str(), Str("sender='org.freedesktop.portal.Desktop'")) >= 0);
  REQUIRE_EQ(bus::sent.len, 1u);

  // Spoofed Response before kDBusMethodReturn must be ignored.
  bus::incoming.push(make_portal_response(lib, job->request_path.c_str(), ":1.999", 0, "file:///home/me/spoof.md", "Markdown"));
  dbus_dispatch();
  REQUIRE_EQ(cap.calls, 0u);
  REQUIRE_EQ(g.dialogs.len, 1u);

  // Portal replies with its unique sender and a different request handle path.
  const char* custom_handle = "/org/freedesktop/portal/desktop/request/custom_42";
  bus::incoming.push(make_portal_handle_return(lib, bus::sent[0], ":1.42", custom_handle));
  dbus_dispatch();
  REQUIRE_EQ(cap.calls, 0u);
  EXPECT_EQ(job->request_path.str(), cstr(custom_handle));
  REQUIRE_EQ(bus::matches_added.len, 2u);
  EXPECT(find(bus::matches_added[1].str(), Str("sender='org.freedesktop.portal.Desktop'")) >= 0);
  EXPECT(find(bus::matches_added[1].str(), cstr(custom_handle)) >= 0);
  EXPECT_EQ(bus::matches_removed.len, 1u);

  // Spoofed Response from another peer on the new handle path must be ignored.
  bus::incoming.push(make_portal_response(lib, custom_handle, ":1.999", 0, "file:///home/me/spoof2.md", "Markdown"));
  dbus_dispatch();
  REQUIRE_EQ(cap.calls, 0u);

  // Real portal Response from :1.42 succeeds and removes the active match rule.
  bus::incoming.push(make_portal_response(lib, custom_handle, ":1.42", 0, "file:///home/me/chosen.md", "Markdown"));
  dbus_dispatch();
  EXPECT_EQ(cap.calls, 1u);
  EXPECT_EQ(g.dialogs.len, 0u);
  REQUIRE_EQ(cap.paths.len, 1u);
  EXPECT_EQ(cap.paths[0].str(), Str("/home/me/chosen.md"));
  EXPECT_EQ(cap.filter, 0);
  EXPECT_EQ(cap.error.len(), 0u);
  EXPECT_EQ(bus::matches_removed.len, 2u);

  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  for (DBusMessage* m : bus::incoming) lib->unref(m);
  bus::incoming.clear();
  g.dbus = nullptr;
  g.dbus_tried = false;
  dlclose(so);
}

// Cancelled portal response (1) resets filter to -1; failed response (2) removes match and falls back.
ISOLATED_TEST(platform_x11_portal_response_cancel_and_failure) {
  setenv("PATH", "", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);
  g.dbus = &bus::api;
  g.dbus_tried = true;

  // Response 1 (cancel) with current_filter populated: filter must be -1 and paths empty.
  {
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    job->stage = 1;
    DBusMessage* m = make_portal_response(lib, "/org/freedesktop/portal/desktop/request/1_77/c", ":1.42", 1,
                                          "file:///home/me/ignored.md", "Markdown");
    portal_response(job, m);
    lib->unref(m);
    EXPECT_EQ(cap.calls, 1u);
    EXPECT_EQ(cap.paths.len, 0u);
    EXPECT_EQ(cap.filter, -1);
    EXPECT_EQ(cap.error.len(), 0u);
  }

  // Response 2 (portal failure): removes match rule and falls back via dialog_next (error when no helpers).
  {
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    job->stage = 1;
    REQUIRE(portal_start(job));
    EXPECT_EQ(bus::matches_added.len, 1u);
    DBusMessage* m = make_portal_response(lib, job->request_path.c_str(), ":1.42", 2, nullptr, "Markdown");
    portal_response(job, m);
    lib->unref(m);
    EXPECT_EQ(bus::matches_removed.len, 1u);
    EXPECT_EQ(cap.calls, 1u);
    EXPECT_EQ(cap.paths.len, 0u);
    EXPECT_EQ(cap.filter, -1);
    EXPECT(cap.error.len() > 0);
  }

  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  g.dbus = nullptr;
  g.dbus_tried = false;
  dlclose(so);
}

// dbus() gates on session_bus_known() and checks get_unix_fd(); POLLNVAL / disconnect tears down
// g.dbus and falls back waiting reveals and portal jobs without spinning.
ISOLATED_TEST(platform_x11_dbus_connect_and_disconnect) {
  setenv("PATH", "", 1);
  unsetenv("DBUS_SESSION_BUS_ADDRESS");
  unsetenv("XDG_RUNTIME_DIR");
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);

  // Part A: without a known session bus, dbus() returns null without autolaunching.
  g.dbus = nullptr;
  g.dbus_tried = false;
  EXPECT(dbus() == nullptr);

  // Part B: get_unix_fd failure closes and unrefs the connection and does not cache g.dbus.
  setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/iw-test-bus", 1);
  static u32 mock_close = 0, mock_unref = 0;
  mock_close = mock_unref = 0;
  DBusApi mock_lib = bus::api;
  mock_lib.bus_get = [](int, DBusError*) -> DBusConnection* { return (DBusConnection*)&bus::api; };
  mock_lib.bus_get_private = [](int, DBusError*) -> DBusConnection* { return (DBusConnection*)&bus::api; };
  mock_lib.set_exit_on_disconnect = [](DBusConnection*, u32) {};
  mock_lib.get_unix_fd = [](DBusConnection*, int* fd) -> u32 {
    *fd = -1;
    return 0;
  };
  mock_lib.connection_close = [](DBusConnection*) { mock_close++; };
  mock_lib.connection_unref = [](DBusConnection*) { mock_unref++; };
  DBusApi* saved_lib = g.dbus_lib;
  bool saved_lib_tried = g.dbus_lib_tried;
  g.dbus_lib = &mock_lib;
  g.dbus_lib_tried = true;
  g.dbus = nullptr;
  g.dbus_tried = false;
  EXPECT(dbus() == nullptr);
  EXPECT(g.dbus == nullptr);
  EXPECT_EQ(mock_close, 1u);
  EXPECT_EQ(mock_unref, 1u);
  g.dbus_lib = saved_lib;
  g.dbus_lib_tried = saved_lib_tried;

  // Part C: POLLNVAL tears down g.dbus and falls back both pending reveals and stage-1 portal jobs.
  g.test_open = bus::open;
  g.dbus = heap_new<DBusApi>(bus::api);
  g.dbus_tried = true;
  u32 closed_before = bus::closed;
  EXPECT(reveal_path("/home/me/a.md"));
  DialogCapture cap;
  DialogJob* job = make_test_dialog_job(&cap);
  job->stage = 1;
  REQUIRE(portal_start(job));
  pollfd p = {g.dbus->fd, POLLIN, POLLNVAL};
  dialogs_poll(&p, 1);
  EXPECT(g.dbus == nullptr);
  EXPECT_EQ(bus::closed, closed_before + 1);
  EXPECT_EQ(g.reveals.len, 0u);
  REQUIRE_EQ(bus::opened.len, 1u);
  EXPECT_EQ(bus::opened[0].str(), Str("/home/me"));
  EXPECT_EQ(cap.calls, 1u);
  EXPECT(cap.error.len() > 0);
  EXPECT_EQ(g.dialogs.len, 0u);
  pollfd after[4];
  EXPECT_EQ(dialog_fds(after, IW_COUNT(after)), 0u);

  // Part D: disconnect (!get_is_connected) on POLLHUP also tears down cleanly.
  bus::opened.clear();
  bus::connected = 1;
  g.dbus = heap_new<DBusApi>(bus::api);
  g.dbus_tried = true;
  EXPECT(reveal_path("/home/me/b.md"));
  bus::connected = 0;
  pollfd h = {g.dbus->fd, POLLIN, POLLHUP};
  dialogs_poll(&h, 1);
  bus::connected = 1;
  EXPECT(g.dbus == nullptr);
  EXPECT_EQ(g.reveals.len, 0u);
  REQUIRE_EQ(bus::opened.len, 1u);
  EXPECT_EQ(bus::opened[0].str(), Str("/home/me"));

  // Cleanup if unmodified code left state behind.
  if (g.dbus) {
    heap_delete(g.dbus);
    g.dbus = nullptr;
  }
  while (g.dialogs.len) dialog_finish(g.dialogs[0], {}, -1, {});
  g.reveals.clear();
  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  g.test_open = nullptr;
  dlclose(so);
}

// A freshly posted IW_FILE_DIALOG=zenity job starts at stage 1 with pid < 0 before run_posted()
// runs dialog_next(); bus_waiting(), dbus_lost(), and dbus_dispatch() must not treat it as an
// active portal dialog (which would free or double-launch the job before run_posted()).
ISOLATED_TEST(platform_x11_zenity_job_not_treated_as_portal) {
  setenv("PATH", "", 1);
  setenv("IW_FILE_DIALOG", "zenity", 1);
  unsetenv("DBUS_SESSION_BUS_ADDRESS");
  unsetenv("XDG_RUNTIME_DIR");
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);

  // Case A: dialogs_poll() disconnects g.dbus before run_posted() runs dialog_next(job).
  {
    g.wake_fd = -1;
    pthread_mutex_init(&g.post_lock, nullptr);
    int bus_pipe[2];
    REQUIRE_EQ(pipe2(bus_pipe, O_CLOEXEC | O_NONBLOCK), 0);
    close(bus_pipe[1]);
    g.dbus = heap_new<DBusApi>(bus::api);
    g.dbus->fd = bus_pipe[0];
    g.dbus_tried = true;

    DialogCapture cap;
    file_dialog({.kind = FileDialogKind::Open}, [&cap](const FileDialogResult& r) { cap.record(r); });
    REQUIRE_EQ(g.dialogs.len, 1u);
    EXPECT(!bus_waiting());
    pollfd fds[4];
    EXPECT_EQ(dialog_fds(fds, IW_COUNT(fds)), 0u);

    bus::connected = 0;
    pollfd hup = {g.dbus->fd, POLLIN, POLLHUP};
    dialogs_poll(&hup, 1);
    EXPECT(g.dbus == nullptr);
    EXPECT_EQ(cap.calls, 0u);
    EXPECT_EQ(g.dialogs.len, 1u);

    // Posted [job] { dialog_next(job); } must still see a live job (no heap UAF).
    run_posted();
    EXPECT_EQ(cap.calls, 1u);
    EXPECT(cap.error.len() > 0);
    EXPECT_EQ(g.dialogs.len, 0u);
    close(bus_pipe[0]);
    bus::connected = 1;
    pthread_mutex_destroy(&g.post_lock);
    g.wake_fd = 0;
  }

  // Case B: full pump() with disconnected g.dbus before run_posted().
  if (ready()) {
    // Subcase B1: unstarted zenity job alone must not cause pump() to poll g.dbus or UAF job.
    {
      int bus_pipe[2];
      REQUIRE_EQ(pipe2(bus_pipe, O_CLOEXEC | O_NONBLOCK), 0);
      close(bus_pipe[1]);
      g.dbus = heap_new<DBusApi>(bus::api);
      g.dbus->fd = bus_pipe[0];
      g.dbus_tried = true;
      bus::connected = 0;

      DialogCapture cap;
      file_dialog({.kind = FileDialogKind::Open}, [&cap](const FileDialogResult& r) { cap.record(r); });
      REQUIRE(pump());
      EXPECT_EQ(cap.calls, 1u);
      EXPECT(cap.error.len() > 0);
      EXPECT_EQ(g.dialogs.len, 0u);

      if (g.dbus) {
        heap_delete(g.dbus);
        g.dbus = nullptr;
      }
      g.dbus_tried = false;
      close(bus_pipe[0]);
      bus::connected = 1;
    }

    // Subcase B2: pending reveal triggers dbus_lost() inside pump() before run_posted(); the
    // reveal falls back while the unstarted zenity job waits cleanly for run_posted().
    {
      int bus_pipe[2];
      REQUIRE_EQ(pipe2(bus_pipe, O_CLOEXEC | O_NONBLOCK), 0);
      close(bus_pipe[1]);
      g.test_open = bus::open;
      bus::opened.clear();
      g.dbus = heap_new<DBusApi>(bus::api);
      g.dbus->fd = bus_pipe[0];
      g.dbus_tried = true;
      EXPECT(reveal_path("/home/me/pending.md"));
      bus::connected = 0;

      DialogCapture cap;
      file_dialog({.kind = FileDialogKind::Open}, [&cap](const FileDialogResult& r) { cap.record(r); });
      REQUIRE(pump());
      EXPECT(g.dbus == nullptr);
      EXPECT_EQ(g.reveals.len, 0u);
      REQUIRE_EQ(bus::opened.len, 1u);
      EXPECT_EQ(bus::opened[0].str(), Str("/home/me"));
      EXPECT_EQ(cap.calls, 1u);
      EXPECT(cap.error.len() > 0);
      EXPECT_EQ(g.dialogs.len, 0u);

      close(bus_pipe[0]);
      g.test_open = nullptr;
      bus::connected = 1;
    }
  }

  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  g.dbus = nullptr;
  g.dbus_tried = false;
  dlclose(so);
}

// Stale disconnected g.dbus is torn down and reconnected cleanly by dbus(), and portal_start()
// tears down a disconnected g.dbus when bus_add_match or send fails so subsequent calls reconnect.
ISOLATED_TEST(platform_x11_dbus_stale_reconnect_and_portal_start_disconnect) {
  setenv("PATH", "", 1);
  setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/iw-test-bus", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);

  static u32 connects = 0, closes = 0, unrefs = 0, add_matches = 0, remove_matches = 0;
  static DBusConnection* live_conn = nullptr;
  static bool fail_add_match_disconnect = false;
  static bool fail_send_disconnect = false;
  connects = closes = unrefs = add_matches = remove_matches = 0;
  live_conn = nullptr;
  fail_add_match_disconnect = false;
  fail_send_disconnect = false;

  DBusApi mock_lib = bus::api;
  mock_lib.bus_get_private = [](int, DBusError*) -> DBusConnection* {
    connects++;
    live_conn = (DBusConnection*)(uintptr_t)(0x1000u + connects);
    return live_conn;
  };
  mock_lib.set_exit_on_disconnect = [](DBusConnection*, u32) {};
  mock_lib.get_unix_fd = [](DBusConnection*, int* fd) -> u32 {
    *fd = 1000 + (int)connects;
    return 1;
  };
  mock_lib.get_is_connected = [](DBusConnection* c) -> u32 { return c && c == live_conn ? 1u : 0u; };
  mock_lib.connection_close = [](DBusConnection* c) {
    closes++;
    if (c == live_conn) live_conn = nullptr;
  };
  mock_lib.connection_unref = [](DBusConnection*) { unrefs++; };
  mock_lib.bus_add_match = [](DBusConnection* c, const char*, DBusError* err) {
    add_matches++;
    if (fail_add_match_disconnect) {
      if (c == live_conn) live_conn = nullptr;
      if (err) bus::set_error_const(err, "org.freedesktop.DBus.Error.Disconnected", "disconnected");
    }
  };
  mock_lib.bus_remove_match = [](DBusConnection*, const char*, DBusError*) { remove_matches++; };
  mock_lib.send = [](DBusConnection* c, DBusMessage* m, u32* serial) -> u32 {
    if (fail_send_disconnect) {
      if (c == live_conn) live_conn = nullptr;
      return 0;
    }
    return bus::send(c, m, serial);
  };

  DBusApi* saved_lib = g.dbus_lib;
  bool saved_lib_tried = g.dbus_lib_tried;
  g.dbus_lib = &mock_lib;
  g.dbus_lib_tried = true;
  g.dbus = nullptr;
  g.dbus_tried = false;
  g.test_open = bus::open;

  // Part A: stale disconnected g.dbus is torn down (falling back waiting work) and reconnected.
  DBusApi* first = dbus();
  REQUIRE(first != nullptr);
  DBusConnection* first_conn = first->conn;
  EXPECT_EQ(connects, 1u);
  EXPECT(reveal_path("/home/me/stale.md"));
  DialogCapture stale_cap;
  DialogJob* stale_job = make_test_dialog_job(&stale_cap);
  stale_job->stage = 1;
  REQUIRE(portal_start(stale_job));

  // Bus drops silently between calls. Next portal_start() tears down stale g.dbus (falling back
  // stale_job and the reveal without touching fresh_job) and reconnects cleanly.
  live_conn = nullptr;
  DialogCapture fresh_cap;
  DialogJob* fresh_job = make_test_dialog_job(&fresh_cap);
  fresh_job->stage = 1;
  EXPECT(portal_start(fresh_job));
  EXPECT_EQ(connects, 2u);
  EXPECT_EQ(closes, 1u);
  EXPECT_EQ(unrefs, 1u);
  REQUIRE(g.dbus != nullptr);
  EXPECT(g.dbus->conn != first_conn);
  EXPECT_EQ(g.reveals.len, 0u);
  EXPECT_EQ(bus::opened.len, 1u);
  if (bus::opened.len) EXPECT_EQ(bus::opened[0].str(), Str("/home/me"));
  EXPECT_EQ(stale_cap.calls, 1u);
  EXPECT(stale_cap.error.len() > 0);
  EXPECT_EQ(fresh_cap.calls, 0u);
  dialog_finish(fresh_job, {}, -1, {});

  // Part B: bus_add_match fails due to disconnect inside portal_start() -> dbus_lost() tears down
  // g.dbus so the next portal_start() reconnects instead of staying permanently dead.
  {
    DialogCapture cap1, cap2;
    DialogJob* j1 = make_test_dialog_job(&cap1);
    j1->stage = 1;
    fail_add_match_disconnect = true;
    EXPECT(!portal_start(j1));
    fail_add_match_disconnect = false;
    EXPECT(g.dbus == nullptr);
    EXPECT(!g.dbus_tried);
    EXPECT_EQ(closes, 2u);
    EXPECT_EQ(unrefs, 2u);
    EXPECT_EQ(j1->match.len(), 0u);
    dialog_finish(j1, {}, -1, {});

    DialogJob* j2 = make_test_dialog_job(&cap2);
    j2->stage = 1;
    EXPECT(portal_start(j2));
    EXPECT_EQ(connects, 3u);
    EXPECT(g.dbus != nullptr);
    dialog_finish(j2, {}, -1, {});
  }

  // Part C: send fails due to disconnect inside portal_start() -> dbus_lost() tears down g.dbus
  // without RemoveMatch on the dead bus, and the next portal_start() reconnects cleanly.
  {
    u32 removes_before = remove_matches;
    DialogCapture cap3, cap4;
    DialogJob* j3 = make_test_dialog_job(&cap3);
    j3->stage = 1;
    fail_send_disconnect = true;
    EXPECT(!portal_start(j3));
    fail_send_disconnect = false;
    EXPECT(g.dbus == nullptr);
    EXPECT(!g.dbus_tried);
    EXPECT_EQ(closes, 3u);
    EXPECT_EQ(unrefs, 3u);
    EXPECT_EQ(remove_matches, removes_before);
    EXPECT_EQ(j3->match.len(), 0u);
    dialog_finish(j3, {}, -1, {});

    DialogJob* j4 = make_test_dialog_job(&cap4);
    j4->stage = 1;
    EXPECT(portal_start(j4));
    EXPECT_EQ(connects, 4u);
    EXPECT(g.dbus != nullptr);
    dialog_finish(j4, {}, -1, {});
  }

  if (g.dbus) dbus_lost();
  while (g.dialogs.len) dialog_finish(g.dialogs[0], {}, -1, {});
  g.reveals.clear();
  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  g.dbus_lib = saved_lib;
  g.dbus_lib_tried = saved_lib_tried;
  g.test_open = nullptr;
  dlclose(so);
}

// Disconnect during dbus_connection_flush() (where real libdbus writes to the socket and drops
// the connection on EPIPE/ECONNRESET) tears down g.dbus without leaving stranded reveals or
// portal_waiting jobs, and falls back to open_with() / dialog_next() cleanly.
ISOLATED_TEST(platform_x11_dbus_flush_disconnect) {
  setenv("PATH", "", 1);
  setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/iw-test-bus", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);

  static u32 connects = 0, closes = 0, unrefs = 0, flushes = 0, remove_matches = 0;
  static DBusConnection* live_conn = nullptr;
  static bool fail_flush_disconnect = false;
  static bool fail_send_disconnect = false;
  connects = closes = unrefs = flushes = remove_matches = 0;
  live_conn = nullptr;
  fail_flush_disconnect = false;
  fail_send_disconnect = false;

  DBusApi mock_lib = bus::api;
  mock_lib.bus_get_private = [](int, DBusError*) -> DBusConnection* {
    connects++;
    live_conn = (DBusConnection*)(uintptr_t)(0x2000u + connects);
    return live_conn;
  };
  mock_lib.set_exit_on_disconnect = [](DBusConnection*, u32) {};
  mock_lib.get_unix_fd = [](DBusConnection*, int* fd) -> u32 {
    *fd = 1000 + (int)connects;
    return 1;
  };
  mock_lib.get_is_connected = [](DBusConnection* c) -> u32 { return c && c == live_conn ? 1u : 0u; };
  mock_lib.connection_close = [](DBusConnection* c) {
    closes++;
    if (c == live_conn) live_conn = nullptr;
  };
  mock_lib.connection_unref = [](DBusConnection*) { unrefs++; };
  mock_lib.bus_add_match = [](DBusConnection*, const char*, DBusError*) {};
  mock_lib.bus_remove_match = [](DBusConnection*, const char*, DBusError*) { remove_matches++; };
  mock_lib.send = [](DBusConnection* c, DBusMessage* m, u32* serial) -> u32 {
    if (fail_send_disconnect) {
      if (c == live_conn) live_conn = nullptr;
      return 0;
    }
    return bus::send(c, m, serial);
  };
  mock_lib.flush = [](DBusConnection* c) {
    flushes++;
    if (fail_flush_disconnect && c == live_conn) live_conn = nullptr;
  };

  DBusApi* saved_lib = g.dbus_lib;
  bool saved_lib_tried = g.dbus_lib_tried;
  g.dbus_lib = &mock_lib;
  g.dbus_lib_tried = true;
  g.dbus = nullptr;
  g.dbus_tried = false;
  g.test_open = bus::open;

  // Part A: reveal_path() send succeeds, then flush() disconnects -> dbus_lost() + open_with(folder)
  // without emplacing into g.reveals.
  REQUIRE(dbus() != nullptr);
  EXPECT_EQ(connects, 1u);
  bus::opened.clear();
  fail_flush_disconnect = true;
  EXPECT(reveal_path("/home/me/flush.md"));
  fail_flush_disconnect = false;
  EXPECT_EQ(flushes, 1u);
  EXPECT(g.dbus == nullptr);
  EXPECT(!g.dbus_tried);
  EXPECT_EQ(closes, 1u);
  EXPECT_EQ(unrefs, 1u);
  EXPECT_EQ(g.reveals.len, 0u);
  EXPECT_EQ(bus::opened.len, 1u);
  if (bus::opened.len) EXPECT_EQ(bus::opened[0].str(), Str("/home/me"));

  // Next reveal_path() reconnects cleanly on a fresh connection.
  EXPECT(reveal_path("/home/me/after_flush.md"));
  EXPECT_EQ(connects, 2u);
  EXPECT(g.dbus != nullptr);
  EXPECT_EQ(g.reveals.len, 1u);
  EXPECT_EQ(bus::opened.len, 1u);
  g.reveals.clear();

  // Part B: portal_start() send succeeds, then flush() disconnects -> clears job->match/portal
  // state, tears down g.dbus without RemoveMatch on the dead bus, and returns false without
  // setting job->portal_waiting.
  {
    u32 removes_before = remove_matches;
    u32 flushes_before = flushes;
    DialogCapture cap1, cap2;
    DialogJob* j1 = make_test_dialog_job(&cap1);
    j1->stage = 1;
    fail_flush_disconnect = true;
    EXPECT(!portal_start(j1));
    fail_flush_disconnect = false;
    EXPECT_EQ(flushes, flushes_before + 1u);
    EXPECT(!j1->portal_waiting);
    EXPECT_EQ(j1->serial, 0u);
    EXPECT_EQ(j1->match.len(), 0u);
    EXPECT_EQ(j1->request_path.len(), 0u);
    EXPECT(g.dbus == nullptr);
    EXPECT(!g.dbus_tried);
    EXPECT_EQ(closes, 2u);
    EXPECT_EQ(unrefs, 2u);
    EXPECT_EQ(remove_matches, removes_before);
    dialog_finish(j1, {}, -1, {});

    DialogJob* j2 = make_test_dialog_job(&cap2);
    j2->stage = 1;
    EXPECT(portal_start(j2));
    EXPECT_EQ(connects, 3u);
    EXPECT(g.dbus != nullptr);
    EXPECT(j2->portal_waiting);
    dialog_finish(j2, {}, -1, {});
  }

  // Part C: reveal_path() !sent disconnect path remains intact.
  {
    bus::opened.clear();
    fail_send_disconnect = true;
    EXPECT(reveal_path("/home/me/send_fail.md"));
    fail_send_disconnect = false;
    EXPECT(g.dbus == nullptr);
    EXPECT(!g.dbus_tried);
    EXPECT_EQ(closes, 3u);
    EXPECT_EQ(unrefs, 3u);
    EXPECT_EQ(g.reveals.len, 0u);
    EXPECT_EQ(bus::opened.len, 1u);
    if (bus::opened.len) EXPECT_EQ(bus::opened[0].str(), Str("/home/me"));
  }

  if (g.dbus) dbus_lost();
  while (g.dialogs.len) dialog_finish(g.dialogs[0], {}, -1, {});
  g.reveals.clear();
  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  g.dbus_lib = saved_lib;
  g.dbus_lib_tried = saved_lib_tried;
  g.test_open = nullptr;
  dlclose(so);
}

// reveal_path() copies its borrowed Str path before calling dbus() or flush() so a waiting portal
// dialog's done callback invoked synchronously from dbus_lost() cannot cause a heap UAF on path
// or folder.
ISOLATED_TEST(platform_x11_reveal_path_callback_frees_path) {
  setenv("PATH", "", 1);
  setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/iw-test-bus", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);

  static u32 connects = 0;
  static DBusConnection* live_conn = nullptr;
  static bool fail_flush_disconnect = false;
  connects = 0;
  live_conn = nullptr;
  fail_flush_disconnect = false;

  DBusApi mock_lib = bus::api;
  mock_lib.bus_get_private = [](int, DBusError*) -> DBusConnection* {
    connects++;
    live_conn = (DBusConnection*)(uintptr_t)(0x3000u + connects);
    return live_conn;
  };
  mock_lib.set_exit_on_disconnect = [](DBusConnection*, u32) {};
  mock_lib.get_unix_fd = [](DBusConnection*, int* fd) -> u32 {
    *fd = 1000 + (int)connects;
    return 1;
  };
  mock_lib.get_is_connected = [](DBusConnection* c) -> u32 { return c && c == live_conn ? 1u : 0u; };
  mock_lib.connection_close = [](DBusConnection* c) {
    if (c == live_conn) live_conn = nullptr;
  };
  mock_lib.connection_unref = [](DBusConnection*) {};
  mock_lib.bus_add_match = [](DBusConnection*, const char*, DBusError*) {};
  mock_lib.bus_remove_match = [](DBusConnection*, const char*, DBusError*) {};
  mock_lib.flush = [](DBusConnection* c) {
    if (fail_flush_disconnect && c == live_conn) live_conn = nullptr;
  };

  DBusApi* saved_lib = g.dbus_lib;
  bool saved_lib_tried = g.dbus_lib_tried;
  g.dbus_lib = &mock_lib;
  g.dbus_lib_tried = true;
  g.dbus = nullptr;
  g.dbus_tried = false;
  g.test_open = bus::open;

  // Part A: dbus() inside reveal_path() calls dbus_lost(), whose waiting portal job callback frees
  // the caller's heap String backing Str path before reveal_path() formats file_uri and folder.
  {
    struct FreeCtx {
      String* owned = nullptr;
      bool freed = false;
    } ctx;
    ctx.owned = heap_new<String>();
    ctx.owned->append("/home/me/deep/folder/reentrant_reveal_target.md");

    DialogJob* job = heap_new<DialogJob>();
    arena_init(job->arena, 1 << 16);
    job->done = [&ctx](const FileDialogResult&) {
      if (ctx.owned) {
        heap_delete(ctx.owned);
        ctx.owned = nullptr;
        ctx.freed = true;
      }
    };
    job->desc.kind = FileDialogKind::Open;
    g.dialogs.push(job);
    job->stage = 1;
    REQUIRE(portal_start(job));

    live_conn = nullptr;
    EXPECT(reveal_path(ctx.owned->str()));
    EXPECT(ctx.freed);
    EXPECT_EQ(g.reveals.len, 1u);
    if (g.reveals.len) EXPECT_EQ(g.reveals[0].folder.str(), Str("/home/me/deep/folder"));
    if (bus::sent.len) {
      Array<String> strings;
      Array<u8> bytes;
      DBusMessageIter it;
      if (lib->iter_init(bus::sent[bus::sent.len - 1], &it)) dbus_walk(lib, &it, &strings, &bytes);
      REQUIRE_EQ(strings.len, 2u);
      EXPECT_EQ(strings[0].str(), Str("file:///home/me/deep/folder/reentrant_reveal_target.md"));
    }
    if (ctx.owned) heap_delete(ctx.owned);
    g.reveals.clear();
  }

  // Part B: flush() inside reveal_path() disconnects and triggers dbus_lost(), freeing the
  // caller's heap String before reveal_path() falls through to open_with(folder).
  {
    struct FreeCtx {
      String* owned = nullptr;
      bool freed = false;
    } ctx;
    ctx.owned = heap_new<String>();
    ctx.owned->append("/home/me/flush_uaf/target.md");

    DialogJob* job = heap_new<DialogJob>();
    arena_init(job->arena, 1 << 16);
    job->done = [&ctx](const FileDialogResult&) {
      if (ctx.owned) {
        heap_delete(ctx.owned);
        ctx.owned = nullptr;
        ctx.freed = true;
      }
    };
    job->desc.kind = FileDialogKind::Open;
    g.dialogs.push(job);
    job->stage = 1;
    REQUIRE(portal_start(job));

    bus::opened.clear();
    fail_flush_disconnect = true;
    EXPECT(reveal_path(ctx.owned->str()));
    fail_flush_disconnect = false;
    EXPECT(ctx.freed);
    EXPECT_EQ(g.reveals.len, 0u);
    REQUIRE_EQ(bus::opened.len, 1u);
    EXPECT_EQ(bus::opened[0].str(), Str("/home/me/flush_uaf"));
    if (ctx.owned) heap_delete(ctx.owned);
  }

  if (g.dbus) dbus_lost();
  while (g.dialogs.len) dialog_finish(g.dialogs[0], {}, -1, {});
  g.reveals.clear();
  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  g.dbus_lib = saved_lib;
  g.dbus_lib_tried = saved_lib_tried;
  g.test_open = nullptr;
  dlclose(so);
}

// dbus_lost() clears portal state on every waiting job before running open_with() or any
// dialog_next(job), so a reconnected bus with colliding reply_serials never lets a still-pending
// dead-bus job steal replies from a newly started portal job.
ISOLATED_TEST(platform_x11_dbus_lost_clears_waiting_before_callbacks) {
  setenv("PATH", "", 1);
  setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/iw-test-bus", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);

  static u32 connects = 0, conn_serial = 0;
  static DBusConnection* live_conn = nullptr;
  static DialogCapture* open_cap_ptr = nullptr;
  static DialogJob* open_started_job = nullptr;
  connects = conn_serial = 0;
  live_conn = nullptr;
  open_cap_ptr = nullptr;
  open_started_job = nullptr;

  DBusApi mock_lib = bus::api;
  mock_lib.bus_get_private = [](int, DBusError*) -> DBusConnection* {
    connects++;
    conn_serial = 0;
    live_conn = (DBusConnection*)(uintptr_t)(0x4000u + connects);
    return live_conn;
  };
  mock_lib.set_exit_on_disconnect = [](DBusConnection*, u32) {};
  mock_lib.get_unix_fd = [](DBusConnection*, int* fd) -> u32 {
    *fd = 1000 + (int)connects;
    return 1;
  };
  mock_lib.get_is_connected = [](DBusConnection* c) -> u32 { return c && c == live_conn ? 1u : 0u; };
  mock_lib.connection_close = [](DBusConnection* c) {
    if (c == live_conn) live_conn = nullptr;
  };
  mock_lib.connection_unref = [](DBusConnection*) {};
  mock_lib.bus_add_match = [](DBusConnection*, const char*, DBusError*) {};
  mock_lib.bus_remove_match = [](DBusConnection*, const char*, DBusError*) {};
  mock_lib.send = [](DBusConnection*, DBusMessage* m, u32* s) -> u32 {
    bus::set_serial(m, ++conn_serial);
    bus::sent.push(bus::ref(m));
    if (s) *s = conn_serial;
    return 1;
  };

  DBusApi* saved_lib = g.dbus_lib;
  bool saved_lib_tried = g.dbus_lib_tried;
  g.dbus_lib = &mock_lib;
  g.dbus_lib_tried = true;
  g.dbus = nullptr;
  g.dbus_tried = false;
  g.test_open = bus::open;

  // Part A: job1 (serial 1) and job2 (serial 2) wait on conn1. Inside job1's done callback during
  // dbus_lost(), the app reconnects conn2, sends a reveal (serial 1) + starts job3 (serial 2,
  // colliding with job2's old serial), and dispatches job3's handle MethodReturn. job2 must NOT
  // steal job3's reply.
  {
    struct ReconnectCtx {
      DBusApi* lib = nullptr;
      DialogCapture cap1;
      DialogCapture cap2;
      DialogCapture cap3;
      DialogJob* job3 = nullptr;
      u32 old_job2_serial = 0;
    } ctx;
    ctx.lib = lib;

    DialogJob* job1 = heap_new<DialogJob>();
    arena_init(job1->arena, 1 << 16);
    job1->desc.kind = FileDialogKind::Open;
    job1->done = [&ctx](const FileDialogResult& r) {
      ctx.cap1.record(r);
      EXPECT(reveal_path("/home/me/bump_serial.md"));
      ctx.job3 = make_test_dialog_job(&ctx.cap3);
      ctx.job3->stage = 1;
      REQUIRE(portal_start(ctx.job3));
      REQUIRE_EQ(ctx.job3->serial, ctx.old_job2_serial);
      bus::incoming.push(make_portal_handle_return(ctx.lib, bus::sent[bus::sent.len - 1], ":1.55",
                                                   "/org/freedesktop/portal/desktop/request/conn2_job3"));
      dbus_dispatch();
    };
    g.dialogs.push(job1);
    job1->stage = 1;
    REQUIRE(portal_start(job1));

    DialogJob* job2 = make_test_dialog_job(&ctx.cap2);
    job2->stage = 1;
    REQUIRE(portal_start(job2));
    ctx.old_job2_serial = job2->serial;
    REQUIRE_EQ(ctx.old_job2_serial, 2u);

    live_conn = nullptr;
    dbus_lost();

    EXPECT_EQ(ctx.cap1.calls, 1u);
    EXPECT(ctx.cap1.error.len() > 0);
    EXPECT_EQ(ctx.cap2.calls, 1u);
    EXPECT(ctx.cap2.error.len() > 0);
    EXPECT_EQ(ctx.cap3.calls, 0u);
    REQUIRE(ctx.job3 != nullptr);
    EXPECT_EQ(g.dialogs.len, 1u);
    EXPECT_EQ(ctx.job3->serial, 0u);
    EXPECT_EQ(ctx.job3->portal_sender.str(), Str(":1.55"));
    EXPECT_EQ(ctx.job3->request_path.str(), Str("/org/freedesktop/portal/desktop/request/conn2_job3"));

    bus::incoming.push(make_portal_response(lib, "/org/freedesktop/portal/desktop/request/conn2_job3", ":1.55", 0,
                                            "file:///home/me/reconnected.md", "Markdown"));
    dbus_dispatch();
    EXPECT_EQ(ctx.cap3.calls, 1u);
    REQUIRE_EQ(ctx.cap3.paths.len, 1u);
    EXPECT_EQ(ctx.cap3.paths[0].str(), Str("/home/me/reconnected.md"));
    EXPECT_EQ(ctx.cap3.filter, 0);
    EXPECT_EQ(g.dialogs.len, 0u);
  }

  // Part B: open_with() invoked for a pending reveal during dbus_lost() reconnects g.dbus and
  // starts a fresh portal job4; dbus_lost() must NOT sweep job4 into the dead connection's list.
  {
    DialogCapture cap4;
    open_cap_ptr = &cap4;
    open_started_job = nullptr;
    g.test_open = [](Str target) -> bool {
      bus::opened.push(String(target));
      if (open_cap_ptr && !open_started_job) {
        open_started_job = make_test_dialog_job(open_cap_ptr);
        open_started_job->stage = 1;
        EXPECT(portal_start(open_started_job));
      }
      return true;
    };
    g.reveals.clear();
    EXPECT(reveal_path("/home/me/open_reentrant.md"));
    live_conn = nullptr;
    dbus_lost();
    g.test_open = bus::open;

    REQUIRE(open_started_job != nullptr);
    EXPECT_EQ(cap4.calls, 0u);
    EXPECT_EQ(g.dialogs.len, 1u);
    EXPECT(open_started_job->portal_waiting);
    dialog_finish(open_started_job, {}, -1, {});
    open_started_job = nullptr;
    open_cap_ptr = nullptr;
  }

  if (g.dbus) dbus_lost();
  while (g.dialogs.len) dialog_finish(g.dialogs[0], {}, -1, {});
  g.reveals.clear();
  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  for (DBusMessage* m : bus::incoming) lib->unref(m);
  bus::incoming.clear();
  g.dbus_lib = saved_lib;
  g.dbus_lib_tried = saved_lib_tried;
  g.test_open = nullptr;
  dlclose(so);
}

// Reconnecting g.dbus inside a callback dispatched by dbus_dispatch() can reuse the freed
// DBusApi* address (ABA under tcache). dbus_dispatch() must not continue popping or tear down
// the newly connected healthy bus on stale hangup or !read_ok state from the old connection.
ISOLATED_TEST(platform_x11_dbus_dispatch_pointer_reuse_aba) {
  setenv("PATH", "", 1);
  setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/iw-test-bus", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);

  static u32 connects = 0, closes = 0, unrefs = 0, conn_serial = 0, watch_pops = 0, read_write_rc = 1;
  static DBusConnection* live_conn = nullptr;
  static DBusConnection* watch_conn = nullptr;
  connects = closes = unrefs = conn_serial = watch_pops = 0;
  read_write_rc = 1;
  live_conn = nullptr;
  watch_conn = nullptr;

  DBusApi mock_lib = bus::api;
  mock_lib.bus_get_private = [](int, DBusError*) -> DBusConnection* {
    connects++;
    conn_serial = 0;
    live_conn = (DBusConnection*)(uintptr_t)(0x5000u + connects);
    return live_conn;
  };
  mock_lib.set_exit_on_disconnect = [](DBusConnection*, u32) {};
  mock_lib.get_unix_fd = [](DBusConnection*, int* fd) -> u32 {
    *fd = 1000 + (int)connects;
    return 1;
  };
  mock_lib.get_is_connected = [](DBusConnection* c) -> u32 { return c && c == live_conn ? 1u : 0u; };
  mock_lib.connection_close = [](DBusConnection* c) {
    closes++;
    if (c == live_conn) live_conn = nullptr;
  };
  mock_lib.connection_unref = [](DBusConnection*) { unrefs++; };
  mock_lib.bus_add_match = [](DBusConnection*, const char*, DBusError*) {};
  mock_lib.bus_remove_match = [](DBusConnection*, const char*, DBusError*) {};
  mock_lib.send = [](DBusConnection*, DBusMessage* m, u32* s) -> u32 {
    bus::set_serial(m, ++conn_serial);
    bus::sent.push(bus::ref(m));
    if (s) *s = conn_serial;
    return 1;
  };
  mock_lib.read_write = [](DBusConnection*, int) -> u32 { return read_write_rc; };
  mock_lib.pop_message = [](DBusConnection* c) -> DBusMessage* {
    if (c && c == watch_conn) watch_pops++;
    return bus::pop(c);
  };

  DBusApi* saved_lib = g.dbus_lib;
  bool saved_lib_tried = g.dbus_lib_tried;
  g.dbus_lib = &mock_lib;
  g.dbus_lib_tried = true;
  g.dbus = nullptr;
  g.dbus_tried = false;
  g.test_open = bus::open;

  // Part A: natural allocator reconnect inside job->done during dbus_dispatch(true, false).
  // Under non-ASan glibc tcache, heap_new<DBusApi> immediately reuses d1's freed address.
  {
    u64 gen_before = g.dbus_gen;
    DBusApi* d1 = dbus();
    REQUIRE(d1 != nullptr);
    u64 gen1 = g.dbus_gen;
    EXPECT_EQ(gen1, gen_before + 1u);
    DBusConnection* conn1 = d1->conn;
    REQUIRE_EQ(connects, 1u);

    struct NaturalCtx {
      DialogCapture cap;
      DBusApi* d2 = nullptr;
      DBusConnection* conn2 = nullptr;
    } ctx;

    DialogJob* job = heap_new<DialogJob>();
    arena_init(job->arena, 1 << 16);
    job->desc.kind = FileDialogKind::Open;
    job->done = [&ctx](const FileDialogResult& r) {
      ctx.cap.record(r);
      EXPECT(reveal_path("/home/me/aba_natural/file.md"));
      ctx.d2 = g.dbus;
      ctx.conn2 = g.dbus ? g.dbus->conn : nullptr;
      watch_conn = ctx.conn2;
    };
    g.dialogs.push(job);
    job->stage = 1;
    REQUIRE(portal_start(job));
    bus::incoming.push(
        make_portal_handle_return(lib, bus::sent[bus::sent.len - 1], ":1.55", "/org/freedesktop/portal/desktop/request/aba_a"));
    dbus_dispatch();
    REQUIRE_EQ(job->portal_sender.str(), Str(":1.55"));

    bus::opened.clear();
    watch_pops = 0;
    bus::incoming.push(make_portal_response(lib, "/org/freedesktop/portal/desktop/request/aba_a", ":1.55", 0,
                                            "file:///home/me/picked_a.md", "Markdown"));
    live_conn = nullptr;
    dbus_dispatch(true, false);

    EXPECT_EQ(ctx.cap.calls, 1u);
    REQUIRE_EQ(ctx.cap.paths.len, 1u);
    EXPECT_EQ(ctx.cap.paths[0].str(), Str("/home/me/picked_a.md"));
    EXPECT_EQ(connects, 2u);
    REQUIRE(ctx.d2 != nullptr);
    EXPECT(ctx.conn2 != nullptr && ctx.conn2 != conn1);
#if !defined(__SANITIZE_ADDRESS__) && !__has_feature(address_sanitizer)
    EXPECT(ctx.d2 == d1);
#endif
    EXPECT(g.dbus == ctx.d2);
    EXPECT(g.dbus != nullptr && g.dbus->conn == ctx.conn2);
    EXPECT_EQ(g.dbus_gen, gen1 + 2u);
    EXPECT(live_conn == ctx.conn2);
    EXPECT_EQ(closes, 1u);
    EXPECT_EQ(unrefs, 1u);
    EXPECT_EQ(watch_pops, 0u);
    EXPECT_EQ(g.reveals.len, 1u);
    if (g.reveals.len) EXPECT_EQ(g.reveals[0].folder.str(), Str("/home/me/aba_natural"));
    EXPECT_EQ(bus::opened.len, 0u);

    watch_conn = nullptr;
    watch_pops = 0;
    if (g.dbus) dbus_lost();
    EXPECT_EQ(g.dbus_gen, gen1 + 3u);
    g.reveals.clear();
    bus::opened.clear();
  }

  // Part B: deterministic exact-address pointer reuse ABA (independent of ASan quarantine) during
  // dbus_dispatch(true, false) via portal Response -> job->done -> reveal_path().
  {
    DBusApi* slot = heap_new<DBusApi>(mock_lib);
    DBusConnection* conn1 = mock_lib.bus_get_private(0, nullptr);
    slot->conn = conn1;
    slot->fd = 1000 + (int)connects;
    g.dbus = slot;
    g.dbus_tried = true;
    u32 closes0 = closes;
    u32 unrefs0 = unrefs;

    struct ForcedCtx {
      DialogCapture cap;
      DBusApi* slot = nullptr;
      DBusConnection* conn2 = nullptr;
    } ctx;
    ctx.slot = slot;

    DialogJob* job = heap_new<DialogJob>();
    arena_init(job->arena, 1 << 16);
    job->desc.kind = FileDialogKind::Open;
    job->done = [&ctx](const FileDialogResult& r) {
      ctx.cap.record(r);
      // Hand dbus_lost() a disposable copy so slot stays live at exact address d under ASan.
      g.dbus = heap_new<DBusApi>(*ctx.slot);
      EXPECT(reveal_path("/home/me/aba_forced/file.md"));
      REQUIRE(g.dbus != nullptr);
      DBusApi* fresh = g.dbus;
      *ctx.slot = *fresh;
      heap_delete(fresh);
      g.dbus = ctx.slot;
      ctx.conn2 = g.dbus->conn;
      watch_conn = ctx.conn2;
    };
    g.dialogs.push(job);
    job->stage = 1;
    REQUIRE(portal_start(job));
    bus::incoming.push(
        make_portal_handle_return(lib, bus::sent[bus::sent.len - 1], ":1.55", "/org/freedesktop/portal/desktop/request/aba_b"));
    dbus_dispatch();
    REQUIRE_EQ(job->portal_sender.str(), Str(":1.55"));

    bus::opened.clear();
    watch_pops = 0;
    bus::incoming.push(make_portal_response(lib, "/org/freedesktop/portal/desktop/request/aba_b", ":1.55", 0,
                                            "file:///home/me/picked_b.md", "Markdown"));
    live_conn = nullptr;
    dbus_dispatch(true, false);

    EXPECT_EQ(ctx.cap.calls, 1u);
    REQUIRE(ctx.conn2 != nullptr && ctx.conn2 != conn1);
    EXPECT(g.dbus == slot);
    EXPECT(g.dbus != nullptr && g.dbus->conn == ctx.conn2);
    EXPECT(live_conn == ctx.conn2);
    EXPECT_EQ(closes, closes0 + 1u);
    EXPECT_EQ(unrefs, unrefs0 + 1u);
    EXPECT_EQ(watch_pops, 0u);
    EXPECT_EQ(g.reveals.len, 1u);
    if (g.reveals.len) EXPECT_EQ(g.reveals[0].folder.str(), Str("/home/me/aba_forced"));
    EXPECT_EQ(bus::opened.len, 0u);

    watch_conn = nullptr;
    watch_pops = 0;
    if (g.dbus) dbus_lost();
    g.reveals.clear();
    bus::opened.clear();
  }

  // Part C: deterministic exact-address reuse during dbus_dispatch(false, false) when read_write
  // returns 0 (!read_ok) and a queued ShowItems error reply runs open_with(), reconnecting and
  // starting a new portal dialog on conn2. conn2 and job2 must survive dbus_dispatch().
  {
    struct OpenAbaCtx {
      DBusApi* slot = nullptr;
      DBusConnection* conn2 = nullptr;
      DialogCapture cap2;
      DialogJob* job2 = nullptr;
    };
    static OpenAbaCtx* open_ctx = nullptr;

    DBusApi* slot = heap_new<DBusApi>(mock_lib);
    DBusConnection* conn1 = mock_lib.bus_get_private(0, nullptr);
    slot->conn = conn1;
    slot->fd = 1000 + (int)connects;
    g.dbus = slot;
    g.dbus_tried = true;
    u32 closes0 = closes;
    u32 unrefs0 = unrefs;

    bus::opened.clear();
    g.reveals.clear();
    EXPECT(reveal_path("/home/me/aba_reveal/target.md"));
    REQUIRE_EQ(g.reveals.len, 1u);
    bus::incoming.push(bus::new_error(bus::sent[bus::sent.len - 1], "org.freedesktop.DBus.Error.ServiceUnknown", "no fm"));

    OpenAbaCtx ctx;
    ctx.slot = slot;
    open_ctx = &ctx;
    g.test_open = [](Str target) -> bool {
      bus::opened.push(String(target));
      if (open_ctx && !open_ctx->job2) {
        g.dbus = heap_new<DBusApi>(*open_ctx->slot);
        open_ctx->job2 = make_test_dialog_job(&open_ctx->cap2);
        open_ctx->job2->stage = 1;
        EXPECT(portal_start(open_ctx->job2));
        EXPECT(g.dbus != nullptr);
        if (g.dbus) {
          DBusApi* fresh = g.dbus;
          *open_ctx->slot = *fresh;
          heap_delete(fresh);
          g.dbus = open_ctx->slot;
          open_ctx->conn2 = g.dbus->conn;
          watch_conn = open_ctx->conn2;
        }
      }
      return true;
    };

    watch_pops = 0;
    live_conn = nullptr;
    read_write_rc = 0;
    dbus_dispatch(false, false);
    read_write_rc = 1;
    g.test_open = bus::open;
    open_ctx = nullptr;

    REQUIRE(ctx.conn2 != nullptr && ctx.conn2 != conn1);
    EXPECT(g.dbus == slot);
    EXPECT(g.dbus != nullptr && g.dbus->conn == ctx.conn2);
    EXPECT(live_conn == ctx.conn2);
    EXPECT_EQ(closes, closes0 + 1u);
    EXPECT_EQ(unrefs, unrefs0 + 1u);
    EXPECT_EQ(watch_pops, 0u);
    REQUIRE(ctx.job2 != nullptr);
    EXPECT_EQ(ctx.cap2.calls, 0u);
    EXPECT_EQ(g.dialogs.len, 1u);
    if (g.dialogs.len) EXPECT(ctx.job2->portal_waiting);
    EXPECT_EQ(bus::opened.len, 1u);

    watch_conn = nullptr;
    watch_pops = 0;
    while (g.dialogs.len) dialog_finish(g.dialogs[0], {}, -1, {});
    if (g.dbus) dbus_lost();
    g.reveals.clear();
    bus::opened.clear();
  }

  while (g.dialogs.len) dialog_finish(g.dialogs[0], {}, -1, {});
  g.reveals.clear();
  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  for (DBusMessage* m : bus::incoming) lib->unref(m);
  bus::incoming.clear();
  g.dbus_lib = saved_lib;
  g.dbus_lib_tried = saved_lib_tried;
  g.test_open = nullptr;
  dlclose(so);
}

// Match rules are recorded only after bus_add_match succeeds and removed immediately on send
// failure or kDBusErrorReply.
ISOLATED_TEST(platform_x11_portal_match_rule_cleanup) {
  setenv("PATH", "", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);
  g.dbus = &bus::api;
  g.dbus_tried = true;

  // Case A: bus_add_match fails -> job->match stays empty and no remove_match is sent on finish.
  {
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    job->stage = 1;
    bus::add_match_error = "org.freedesktop.DBus.Error.Failed";
    EXPECT(!portal_start(job));
    EXPECT_EQ(job->match.len(), 0u);
    dialog_finish(job, {}, -1, "done");
    EXPECT_EQ(bus::matches_removed.len, 0u);
    bus::add_match_error = nullptr;
  }

  // Case B: d->send fails -> match rule is removed immediately and job->match is cleared.
  {
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    job->stage = 1;
    bus::send_fail = true;
    EXPECT(!portal_start(job));
    EXPECT_EQ(bus::matches_added.len, 1u);
    EXPECT_EQ(bus::matches_removed.len, 1u);
    EXPECT_EQ(job->match.len(), 0u);
    EXPECT_EQ(job->serial, 0u);
    dialog_finish(job, {}, -1, "done");
    EXPECT_EQ(bus::matches_removed.len, 1u);
    bus::send_fail = false;
  }

  // Case B2: portal_message OOM inside portal_start -> match rule is removed immediately.
  {
    bus::matches_added.clear();
    bus::matches_removed.clear();
    DBusApi* saved = g.dbus;
    DBusApi oom = bus::api;
    oom.new_method_call = [](const char*, const char*, const char*, const char*) -> DBusMessage* { return nullptr; };
    g.dbus = &oom;
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    job->stage = 1;
    EXPECT(!portal_start(job));
    EXPECT_EQ(bus::matches_added.len, 1u);
    EXPECT_EQ(bus::matches_removed.len, 1u);
    EXPECT_EQ(job->match.len(), 0u);
    dialog_finish(job, {}, -1, "done");
    EXPECT_EQ(bus::matches_removed.len, 1u);
    g.dbus = saved;
  }

  // Case C: kDBusErrorReply removes match rule immediately before fallback.
  {
    bus::matches_added.clear();
    bus::matches_removed.clear();
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    job->stage = 1;
    REQUIRE(portal_start(job));
    REQUIRE_EQ(bus::sent.len, 1u);
    bus::incoming.push(bus::new_error(bus::sent[0], "org.freedesktop.DBus.Error.ServiceUnknown", "no portal"));
    dbus_dispatch();
    EXPECT_EQ(bus::matches_removed.len, 1u);
    EXPECT_EQ(cap.calls, 1u);
    EXPECT(cap.error.len() > 0);
  }

  for (DBusMessage* m : bus::sent) lib->unref(m);
  bus::sent.clear();
  g.dbus = nullptr;
  g.dbus_tried = false;
  dlclose(so);
}

// Null/empty/invalid bus unique names are rejected, and any OOM failure while building
// portal_message returns null and unrefs the message cleanly.
ISOLATED_TEST(platform_x11_portal_message_oom_and_unique_name) {
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);
  g.dbus = &bus::api;
  g.dbus_tried = true;

  // Case A: null, empty, bare ':', and match-injection unique names fail before bus_add_match.
  const char* bad_names[] = {nullptr, "", ":", ":1.2'bad"};
  for (const char* name : bad_names) {
    bus::unique_name = name;
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap);
    job->stage = 1;
    EXPECT(!portal_start(job));
    EXPECT_EQ(bus::matches_added.len, 0u);
    dialog_finish(job, {}, -1, {});
  }
  bus::unique_name = ":1.77";

  // Case B: fail each container/append call k = 1..N in portal_message -> returns null and unrefs.
  static DBusApi* real_lib = nullptr;
  static u32 op_count = 0, fail_at = 0, unref_count = 0;
  real_lib = lib;
  DBusApi oom = *lib;
  oom.iter_open_container = [](DBusMessageIter* it, int t, const char* sig, DBusMessageIter* sub) -> u32 {
    if (++op_count == fail_at) return 0;
    return real_lib->iter_open_container(it, t, sig, sub);
  };
  oom.iter_append_basic = [](DBusMessageIter* it, int t, const void* val) -> u32 {
    if (++op_count == fail_at) return 0;
    return real_lib->iter_append_basic(it, t, val);
  };
  oom.iter_close_container = [](DBusMessageIter* it, DBusMessageIter* sub) -> u32 {
    if (++op_count == fail_at) {
      real_lib->iter_close_container(it, sub);
      return 0;
    }
    return real_lib->iter_close_container(it, sub);
  };
  oom.unref = [](DBusMessage* m) {
    unref_count++;
    real_lib->unref(m);
  };

  auto make_save_job = [](DialogJob& job, FileFilter* filters) {
    arena_init(job.arena, 1 << 16);
    filters[0] = {"Markdown", "*.md;*.txt"};
    filters[1] = {"All", "*"};
    job.desc = {
        .kind = FileDialogKind::Save, .title = "Save file", .folder = "/home/me", .name = "notes.md", .filters = {filters, 2}};
  };

  // First measure total ops N on a successful build.
  u32 total_ops = 0;
  {
    DialogJob job;
    FileFilter filters[2];
    make_save_job(job, filters);
    op_count = 0;
    fail_at = 0;
    unref_count = 0;
    DBusMessage* m = portal_message(&oom, &job, "tok_ok");
    REQUIRE(m != nullptr);
    total_ops = op_count;
    oom.unref(m);
    arena_destroy(job.arena);
  }
  REQUIRE(total_ops > 20u);

  for (u32 k = 1; k <= total_ops; k++) {
    DialogJob job;
    FileFilter filters[2];
    make_save_job(job, filters);
    op_count = 0;
    fail_at = k;
    unref_count = 0;
    DBusMessage* m = portal_message(&oom, &job, "tok_oom");
    EXPECTF(m == nullptr, "portal_message should fail at op %u/%u", k, total_ops);
    if (m) real_lib->unref(m);
    EXPECTF(unref_count == 1u, "portal_message should unref on fail at op %u/%u (got %u)", k, total_ops, unref_count);
    arena_destroy(job.arena);
  }

  g.dbus = nullptr;
  g.dbus_tried = false;
  dlclose(so);
}

// Helper pipes are non-blocking (EAGAIN ignored), waitpid failure never reports false exit 0,
// dialog_fds reserves a slot for g.dbus->fd, and dialogs_poll stops on callback mutations.
ISOLATED_TEST(platform_x11_helper_pipe_and_poll_safety) {
  setenv("PATH", "", 1);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);

  // Case A: helper_start sets O_NONBLOCK on job->fd, and EAGAIN on empty pipe does not end the job.
  {
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap, false);
    job->stage = 3;
    const char* argv[] = {"/bin/sh", "-c", "printf '/home/me/ok.md\\n'", nullptr};
    REQUIRE(helper_start(job, argv));
    int fl = fcntl(job->fd, F_GETFL, 0);
    EXPECT(fl >= 0 && (fl & O_NONBLOCK) != 0);
    // Reap/drain cleanly so we leave no child behind.
    for (int spins = 0; spins < 200 && cap.calls == 0; spins++) {
      pollfd p = {job->fd, POLLIN, 0};
      if (poll(&p, 1, 20) > 0) dialogs_poll(&p, 1);
    }
    EXPECT_EQ(cap.calls, 1u);
    REQUIRE_EQ(cap.paths.len, 1u);
    EXPECT_EQ(cap.paths[0].str(), Str("/home/me/ok.md"));

    // Explicit EAGAIN test on an empty non-blocking pipe: dialogs_poll must leave the job alive.
    int ep[2];
    REQUIRE_EQ(pipe2(ep, O_CLOEXEC | O_NONBLOCK), 0);
    DialogCapture ecap;
    DialogJob* ejob = make_test_dialog_job(&ecap, false);
    ejob->stage = 3;
    ejob->fd = ep[0];
    ejob->pid = -1;
    pollfd pf = {ep[0], POLLIN, POLLIN};
    dialogs_poll(&pf, 1);
    EXPECT_EQ(ecap.calls, 0u);
    EXPECT_EQ(g.dialogs.len, 1u);
    close(ep[1]);
    if (g.dialogs.len) {
      close(ejob->fd);
      ejob->fd = -1;
      dialog_finish(ejob, {}, -1, {});
    }
  }

  // Case B: helper_done when waitpid fails (ECHILD) must NOT report false exit 0 (empty success).
  {
    int p[2];
    REQUIRE_EQ(pipe2(p, O_CLOEXEC), 0);
    close(p[1]);
    pid_t dead = fork();
    REQUIRE(dead >= 0);
    if (dead == 0) _exit(0);
    int st = 0;
    while (waitpid(dead, &st, 0) < 0 && errno == EINTR) {
    }
    DialogCapture cap;
    DialogJob* job = make_test_dialog_job(&cap, false);
    job->stage = 3;  // no further helpers: error must be reported if code != 0 and code != 1
    job->fd = p[0];
    job->pid = dead;  // already reaped -> waitpid returns -1 (ECHILD)
    helper_done(job);
    EXPECT_EQ(cap.calls, 1u);
    EXPECT(cap.error.len() > 0);
  }

  // Case C: dialog_fds reserves a slot for g.dbus->fd even when helper jobs fill cap.
  {
    g.dbus = &bus::api;
    g.dbus_tried = true;
    EXPECT(reveal_path("/home/me/r.md"));
    int pipes[8][2];
    DialogCapture caps[8];
    for (int i = 0; i < 8; i++) {
      REQUIRE_EQ(pipe2(pipes[i], O_CLOEXEC | O_NONBLOCK), 0);
      DialogJob* j = make_test_dialog_job(&caps[i], false);
      j->fd = pipes[i][0];
    }
    pollfd fds[8];
    u32 n = dialog_fds(fds, 8);
    EXPECT_EQ(n, 8u);
    bool has_bus = false;
    for (u32 i = 0; i < n; i++)
      if (fds[i].fd == bus::api.fd) has_bus = true;
    EXPECT(has_bus);
    while (g.dialogs.len) {
      DialogJob* j = g.dialogs[0];
      j->fd = -1;
      dialog_finish(j, {}, -1, {});
    }
    for (int i = 0; i < 8; i++) {
      close(pipes[i][0]);
      close(pipes[i][1]);
    }
    g.reveals.clear();
    for (DBusMessage* m : bus::sent) lib->unref(m);
    bus::sent.clear();
    g.dbus = nullptr;
    g.dbus_tried = false;
  }

  // Case D: dialogs_poll stops after a helper_done callback mutates g.dialogs and reuses an fd.
  {
    int p1[2], p2[2];
    REQUIRE_EQ(pipe2(p1, O_CLOEXEC | O_NONBLOCK), 0);
    REQUIRE_EQ(pipe2(p2, O_CLOEXEC | O_NONBLOCK), 0);
    close(p1[1]);  // p1 hits EOF immediately
    pid_t c1 = fork();
    REQUIRE(c1 >= 0);
    if (c1 == 0) _exit(0);

    DialogCapture cap1, cap2, cap3;
    DialogJob* j2 = make_test_dialog_job(&cap2, false);
    j2->stage = 3;
    j2->fd = p2[0];
    j2->pid = -1;

    struct RebindCtx {
      DialogCapture* cap1;
      DialogCapture* cap3;
      DialogJob** j2_ptr;
      DialogJob* j3 = nullptr;
    } ctx = {&cap1, &cap3, &j2};

    DialogJob* j1 = heap_new<DialogJob>();
    arena_init(j1->arena, 1 << 16);
    j1->stage = 3;
    j1->fd = p1[0];
    j1->pid = c1;
    j1->done = [&ctx](const FileDialogResult& r) {
      ctx.cap1->record(r);
      // Destroy j2 (closing p2[0]) and open a new pipe reusing that fd for j3!
      int old_fd = (*ctx.j2_ptr)->fd;
      close(old_fd);
      (*ctx.j2_ptr)->fd = -1;
      dialog_finish(*ctx.j2_ptr, {}, -1, {});
      *ctx.j2_ptr = nullptr;
      int p3[2];
      if (pipe2(p3, O_CLOEXEC | O_NONBLOCK) == 0) {
        close(p3[1]);  // if stale fds[1] still dispatches to this fd, j3 would prematurely hit EOF!
        if (p3[0] != old_fd && dup2(p3[0], old_fd) == old_fd) {
          fcntl(old_fd, F_SETFD, FD_CLOEXEC);
          close(p3[0]);
          p3[0] = old_fd;
        }
        ctx.j3 = make_test_dialog_job(ctx.cap3, false);
        ctx.j3->stage = 3;
        ctx.j3->fd = p3[0];
        ctx.j3->pid = -1;
      }
    };
    g.dialogs.push(j1);

    pollfd fds[2] = {{p1[0], POLLIN, POLLIN}, {p2[0], POLLIN, POLLIN}};
    dialogs_poll(fds, 2);
    EXPECT_EQ(cap1.calls, 1u);
    EXPECT_EQ(cap3.calls, 0u);  // stale fds[1] must NOT have dispatched onto j3!
    close(p2[1]);
    if (ctx.j3) {
      bool still_there = false;
      for (DialogJob* cur : g.dialogs)
        if (cur == ctx.j3) still_there = true;
      if (still_there) {
        if (ctx.j3->fd >= 0) close(ctx.j3->fd);
        ctx.j3->fd = -1;
        dialog_finish(ctx.j3, {}, -1, {});
      }
    }
  }

  dlclose(so);
}

// spawn_detached reports exec failure accurately even when signals interrupt waitpid/read.
ISOLATED_TEST(platform_x11_spawn_detached_errors_and_eintr) {
  static volatile sig_atomic_t alarm_hits = 0;
  alarm_hits = 0;
  struct sigaction sa = {}, old_sa = {};
  sa.sa_handler = [](int) { alarm_hits = alarm_hits + 1; };
  sa.sa_flags = 0;  // deliberately without SA_RESTART so waitpid/read see EINTR
  REQUIRE_EQ(sigaction(SIGALRM, &sa, &old_sa), 0);

  itimerval tv = {};
  tv.it_interval = {0, 200};  // 200 us
  tv.it_value = {0, 200};
  REQUIRE_EQ(setitimer(ITIMER_REAL, &tv, nullptr), 0);

  const char* good[] = {"/bin/true", nullptr};
  const char* bad[] = {"/nonexistent/iw_no_such_binary_98765", nullptr};

  // Grandchild fork failure reports errno over the pipe instead of returning false success.
  g.test_spawn_fail_grand = true;
  EXPECT(!spawn_detached(good));
  g.test_spawn_fail_grand = false;

  for (int i = 0; i < 20; i++) {
    EXPECT(spawn_detached(good));
    EXPECT(!spawn_detached(bad));
  }

  itimerval off = {};
  setitimer(ITIMER_REAL, &off, nullptr);
  sigaction(SIGALRM, &old_sa, nullptr);
  EXPECT(alarm_hits > 0);
}

// ---------------------------------------------------------------------------------------------
// System theme and window chrome

u32 count(const Recorder& r, EventKind k) {
  u32 n = 0;
  for (const Recorder::Rec& e : r.events) n += e.kind == k;
  return n;
}

// A SettingChanged signal of the portal with one basic value.
DBusMessage* setting_changed(DBusApi* d, const char* ns, const char* key, int type, const char* sig, const void* value) {
  DBusMessage* m = bus::new_signal("/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "SettingChanged");
  bus::set_sender(m, ":1.42");
  DBusMessageIter args, v;
  d->iter_init_append(m, &args);
  d->iter_append_basic(&args, kDBusString, &ns);
  d->iter_append_basic(&args, kDBusString, &key);
  d->iter_open_container(&args, kDBusVariant, sig, &v);
  d->iter_append_basic(&v, type, value);
  d->iter_close_container(&args, &v);
  return m;
}

// The answer to Settings.ReadAll call: a{sa{sv}} with the appearance namespace (light, normal
// contrast, an accent color) and GNOME's interface settings (animations on, a theme name).
DBusMessage* read_all_answer(DBusApi* d, DBusMessage* call, u32 scheme = 2, Color color = rgb(0x3366ff)) {
  ArenaScope scope(scratch());
  DBusMessage* m = bus::new_return(call);
  bus::set_sender(m, ":1.42");
  DBusMessageIter args, spaces, e, keys, k, v, rgb_it;
  d->iter_init_append(m, &args);
  d->iter_open_container(&args, kDBusArray, "{sa{sv}}", &spaces);
  d->iter_open_container(&spaces, kDBusDictEntry, nullptr, &e);
  dbus_string(d, &e, scratch(), "org.freedesktop.appearance");
  d->iter_open_container(&e, kDBusArray, "{sv}", &keys);
  u32 normal = 0;
  dbus_dict_entry(d, &keys, scratch(), "color-scheme", kDBusUint32, "u", &scheme);
  dbus_dict_entry(d, &keys, scratch(), "contrast", kDBusUint32, "u", &normal);
  d->iter_open_container(&keys, kDBusDictEntry, nullptr, &k);
  dbus_string(d, &k, scratch(), "accent-color");
  d->iter_open_container(&k, kDBusVariant, "(ddd)", &v);
  d->iter_open_container(&v, kDBusStruct, nullptr, &rgb_it);
  f64 accent[3] = {color.r / 255.0, color.g / 255.0, color.b / 255.0};
  for (f64& x : accent) d->iter_append_basic(&rgb_it, kDBusDouble, &x);
  d->iter_close_container(&v, &rgb_it);
  d->iter_close_container(&k, &v);
  d->iter_close_container(&keys, &k);
  d->iter_close_container(&e, &keys);
  d->iter_close_container(&spaces, &e);
  d->iter_open_container(&spaces, kDBusDictEntry, nullptr, &e);
  dbus_string(d, &e, scratch(), "org.gnome.desktop.interface");
  d->iter_open_container(&e, kDBusArray, "{sv}", &keys);
  dbus_dict_string(d, &keys, scratch(), "gtk-theme", "Adwaita");
  u32 on = 1;
  dbus_dict_entry(d, &keys, scratch(), "enable-animations", kDBusBool, "b", &on);
  d->iter_close_container(&e, &keys);
  d->iter_close_container(&spaces, &e);
  d->iter_close_container(&args, &spaces);
  return m;
}

// The portal's answer to ReadAll and its SettingChanged signals, over a played bus: the theme is
// the portal's values over what the files said, and the windows hear of each change once.
ISOLATED_TEST(platform_x11_system_theme_portal) {
  // This child plays every bus message itself; init must not contact the actual desktop.
  unsetenv("DBUS_SESSION_BUS_ADDRESS");
  unsetenv("XDG_RUNTIME_DIR");
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  if (!ready()) return;
  REQUIRE(!g.theme_query && !g.theme_bus);
  Recorder app;
  Window* w = window_create({.title = "inkwell theme test", .width = 100, .height = 100}, &app);
  REQUIRE(w);
  w->shown = true;
  void* so = bus::play(lib);
  REQUIRE(so);
  DBusApi* saved_bus = g.theme_bus;
  u32 saved_serial = g.theme_serial;
  String saved_owner;
  swap(saved_owner.buf, g.portal_owner.buf);
  g.portal_owner.append(":1.42");
  i32 saved_process = g.process_dark, saved_settings = g.settings_dark;
  g.process_dark = g.settings_dark = -1;
  util::PortalAppearance saved_portal = g.portal;
  SystemTheme saved_files = g.theme_files, saved_theme = g.theme;
  bool saved_read = g.theme_read;
  g.theme_bus = heap_new<DBusApi>(bus::api);  // a dropped connection is freed
  g.theme_files = {.dark = true, .shell_dark = true, .accent = rgb(0x3DAEE9)};  // say the files
  g.portal = {};
  g.theme = g.theme_files;
  g.theme_read = true;

  // ReadAll's answer: light, the portal's accent.
  DBusMessage* call = lib->new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                            "org.freedesktop.portal.Settings", "ReadAll");
  bus::set_serial(call, 41);
  g.theme_serial = 41;
  bus::incoming.push(read_all_answer(lib, call));
  theme_ready(false);
  EXPECT_EQ(g.theme_serial, 0);
  EXPECT_EQ(count(app, EventKind::SystemTheme), 1);
  SystemTheme t = system_theme();
  EXPECT(!t.dark && !t.shell_dark && !t.high_contrast && !t.reduced_motion);
  EXPECT_EQ(t.accent, rgb(0x3366FF));
  // No preference: the files' dark again.
  u32 none = 0;
  bus::incoming.push(setting_changed(lib, "org.freedesktop.appearance", "color-scheme", kDBusUint32, "u", &none));
  theme_ready(false);
  EXPECT(system_theme().dark);
  EXPECT_EQ(count(app, EventKind::SystemTheme), 2);
  // The same again and a setting the theme does not read: nothing.
  const char* font = "Cantarell 11";
  bus::incoming.push(setting_changed(lib, "org.freedesktop.appearance", "color-scheme", kDBusUint32, "u", &none));
  bus::incoming.push(setting_changed(lib, "org.gnome.desktop.interface", "font-name", kDBusString, "s", &font));
  theme_ready(false);
  EXPECT_EQ(count(app, EventKind::SystemTheme), 2);
  // GNOME's animations off: reduced motion.
  u32 off = 0;
  bus::incoming.push(setting_changed(lib, "org.gnome.desktop.interface", "enable-animations", kDBusBool, "b", &off));
  theme_ready(false);
  EXPECT(system_theme().reduced_motion);
  EXPECT_EQ(count(app, EventKind::SystemTheme), 3);
  // An error answer (no portal): the call is over, nothing changes.
  bus::set_serial(call, 42);
  g.theme_serial = 42;
  DBusMessage* unavailable = bus::new_error(call, "org.freedesktop.DBus.Error.ServiceUnknown", "no portal");
  bus::set_sender(unavailable, "org.freedesktop.DBus");
  bus::incoming.push(unavailable);
  theme_ready(false);
  EXPECT_EQ(g.theme_serial, 0);
  EXPECT_EQ(count(app, EventKind::SystemTheme), 3);
  // The bus went away and libdbus noticed (it closed the socket, so the descriptor would poll as
  // ready forever): the connection is closed and dropped, nothing polls it anymore.
  u32 closed = bus::closed;
  bus::connected = 0;
  theme_ready(false);
  bus::connected = 1;
  EXPECT(!g.theme_bus && theme_fd() == -1);
  EXPECT_EQ(bus::closed, closed + 1);
  // A hung up descriptor, before libdbus noticed: dropped as well.
  g.theme_bus = heap_new<DBusApi>(bus::api);
  theme_ready(true);
  EXPECT(!g.theme_bus && theme_fd() == -1);
  EXPECT_EQ(bus::closed, closed + 2);
  EXPECT(system_theme() == g.theme_files);
  EXPECT_EQ(count(app, EventKind::SystemTheme), 4);

  lib->unref(call);
  window_destroy(w);
  sweep_dead_windows();
  g.theme_bus = saved_bus;
  g.theme_serial = saved_serial;
  swap(saved_owner.buf, g.portal_owner.buf);
  g.process_dark = saved_process;
  g.settings_dark = saved_settings;
  g.portal = saved_portal;
  g.theme_files = saved_files;
  g.theme = saved_theme;
  g.theme_read = saved_read;
  dlclose(so);
}

ISOLATED_TEST(platform_x11_system_theme_backpressure) {
  unsetenv("DBUS_SESSION_BUS_ADDRESS");
  unsetenv("XDG_RUNTIME_DIR");
  if (!ready()) return;
  REQUIRE(!g.theme_query && !g.theme_bus);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);
  int ends[2];
  REQUIRE(pipe2(ends, O_NONBLOCK | O_CLOEXEC) == 0);
  char block[4096] = {};
  while (write(ends[1], block, sizeof block) > 0) {}
  REQUIRE(errno == EAGAIN);
  static bool queued;
  static u32 flushes;
  bus::api.fd = ends[1];
  bus::api.send = [](DBusConnection* c, DBusMessage* m, u32* serial) -> u32 {
    queued = true;
    return bus::send(c, m, serial);
  };
  bus::api.has_messages_to_send = [](DBusConnection*) -> u32 { return queued; };
  bus::api.flush = [](DBusConnection*) { ++flushes; };  // record a blocking call instead of hanging the test
  bus::api.read_write = [](DBusConnection*, int timeout) -> u32 {
    EXPECT_EQ(timeout, 0);
    if (queued && write(bus::api.fd, "x", 1) == 1) queued = false;
    return 1;
  };
  g.theme_bus = &bus::api;
  DBusMessage* change = bus::new_signal("/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged");
  bus::set_sender(change, "org.freedesktop.DBus");
  DBusMessageIter args;
  lib->iter_init_append(change, &args);
  const char* names[] = {"org.freedesktop.portal.Desktop", ":1.41", ":1.42"};
  for (const char*& name : names) lib->iter_append_basic(&args, kDBusString, &name);
  bus::incoming.push(change);
  theme_ready(false);
  EXPECT(queued);
  EXPECT_EQ(flushes, 0u);
  EXPECT(theme_events() & POLLOUT);
  static bool ran;
  post([] { ran = true; });
  platform::pump();
  EXPECT(ran && queued);
  while (read(ends[0], block, sizeof block) > 0) {}
  platform::pump();
  EXPECT(!queued);
  EXPECT(!(theme_events() & POLLOUT));
  g.theme_bus = nullptr;
  close(ends[1]);
  close(ends[0]);
  for (DBusMessage* msg : bus::sent) lib->unref(msg);
  bus::sent.clear();
  dlclose(so);
}

static DBusMessage* accent_signal(DBusApi* d, const char* signature, f64 green) {
  DBusMessage* m = bus::new_signal("/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "SettingChanged");
  bus::set_sender(m, ":1.42");
  DBusMessageIter args, variant, tuple;
  d->iter_init_append(m, &args);
  const char* ns = "org.freedesktop.appearance";
  const char* key = "accent-color";
  d->iter_append_basic(&args, kDBusString, &ns);
  d->iter_append_basic(&args, kDBusString, &key);
  d->iter_open_container(&args, kDBusVariant, signature, &variant);
  d->iter_open_container(&variant, kDBusStruct, nullptr, &tuple);
  f64 channels[] = {0.2, green, 1, 0};
  const char* invalid = "invalid";
  for (int i = 0; signature[i + 1] != ')'; ++i) {
    if (signature[i + 1] == 's') d->iter_append_basic(&tuple, kDBusString, &invalid);
    else d->iter_append_basic(&tuple, kDBusDouble, &channels[i]);
  }
  d->iter_close_container(&variant, &tuple);
  d->iter_close_container(&args, &variant);
  return m;
}

enum class PortalBatch { Nested, Malformed, Reset };

static void check_portal_batch(PortalBatch batch) {
  unsetenv("DBUS_SESSION_BUS_ADDRESS");
  unsetenv("XDG_RUNTIME_DIR");
  if (!ready()) return;
  REQUIRE(!g.theme_query && !g.theme_bus);
  DBusApi* lib = dbus_lib();
  if (!lib) return test::skip("libdbus unavailable");
  void* so = bus::play(lib);
  REQUIRE(so);
  int ends[2];
  REQUIRE(pipe2(ends, O_NONBLOCK | O_CLOEXEC) == 0);
  REQUIRE(write(ends[1], "x", 1) == 1);  // the played connection stays readable even during the nested pump
  bus::api.fd = ends[0];
  g.theme_bus = &bus::api;
  g.portal_owner.append(":1.42");
  g.theme_files = {.dark = true, .shell_dark = true};
  if (batch != PortalBatch::Nested) g.theme_files.accent = rgb(0x3daee9);
  g.theme = g.theme_files;
  g.theme_read = true;
  struct Listener final : App {
    String seen;
    bool nest = false;
    void on_frame(Window*) override {}
    void on_event(Window*, const Event& e) override {
      if (e.kind != EventKind::SystemTheme) return;
      SystemTheme t = system_theme();
      seen.append(t.dark ? 'D' : 'L');
      if (t.accent.a) seen.appendf(":%02x%02x%02x ", t.accent.r, t.accent.g, t.accent.b);
      else seen.append(":none ");
      if (nest) {
        nest = false;
        u32 dark = 1;
        bus::incoming.push(setting_changed(&bus::api, "org.freedesktop.appearance", "color-scheme", kDBusUint32, "u", &dark));
        platform::pump();
        EXPECT(system_theme() == t);
      }
    }
  } second, first;
  Window* w2 = window_create({.width = 64, .height = 48}, &second);
  Window* w1 = window_create({.width = 64, .height = 48}, &first);
  REQUIRE(w1 && w2);
  window_show(w2);
  window_show(w1);
  first.nest = batch == PortalBatch::Nested;
  if (batch != PortalBatch::Nested) {
    bus::incoming.push(accent_signal(lib, "(ddd)", 0.4));
    platform::pump();
    EXPECT_EQ(first.seen.str(), Str("D:3366ff "));
    EXPECT_EQ(second.seen.str(), Str("D:3366ff "));
  }
  DBusMessage* call = lib->new_method_call("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                           "org.freedesktop.portal.Settings", "ReadAll");
  bus::set_serial(call, 41);
  g.theme_serial = 41;
  if (batch == PortalBatch::Malformed) {
    const char* malformed[] = {"(dds)", "(dd)", "(dddd)"};
    for (const char* sig : malformed) bus::incoming.push(accent_signal(lib, sig, 1.5));
    platform::pump();
    EXPECT_EQ(system_theme().accent, rgb(0x3366ff));
    EXPECT_EQ(first.seen.str(), Str("D:3366ff "));
    EXPECT_EQ(second.seen.str(), Str("D:3366ff "));
  } else if (batch == PortalBatch::Reset) {
    bus::incoming.push(accent_signal(lib, "(ddd)", 1.5));
    platform::pump();
    EXPECT_EQ(first.seen.str(), Str("D:3366ff D:3daee9 "));
    EXPECT_EQ(second.seen.str(), Str("D:3366ff D:3daee9 "));
  } else {
    u32 light = 2;
    bus::incoming.push(setting_changed(lib, "org.freedesktop.appearance", "color-scheme", kDBusUint32, "u", &light));
  }
  bus::incoming.push(read_all_answer(lib, call, 1, rgb(0xe6b450)));
  platform::pump();
  EXPECT_EQ(g.theme_serial, 0);
  if (batch == PortalBatch::Reset) EXPECT_EQ(system_theme().accent, rgb(0x3daee9));
  Str expected = batch == PortalBatch::Reset ? Str("D:3366ff D:3daee9 ") :
                 batch == PortalBatch::Malformed ? Str("D:3366ff D:e6b450 ") : Str("L:none L:e6b450 D:e6b450 ");
  EXPECT_EQ(first.seen.str(), expected);
  EXPECT_EQ(second.seen.str(), expected);
  lib->unref(call);
  window_destroy(w1);
  window_destroy(w2);
  sweep_dead_windows();
  g.theme_bus = nullptr;
  close(ends[0]);
  close(ends[1]);
  dlclose(so);
}

ISOLATED_TEST(platform_x11_system_theme_batched_notifications) { check_portal_batch(PortalBatch::Nested); }
ISOLATED_TEST(platform_x11_system_theme_malformed_accent) { check_portal_batch(PortalBatch::Malformed); }
ISOLATED_TEST(platform_x11_system_theme_accent_reset) { check_portal_batch(PortalBatch::Reset); }

// A child with a private stand-in for both the screen root and its settings selection.
// No MANAGER message or selection write goes to the desktop, even on a developer's display.
ISOLATED_TEST(platform_x11_system_theme_xsettings) {
  unsetenv("DBUS_SESSION_BUS_ADDRESS");
  unsetenv("XDG_RUNTIME_DIR");
  if (!ready()) return;
  Peer root, first, second;
  REQUIRE(root.open() && first.open() && second.open());
  Recorder app;
  Window* w = window_create({.title = "inkwell settings test", .width = 100, .height = 100}, &app);
  REQUIRE(w);
  w->shown = true;
  g.root = root.win;
  char selection[64];
  snprintf(selection, sizeof selection, "IW_TEST_SETTINGS_%lx", root.win);
  Atom sel = root.atom(selection), prop = root.atom("_XSETTINGS_SETTINGS");
  auto announce = [&](Peer& owner) {
    XSetSelectionOwner(owner.dpy, sel, owner.win, CurrentTime);
    XEvent msg = {};
    msg.xclient.type = kXClientMessage;
    msg.xclient.window = root.win;
    msg.xclient.message_type = owner.atom("MANAGER");
    msg.xclient.format = 32;
    msg.xclient.data.l[1] = (long)sel;
    msg.xclient.data.l[2] = (long)owner.win;
    XSendEvent(owner.dpy, root.win, False, StructureNotifyMask, &msg);
    XSync(owner.dpy, False);
  };
  u8 serial = 0;
  auto write = [&](Peer& owner, Str theme) {
    u8 bytes[64] = {};
    bytes[4] = bytes[32] = ++serial;
    bytes[8] = 1;
    bytes[12] = 1;
    bytes[14] = 13;
    memcpy(bytes + 16, "Net/ThemeName", 13);
    bytes[36] = (u8)theme.len();
    memcpy(bytes + 40, theme.ptr, theme.len());
    XChangeProperty(owner.dpy, owner.win, prop, prop, 8, PropModeReplace, bytes, 40 + (((int)theme.len() + 3) & ~3));
    XSync(owner.dpy, False);
  };
  auto check = [&](bool dark, int events) {
    XSync(g.dpy, False);
    platform::pump();
    SystemTheme theme = system_theme();
    EXPECT_EQ(theme.dark, dark);
    EXPECT_EQ(theme.shell_dark, dark);
    EXPECT_EQ(theme.accent, rgb(0x123456));
    EXPECT_EQ(count(app, EventKind::SystemTheme), events);
  };
  g.theme_files = {.dark = true, .shell_dark = true, .accent = rgb(0x123456)};
  g.theme = g.theme_files;
  g.theme_read = true;
  write(first, "Day");
  announce(first);
  settings_start(selection);  // owner already present, no MANAGER needed
  check(false, 1);
  write(first, "Day-dark");
  check(true, 2);
  write(first, "Night-dark");
  check(true, 2);
  write(second, "Darkroom-light");
  announce(second);  // first still lives
  check(false, 3);
  write(first, "Day");
  write(first, "Night-dark");
  check(false, 3);
  g.process_dark = 0;
  write(second, "Night-dark");
  check(false, 3);
  g.portal.color_scheme = 1;
  write(second, "Day");
  check(true, 4);
  g.portal.color_scheme = 0;
  g.process_dark = -1;
  write(second, "Day");
  check(false, 5);
  XDestroyWindow(second.dpy, second.win);  // fallback to files without a MANAGER replacement
  XSync(second.dpy, False);
  check(true, 6);
  write(first, "Day");
  announce(first);
  check(false, 7);
  // Big-endian integer preference, then a short snapshot: discard the preference instead of
  // accepting the first entry of a malformed list.
  constexpr Str prefer = "Gtk/ApplicationPreferDarkTheme";
  u8 integer[56] = {};
  integer[0] = integer[11] = 1;
  integer[15] = (u8)prefer.len();
  memcpy(integer + 16, prefer.ptr, prefer.len());
  XChangeProperty(first.dpy, first.win, prop, prop, 8, PropModeReplace, integer, sizeof integer);
  XSync(first.dpy, False);
  check(false, 7);  // prefer-light (0) over the dark file fallback
  integer[55] = 1;
  XChangeProperty(first.dpy, first.win, prop, prop, 8, PropModeReplace, integer, sizeof integer);
  XSync(first.dpy, False);
  check(true, 8);
  integer[11] = 2;
  integer[55] = 0;
  XChangeProperty(first.dpy, first.win, prop, prop, 8, PropModeReplace, integer, sizeof integer);
  XSync(first.dpy, False);
  check(true, 8);
  window_destroy(w);
  sweep_dead_windows();
}

// An isolated client and a second connection playing its WM. Neither the messages nor the
// mapped client reach the desktop: their root is our unmapped InputOutput window.
ISOLATED_TEST(platform_x11_maximize_restore) {
  if (!ready()) return;
  Peer wm;
  REQUIRE(wm.open());
  g.root = XCreateSimpleWindow(wm.dpy, DefaultRootWindow(wm.dpy), 0, 0, 800, 600, 0, 0, 0);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);
  struct StateLog final : App {
    String seen;
    String frames, resizes;
    void on_frame(Window* w) override { frames.append(window_frame(w).maximized ? 'M' : 'N'); }
    void on_event(Window* w, const Event& e) override {
      if (e.kind == EventKind::WindowState) seen.append(window_frame(w).maximized ? 'M' : 'N');
      if (e.kind == EventKind::Resize) resizes.append(window_frame(w).maximized ? 'M' : 'N');
    }
  } app;
  Window* w = window_create({.width = 320, .height = 180, .title_bar = TitleBar::Auto}, &app);
  REQUIRE(w);
  const Atom state = wm.atom("_NET_WM_STATE"), vert = wm.atom("_NET_WM_STATE_MAXIMIZED_VERT"),
             horz = wm.atom("_NET_WM_STATE_MAXIMIZED_HORZ"), other = wm.atom("_NET_WM_STATE_ABOVE");
  auto request = [&](long action) {
    XSync(g.dpy, False);
    XEvent msg = {};
    if (!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg)) return false;
    const long* data = msg.xclient.data.l;
    return msg.xclient.window == w->xwin && msg.xclient.message_type == state && msg.xclient.format == 32 &&
           data[0] == action && ((Atom)data[1] == vert || (Atom)data[2] == vert) &&
           ((Atom)data[1] == horz || (Atom)data[2] == horz) && data[3] == 1;
  };
  Atom atoms[] = {other, horz, vert};
  auto publish = [&](int count) {
    if (count) XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)atoms, count);
    else XDeleteProperty(wm.dpy, w->xwin, state);
    XSync(wm.dpy, False);
    platform::pump();
  };
  window_maximize(w);  // defer the WM request until mapped
  EXPECT(!request(1));
  window_show(w);
  EXPECT(request(1));
  EXPECT(!window_frame(w).maximized);
  publish(2);  // only one axis
  EXPECT(!window_frame(w).maximized);
  publish(3);
  EXPECT(window_frame(w).maximized);
  EXPECT(window_frame(w).title_bar == TitleBar::System);
  publish(3);  // not another transition
  window_maximize(w);
  EXPECT(request(1));  // add, not toggle
  window_restore(w);
  EXPECT(request(0));
  EXPECT(window_frame(w).maximized);  // not optimistic
  publish(0);
  EXPECT(!window_frame(w).maximized);
  EXPECT_EQ(app.seen.str(), Str("MN"));

  // Neither property version has both axes. Replace it immediately after the first Xlib
  // read returns: combining the start of one version with the end of the other is wrong.
  Atom many[33];
  for (Atom& atom : many) atom = other;
  many[0] = horz;
  auto write_many = [&] {
    XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)many, IW_COUNT(many));
    XSync(wm.dpy, False);
  };
  write_many();
  many[0] = other;
  many[32] = vert;
  static decltype(write_many)* replace;
  replace = &write_many;
  auto previous = XSetAfterFunction(g.dpy, [](Display*) {
    if (replace) {
      (*replace)();
      replace = nullptr;
    }
    return 0;
  });
  refresh_window_state(w);
  XSetAfterFunction(g.dpy, previous);
  EXPECT(!replace);
  platform::pump();
  EXPECT_EQ(app.seen.str(), Str("MN"));
  many[0] = horz;
  write_many();
  platform::pump();
  EXPECT(window_frame(w).maximized);  // both axes in the same long property
  window_destroy(w);
  sweep_dead_windows();

  // A session restore resizes and maximizes the client before map. Even the first resize
  // callback and first frame must see that state, independent of the pending REMOVE request.
  StateLog restored;
  w = window_create({.width = 320, .height = 180}, &restored);
  REQUIRE(w);
  XSync(g.dpy, False);
  XResizeWindow(wm.dpy, w->xwin, 800, 600);
  XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)atoms, 3);
  XSync(wm.dpy, False);
  window_maximize(w);
  window_restore(w);
  window_show(w);
  EXPECT(request(0));  // last pre-map action wins
  EXPECT(!request(1));
  EXPECT_EQ(restored.resizes.str(), Str("M"));
  EXPECT_EQ(restored.frames.str(), Str("M"));
  platform::pump();
  EXPECT_EQ(restored.seen.str(), Str("M"));  // queued PropertyNotify is not a second transition
  publish(0);
  EXPECT_EQ(restored.seen.str(), Str("MN"));
  window_destroy(w);
  sweep_dead_windows();
}

ISOLATED_TEST(platform_x11_custom_decoration_negotiation) {
  if (!ready()) return;
  Peer wm;
  REQUIRE(wm.open());
  g.root = XCreateSimpleWindow(wm.dpy, DefaultRootWindow(wm.dpy), 0, 0, 800, 600, 0, 0, 0);
  XWindow manager = XCreateSimpleWindow(wm.dpy, g.root, 0, 0, 1, 1, 0, 0, 0);
  Atom check = wm.atom("_NET_SUPPORTING_WM_CHECK"), supported = wm.atom("_NET_SUPPORTED"),
       move = wm.atom("_NET_WM_MOVERESIZE"), motif = wm.atom("_MOTIF_WM_HINTS");
  auto prop = [&](XWindow id, Atom key, Atom type, unsigned long value) {
    XChangeProperty(wm.dpy, id, key, type, 32, PropModeReplace, (unsigned char*)&value, 1);
    XSync(wm.dpy, False);
  };
  Recorder app;
  auto hint = [&](Window* w, bool custom, bool awaiting_caption = false) {
    unsigned char* data = nullptr;
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, after = 0;
    XSync(g.dpy, False);
    EXPECT_EQ(XGetWindowProperty(wm.dpy, w->xwin, motif, 0, 5, False, AnyPropertyType,
                                 &type, &format, &count, &after, &data), Success);
    if (custom) {
      EXPECT(type == motif && format == 32 && count == 5 && !after);
      if (count == 5 && format == 32) {
        const unsigned long* fields = (const unsigned long*)data;
        EXPECT(fields[0] == 2 && fields[2] == 0);
      }
    } else EXPECT(type == 0);
    if (data) XFree(data);
    EXPECT(window_frame(w).title_bar == (custom || awaiting_caption ? TitleBar::Custom : TitleBar::System));
  };
  auto before_map = [&](TitleBar requested, bool custom) {
    Window* w = window_create({.width = 100, .height = 100, .title_bar = requested}, &app);
    REQUIRE(w);
    hint(w, custom);
    XWindowAttributes attr = {};
    EXPECT(XGetWindowAttributes(wm.dpy, w->xwin, &attr) && attr.map_state == IsUnmapped);
    window_destroy(w);
    sweep_dead_windows();
  };
  prop(g.root, supported, XA_ATOM, move);
  before_map(TitleBar::Custom, false);  // leftover capability, no WM
  prop(g.root, check, XA_WINDOW, manager);
  before_map(TitleBar::Custom, false);  // missing self-reference
  prop(manager, check, XA_WINDOW, manager);
  prop(g.root, supported, XA_ATOM, supported);
  before_map(TitleBar::Custom, false);  // live WM without interactive move/resize
  prop(g.root, supported, XA_ATOM, move);
  before_map(TitleBar::Custom, true);
  before_map(TitleBar::Auto, false);
  before_map(TitleBar::System, false);

  Atom query = wm.atom("_NET_REQUEST_FRAME_EXTENTS"), extents = wm.atom("_NET_FRAME_EXTENTS");
  Atom caps[] = {move, query};
  XChangeProperty(wm.dpy, g.root, supported, XA_ATOM, 32, PropModeReplace, (unsigned char*)caps, 2);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);
  Window* w = window_create({.width = 100, .height = 100}, &app);
  REQUIRE(w);
  window_show(w);
  window_set_title_bar(w, TitleBar::Custom);
  hint(w, false);  // only after the handler returns
  platform::pump();
  hint(w, true);
  auto publish_extents = [&](unsigned long top) {
    XSync(g.dpy, False);  // the WM observes the new hint before publishing fresh extents
    unsigned long sides[] = {1, 1, top, 1};
    XChangeProperty(wm.dpy, w->xwin, extents, XA_CARDINAL, 32, PropModeReplace, (unsigned char*)sides, 4);
    XSync(wm.dpy, False);
    platform::pump();
    XSync(g.dpy, False);
    platform::pump();
  };
  auto answer = [&](unsigned long top) {
    XEvent msg = {};
    XSync(g.dpy, False);
    REQUIRE(XCheckTypedEvent(wm.dpy, kXClientMessage, &msg));
    EXPECT(msg.xclient.window == w->xwin && msg.xclient.message_type == query && msg.xclient.format == 32);
    publish_extents(top);
  };
  XEvent unmap = {};
  answer(1);  // the WM kept a border but honored the change
  EXPECT(!XCheckTypedEvent(wm.dpy, kXUnmapNotify, &unmap));
  hint(w, true);
  window_set_title_bar(w, TitleBar::Auto);
  platform::pump();
  hint(w, false, true);  // hint removed, but the WM has not supplied a caption yet
  answer(1);
  EXPECT(XCheckTypedEvent(wm.dpy, kXUnmapNotify, &unmap));
  hint(w, false, true);
  answer(22);
  hint(w, false);
  window_set_title_bar(w, TitleBar::Custom);
  platform::pump();
  const u64 wake = time_ns() + 60'000'000'000ull;
  window_request_wake_at(w, wake);
  answer(22);  // the WM kept its title: retry the live change once by remapping
  EXPECT(XCheckTypedEvent(wm.dpy, kXUnmapNotify, &unmap));
  EXPECT_EQ(w->requests.wake_at, wake);
  hint(w, true);
  answer(22);  // ignored on map too: restore System rather than showing two captions
  EXPECT(!XCheckTypedEvent(wm.dpy, kXUnmapNotify, &unmap));
  hint(w, false);
  int transitions = 0;
  for (const auto& event : app.events) transitions += event.kind == EventKind::WindowState;
  EXPECT_EQ(transitions, 4);
  // A WM can publish extents without supporting the explicit query. A withdrawal can
  // also discard its state atoms. Leave the client maximized only if the WM confirms.
  prop(g.root, supported, XA_ATOM, move);
  Atom state = wm.atom("_NET_WM_STATE");
  Atom axes[] = {wm.atom("_NET_WM_STATE_MAXIMIZED_HORZ"), wm.atom("_NET_WM_STATE_MAXIMIZED_VERT")};
  XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)axes, 2);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).maximized);
  window_set_title_bar(w, TitleBar::Custom);
  platform::pump();
  hint(w, true);
  XSelectInput(wm.dpy, g.root, SubstructureRedirectMask | SubstructureNotifyMask);
  publish_extents(22);
  EXPECT(XCheckTypedEvent(wm.dpy, kXUnmapNotify, &unmap));
  EXPECT_EQ(w->requests.wake_at, wake);
  XEvent map = {};
  EXPECT(XCheckTypedEvent(wm.dpy, MapRequest, &map));
  XDeleteProperty(wm.dpy, w->xwin, state);
  XSync(wm.dpy, False);
  platform::pump();
  EXPECT(!window_frame(w).maximized);
  XMapWindow(wm.dpy, w->xwin);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);
  platform::pump();
  XSync(g.dpy, False);
  XEvent add = {};
  EXPECT(XCheckTypedEvent(wm.dpy, kXClientMessage, &add));
  EXPECT(add.xclient.window == w->xwin && add.xclient.message_type == state && add.xclient.data.l[0] == 1 &&
         (Atom)add.xclient.data.l[1] == axes[0] && (Atom)add.xclient.data.l[2] == axes[1]);
  XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)axes, 2);
  XSync(wm.dpy, False);
  platform::pump();
  EXPECT(window_frame(w).maximized);
  publish_extents(1);
  hint(w, true);
  window_set_title_bar(w, TitleBar::System);
  platform::pump();
  publish_extents(1);
  EXPECT(XCheckTypedEvent(wm.dpy, kXUnmapNotify, &unmap));
  publish_extents(1);  // even a remap failed to bring back the WM caption
  hint(w, false, true);
  EXPECT(!XCheckTypedEvent(wm.dpy, kXUnmapNotify, &unmap));

  // Start another live switch with confirmed Custom and maximized state.
  window_set_title_bar(w, TitleBar::Custom);
  platform::pump();
  publish_extents(1);
  hint(w, true);
  while (XCheckTypedEvent(wm.dpy, kXClientMessage, &add)) {}
  window_set_title_bar(w, TitleBar::Auto);
  platform::pump();
  XSelectInput(wm.dpy, g.root, SubstructureRedirectMask | SubstructureNotifyMask);
  window_restore(w);
  XSync(g.dpy, False);
  REQUIRE(XCheckTypedEvent(wm.dpy, kXClientMessage, &add));
  EXPECT(add.xclient.message_type == state && add.xclient.data.l[0] == 0);
  // Delay acknowledgment until after the contrary extents have triggered withdrawal.
  publish_extents(1);
  REQUIRE(XCheckTypedEvent(wm.dpy, MapRequest, &map));
  publish_extents(22);  // WM's only caption evidence: before it releases the map
  hint(w, false, true);
  XDeleteProperty(wm.dpy, w->xwin, state);
  XMapWindow(wm.dpy, w->xwin);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);
  platform::pump();
  hint(w, false);
  EXPECT(!window_frame(w).maximized);
  while (XCheckTypedEvent(wm.dpy, kXClientMessage, &add))
    EXPECT(add.xclient.message_type != state || add.xclient.data.l[0] != 1);

  // A subsequent genuine unmap/map starts a new negotiation, even if Custom was
  // confirmed on the previous map. No extents request or second notification is needed.
  window_set_title_bar(w, TitleBar::Custom);
  platform::pump();
  publish_extents(1);
  hint(w, true);
  XUnmapWindow(wm.dpy, w->xwin);
  XSync(wm.dpy, False);
  platform::pump();
  publish_extents(22);
  XMapWindow(wm.dpy, w->xwin);
  XSync(wm.dpy, False);
  platform::pump();
  hint(w, false);

  // Both WM events predate our new hint, but the live switch runs before dispatch.
  XUnmapWindow(wm.dpy, w->xwin);
  unsigned long old_caption[] = {1, 1, 22, 1};
  XChangeProperty(wm.dpy, w->xwin, extents, XA_CARDINAL, 32, PropModeReplace, (unsigned char*)old_caption, 4);
  XSync(wm.dpy, False);
  window_set_title_bar(w, TitleBar::Custom);
  run_posted();
  hint(w, true);
  XMapWindow(wm.dpy, w->xwin);
  XSync(wm.dpy, False);
  platform::pump();
  hint(w, true);  // the old caption must not cause withdrawal of the hint
  publish_extents(1);
  hint(w, true);
  window_destroy(w);
  sweep_dead_windows();

  auto wm_state = [&](bool maximized) {
    if (maximized)
      XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)axes, 2);
    else XDeleteProperty(wm.dpy, w->xwin, state);
    XSync(wm.dpy, False);
    platform::pump();
    EXPECT(window_frame(w).maximized == maximized);
  };
  // A no-op needs no acknowledgment. Test both directions: the next decoration
  // retry must preserve the WM's later choice, not replay the older no-op.
  for (int initial = 0; initial <= 1; ++initial) {
    w = window_create({.width = 100, .height = 100}, &app);
    REQUIRE(w);
    window_show(w);
    wm_state(initial != 0);
    if (initial) window_maximize(w);
    else window_restore(w);
    XSync(g.dpy, False);
    REQUIRE(XCheckTypedEvent(wm.dpy, kXClientMessage, &add));
    EXPECT(add.xclient.window == w->xwin && add.xclient.message_type == state && add.xclient.data.l[0] == initial);
    wm_state(!initial);
    window_set_title_bar(w, TitleBar::Custom);
    platform::pump();
    publish_extents(22);
    XSync(g.dpy, False);
    bool replay = XCheckTypedEvent(wm.dpy, kXClientMessage, &add);
    EXPECT(replay == !initial);
    if (replay) EXPECT(add.xclient.window == w->xwin && add.xclient.message_type == state && add.xclient.data.l[0] == 1);
    window_destroy(w);
    sweep_dead_windows();
  }

  w = window_create({.width = 100, .height = 100}, &app);
  REQUIRE(w);
  window_show(w);
  window_set_title_bar(w, TitleBar::Custom);
  platform::pump();
  // The WM has maximized the window, but its notification is still queued.
  XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)axes, 2);
  XSync(wm.dpy, False);
  REQUIRE(!window_frame(w).maximized);
  XSelectInput(wm.dpy, g.root, SubstructureRedirectMask | SubstructureNotifyMask);
  window_restore(w);
  EXPECT(!window_frame(w).maximized);
  XEvent msg = {};
  auto take_action = [&](long action) {
    XSync(g.dpy, False);
    return XCheckTypedEvent(wm.dpy, kXClientMessage, &msg) && msg.xclient.window == w->xwin &&
           msg.xclient.message_type == state && msg.xclient.format == 32 && msg.xclient.data.l[0] == action &&
           (Atom)msg.xclient.data.l[1] == axes[0] && (Atom)msg.xclient.data.l[2] == axes[1];
  };
  REQUIRE(take_action(0));
  publish_extents(22);  // withhold the REMOVE acknowledgment across the decoration remap
  REQUIRE(XCheckTypedEvent(wm.dpy, MapRequest, &map));
  REQUIRE(map.xmaprequest.window == w->xwin);
  EXPECT(window_frame(w).maximized);  // the queued two-axis property has now been dispatched
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg));
  XMapWindow(wm.dpy, w->xwin);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(take_action(0));  // in particular, not ADD
  while (XCheckTypedEvent(wm.dpy, kXClientMessage, &msg))
    EXPECT(msg.xclient.message_type != state || msg.xclient.data.l[0] != 1);

  // The WM acknowledges REMOVE just before a repeat. It owes no second notification.
  auto clear_axes = [&] {
    XDeleteProperty(wm.dpy, w->xwin, state);
    XSync(wm.dpy, False);
  };
  clear_axes();
  window_restore(w);
  REQUIRE(take_action(0));
  platform::pump();
  EXPECT(!window_frame(w).maximized);
  EXPECT(w->maximize_in_flight == MaximizeAction::None);

  auto restore_during_wm_clear = [&] {
    static decltype(clear_axes)* after_read;
    after_read = &clear_axes;
    auto previous = XSetAfterFunction(g.dpy, [](Display*) {
      if (after_read) {
        (*after_read)();
        after_read = nullptr;
      }
      return 0;
    });
    const unsigned long read_serial = NextRequest(g.dpy);
    window_restore(w);
    XSetAfterFunction(g.dpy, previous);
    XEvent notice = {};
    if (after_read || !take_action(0) || !XCheckTypedWindowEvent(g.dpy, w->xwin, kXPropertyNotify, &notice)) return false;
    if (notice.xproperty.atom != state || notice.xproperty.state != PropertyDelete || notice.xproperty.serial != read_serial)
      return false;
    handle(notice);
    return !window_frame(w).maximized;
  };
  // The repeat reads both axes before the WM acknowledges the first REMOVE.
  wm_state(true);
  window_restore(w);
  REQUIRE(take_action(0));
  REQUIRE(restore_during_wm_clear());
  EXPECT(w->maximize_in_flight == MaximizeAction::None);
  wm_state(true);
  window_set_title_bar(w, TitleBar::System);
  platform::pump();
  publish_extents(1);  // still no WM caption: force another decoration remap
  REQUIRE(take_action(1));
  window_destroy(w);
  sweep_dead_windows();

  w = window_create({.width = 100, .height = 100}, &app);
  REQUIRE(w);
  window_show(w);
  // A fresh Restore sees the same property change, but its REMOVE has not been sent yet.
  wm_state(true);
  REQUIRE(w->maximize_in_flight == MaximizeAction::None);
  REQUIRE(restore_during_wm_clear());
  EXPECT(w->maximize_in_flight == MaximizeAction::Remove);
  wm_state(true);
  window_set_title_bar(w, TitleBar::Custom);
  platform::pump();
  XSelectInput(wm.dpy, g.root, SubstructureRedirectMask | SubstructureNotifyMask);
  publish_extents(22);
  REQUIRE(XCheckTypedEvent(wm.dpy, MapRequest, &map) && map.xmaprequest.window == w->xwin);
  wm_state(false);  // apply the held REMOVE after withdrawal, before releasing the map
  XMapWindow(wm.dpy, w->xwin);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(take_action(0));
  window_destroy(w);
  sweep_dead_windows();

  // One axis neither satisfies Restore when sent nor acknowledges it later.
  for (int partial_at_request = 0; partial_at_request <= 1; ++partial_at_request) {
    w = window_create({.width = 100, .height = 100}, &app);
    REQUIRE(w);
    window_show(w);
    auto set_axes = [&](Atom* values, int count) {
      XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)values, count);
      XSync(wm.dpy, False);
    };
    set_axes(axes, 2);
    platform::pump();
    REQUIRE(window_frame(w).maximized);
    if (partial_at_request) set_axes(axes, 1);  // leave single-axis notification queued
    window_restore(w);
    EXPECT(window_frame(w).maximized);
    EXPECT(w->maximize_in_flight == MaximizeAction::Remove);
    REQUIRE(take_action(0));
    if (!partial_at_request) set_axes(axes + 1, 1);  // WM cleared only HORZ; VERT remains
    window_set_title_bar(w, TitleBar::Custom);
    platform::pump();
    EXPECT(!window_frame(w).maximized);
    EXPECT(w->maximize_in_flight == MaximizeAction::Remove);
    if (partial_at_request) set_axes(axes, 2);  // must not turn the outstanding REMOVE into ADD
    publish_extents(22);
    EXPECT(take_action(0));
    EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg));
    if (!partial_at_request) {
      // Repeat Restore while one axis remains: clearing the second axis between read and
      // send still settles the in-flight Remove at read_serial.
      REQUIRE(restore_during_wm_clear());
      EXPECT(w->maximize_in_flight == MaximizeAction::None);
    } else {
      wm_state(false);
      EXPECT(w->maximize_in_flight == MaximizeAction::None);
    }
    window_destroy(w);
    sweep_dead_windows();
  }
}

ISOLATED_TEST(platform_x11_minimize_and_restore) {
  if (!ready()) return;
  Peer wm;
  REQUIRE(wm.open());
  g.root = XCreateSimpleWindow(wm.dpy, DefaultRootWindow(wm.dpy), 0, 0, 800, 600, 0, 0, 0);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);
  struct StateLog final : App {
    u32 state_events = 0;
    u32 visibility_events = 0;
    void on_frame(Window*) override {}
    void on_event(Window*, const Event& e) override {
      if (e.kind == EventKind::WindowState) ++state_events;
      if (e.kind == EventKind::Visibility) ++visibility_events;
    }
  } app;
  const Atom change_state = wm.atom("WM_CHANGE_STATE"), wm_state = wm.atom("WM_STATE"), net_state = wm.atom("_NET_WM_STATE"),
             hidden = wm.atom("_NET_WM_STATE_HIDDEN"), active = wm.atom("_NET_ACTIVE_WINDOW"),
             horz = wm.atom("_NET_WM_STATE_MAXIMIZED_HORZ"), vert = wm.atom("_NET_WM_STATE_MAXIMIZED_VERT"),
             fs = wm.atom("_NET_WM_STATE_FULLSCREEN");
  auto take_client_msg = [&](Window* w, Atom msg_type, long* out_l0 = nullptr) {
    XSync(g.dpy, False);
    XEvent msg = {};
    if (!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg)) return false;
    if (out_l0) *out_l0 = msg.xclient.data.l[0];
    return msg.xclient.window == w->xwin && msg.xclient.message_type == msg_type && msg.xclient.format == 32;
  };
  auto take_max_msg = [&](Window* w, long action) {
    XSync(g.dpy, False);
    XEvent msg = {};
    if (!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg)) return false;
    const long* data = msg.xclient.data.l;
    return msg.xclient.window == w->xwin && msg.xclient.message_type == net_state && msg.xclient.format == 32 &&
           data[0] == action && ((Atom)data[1] == horz || (Atom)data[2] == horz) &&
           ((Atom)data[1] == vert || (Atom)data[2] == vert) && data[3] == 1;
  };
  auto take_fs_msg = [&](Window* w, long action) {
    XSync(g.dpy, False);
    XEvent msg = {};
    if (!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg)) return false;
    const long* data = msg.xclient.data.l;
    return msg.xclient.window == w->xwin && msg.xclient.message_type == net_state && msg.xclient.format == 32 &&
           data[0] == action && (Atom)data[1] == fs && data[2] == 0 && data[3] == 1;
  };
  auto set_wm_state = [&](Window* w, unsigned long state_val) {
    unsigned long prop[2] = {state_val, 0};
    XChangeProperty(wm.dpy, w->xwin, wm_state, wm_state, 32, PropModeReplace, (unsigned char*)prop, 2);
    XSync(wm.dpy, False);
    platform::pump();
  };
  auto set_hidden = [&](Window* w, bool on) {
    if (on) XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&hidden, 1);
    else XDeleteProperty(wm.dpy, w->xwin, net_state);
    XSync(wm.dpy, False);
    platform::pump();
  };

  Window* w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  app.state_events = 0;
  app.visibility_events = 0;

  window_minimize(w);
  long l0 = -1;
  EXPECT(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  EXPECT(!window_frame(w).minimized);  // not optimistic until WM updates state
  EXPECT_EQ(app.state_events, 0);

  // ICCCM WM_STATE = IconicState marks minimized and hides visibility.
  set_wm_state(w, IconicState);
  EXPECT(window_frame(w).minimized);
  EXPECT(!window_visible(w));
  EXPECT_EQ(app.state_events, 1);
  EXPECT_EQ(app.visibility_events, 1);

  // Adding EWMH _NET_WM_STATE_HIDDEN while already iconic must not emit a duplicate transition.
  set_hidden(w, true);
  EXPECT(window_frame(w).minimized);
  EXPECT_EQ(app.state_events, 1);
  EXPECT_EQ(app.visibility_events, 1);

  // Restoring a minimized window on a compositing WM (still mapped) sends _NET_ACTIVE_WINDOW,
  // not a maximize REMOVE.
  window_restore(w);
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  XEvent extra = {};
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &extra));

  // Restoring an unmapped iconic window (non-compositing WM) also triggers MapRequest on root.
  XUnmapWindow(wm.dpy, w->xwin);
  XSync(wm.dpy, False);
  platform::pump();
  EXPECT_EQ(app.visibility_events, 1);  // unmap while minimized does not change visibility
  XSelectInput(wm.dpy, g.root, SubstructureRedirectMask | SubstructureNotifyMask);
  XSync(wm.dpy, False);
  window_restore(w);
  XSync(g.dpy, False);
  XEvent map_req = {};
  EXPECT(XCheckTypedEvent(wm.dpy, MapRequest, &map_req) && map_req.xmaprequest.window == w->xwin);
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XMapWindow(wm.dpy, w->xwin);
  XSync(wm.dpy, False);
  platform::pump();
  EXPECT_EQ(app.visibility_events, 1);  // remap while still minimized does not change visibility

  // VisibilityNotify while minimized must not emit spurious Visibility transitions.
  XEvent vis = {};
  vis.xvisibility.type = kXVisibilityNotify;
  vis.xvisibility.display = g.dpy;
  vis.xvisibility.window = w->xwin;
  vis.xvisibility.state = VisibilityFullyObscured;
  handle(vis);
  EXPECT(!window_visible(w));
  EXPECT_EQ(app.visibility_events, 1);
  vis.xvisibility.state = VisibilityUnobscured;
  handle(vis);
  EXPECT(!window_visible(w));
  EXPECT_EQ(app.visibility_events, 1);

  // Clearing WM_STATE alone while _NET_WM_STATE_HIDDEN remains keeps minimized true.
  set_wm_state(w, NormalState);
  EXPECT(window_frame(w).minimized);
  set_hidden(w, false);
  EXPECT(!window_frame(w).minimized);
  EXPECT(window_visible(w));
  EXPECT_EQ(app.state_events, 2);
  EXPECT_EQ(app.visibility_events, 2);

  // Pure EWMH minimize via _NET_WM_STATE_HIDDEN without WM_STATE.
  XDeleteProperty(wm.dpy, w->xwin, wm_state);
  XSync(wm.dpy, False);
  platform::pump();
  set_hidden(w, true);
  EXPECT(window_frame(w).minimized);
  EXPECT(!window_visible(w));
  set_hidden(w, false);
  EXPECT(!window_frame(w).minimized);
  EXPECT(window_visible(w));

  // Unpumped WM_STATE = IconicState is still detected by window_restore before PropertyNotify runs.
  unsigned long iconic_prop[2] = {IconicState, 0};
  XChangeProperty(wm.dpy, w->xwin, wm_state, wm_state, 32, PropModeReplace, (unsigned char*)iconic_prop, 2);
  XSync(wm.dpy, False);
  window_restore(w);
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &extra));
  window_destroy(w);
  sweep_dead_windows();

  // Pre-show deferral: minimize before window_show sends WM_CHANGE_STATE after MapNotify.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_minimize(w);
  EXPECT(!take_client_msg(w, change_state));
  window_show(w);
  l0 = -1;
  EXPECT(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_destroy(w);
  sweep_dead_windows();

  // Pre-show restore cancels a pending pre-show minimize.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_minimize(w);
  window_restore(w);
  window_show(w);
  EXPECT(!take_client_msg(w, change_state));
  XEvent drain = {};
  while (XCheckTypedEvent(wm.dpy, kXClientMessage, &drain)) {
  }
  window_destroy(w);
  window_minimize(w);
  EXPECT(!take_client_msg(w, change_state));
  sweep_dead_windows();

  // maximize -> ignored minimize -> restore: window_restore still unmaximizes on the first call.
  Atom max_axes[] = {horz, vert};
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)max_axes, 2);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).maximized);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  EXPECT(w->minimize_in_flight == StateAction::Add);
  window_restore(w);
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  EXPECT(take_max_msg(w, 0));
  EXPECT(w->minimize_in_flight == StateAction::None);
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &extra));
  window_destroy(w);
  sweep_dead_windows();

  // ignored minimize -> maximize -> restore: acknowledged newer maximize clears minimize_in_flight,
  // and window_restore emits _NET_WM_STATE REMOVE on the first call.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  EXPECT(w->minimize_in_flight == StateAction::Add);
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)max_axes, 2);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).maximized);
  EXPECT(w->minimize_in_flight == StateAction::None);
  window_restore(w);
  EXPECT(take_max_msg(w, 0));
  EXPECT(w->minimize_in_flight == StateAction::None);
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &extra));
  window_destroy(w);
  sweep_dead_windows();

  // ignored minimize -> unacknowledged maximize -> restore: reverses both on the first call.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  window_restore(w);
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  EXPECT(take_max_msg(w, 0));
  EXPECT(w->minimize_in_flight == StateAction::None);
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &extra));
  window_destroy(w);
  sweep_dead_windows();

  // Acknowledging a newer fullscreen request clears an ignored minimize; acknowledging an older
  // maximize after a newer minimize must preserve minimize_in_flight == Add.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_set_fullscreen(w, true);
  XEvent fs_msg = {};
  XSync(g.dpy, False);
  REQUIRE(XCheckTypedEvent(wm.dpy, kXClientMessage, &fs_msg) && fs_msg.xclient.window == w->xwin &&
          fs_msg.xclient.message_type == net_state && fs_msg.xclient.format == 32 && fs_msg.xclient.data.l[0] == 1 &&
          (Atom)fs_msg.xclient.data.l[1] == fs);
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&fs, 1);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).fullscreen);
  EXPECT(w->minimize_in_flight == StateAction::None);
  window_destroy(w);
  sweep_dead_windows();

  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)max_axes, 2);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).maximized);
  EXPECT(w->minimize_in_flight == StateAction::Add);
  window_destroy(w);
  sweep_dead_windows();

  // Repeating an older maximize after minimize must not advance its origin past minimize_serial.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)max_axes, 2);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).maximized);
  EXPECT(w->maximize_in_flight == MaximizeAction::None);
  EXPECT(w->minimize_in_flight == StateAction::Add);
  window_destroy(w);
  sweep_dead_windows();

  // Symmetric fullscreen case: repeating an older fullscreen after minimize preserves minimize_in_flight.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_set_fullscreen(w, true);
  REQUIRE(take_fs_msg(w, 1));
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_set_fullscreen(w, true);
  REQUIRE(take_fs_msg(w, 1));
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&fs, 1);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).fullscreen);
  EXPECT(w->fullscreen_in_flight == StateAction::None);
  EXPECT(w->minimize_in_flight == StateAction::Add);
  window_destroy(w);
  sweep_dead_windows();

  // Positive repeat case: repeating a newer maximize after minimize still clears minimize_in_flight on ack.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)max_axes, 2);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).maximized);
  EXPECT(w->maximize_in_flight == MaximizeAction::None);
  EXPECT(w->minimize_in_flight == StateAction::None);
  window_destroy(w);
  sweep_dead_windows();

  // Single-axis maximize -> unacknowledged minimize -> restore: still emits _NET_WM_STATE REMOVE.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&vert, 1);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(!window_frame(w).maximized);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  EXPECT(w->minimize_in_flight == StateAction::Add);
  window_restore(w);
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  EXPECT(take_max_msg(w, 0));
  EXPECT(w->maximize_in_flight == MaximizeAction::Remove);
  EXPECT(w->minimize_in_flight == StateAction::None);
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &extra));
  window_destroy(w);
  sweep_dead_windows();

  // WM writes WM_STATE = IconicState after the two property reads in request_maximized(w, false):
  // cancelling minimize_in_flight must not re-read minimized state or arm both Remove actions.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_maximize(w);
  REQUIRE(take_max_msg(w, 1));
  XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)max_axes, 2);
  XSync(wm.dpy, False);
  platform::pump();
  REQUIRE(window_frame(w).maximized);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  EXPECT(w->minimize_in_flight == StateAction::Add);
  {
    auto set_iconic = [&] {
      XChangeProperty(wm.dpy, w->xwin, wm_state, wm_state, 32, PropModeReplace, (unsigned char*)iconic_prop, 2);
      XSync(wm.dpy, False);
    };
    static decltype(set_iconic)* after_reads;
    static int req_count;
    after_reads = &set_iconic;
    req_count = 0;
    auto previous = XSetAfterFunction(g.dpy, [](Display*) {
      if (++req_count == 2 && after_reads) {
        (*after_reads)();
        after_reads = nullptr;
      }
      return 0;
    });
    const unsigned long before_serial = NextRequest(g.dpy);
    window_restore(w);
    XSetAfterFunction(g.dpy, previous);
    bool injected = !after_reads;
    after_reads = nullptr;
    REQUIRE(injected);
    // 2 GetProperty + MapWindow + 2 SendEvent (no redundant GetProperty pair).
    EXPECT_EQ(NextRequest(g.dpy) - before_serial, 5ul);
  }
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  EXPECT(take_max_msg(w, 0));
  EXPECT(w->minimize_in_flight == StateAction::None);
  EXPECT(w->maximize_in_flight == MaximizeAction::Remove);
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &extra));
  window_destroy(w);
  sweep_dead_windows();
}

ISOLATED_TEST(platform_x11_minimize_decoration_remap) {
  if (!ready()) return;
  Peer wm;
  REQUIRE(wm.open());
  g.root = XCreateSimpleWindow(wm.dpy, DefaultRootWindow(wm.dpy), 0, 0, 800, 600, 0, 0, 0);
  XWindow manager = XCreateSimpleWindow(wm.dpy, g.root, 0, 0, 1, 1, 0, 0, 0);
  const Atom check = wm.atom("_NET_SUPPORTING_WM_CHECK"), supported = wm.atom("_NET_SUPPORTED"),
             move = wm.atom("_NET_WM_MOVERESIZE"), extents = wm.atom("_NET_FRAME_EXTENTS"),
             change_state = wm.atom("WM_CHANGE_STATE"), wm_state = wm.atom("WM_STATE"), net_state = wm.atom("_NET_WM_STATE"),
             hidden = wm.atom("_NET_WM_STATE_HIDDEN"), active = wm.atom("_NET_ACTIVE_WINDOW");
  XChangeProperty(wm.dpy, g.root, check, XA_WINDOW, 32, PropModeReplace, (unsigned char*)&manager, 1);
  XChangeProperty(wm.dpy, manager, check, XA_WINDOW, 32, PropModeReplace, (unsigned char*)&manager, 1);
  XChangeProperty(wm.dpy, g.root, supported, XA_ATOM, 32, PropModeReplace, (unsigned char*)&move, 1);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);

  Recorder app;
  auto take_client_msg = [&](Window* w, Atom msg_type, long* out_l0 = nullptr) {
    XSync(g.dpy, False);
    XEvent msg = {};
    if (!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg)) return false;
    if (out_l0) *out_l0 = msg.xclient.data.l[0];
    return msg.xclient.window == w->xwin && msg.xclient.message_type == msg_type && msg.xclient.format == 32;
  };
  auto set_wm_state = [&](Window* w, unsigned long state_val) {
    unsigned long prop[2] = {state_val, 0};
    XChangeProperty(wm.dpy, w->xwin, wm_state, wm_state, 32, PropModeReplace, (unsigned char*)prop, 2);
    XSync(wm.dpy, False);
    platform::pump();
  };
  auto set_hidden = [&](Window* w, bool on) {
    if (on) XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&hidden, 1);
    else XDeleteProperty(wm.dpy, w->xwin, net_state);
    XSync(wm.dpy, False);
    platform::pump();
  };
  auto arm_remap = [&](Window* w, TitleBar bar) {
    window_set_title_bar(w, bar);
    platform::pump();
    XSync(g.dpy, False);
  };
  auto publish_extents = [&](Window* w, unsigned long top) {
    unsigned long sides[] = {1, 1, top, 1};
    XChangeProperty(wm.dpy, w->xwin, extents, XA_CARDINAL, 32, PropModeReplace, (unsigned char*)sides, 4);
    XSync(wm.dpy, False);
    platform::pump();
    XSync(g.dpy, False);
    platform::pump();
  };

  // Stale cached w->minimized (WM cleared WM_STATE after queueing extents): remap must not re-minimize.
  Window* w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  set_wm_state(w, IconicState);
  REQUIRE(window_frame(w).minimized);
  arm_remap(w, TitleBar::Custom);
  {
    unsigned long sides[] = {1, 1, 22, 1};
    XChangeProperty(wm.dpy, w->xwin, extents, XA_CARDINAL, 32, PropModeReplace, (unsigned char*)sides, 4);
    unsigned long normal_prop[2] = {NormalState, 0};
    XChangeProperty(wm.dpy, w->xwin, wm_state, wm_state, 32, PropModeReplace, (unsigned char*)normal_prop, 2);
    XSync(wm.dpy, False);
    platform::pump();
    XSync(g.dpy, False);
    platform::pump();
  }
  EXPECT(!window_frame(w).minimized);
  EXPECT(!take_client_msg(w, change_state));
  window_destroy(w);
  sweep_dead_windows();

  // In-flight restore during decoration remap must not replay minimize.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  set_wm_state(w, IconicState);
  set_hidden(w, true);
  REQUIRE(window_frame(w).minimized);
  arm_remap(w, TitleBar::Custom);
  window_restore(w);
  long l0 = -1;
  REQUIRE(take_client_msg(w, active, &l0) && l0 == 1);
  EXPECT(w->minimize_in_flight == StateAction::Remove);
  publish_extents(w, 22);
  EXPECT(!take_client_msg(w, change_state));
  EXPECT(w->minimize_in_flight == StateAction::None);
  // Remap clears the superseded in-flight Remove; a later steady-state minimize is preserved.
  set_wm_state(w, NormalState);
  set_hidden(w, false);
  set_wm_state(w, IconicState);
  arm_remap(w, TitleBar::System);
  publish_extents(w, 1);
  l0 = -1;
  EXPECT(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_destroy(w);
  sweep_dead_windows();

  // In-flight minimize during decoration remap must replay WM_CHANGE_STATE after remap.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  arm_remap(w, TitleBar::Custom);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  publish_extents(w, 22);
  l0 = -1;
  EXPECT(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  // Once WM_STATE settles the in-flight Add and later returns to NormalState, remap does not minimize.
  set_wm_state(w, IconicState);
  set_wm_state(w, NormalState);
  arm_remap(w, TitleBar::System);
  publish_extents(w, 1);
  EXPECT(!take_client_msg(w, change_state));
  window_destroy(w);
  sweep_dead_windows();

  // Reversing an in-flight minimize with window_restore before WM responds suppresses remap
  // minimize, clears minimize_in_flight, and preserves a later WM minimize across remap.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  arm_remap(w, TitleBar::Custom);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_restore(w);
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  EXPECT(w->minimize_in_flight == StateAction::None);
  publish_extents(w, 22);
  EXPECT(!take_client_msg(w, change_state));
  set_wm_state(w, IconicState);
  arm_remap(w, TitleBar::System);
  publish_extents(w, 1);
  l0 = -1;
  EXPECT(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_destroy(w);
  sweep_dead_windows();

  // Same reversal without an intervening remap: a later WM minimize still replays on remap.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  window_minimize(w);
  l0 = -1;
  REQUIRE(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_restore(w);
  l0 = -1;
  EXPECT(take_client_msg(w, active, &l0) && l0 == 1);
  EXPECT(w->minimize_in_flight == StateAction::None);
  set_wm_state(w, IconicState);
  arm_remap(w, TitleBar::Custom);
  publish_extents(w, 22);
  l0 = -1;
  EXPECT(take_client_msg(w, change_state, &l0) && l0 == IconicState);
  window_destroy(w);
  sweep_dead_windows();
}

ISOLATED_TEST(platform_x11_fullscreen) {
  if (!ready()) return;
  Peer wm;
  REQUIRE(wm.open());
  g.root = XCreateSimpleWindow(wm.dpy, DefaultRootWindow(wm.dpy), 0, 0, 800, 600, 0, 0, 0);
  XWindow manager = XCreateSimpleWindow(wm.dpy, g.root, 0, 0, 1, 1, 0, 0, 0);
  const Atom check = wm.atom("_NET_SUPPORTING_WM_CHECK"), supported = wm.atom("_NET_SUPPORTED"),
             move = wm.atom("_NET_WM_MOVERESIZE"), query = wm.atom("_NET_REQUEST_FRAME_EXTENTS"),
             extents = wm.atom("_NET_FRAME_EXTENTS"), state = wm.atom("_NET_WM_STATE"), fs = wm.atom("_NET_WM_STATE_FULLSCREEN"),
             horz = wm.atom("_NET_WM_STATE_MAXIMIZED_HORZ"), vert = wm.atom("_NET_WM_STATE_MAXIMIZED_VERT");
  XChangeProperty(wm.dpy, g.root, check, XA_WINDOW, 32, PropModeReplace, (unsigned char*)&manager, 1);
  XChangeProperty(wm.dpy, manager, check, XA_WINDOW, 32, PropModeReplace, (unsigned char*)&manager, 1);
  Atom caps[] = {move, query};
  XChangeProperty(wm.dpy, g.root, supported, XA_ATOM, 32, PropModeReplace, (unsigned char*)caps, 2);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);

  struct StateLog final : App {
    String seen, frames;
    void on_frame(Window* w) override { frames.append(window_frame(w).fullscreen ? 'F' : 'W'); }
    void on_event(Window* w, const Event& e) override {
      if (e.kind == EventKind::WindowState) {
        WindowFrame f = window_frame(w);
        seen.append(f.fullscreen ? 'F' : f.maximized ? 'M' : 'W');
      }
    }
  } app;
  auto take_fs = [&](Window* w, long action) {
    XSync(g.dpy, False);
    XEvent msg = {};
    while (XCheckTypedEvent(wm.dpy, kXClientMessage, &msg)) {
      if (msg.xclient.message_type == query) continue;
      const long* data = msg.xclient.data.l;
      return msg.xclient.window == w->xwin && msg.xclient.message_type == state && msg.xclient.format == 32 &&
             data[0] == action && (Atom)data[1] == fs && data[2] == 0 && data[3] == 1;
    }
    return false;
  };
  auto set_state = [&](Window* w, const Atom* list, int count) {
    if (count) XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)list, count);
    else XDeleteProperty(wm.dpy, w->xwin, state);
    XSync(wm.dpy, False);
    platform::pump();
  };

  Window* w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  app.seen.clear();

  window_set_fullscreen(w, true);
  EXPECT(take_fs(w, 1));
  EXPECT(!window_frame(w).fullscreen);  // not optimistic
  Atom only_fs[] = {fs};
  set_state(w, only_fs, 1);
  EXPECT(window_frame(w).fullscreen);
  EXPECT_EQ(app.seen.str(), Str("F"));

  // Repeat request sends ADD (1), never toggle (2).
  window_set_fullscreen(w, true);
  EXPECT(take_fs(w, 1));

  // Fullscreen on top of maximized hides maximized in WindowFrame until fullscreen exits.
  Atom max_and_fs[] = {horz, vert, fs};
  set_state(w, max_and_fs, 3);
  EXPECT(window_frame(w).fullscreen && !window_frame(w).maximized);
  EXPECT_EQ(app.seen.str(), Str("F"));  // unchanged WindowFrame: no spurious WindowState

  window_set_fullscreen(w, false);
  EXPECT(take_fs(w, 0));
  EXPECT(window_frame(w).fullscreen);  // not optimistic
  Atom only_max[] = {horz, vert};
  set_state(w, only_max, 2);
  EXPECT(!window_frame(w).fullscreen && window_frame(w).maximized);
  EXPECT_EQ(app.seen.str(), Str("FM"));
  set_state(w, nullptr, 0);
  EXPECT(!window_frame(w).fullscreen && !window_frame(w).maximized);
  EXPECT_EQ(app.seen.str(), Str("FMW"));
  window_destroy(w);
  sweep_dead_windows();

  // Pre-show deferral, reversal, and session-restored fullscreen before map.
  StateLog restored;
  w = window_create({.width = 320, .height = 180}, &restored);
  REQUIRE(w);
  XSync(g.dpy, False);
  XChangeProperty(wm.dpy, w->xwin, state, XA_ATOM, 32, PropModeReplace, (unsigned char*)only_fs, 1);
  XSync(wm.dpy, False);
  window_set_fullscreen(w, true);
  window_set_fullscreen(w, false);
  EXPECT(!take_fs(w, 0));
  window_show(w);
  EXPECT(take_fs(w, 0));  // last pre-map action wins
  EXPECT_EQ(restored.frames.str(), Str("F"));
  platform::pump();
  EXPECT_EQ(restored.seen.str(), Str("F"));
  window_destroy(w);
  sweep_dead_windows();

  // Decoration-retry remap preserves steady fullscreen and an in-flight exit-fullscreen REMOVE.
  w = window_create({.width = 320, .height = 180}, &app);
  REQUIRE(w);
  window_show(w);
  set_state(w, only_fs, 1);
  REQUIRE(window_frame(w).fullscreen);
  auto trigger_remap = [&](TitleBar bar, unsigned long top) {
    window_set_title_bar(w, bar);
    platform::pump();
    XSync(g.dpy, False);
    unsigned long sides[] = {1, 1, top, 1};
    XChangeProperty(wm.dpy, w->xwin, extents, XA_CARDINAL, 32, PropModeReplace, (unsigned char*)sides, 4);
    XSync(wm.dpy, False);
    platform::pump();
    XSync(g.dpy, False);
    platform::pump();
  };
  trigger_remap(TitleBar::Custom, 22);
  EXPECT(take_fs(w, 1));
  // In-flight REMOVE must replay as REMOVE across a remap, never ADD.
  window_set_fullscreen(w, false);
  REQUIRE(take_fs(w, 0));
  trigger_remap(TitleBar::System, 1);
  EXPECT(take_fs(w, 0));
  window_destroy(w);
  window_set_fullscreen(w, true);
  EXPECT(!take_fs(w, 1));
  sweep_dead_windows();
}

TEST(platform_x11_request_close) {
  if (!ready()) return;
  struct CloseLog final : App {
    u32 closes = 0;
    void on_frame(Window*) override {}
    void on_event(Window*, const Event& e) override {
      if (e.kind == EventKind::Close) ++closes;
    }
  } app;
  Window* w = window_create({.width = 200, .height = 120}, &app);
  REQUIRE(w);
  window_show(w);

  window_request_close(w);
  EXPECT_EQ(app.closes, 0);  // delivered after caller returns
  platform::pump();
  EXPECT_EQ(app.closes, 1);
  EXPECT(!w->dead);  // the app decides whether to destroy the window

  // Respects PostedHold: never fires during a nested pump inside a frame.
  {
    PostedHold hold;
    window_request_close(w);
    platform::pump();
    EXPECT_EQ(app.closes, 1);
  }
  platform::pump();
  EXPECT_EQ(app.closes, 2);

  // Destroying the window before the posted Close runs drops it cleanly.
  window_request_close(w);
  window_destroy(w);
  platform::pump();
  EXPECT_EQ(app.closes, 2);

  // Requesting close on an already-dead window is a no-op.
  window_request_close(w);
  platform::pump();
  EXPECT_EQ(app.closes, 2);
  sweep_dead_windows();
}

ISOLATED_TEST(platform_x11_show_system_menu) {
  if (!ready()) return;
  Peer wm;
  REQUIRE(wm.open());
  g.root = XCreateSimpleWindow(wm.dpy, DefaultRootWindow(wm.dpy), 0, 0, 800, 600, 0, 0, 0);
  XWindow manager = XCreateSimpleWindow(wm.dpy, g.root, 0, 0, 1, 1, 0, 0, 0);
  const Atom check = wm.atom("_NET_SUPPORTING_WM_CHECK"), supported = wm.atom("_NET_SUPPORTED"),
             move = wm.atom("_NET_WM_MOVERESIZE"), menu = wm.atom("_GTK_SHOW_WINDOW_MENU");
  XChangeProperty(wm.dpy, g.root, check, XA_WINDOW, 32, PropModeReplace, (unsigned char*)&manager, 1);
  XChangeProperty(wm.dpy, manager, check, XA_WINDOW, 32, PropModeReplace, (unsigned char*)&manager, 1);
  Atom with_menu[] = {move, menu};
  XChangeProperty(wm.dpy, g.root, supported, XA_ATOM, 32, PropModeReplace, (unsigned char*)with_menu, 2);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);

  auto take_menu = [&](Window* w, long* rx = nullptr, long* ry = nullptr) {
    XSync(g.dpy, False);
    XEvent msg = {};
    if (!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg)) return false;
    if (rx) *rx = msg.xclient.data.l[1];
    if (ry) *ry = msg.xclient.data.l[2];
    return msg.xclient.window == w->xwin && msg.xclient.message_type == menu && msg.xclient.format == 32 &&
           msg.xclient.data.l[0] == 0;
  };

  Recorder app;
  Window* w = window_create({.width = 200, .height = 120}, &app);
  REQUIRE(w);
  // Unshown window: no-op even when the WM advertises _GTK_SHOW_WINDOW_MENU.
  window_show_system_menu(w, {24.f, 16.f});
  EXPECT(!take_menu(w));

  window_show(w);
  XMoveWindow(wm.dpy, w->xwin, 120, 80);
  XSync(wm.dpy, False);
  w->scale = 2.0f;

  // WM without _GTK_SHOW_WINDOW_MENU in _NET_SUPPORTED: stays a no-op.
  XChangeProperty(wm.dpy, g.root, supported, XA_ATOM, 32, PropModeReplace, (unsigned char*)&move, 1);
  XSync(wm.dpy, False);
  window_show_system_menu(w, {24.f, 16.f});
  EXPECT(!take_menu(w));

  // WM advertising _GTK_SHOW_WINDOW_MENU: sends scaled client point translated to root px.
  XChangeProperty(wm.dpy, g.root, supported, XA_ATOM, 32, PropModeReplace, (unsigned char*)with_menu, 2);
  XSync(wm.dpy, False);
  window_show_system_menu(w, {24.f, 16.f});
  long rx = 0, ry = 0;
  EXPECT(take_menu(w, &rx, &ry));
  EXPECT_EQ(rx, 168);
  EXPECT_EQ(ry, 112);

  // Calling window_show_system_menu from MouseDown clears held buttons after XUngrabPointer.
  struct MenuOnDown final : App {
    u32 downs = 0;
    u32 ups = 0;
    void on_frame(Window*) override {}
    void on_event(Window* win, const Event& e) override {
      if (e.kind == EventKind::MouseDown) {
        ++downs;
        window_show_system_menu(win, e.pos);
      } else if (e.kind == EventKind::MouseUp) {
        ++ups;
      }
    }
  } menu_app;
  Window* mw = window_create({.width = 200, .height = 120}, &menu_app);
  REQUIRE(mw);
  window_show(mw);
  XMoveWindow(wm.dpy, mw->xwin, 120, 80);
  XSync(wm.dpy, False);
  mw->scale = 2.0f;
  XEvent press = {};
  press.xbutton.type = kXButtonPress;
  press.xbutton.display = g.dpy;
  press.xbutton.window = mw->xwin;
  press.xbutton.button = 3;  // MouseButton::Right
  press.xbutton.x = 48;
  press.xbutton.y = 32;
  handle(press);
  EXPECT_EQ(menu_app.downs, 1);
  rx = 0;
  ry = 0;
  EXPECT(take_menu(mw, &rx, &ry));
  EXPECT_EQ(rx, 168);
  EXPECT_EQ(ry, 112);
  EXPECT_EQ(mw->buttons, 0);
  XEvent release = press;
  release.xbutton.type = kXButtonRelease;
  handle(release);
  EXPECT_EQ(menu_app.ups, 0);

  // Stale _NET_SUPPORTED after the WM check window is gone: no-op (and buttons stay intact).
  XDestroyWindow(wm.dpy, manager);
  XSync(wm.dpy, False);
  window_show_system_menu(w, {10.f, 10.f});
  EXPECT(!take_menu(w));
  handle(press);
  EXPECT(!take_menu(mw));
  EXPECT_EQ(mw->buttons, button_bit(MouseButton::Right));
  handle(release);
  EXPECT_EQ(mw->buttons, 0);
  EXPECT_EQ(menu_app.ups, 1);
  window_destroy(mw);

  window_destroy(w);
  window_show_system_menu(w, {10.f, 10.f});
  EXPECT(!take_menu(w));
  sweep_dead_windows();
}

ISOLATED_TEST(platform_x11_show_system_menu_xi2) {
  if (!ready()) return;
  Peer wm;
  REQUIRE(wm.open());
  g.root = XCreateSimpleWindow(wm.dpy, DefaultRootWindow(wm.dpy), 0, 0, 800, 600, 0, 0, 0);
  XWindow manager = XCreateSimpleWindow(wm.dpy, g.root, 0, 0, 1, 1, 0, 0, 0);
  const Atom check = wm.atom("_NET_SUPPORTING_WM_CHECK"), supported = wm.atom("_NET_SUPPORTED"),
             menu = wm.atom("_GTK_SHOW_WINDOW_MENU");
  XChangeProperty(wm.dpy, g.root, check, XA_WINDOW, 32, PropModeReplace, (unsigned char*)&manager, 1);
  XChangeProperty(wm.dpy, manager, check, XA_WINDOW, 32, PropModeReplace, (unsigned char*)&manager, 1);
  XChangeProperty(wm.dpy, g.root, supported, XA_ATOM, 32, PropModeReplace, (unsigned char*)&menu, 1);
  XSelectInput(wm.dpy, g.root, SubstructureNotifyMask);
  XSync(wm.dpy, False);

  static Array<int>* ungrabbed = nullptr;
  Array<int> ungrab_log;
  ungrabbed = &ungrab_log;
  xi.devices.clear();
  xi.retired_sources.clear();
  xi.opcode = 131;
  xi.select = [](Display*, XWindow, XiEventMask*, int) -> int { return Success; };
  xi.ungrab_device = [](Display*, int deviceid, Time) -> int {
    if (ungrabbed) ungrabbed->push(deviceid);
    return Success;
  };
  xi.query = [](Display*, int, int* count) -> XiDeviceInfo* {
    static XiDeviceInfo sentinel = {};
    *count = 0;
    return &sentinel;
  };
  xi.release = [](XiDeviceInfo*) {};

  auto take_menu = [&](Window* w, long* rx = nullptr, long* ry = nullptr) {
    XSync(g.dpy, False);
    XEvent msg = {};
    if (!XCheckTypedEvent(wm.dpy, kXClientMessage, &msg)) return false;
    if (rx) *rx = msg.xclient.data.l[1];
    if (ry) *ry = msg.xclient.data.l[2];
    return msg.xclient.window == w->xwin && msg.xclient.message_type == menu && msg.xclient.format == 32 &&
           msg.xclient.data.l[0] == 0;
  };

  auto make_xi_press = [](Window* w, int master, int source, int button, double x, double y) {
    XiDeviceEvent e = {};
    e.evtype = XI_ButtonPress;
    e.event = w->xwin;
    e.deviceid = master;
    e.sourceid = source;
    e.detail = button;
    e.event_x = x;
    e.event_y = y;
    return e;
  };

  // 1) Held XI2 mouse buttons (chorded on same master) + deferred xi_select_pending after tablet unplug.
  xi.devices.push({.source = 9, .eraser = true});
  XiRecorder app;
  Window* w = window_create({.width = 200, .height = 120}, &app);
  REQUIRE(w);
  window_show(w);
  XMoveWindow(wm.dpy, w->xwin, 120, 80);
  XSync(wm.dpy, False);
  w->scale = 2.0f;
  REQUIRE(w->xi_events);

  auto right_down = make_xi_press(w, 2, 10, 3, 48.0, 32.0);
  auto left_down = make_xi_press(w, 2, 10, 1, 48.0, 32.0);
  xi_dispatch(XI_ButtonPress, &right_down);
  xi_dispatch(XI_ButtonPress, &left_down);
  const u8 chord = (u8)(button_bit(MouseButton::Right) | button_bit(MouseButton::Left));
  REQUIRE_EQ(w->buttons, chord);
  REQUIRE_EQ(w->xi_buttons, chord);
  REQUIRE_EQ(w->mouse_master[(u32)MouseButton::Right], 2);
  REQUIRE_EQ(w->mouse_master[(u32)MouseButton::Left], 2);

  // Unplug tablet while buttons are held: transition back to core is deferred in xi_select_pending.
  xi.devices.clear();
  xi_select(w);
  REQUIRE(w->xi_events);
  REQUIRE(w->xi_select_pending);

  app.input.clear();
  ungrab_log.clear();
  window_show_system_menu(w, {24.f, 16.f});

  long rx = 0, ry = 0;
  EXPECT(take_menu(w, &rx, &ry));
  EXPECT_EQ(rx, 168);
  EXPECT_EQ(ry, 112);
  // Deduplicated XI2 master ungrab for the chorded buttons.
  REQUIRE_EQ(ungrab_log.len, 1);
  EXPECT_EQ(ungrab_log[0], 2);
  EXPECT_EQ(w->buttons, 0);
  EXPECT_EQ(w->xi_buttons, 0);
  EXPECT_EQ(w->mouse_master[(u32)MouseButton::Right], 0);
  EXPECT_EQ(w->mouse_master[(u32)MouseButton::Left], 0);
  EXPECT_EQ(w->mouse_source[(u32)MouseButton::Right], 0);
  EXPECT_EQ(w->mouse_source[(u32)MouseButton::Left], 0);
  EXPECT(!w->xi_select_pending);
  EXPECT(!w->xi_events);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseCancel), 1);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseUp), 0);

  // Subsequent core mouse events must NOT be dropped by xi_core_ignored().
  unsigned long core_serial = NextRequest(g.dpy);
  EXPECT(!xi_core_ignored(w, 0));
  EXPECT(!xi_core_ignored(w, core_serial));
  app.input.clear();
  XEvent core_press = {};
  core_press.xbutton.type = kXButtonPress;
  core_press.xbutton.display = g.dpy;
  core_press.xbutton.window = w->xwin;
  core_press.xbutton.serial = core_serial;
  core_press.xbutton.button = 1;
  core_press.xbutton.x = 20;
  core_press.xbutton.y = 14;
  handle(core_press);
  XEvent core_release = core_press;
  core_release.xbutton.type = kXButtonRelease;
  handle(core_release);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseDown), 1);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseUp), 1);
  EXPECT_EQ(w->buttons, 0);

  // 2) Calling window_show_system_menu from a pen MouseDown ungrabs the pen master,
  // cancels the pen contact, flushes xi_select_pending, and restores core mouse delivery.
  struct PenMenuApp final : App {
    Array<Event> input;
    void on_frame(Window*) override {}
    void on_event(Window* win, const Event& e) override {
      input.push(e);
      if (e.kind == EventKind::MouseDown && e.pointer.type == PointerType::Pen) {
        xi.devices.clear();
        xi_select(win);
        window_show_system_menu(win, e.pos);
      }
    }
  } pen_app;
  xi.devices.push({.source = 9, .eraser = true});
  Window* pw = window_create({.width = 200, .height = 120}, &pen_app);
  REQUIRE(pw);
  window_show(pw);
  XMoveWindow(wm.dpy, pw->xwin, 120, 80);
  XSync(wm.dpy, False);
  pw->scale = 2.0f;
  REQUIRE(pw->xi_events);

  ungrab_log.clear();
  auto pen_down = make_xi_press(pw, 4, 9, 1, 48.0, 32.0);
  xi_dispatch(XI_ButtonPress, &pen_down);
  rx = 0;
  ry = 0;
  EXPECT(take_menu(pw, &rx, &ry));
  EXPECT_EQ(rx, 168);
  EXPECT_EQ(ry, 112);
  REQUIRE_EQ(ungrab_log.len, 1);
  EXPECT_EQ(ungrab_log[0], 4);
  EXPECT(pw->contacts.empty());
  EXPECT(pw->hover_pens.empty());
  EXPECT_EQ(pw->buttons, 0);
  EXPECT_EQ(pw->xi_buttons, 0);
  EXPECT(!pw->xi_select_pending);
  EXPECT(!pw->xi_events);
  EXPECT_EQ(count_event_kind(pen_app.input, EventKind::MouseCancel), 1);
  EXPECT_EQ(count_event_kind(pen_app.input, EventKind::MouseLeave), 1);
  EXPECT(!xi_core_ignored(pw, NextRequest(g.dpy)));

  // 3) Reentrant destroy + sweep during MouseCancel skips _GTK_SHOW_WINDOW_MENU without UAF.
  struct DestroyOnCancel final : App {
    u32 cancels = 0;
    void on_frame(Window*) override {}
    void on_event(Window* win, const Event& e) override {
      if (e.kind == EventKind::MouseCancel) {
        ++cancels;
        window_destroy(win);
        sweep_dead_windows();
      }
    }
  } destroy_app;
  xi.devices.push({.source = 9, .eraser = true});
  Window* dw = window_create({.width = 200, .height = 120}, &destroy_app);
  REQUIRE(dw);
  window_show(dw);
  REQUIRE(dw->xi_events);
  auto dpress = make_xi_press(dw, 2, 10, 3, 20.0, 12.0);
  xi_dispatch(XI_ButtonPress, &dpress);
  REQUIRE_EQ(dw->xi_buttons, button_bit(MouseButton::Right));
  ungrab_log.clear();
  window_show_system_menu(dw, {10.f, 6.f});
  EXPECT_EQ(destroy_app.cancels, 1);
  REQUIRE_EQ(ungrab_log.len, 1);
  EXPECT_EQ(ungrab_log[0], 2);
  XSync(g.dpy, False);
  XEvent stray = {};
  EXPECT(!XCheckTypedEvent(wm.dpy, kXClientMessage, &stray));

  window_destroy(pw);
  window_destroy(w);
  sweep_dead_windows();
  xi.devices.clear();
  ungrabbed = nullptr;
}

ISOLATED_TEST(platform_x11_minimize_cancels_xi2_and_drag) {
  if (!ready()) return;
  static Array<int>* ungrabbed = nullptr;
  Array<int> ungrab_log;
  ungrabbed = &ungrab_log;
  xi.devices.clear();
  xi.retired_sources.clear();
  xi.opcode = 131;
  xi.select = [](Display*, XWindow, XiEventMask*, int) -> int { return Success; };
  xi.ungrab_device = [](Display*, int deviceid, Time) -> int {
    if (ungrabbed) ungrabbed->push(deviceid);
    return Success;
  };
  xi.query = [](Display*, int, int* count) -> XiDeviceInfo* {
    static XiDeviceInfo sentinel = {};
    *count = 0;
    return &sentinel;
  };
  xi.release = [](XiDeviceInfo*) {};

  auto make_xi_event = [](Window* w, int evtype, int master, int source, int button, double x, double y) {
    XiDeviceEvent e = {};
    e.evtype = evtype;
    e.event = w->xwin;
    e.deviceid = master;
    e.sourceid = source;
    e.detail = button;
    e.event_x = x;
    e.event_y = y;
    return e;
  };

  // Compositing WM minimizes via _NET_WM_STATE_HIDDEN without sending UnmapNotify:
  // held XI2 button, pen contact, hover pen, and deferred xi_select_pending must all clear.
  xi.devices.push({.source = 9, .eraser = true});
  xi.devices.push({.source = 11, .eraser = true});
  XiRecorder app;
  Window* w = window_create({.width = 200, .height = 120}, &app);
  REQUIRE(w);
  window_show(w);
  REQUIRE(w->xi_events);
  REQUIRE(window_visible(w));

  auto mouse_down = make_xi_event(w, XI_ButtonPress, 2, 10, 1, 20.0, 20.0);
  xi_dispatch(XI_ButtonPress, &mouse_down);
  auto pen_down = make_xi_event(w, XI_ButtonPress, 4, 9, 1, 30.0, 30.0);
  xi_dispatch(XI_ButtonPress, &pen_down);
  auto pen_hover = make_xi_event(w, XI_Motion, 4, 11, 0, 40.0, 40.0);
  xi_dispatch(XI_Motion, &pen_hover);
  REQUIRE_EQ(w->buttons, button_bit(MouseButton::Left));
  REQUIRE_EQ(w->xi_buttons, button_bit(MouseButton::Left));
  REQUIRE_EQ(w->contacts.len, 1);
  REQUIRE(!w->hover_pens.empty());

  xi.devices.clear();
  xi_select(w);
  REQUIRE(w->xi_events);
  REQUIRE(w->xi_select_pending);

  app.input.clear();
  app.all.clear();
  ungrab_log.clear();
  apply_window_state(w, false, false, true, false);

  EXPECT(w->minimized);
  EXPECT(!window_visible(w));
  EXPECT_EQ(ungrab_log.len, 2);
  EXPECT_EQ(w->buttons, 0);
  EXPECT_EQ(w->xi_buttons, 0);
  EXPECT(w->contacts.empty());
  EXPECT(w->hover_pens.empty());
  EXPECT(!w->xi_select_pending);
  EXPECT(!w->xi_events);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseCancel), 2);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseLeave), 2);
  EXPECT_EQ(count_event_kind(app.all, EventKind::WindowState), 1);
  EXPECT_EQ(count_event_kind(app.all, EventKind::Visibility), 1);
  EXPECT(!xi_core_ignored(w, NextRequest(g.dpy)));

  // Follow-up UnmapNotify on a non-compositing WM must not emit duplicate cancel or visibility.
  app.input.clear();
  app.all.clear();
  XEvent unmap = {};
  unmap.type = kXUnmapNotify;
  unmap.xany.display = g.dpy;
  unmap.xunmap.event = w->xwin;
  unmap.xunmap.window = w->xwin;
  handle(unmap);
  EXPECT_EQ(count_event_kind(app.input, EventKind::MouseCancel), 0);
  EXPECT_EQ(count_event_kind(app.all, EventKind::Visibility), 0);

  // Active XDND drag on a compositing-WM minimize sends XdndLeave, releases the XI2 grab,
  // flushes deferred xi_select_pending, clears hover, and posts DragResult{DropNone}.
  {
    PrivateClipboard clip;
    REQUIRE(clip.ok);
    Peer target_peer;
    REQUIRE(target_peer.open());
    XWindow target = XCreateSimpleWindow(target_peer.dpy, DefaultRootWindow(target_peer.dpy), 0, 0, 16, 16, 0, 0, 0);
    XSync(target_peer.dpy, False);
    xi.grab_device = [](Display*, int, XWindow, Time, XCursor, int, int, Bool, XiEventMask*) -> int { return XIGrabSuccess; };
    xi.devices.push({.source = 9, .eraser = true});
    xi.devices.push({.source = 11, .eraser = true});
    XiRecorder drag_app;
    Window* drag_w = window_create({.width = 200, .height = 120}, &drag_app);
    REQUIRE(drag_w);
    window_show(drag_w);
    REQUIRE(drag_w->xi_events);

    auto drag_press = make_xi_event(drag_w, XI_ButtonPress, 4, 9, 1, 20.0, 20.0);
    xi_dispatch(XI_ButtonPress, &drag_press);
    auto drag_hover = make_xi_event(drag_w, XI_Motion, 4, 11, 0, 36.0, 24.0);
    xi_dispatch(XI_Motion, &drag_hover);
    bool drag_done = false;
    DragResult drag_res = {.effect = DropCopy, .delete_source = true};
    REQUIRE(drag_start(drag_w, {.data = {.text = "minimize drag"}, .effects = DropCopy}, [&](const DragResult& r) {
      drag_done = true;
      drag_res = r;
    }));
    REQUIRE(drag.active);
    REQUIRE_EQ(drag.grab, drag_w->xwin);
    REQUIRE_EQ(drag.xi_grab_device, 4);
    drag.target = drag.dest = target;

    xi.devices.clear();
    xi_select(drag_w);
    REQUIRE(drag_w->xi_events);
    REQUIRE(drag_w->xi_select_pending);

    drag_app.input.clear();
    drag_app.all.clear();
    ungrab_log.clear();
    apply_window_state(drag_w, false, false, true, false);

    EXPECT(drag_w->minimized);
    EXPECT(!window_visible(drag_w));
    EXPECT(!drag.active);
    EXPECT_EQ(drag.target, (XWindow)0);
    REQUIRE_EQ(ungrab_log.len, 1);
    EXPECT_EQ(ungrab_log[0], 4);
    EXPECT(!drag_w->xi_select_pending);
    EXPECT(!drag_w->xi_events);
    EXPECT(drag_w->hover_pens.empty());
    EXPECT_EQ(count_event_kind(drag_app.input, EventKind::MouseLeave), 2);
    EXPECT_EQ(count_event_kind(drag_app.all, EventKind::WindowState), 1);
    EXPECT_EQ(count_event_kind(drag_app.all, EventKind::Visibility), 1);
    EXPECT(!drag_done);
    run_posted();
    EXPECT(drag_done);
    EXPECT_EQ(drag_res.effect, DropNone);
    EXPECT(!drag_res.delete_source);

    XSync(g.dpy, False);
    XSync(target_peer.dpy, False);
    XEvent leave_ev = {};
    REQUIRE(XCheckTypedWindowEvent(target_peer.dpy, target, kXClientMessage, &leave_ev));
    EXPECT_EQ(leave_ev.xclient.message_type, target_peer.atom("XdndLeave"));
    EXPECT_EQ((XWindow)leave_ev.xclient.data.l[0], g.helper);

    XDestroyWindow(target_peer.dpy, target);
    XSync(target_peer.dpy, False);
    window_destroy(drag_w);
    sweep_dead_windows();
  }

  // Reentrant destroy + sweep inside MouseCancel during compositing-WM minimize must not UAF.
  struct DestroyOnMinimizeCancel final : App {
    u32 cancels = 0;
    u32 states = 0;
    u32 vis = 0;
    void on_frame(Window*) override {}
    void on_event(Window* win, const Event& e) override {
      if (e.kind == EventKind::MouseCancel) {
        ++cancels;
        window_destroy(win);
        sweep_dead_windows();
      } else if (e.kind == EventKind::WindowState) {
        ++states;
      } else if (e.kind == EventKind::Visibility) {
        ++vis;
      }
    }
  } destroy_app;
  xi.devices.push({.source = 9, .eraser = true});
  Window* dw = window_create({.width = 200, .height = 120}, &destroy_app);
  REQUIRE(dw);
  window_show(dw);
  auto dpress = make_xi_event(dw, XI_ButtonPress, 2, 10, 1, 16.0, 16.0);
  xi_dispatch(XI_ButtonPress, &dpress);
  apply_window_state(dw, false, false, true, false);
  EXPECT_EQ(destroy_app.cancels, 1);
  EXPECT_EQ(destroy_app.states, 0);
  EXPECT_EQ(destroy_app.vis, 0);

  window_destroy(w);
  sweep_dead_windows();
  xi.devices.clear();
  ungrabbed = nullptr;
}

ISOLATED_TEST(platform_x11_minimize_reentrant_property_notify) {
  if (!ready()) return;
  Peer wm;
  REQUIRE(wm.open());
  xi.devices.clear();
  xi.retired_sources.clear();
  xi.opcode = 131;
  xi.select = [](Display*, XWindow, XiEventMask*, int) -> int { return Success; };
  xi.ungrab_device = [](Display*, int, Time) -> int { return Success; };
  xi.query = [](Display*, int, int* count) -> XiDeviceInfo* {
    static XiDeviceInfo sentinel = {};
    *count = 0;
    return &sentinel;
  };
  xi.release = [](XiDeviceInfo*) {};

  const Atom net_state = wm.atom("_NET_WM_STATE"), hidden = wm.atom("_NET_WM_STATE_HIDDEN"), wm_state = wm.atom("WM_STATE"),
             horz = wm.atom("_NET_WM_STATE_MAXIMIZED_HORZ"), vert = wm.atom("_NET_WM_STATE_MAXIMIZED_VERT");
  auto make_xi_event = [](Window* w, int evtype, int master, int source, int button, double x, double y) {
    XiDeviceEvent e = {};
    e.evtype = evtype;
    e.event = w->xwin;
    e.deviceid = master;
    e.sourceid = source;
    e.detail = button;
    e.event_x = x;
    e.event_y = y;
    return e;
  };
  auto queue_minimize_pair = [&](Window* w) {
    XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&hidden, 1);
    unsigned long iconic[2] = {IconicState, 0};
    XChangeProperty(wm.dpy, w->xwin, wm_state, wm_state, 32, PropModeReplace, (unsigned char*)iconic, 2);
    XSync(wm.dpy, False);
    XSync(g.dpy, False);
  };

  // 1) Reentrant PropertyNotify(WM_STATE = IconicState) pumped inside MouseCancel must not drop
  // xi_hover_leave / MouseLeave, WindowState, or Visibility.
  {
    struct PumpOnCancel final : App {
      bool pumped = false;
      u32 cancels = 0, leaves = 0, states = 0, vis = 0;
      WindowFrame last_frame;
      bool last_visible = true;
      void on_frame(Window*) override {}
      void on_event(Window* win, const Event& e) override {
        if (e.kind == EventKind::MouseCancel) {
          ++cancels;
          if (!pumped) {
            pumped = true;
            drain_events();
          }
        } else if (e.kind == EventKind::MouseLeave) {
          ++leaves;
        } else if (e.kind == EventKind::WindowState) {
          ++states;
          last_frame = window_frame(win);
        } else if (e.kind == EventKind::Visibility) {
          ++vis;
          last_visible = window_visible(win);
        }
      }
    } app;
    xi.devices.clear();
    xi.devices.push({.source = 9, .eraser = true});
    xi.devices.push({.source = 11, .eraser = true});
    Window* w = window_create({.width = 200, .height = 120}, &app);
    REQUIRE(w);
    window_show(w);
    drain_events();
    app.states = app.vis = app.cancels = app.leaves = 0;

    auto mouse_down = make_xi_event(w, XI_ButtonPress, 2, 10, 1, 20.0, 20.0);
    xi_dispatch(XI_ButtonPress, &mouse_down);
    auto pen_down = make_xi_event(w, XI_ButtonPress, 4, 9, 1, 30.0, 30.0);
    xi_dispatch(XI_ButtonPress, &pen_down);
    auto pen_hover = make_xi_event(w, XI_Motion, 4, 11, 0, 40.0, 40.0);
    xi_dispatch(XI_Motion, &pen_hover);
    REQUIRE_EQ(w->buttons, button_bit(MouseButton::Left));
    REQUIRE_EQ(w->contacts.len, 1);
    REQUIRE_EQ(w->hover_pens.len, 2);

    queue_minimize_pair(w);
    drain_events();

    EXPECT(app.pumped);
    EXPECT(w->minimized);
    EXPECT(!window_visible(w));
    EXPECT_EQ(w->buttons, 0);
    EXPECT(w->contacts.empty());
    EXPECT(w->hover_pens.empty());
    EXPECT_EQ(app.cancels, 2u);
    EXPECT_EQ(app.leaves, 2u);
    EXPECT_EQ(app.states, 1u);
    EXPECT_EQ(app.vis, 1u);
    EXPECT(app.last_frame.minimized);
    EXPECT(!app.last_visible);

    window_destroy(w);
    sweep_dead_windows();
  }

  // 2) Reentrant PropertyNotify(WM_STATE = IconicState) pumped inside WindowState must not drop
  // Visibility or duplicate WindowState.
  {
    struct PumpOnState final : App {
      bool pumped = false;
      u32 states = 0, vis = 0;
      WindowFrame last_frame;
      bool last_visible = true;
      void on_frame(Window*) override {}
      void on_event(Window* win, const Event& e) override {
        if (e.kind == EventKind::WindowState) {
          ++states;
          last_frame = window_frame(win);
          if (!pumped) {
            pumped = true;
            drain_events();
          }
        } else if (e.kind == EventKind::Visibility) {
          ++vis;
          last_visible = window_visible(win);
        }
      }
    } app;
    xi.devices.clear();
    Window* w = window_create({.width = 200, .height = 120}, &app);
    REQUIRE(w);
    window_show(w);
    drain_events();
    app.states = app.vis = 0;

    queue_minimize_pair(w);
    drain_events();

    EXPECT(app.pumped);
    EXPECT(w->minimized);
    EXPECT(!window_visible(w));
    EXPECT_EQ(app.states, 1u);
    EXPECT_EQ(app.vis, 1u);
    EXPECT(app.last_frame.minimized);
    EXPECT(!app.last_visible);

    window_destroy(w);
    sweep_dead_windows();
  }

  // 3) Reentrant unminimize inside MouseCancel must skip stale xi_hover_leave and emit only the
  // real final state transitions (none for plain unminimize, WindowState for unminimize+maximize).
  {
    struct UnminimizeOnCancel final : App {
      Display* wm_dpy = nullptr;
      Atom net_state = 0;
      Atom max_axes[2] = {};
      bool also_maximize = false;
      bool pumped = false;
      u32 cancels = 0, leaves = 0, states = 0, vis = 0;
      WindowFrame last_frame;
      void on_frame(Window*) override {}
      void on_event(Window* win, const Event& e) override {
        if (e.kind == EventKind::MouseCancel) {
          ++cancels;
          if (!pumped) {
            pumped = true;
            if (also_maximize)
              XChangeProperty(wm_dpy, win->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)max_axes, 2);
            else XDeleteProperty(wm_dpy, win->xwin, net_state);
            XSync(wm_dpy, False);
            XSync(g.dpy, False);
            drain_events();
          }
        } else if (e.kind == EventKind::MouseLeave) {
          ++leaves;
        } else if (e.kind == EventKind::WindowState) {
          ++states;
          last_frame = window_frame(win);
        } else if (e.kind == EventKind::Visibility) {
          ++vis;
        }
      }
    };

    for (int mode = 0; mode < 2; ++mode) {
      UnminimizeOnCancel app;
      app.wm_dpy = wm.dpy;
      app.net_state = net_state;
      app.max_axes[0] = horz;
      app.max_axes[1] = vert;
      app.also_maximize = mode == 1;

      xi.devices.clear();
      xi.devices.push({.source = 11, .eraser = true});
      Window* w = window_create({.width = 200, .height = 120}, &app);
      REQUIRE(w);
      window_show(w);
      drain_events();
      app.states = app.vis = app.cancels = app.leaves = 0;

      auto mouse_down = make_xi_event(w, XI_ButtonPress, 2, 10, 1, 20.0, 20.0);
      xi_dispatch(XI_ButtonPress, &mouse_down);
      auto pen_hover = make_xi_event(w, XI_Motion, 4, 11, 0, 40.0, 40.0);
      xi_dispatch(XI_Motion, &pen_hover);
      REQUIRE_EQ(w->buttons, button_bit(MouseButton::Left));
      REQUIRE_EQ(w->hover_pens.len, 1);

      XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&hidden, 1);
      XSync(wm.dpy, False);
      XSync(g.dpy, False);
      drain_events();

      EXPECT(app.pumped);
      EXPECT(!w->minimized);
      EXPECT(window_visible(w));
      EXPECT_EQ(w->hover_pens.len, 1);
      EXPECT_EQ(app.cancels, 1u);
      EXPECT_EQ(app.leaves, 0u);
      EXPECT_EQ(app.vis, 0u);
      if (mode == 0) {
        EXPECT_EQ(app.states, 0u);
      } else {
        EXPECT_EQ(app.states, 1u);
        EXPECT(app.last_frame.maximized && !app.last_frame.minimized);
      }

      window_destroy(w);
      sweep_dead_windows();
    }
  }

  // 4) Reentrant unminimize inside WindowState emits both WindowState transitions in order,
  // emits no bogus Visibility transition when visibility never left true, and keeps future
  // minimize/unminimize transitions exact.
  {
    struct UnminimizeOnState final : App {
      Display* wm_dpy = nullptr;
      Atom net_state = 0;
      bool pumped = false;
      String seen;
      u32 vis = 0;
      bool last_visible = true;
      void on_frame(Window*) override {}
      void on_event(Window* win, const Event& e) override {
        if (e.kind == EventKind::WindowState) {
          seen.append(window_frame(win).minimized ? 'm' : 'n');
          if (!pumped) {
            pumped = true;
            XDeleteProperty(wm_dpy, win->xwin, net_state);
            XSync(wm_dpy, False);
            XSync(g.dpy, False);
            drain_events();
          }
        } else if (e.kind == EventKind::Visibility) {
          ++vis;
          last_visible = window_visible(win);
        }
      }
    } app;
    app.wm_dpy = wm.dpy;
    app.net_state = net_state;
    xi.devices.clear();
    Window* w = window_create({.width = 200, .height = 120}, &app);
    REQUIRE(w);
    window_show(w);
    drain_events();
    app.seen.clear();
    app.vis = 0;

    XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&hidden, 1);
    XSync(wm.dpy, False);
    XSync(g.dpy, False);
    drain_events();

    EXPECT(app.pumped);
    EXPECT(!w->minimized);
    EXPECT(window_visible(w));
    EXPECT_EQ(app.seen.str(), Str("mn"));
    EXPECT_EQ(app.vis, 0u);

    // Subsequent normal minimize and restore still emit exact WindowState + Visibility transitions.
    XChangeProperty(wm.dpy, w->xwin, net_state, XA_ATOM, 32, PropModeReplace, (unsigned char*)&hidden, 1);
    XSync(wm.dpy, False);
    XSync(g.dpy, False);
    drain_events();
    EXPECT_EQ(app.seen.str(), Str("mnm"));
    EXPECT_EQ(app.vis, 1u);
    EXPECT(!app.last_visible);

    XDeleteProperty(wm.dpy, w->xwin, net_state);
    XSync(wm.dpy, False);
    XSync(g.dpy, False);
    drain_events();
    EXPECT_EQ(app.seen.str(), Str("mnmn"));
    EXPECT_EQ(app.vis, 2u);
    EXPECT(app.last_visible);

    window_destroy(w);
    sweep_dead_windows();
  }

  xi.devices.clear();
}

TEST(platform_x11_clear_window_title) {
  if (!ready()) return;
  Recorder app;
  Window* w = window_create({.title = "old title", .width = 100, .height = 100}, &app);
  REQUIRE(w);
  window_set_title(w, Str{});
  auto expect_empty = [w](Atom property, Atom encoding) {
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, after = 0;
    unsigned char* data = nullptr;
    EXPECT_EQ(XGetWindowProperty(g.dpy, w->xwin, property, 0, 64, False, AnyPropertyType, &type, &format, &count, &after, &data),
              Success);
    EXPECT(type == encoding && format == 8 && count == 0 && after == 0);
    if (data) XFree(data);
  };
  expect_empty(g.net_wm_name, g.utf8_string);
  expect_empty(XA_WM_NAME, XA_STRING);
  window_destroy(w);
  sweep_dead_windows();
}

// The frame's variant goes to the window manager as _GTK_THEME_VARIANT, set by the first
// window_set_chrome (until then the window manager picks).
TEST(platform_x11_window_chrome) {
  if (!ready()) return;
  Recorder app;
  Window* w = window_create({.title = "inkwell chrome test", .width = 100, .height = 100}, &app);
  REQUIRE(w);
  auto variant = [w] {
    String s;
    Atom type = 0;
    int format = 0;
    unsigned long count = 0, after = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(g.dpy, w->xwin, g.gtk_theme_variant, 0, 64, False, AnyPropertyType, &type, &format, &count, &after,
                           &data) == Success &&
        data) {
      s.append(Str((const char*)data, count));
      XFree(data);
    }
    return s;
  };
  EXPECT_EQ(variant().str(), "");
  window_set_chrome(w, {.caption = rgb(0xFFFFFF), .text = rgb(0x0A0A0A)});
  EXPECT_EQ(variant().str(), "light");
  window_set_chrome(w, {.dark = true, .caption = rgb(0x0A0A0A), .text = rgb(0xFAFAFA)});
  EXPECT_EQ(variant().str(), "dark");
  EXPECT(w->chrome.dark && w->chrome.caption == rgb(0x0A0A0A));
  window_destroy(w);
  sweep_dead_windows();
}

TEST(platform_x11_preedit_callbacks) {
  if (!ready()) return;
  Recorder app;
  Window* w = window_create({.title = "inkwell xim test", .width = 100, .height = 100}, &app);
  REQUIRE(w);
  w->shown = true;
  XPointer client = (XPointer)w;
  preedit_start(nullptr, client, nullptr);
  // Two characters typed (underlined), then the second becomes the target clause.
  char mb[] = "\xE3\x81\x8B\xE3\x81\xAA";  // in the locale's encoding (UTF-8)
  XIMFeedback fb[2] = {XIMUnderline, XIMUnderline};
  XIMText text = {};
  text.length = 2;
  text.feedback = fb;
  text.encoding_is_wchar = False;
  text.string.multi_byte = mb;
  XIMPreeditDrawCallbackStruct draw = {2, 0, 0, &text};
  preedit_draw(nullptr, client, (XPointer)&draw);
  REQUIRE_EQ(app.events.len, 2);
  EXPECT(app.events[0].kind == EventKind::CompositionStart);
  EXPECT(app.events[1].kind == EventKind::CompositionUpdate && app.events[1].text.str() == "\xE3\x81\x8B\xE3\x81\xAA");
  EXPECT_EQ(app.events[1].caret, 6);
  XIMFeedback rev[1] = {XIMReverse};
  XIMText highlight = {};
  highlight.length = 1;
  highlight.feedback = rev;
  XIMPreeditDrawCallbackStruct draw2 = {2, 1, 0, &highlight};
  preedit_draw(nullptr, client, (XPointer)&draw2);
  REQUIRE_EQ(app.events.len, 3);
  REQUIRE_EQ(app.events[2].segments.len, 2);
  EXPECT(app.events[2].segments[1].style == ImeStyle::Target);
  XIMPreeditCaretCallbackStruct caret = {0, XIMBackwardChar, XIMIsPrimary};
  preedit_caret(nullptr, client, (XPointer)&caret);
  EXPECT_EQ(caret.position, 1);
  REQUIRE_EQ(app.events.len, 4);
  EXPECT_EQ(app.events[3].caret, 3);
  // Finishing commits the preedit: End, then the text.
  window_ime_finish(w, true);
  REQUIRE_EQ(app.events.len, 7);
  EXPECT(app.events[4].kind == EventKind::CompositionEnd);
  EXPECT(app.events[5].kind == EventKind::Text && app.events[5].text.str() == "\xE3\x81\x8B");
  preedit_done(nullptr, client, nullptr);  // the input method's own end afterwards: nothing more
  EXPECT_EQ(app.events.len, 7);
  window_destroy(w);
  sweep_dead_windows();
}

// Control, Alt, and Super key presses emit KeyDown only (no committed Text), while plain keys,
// Shift, and AltGr (Mod5 / Level 3) still emit Text. Checked both without and with an XIC.
TEST(platform_x11_key_modifier_text) {
  if (!ready()) return;
  KeyCode kc_d = XKeysymToKeycode(g.dpy, XK_d);
  KeyCode kc_a = XKeysymToKeycode(g.dpy, XK_a);
  KeyCode kc_1 = XKeysymToKeycode(g.dpy, XK_1);
  REQUIRE(kc_d != 0 && kc_a != 0 && kc_1 != 0);
  KeyCode kc_lvl3 = XKeysymToKeycode(g.dpy, XK_brokenbar);

  auto lookup_key = [&](KeyCode kc) -> Key {
    XKeyEvent ev = {};
    ev.display = g.dpy;
    ev.keycode = kc;
    return map_keysym(XLookupKeysym(&ev, 0));
  };
  Key key_d = lookup_key(kc_d);
  Key key_a = lookup_key(kc_a);
  Key key_1 = lookup_key(kc_1);

  Recorder app;
  Window* w = window_create({.title = "inkwell key mod test", .width = 100, .height = 100}, &app);
  REQUIRE(w);
  w->shown = true;

  auto press = [&](KeyCode kc, unsigned state) {
    app.events.clear();
    XKeyEvent ev = {};
    ev.type = kXKeyPress;
    ev.display = g.dpy;
    ev.window = w->xwin;
    ev.root = g.root;
    ev.keycode = kc;
    ev.state = state;
    key_event(w, ev, true);
    ev.type = kXKeyRelease;
    key_event(w, ev, false);
  };

  auto check_no_text = [&](KeyCode kc, unsigned state, Key expected_key, u8 expected_mods) {
    press(kc, state);
    REQUIRE_EQ(app.events.len, 2);
    EXPECT(app.events[0].kind == EventKind::KeyDown);
    EXPECT(app.events[0].key == expected_key);
    EXPECT_EQ(app.events[0].mods, expected_mods);
    EXPECT(app.events[1].kind == EventKind::KeyUp);
  };

  auto check_text = [&](KeyCode kc, unsigned state, Key expected_key, u8 expected_mods, Str expected_text, u32 expected_cp) {
    press(kc, state);
    REQUIRE_EQ(app.events.len, 3);
    EXPECT(app.events[0].kind == EventKind::KeyDown);
    EXPECT(app.events[0].key == expected_key);
    EXPECT_EQ(app.events[0].mods, expected_mods);
    EXPECT(app.events[1].kind == EventKind::Text);
    EXPECT_EQ(app.events[1].mods, expected_mods);
    EXPECT(app.events[1].text.str() == expected_text);
    EXPECT_EQ(app.events[1].codepoint, expected_cp);
    EXPECT(app.events[2].kind == EventKind::KeyUp);
  };

  auto lookup_live_cps = [&](KeyCode kc, unsigned state, Array<u32>& out) -> bool {
    out.clear();
    XKeyEvent ev = {};
    ev.type = kXKeyPress;
    ev.display = g.dpy;
    ev.window = w->xwin;
    ev.root = g.root;
    ev.keycode = kc;
    ev.state = state;
    char buf[64];
    KeySym sym = 0;
    ArenaScope scope(scratch());
    Str raw;
    if (w->ic) {
      Status status = 0;
      int n = Xutf8LookupString(w->ic, &ev, buf, (int)sizeof buf, &sym, &status);
      if (status == XLookupNone) {
        if (char* r = Xutf8ResetIC(w->ic)) XFree(r);
        return false;
      }
      if ((status != XLookupChars && status != XLookupBoth) || n <= 0) return false;
      raw = Str(buf, (usize)n);
    } else {
      int n = XLookupString(&ev, buf, (int)sizeof buf, &sym, nullptr);
      if (n <= 0) return false;
      raw = util::latin1_to_utf8(scratch(), Str(buf, (usize)n));
    }
    for (usize i = 0; i < raw.len();) {
      u32 cp = 0;
      i += utf8_decode(raw.ptr + i, raw.len() - i, &cp);
      if (cp >= 32 && cp != 127) out.push(cp);
    }
    return out.len > 0;
  };

  auto check_live_text = [&](KeyCode kc, unsigned state, u8 expected_mods) {
    Array<u32> cps;
    if (!lookup_live_cps(kc, state, cps)) return;
    Key expected_key = lookup_key(kc);
    press(kc, state);
    REQUIRE_EQ(app.events.len, cps.len + 2);
    EXPECT(app.events[0].kind == EventKind::KeyDown);
    EXPECT(app.events[0].key == expected_key);
    EXPECT_EQ(app.events[0].mods, expected_mods);
    for (usize i = 0; i < cps.len; ++i) {
      char enc[4];
      u32 len = utf8_encode(cps[i], enc);
      EXPECT(app.events[1 + i].kind == EventKind::Text);
      EXPECT_EQ(app.events[1 + i].mods, expected_mods);
      EXPECT(app.events[1 + i].text.str() == Str(enc, len));
      EXPECT_EQ(app.events[1 + i].codepoint, cps[i]);
    }
    EXPECT(app.events[cps.len + 1].kind == EventKind::KeyUp);
  };

  {
    XIC saved_ic = w->ic;
    struct IcGuard {
      Window* w;
      XIC& saved;
      ~IcGuard() {
        if (saved && !w->ic) {
          w->ic = saved;
          saved = nullptr;
        }
      }
    } ic_guard{w, saved_ic};

    for (int pass = 0; pass < 2; ++pass) {
      if (pass == 0) {
        w->ic = nullptr;
      } else {
        if (saved_ic) {
          w->ic = saved_ic;
          saved_ic = nullptr;
        }
        if (!w->ic) im_ensure(w);
        REQUIRE(w->ic);
      }

      // Alt, Control, and Super shortcuts must not emit committed Text.
      check_no_text(kc_d, Mod1Mask, key_d, ModAlt);
      check_no_text(kc_d, Mod1Mask | ShiftMask, key_d, ModAlt | ModShift);
      check_no_text(kc_d, Mod4Mask, key_d, ModSuper);
      check_no_text(kc_d, Mod4Mask | ShiftMask, key_d, ModSuper | ModShift);
      check_no_text(kc_a, ControlMask, key_a, ModCtrl);
      check_no_text(kc_d, ControlMask, key_d, ModCtrl);
      check_no_text(kc_1, ControlMask, key_1, ModCtrl);
      check_no_text(kc_1, ControlMask | Mod1Mask, key_1, ModCtrl | ModAlt);

      // Plain keys, Shift, and live AltGr (Mod5) lookups must still emit Text.
      check_text(kc_d, 0, key_d, 0, "d", 'd');
      check_text(kc_d, ShiftMask, key_d, ModShift, "D", 'D');
      check_live_text(kc_d, Mod5Mask, 0);
      check_live_text(kc_d, Mod5Mask | ShiftMask, ModShift);
      if (kc_lvl3) {
        check_live_text(kc_lvl3, Mod5Mask, 0);
        check_live_text(kc_lvl3, Mod5Mask | ShiftMask, ModShift);
      }

      // Active preedit must not be falsely ended by a dropped Control/Alt/Super shortcut.
      auto start_preedit = [&]() {
        XPointer client = (XPointer)w;
        preedit_start(nullptr, client, nullptr);
        char mb[] = "\xE3\x81\x8B";
        XIMFeedback fb[1] = {XIMUnderline};
        XIMText text = {};
        text.length = 1;
        text.feedback = fb;
        text.encoding_is_wchar = False;
        text.string.multi_byte = mb;
        XIMPreeditDrawCallbackStruct draw = {1, 0, 0, &text};
        preedit_draw(nullptr, client, (XPointer)&draw);
        REQUIRE(w->composing);
      };
      start_preedit();
      check_no_text(kc_d, Mod1Mask, key_d, ModAlt);
      EXPECT(w->composing);
      if (w->composing) preedit_done(nullptr, (XPointer)w, nullptr);

      start_preedit();
      check_no_text(kc_d, ControlMask, key_d, ModCtrl);
      EXPECT(w->composing);
      if (w->composing) preedit_done(nullptr, (XPointer)w, nullptr);

      start_preedit();
      check_no_text(kc_d, Mod4Mask, key_d, ModSuper);
      EXPECT(w->composing);
      if (w->composing) preedit_done(nullptr, (XPointer)w, nullptr);
      EXPECT(!w->composing);
    }
  }

  // Deterministic AltGr (Mod5Mask and Mod5Mask | ShiftMask) preservation regardless of host XKB layout.
  {
    static Str mod5_reply;
    struct LookupGuard {
      decltype(g.test_utf8_lookup) saved;
      ~LookupGuard() {
        g.test_utf8_lookup = saved;
        mod5_reply = {};
      }
    } lookup_guard{g.test_utf8_lookup};
    g.test_utf8_lookup = [](XIC, XKeyPressedEvent*, char* buf, int cap, KeySym*, Status* status) -> int {
      int n = (int)mod5_reply.len();
      if (cap < n) {
        *status = XBufferOverflow;
        return n;
      }
      memcpy(buf, mod5_reply.ptr, (usize)n);
      *status = XLookupChars;
      return n;
    };
    mod5_reply = "|";
    check_text(kc_d, Mod5Mask, key_d, 0, "|", '|');
    mod5_reply = "\xC2\xA6";
    check_text(kc_d, Mod5Mask | ShiftMask, key_d, ModShift, "\xC2\xA6", 0x00A6);
  }

  window_destroy(w);
  sweep_dead_windows();
}

// Xutf8LookupString still runs on Control/Alt/Super presses (keeping input method state and
// draining overflow), and input method commits (keycode 0) still emit Text even with modifier bits set.
TEST(platform_x11_key_xim_lookup_and_commit) {
  if (!ready()) return;
  KeyCode kc_d = XKeysymToKeycode(g.dpy, XK_d);
  KeyCode kc_a = XKeysymToKeycode(g.dpy, XK_a);
  KeyCode kc_1 = XKeysymToKeycode(g.dpy, XK_1);
  REQUIRE(kc_d != 0 && kc_a != 0 && kc_1 != 0);

  Recorder app;
  Window* w = window_create({.title = "inkwell xim lookup test", .width = 100, .height = 100}, &app);
  REQUIRE(w);
  w->shown = true;
  if (!w->ic) im_ensure(w);
  REQUIRE(w->ic);

  struct LookupMock {
    int calls = 0;
    bool synthetic = false;
    Str reply;
  };
  static LookupMock* active = nullptr;
  LookupMock mock;
  active = &mock;
  struct Guard {
    ~Guard() {
      g.test_utf8_lookup = nullptr;
      active = nullptr;
    }
  } guard;
  g.test_utf8_lookup = [](XIC ic, XKeyPressedEvent* ev, char* buf, int cap, KeySym* sym, Status* status) -> int {
    active->calls++;
    if (!active->synthetic) return Xutf8LookupString(ic, ev, buf, cap, sym, status);
    int need = (int)active->reply.len();
    if (cap < need) {
      *status = XBufferOverflow;
      return need;
    }
    memcpy(buf, active->reply.ptr, (usize)need);
    *status = XLookupChars;
    return need;
  };

  auto send_key = [&](KeyCode kc, unsigned state) {
    app.events.clear();
    mock.calls = 0;
    XKeyEvent ev = {};
    ev.type = kXKeyPress;
    ev.display = g.dpy;
    ev.window = w->xwin;
    ev.root = g.root;
    ev.keycode = kc;
    ev.state = state;
    key_event(w, ev, true);
  };

  // Real Xutf8LookupString must still be called on Control, Alt, and Super presses, with no Text emitted.
  const struct {
    KeyCode kc;
    unsigned state;
    u8 mods;
  } shortcuts[] = {
      {kc_d, Mod1Mask, ModAlt},     {kc_d, Mod4Mask, ModSuper},   {kc_a, ControlMask, ModCtrl},
      {kc_d, ControlMask, ModCtrl}, {kc_1, ControlMask, ModCtrl},
  };
  for (auto s : shortcuts) {
    send_key(s.kc, s.state);
    EXPECT_EQ(mock.calls, 1);
    REQUIRE_EQ(app.events.len, 1);
    EXPECT(app.events[0].kind == EventKind::KeyDown);
    EXPECT_EQ(app.events[0].mods, s.mods);
  }

  // Even an XBufferOverflow reply under Alt or Super drains the retry call without emitting Text.
  char long_buf[80];
  memset(long_buf, 'a', sizeof long_buf);
  mock.synthetic = true;
  mock.reply = Str(long_buf, sizeof long_buf);
  send_key(kc_d, Mod1Mask);
  EXPECT_EQ(mock.calls, 2);
  REQUIRE_EQ(app.events.len, 1);
  EXPECT(app.events[0].kind == EventKind::KeyDown);
  send_key(kc_d, Mod4Mask);
  EXPECT_EQ(mock.calls, 2);
  REQUIRE_EQ(app.events.len, 1);
  EXPECT(app.events[0].kind == EventKind::KeyDown);

  // Input method commits (keycode 0) emit Text regardless of modifier bits on the event.
  mock.reply = "\xE3\x81\x8B\xE3\x81\xAA";
  const unsigned states[] = {0u, ControlMask, Mod1Mask, Mod4Mask, ControlMask | Mod1Mask};
  for (unsigned state : states) {
    send_key(0, state);
    EXPECT_EQ(mock.calls, 1);
    REQUIRE_EQ(app.events.len, 2);
    EXPECT(app.events[0].kind == EventKind::Text);
    EXPECT_EQ(app.events[0].mods, 0);
    EXPECT(app.events[0].text.str() == "\xE3\x81\x8B");
    EXPECT_EQ(app.events[0].codepoint, 0x304Bu);
    EXPECT(app.events[1].kind == EventKind::Text);
    EXPECT_EQ(app.events[1].mods, 0);
    EXPECT(app.events[1].text.str() == "\xE3\x81\xAA");
    EXPECT_EQ(app.events[1].codepoint, 0x306Au);
  }

  // An input method commit (keycode 0) still ends an active composition before emitting Text.
  XPointer client = (XPointer)w;
  preedit_start(nullptr, client, nullptr);
  char mb[] = "\xE3\x81\x8B";
  XIMFeedback fb[1] = {XIMUnderline};
  XIMText text = {};
  text.length = 1;
  text.feedback = fb;
  text.encoding_is_wchar = False;
  text.string.multi_byte = mb;
  XIMPreeditDrawCallbackStruct draw = {1, 0, 0, &text};
  preedit_draw(nullptr, client, (XPointer)&draw);
  REQUIRE(w->composing);
  mock.reply = "\xE3\x81\x8B";
  send_key(0, Mod1Mask);
  EXPECT(!w->composing);
  REQUIRE_EQ(app.events.len, 2);
  EXPECT(app.events[0].kind == EventKind::CompositionEnd);
  EXPECT(app.events[0].text.str() == "\xE3\x81\x8B");
  EXPECT(app.events[1].kind == EventKind::Text);
  EXPECT_EQ(app.events[1].mods, 0);
  EXPECT(app.events[1].text.str() == "\xE3\x81\x8B");

  // Long input method commit (XBufferOverflow retry) with keycode 0 and Mod1Mask emits all codepoints.
  mock.reply = Str(long_buf, sizeof long_buf);
  send_key(0, Mod1Mask);
  EXPECT_EQ(mock.calls, 2);
  REQUIRE_EQ(app.events.len, sizeof long_buf);
  for (usize i = 0; i < sizeof long_buf; ++i) {
    EXPECT(app.events[i].kind == EventKind::Text);
    EXPECT_EQ(app.events[i].mods, 0);
    EXPECT_EQ(app.events[i].codepoint, (u32)'a');
  }

  window_destroy(w);
  sweep_dead_windows();
}

// With no way to show a dialog (kdialog forced, and not on PATH) the result is an error, and it
// arrives from the loop, never inside file_dialog.
TEST(platform_x11_file_dialog_unavailable) {
  if (!iw::test_platform::platform_ready()) return;
  String path;
  if (const char* p = getenv("PATH")) path.append(cstr(p));
  setenv("IW_FILE_DIALOG", "kdialog", 1);
  setenv("PATH", "/nonexistent", 1);
  struct Seen {
    bool called = false;
    usize paths = 0;
    String error;
  } seen;
  file_dialog({.kind = FileDialogKind::Open}, [&seen](const FileDialogResult& r) {
    seen.called = true;
    seen.paths = r.paths.len;
    seen.error.append(r.error);
  });
  EXPECT(!seen.called);
  for (u64 end = time_ns() + test::kWatchdogNs; !seen.called && time_ns() < end; usleep(1000)) platform::pump();
  setenv("PATH", path.c_str(), 1);
  unsetenv("IW_FILE_DIALOG");
  REQUIRE(seen.called);
  EXPECT_EQ(seen.paths, 0);
  EXPECT(seen.error.len() > 0);
  EXPECT_EQ(g.dialogs.len, 0);
}

}  // namespace iw::test_platform_x11
