// Included inside iw::platform after the core pointer and XDND handlers.
// Private libXi C ABI declarations (XI 2.0/2.2 and XInput 1.x ProximityOut) loaded through dlopen,
// using only protocol constants from <X11/extensions/XI2.h> and <X11/extensions/XI.h>.

struct XiEventMask {
  int deviceid;
  int mask_len;
  unsigned char* mask;
};

struct XiAnyClassInfo {
  int type;
  int sourceid;
};

struct XiValuatorClassInfo {
  int type;
  int sourceid;
  int number;
  Atom label;
  double min;
  double max;
  double value;
  int resolution;
  int mode;
};

struct XiTouchClassInfo {
  int type;
  int sourceid;
  int mode;
  int num_touches;
};

struct XiDeviceInfo {
  int deviceid;
  char* name;
  int use;
  int attachment;
  Bool enabled;
  int num_classes;
  XiAnyClassInfo** classes;
};

struct XiButtonState {
  int mask_len;
  unsigned char* mask;
};

struct XiValuatorState {
  int mask_len;
  unsigned char* mask;
  double* values;
};

struct XiModifierState {
  int base;
  int latched;
  int locked;
  int effective;
};

struct XiGroupState {
  int base;
  int latched;
  int locked;
  int effective;
};

struct XiDeviceEvent {
  int type;
  unsigned long serial;
  Bool send_event;
  Display* display;
  int extension;
  int evtype;
  Time time;
  int deviceid;
  int sourceid;
  int detail;
  XWindow root;
  XWindow event;
  XWindow child;
  double root_x;
  double root_y;
  double event_x;
  double event_y;
  int flags;
  XiButtonState buttons;
  XiValuatorState valuators;
  XiModifierState mods;
  XiGroupState group;
};

struct XiEnterEvent {
  int type;
  unsigned long serial;
  Bool send_event;
  Display* display;
  int extension;
  int evtype;
  Time time;
  int deviceid;
  int sourceid;
  int detail;
  XWindow root;
  XWindow event;
  XWindow child;
  double root_x;
  double root_y;
  double event_x;
  double event_y;
  int mode;
  Bool focus;
  Bool same_screen;
  XiButtonState buttons;
  XiModifierState mods;
  XiGroupState group;
};

using XiLeaveEvent = XiEnterEvent;

struct XiHierarchyInfo {
  int deviceid;
  int attachment;
  int use;
  Bool enabled;
  int flags;
};

struct XiHierarchyEvent {
  int type;
  unsigned long serial;
  Bool send_event;
  Display* display;
  int extension;
  int evtype;
  Time time;
  int flags;
  int num_info;
  XiHierarchyInfo* info;
};

struct XiDeviceChangedEvent {
  int type;
  unsigned long serial;
  Bool send_event;
  Display* display;
  int extension;
  int evtype;
  Time time;
  int deviceid;
  int sourceid;
  int reason;
  int num_classes;
  XiAnyClassInfo** classes;
};

using XiEventClass = unsigned long;

struct XiInputClassInfo {
  unsigned char input_class;
  unsigned char event_type_base;
};

struct XiDeviceHandle {
  XID device_id;
  int num_classes;
  XiInputClassInfo* classes;
};

struct XiProximityNotifyEvent {
  int type;
  unsigned long serial;
  Bool send_event;
  Display* display;
  XWindow window;
  XID deviceid;
  XWindow root;
  XWindow subwindow;
  Time time;
  int x, y;
  int x_root, y_root;
  unsigned int state;
  Bool same_screen;
  unsigned int device_state;
  unsigned char axes_count;
  unsigned char first_axis;
  int axis_data[6];
};

#if defined(__LP64__)
static_assert(sizeof(XiEventMask) == 0x10);
static_assert(sizeof(XiValuatorClassInfo) == 0x38);
static_assert(sizeof(XiTouchClassInfo) == 0x10);
static_assert(sizeof(XiDeviceInfo) == 0x28);
static_assert(sizeof(XiDeviceEvent) == 0xc8);
static_assert(sizeof(XiEnterEvent) == 0xb8);
static_assert(sizeof(XiDeviceChangedEvent) == 0x48);
static_assert(sizeof(XiDeviceHandle) == 0x18);
static_assert(sizeof(XiProximityNotifyEvent) <= sizeof(XEvent));
#endif

static constexpr int xi_mask_len(int event) { return (event >> 3) + 1; }
static inline void xi_set_mask(unsigned char* mask, int event) { mask[event >> 3] |= (unsigned char)(1u << (event & 7)); }
static inline bool xi_mask_is_set(const unsigned char* mask, int event) { return (mask[event >> 3] & (1u << (event & 7))) != 0; }

struct XiAxis {
  int number = -1;
  double min = 0, max = 0;
  bool valid() const { return number >= 0; }
};

struct XiDevice {
  int source = 0;
  bool touch = false, eraser = false;
  XiAxis pressure, tx, ty;
  V2 tilt;
  f32 force = 0;
};

struct XiProxDevice {
  int source = 0;
  XiDeviceHandle* handle = nullptr;
  int out_type = 0;
  XiEventClass out_class = 0;
};

static struct {
  void* lib;
  int opcode;
  int event_base;
  int error_base;
  bool touch;
  unsigned long select_serial;
  bool select_failed;
  Atom pressure, mt_pressure, tx, ty;
  int (*select)(Display*, XWindow, XiEventMask*, int);
  XiDeviceInfo* (*query)(Display*, int, int*);
  void (*release)(XiDeviceInfo*);
  int (*grab_device)(Display*, int, XWindow, Time, XCursor, int, int, Bool, XiEventMask*);
  int (*ungrab_device)(Display*, int, Time);
  XiDeviceHandle* (*open_device)(Display*, XID);
  int (*close_device)(Display*, XiDeviceHandle*);
  int (*select_ext)(Display*, XWindow, XiEventClass*, int);
  Array<XiDevice> devices;
  Array<int> retired_sources;
  Array<XiProxDevice> prox_devices;
  u32 next_touch;
} xi;

static XiDevice* xi_device(int source) {
  for (XiDevice& d : xi.devices)
    if (d.source == source) return &d;
  return nullptr;
}

static bool xi_retired(int source) {
  for (int id : xi.retired_sources)
    if (id == source) return true;
  return false;
}

static void xi_retire_source(int source) {
  if (source && !xi_retired(source)) xi.retired_sources.push(source);
}

static void xi_unretire_source(int source) {
  for (u32 i = 0; i < xi.retired_sources.len; ++i)
    if (xi.retired_sources[i] == source) {
      xi.retired_sources.remove_swap(i);
      return;
    }
}

static bool xi_accept_event(const Window* w, unsigned long serial) {
  if (w->xi_events || w->xi_buttons || !w->contacts.empty()) return true;
  if (!w->xi_prev_events) return false;
  return !serial || !w->xi_serial || (long)(serial - w->xi_serial) < 0;
}

static bool xi_core_ignored(Window* w, unsigned long serial) {
  if (w->buttons & ~w->xi_buttons) return false;
  if (w->xi_buttons || !w->contacts.empty()) return true;
  if (!serial || !w->xi_serial) return w->xi_events;
  bool after = (long)(serial - w->xi_serial) >= 0;
  if (after && !w->xi_events) w->xi_prev_events = false;
  return after ? w->xi_events : w->xi_prev_events;
}

static void xi_select(Window* w);

static bool xi_window_busy(const Window* w) {
  return w->buttons != 0 || !w->contacts.empty() || (drag.active && drag.grab == w->xwin);
}

static void xi_flush_select(Window* w) {
  if (w && !w->dead && w->xi_select_pending && !xi_window_busy(w)) xi_select(w);
}

static bool xi_has_grab() { return xi.grab_device && xi.ungrab_device; }

static bool xi_grab_device(int deviceid, XWindow xwin, Time time) {
  if (!xi.grab_device || !xi.ungrab_device || deviceid <= 0) return false;
  unsigned char bits[xi_mask_len(XI_Motion)] = {};
  xi_set_mask(bits, XI_ButtonPress);
  xi_set_mask(bits, XI_ButtonRelease);
  xi_set_mask(bits, XI_Motion);
  XiEventMask mask = {deviceid, (int)sizeof(bits), bits};
  unsigned long req_serial = g.dpy ? NextRequest(g.dpy) : 0;
  xi.select_serial = req_serial ? req_serial : 1;
  xi.select_failed = false;
  int st = xi.grab_device(g.dpy, deviceid, xwin, time, 0, XIGrabModeAsync, XIGrabModeAsync, False, &mask);
  xi.select_serial = 0;
  return st == XIGrabSuccess && !xi.select_failed;
}

static void xi_ungrab_device(int deviceid) {
  if (g.dpy && xi.ungrab_device && deviceid > 0) xi.ungrab_device(g.dpy, deviceid, CurrentTime);
}

static bool xi_ungrab_active_masters(const Window* w) {
  Array<int> masters;
  auto push_unique = [&](int master) {
    if (master <= 0) return;
    for (int id : masters)
      if (id == master) return;
    masters.push(master);
  };
  for (u32 i = 1; i < IW_COUNT(w->mouse_master); ++i) {
    u8 bit = (u8)(1u << i);
    if ((w->buttons & w->xi_buttons & bit) != 0) push_unique(w->mouse_master[i]);
  }
  for (const XiContact& c : w->contacts)
    if (c.pointer.type == PointerType::Pen) push_unique(c.master);
  for (int master : masters) xi_ungrab_device(master);
  return !masters.empty();
}

static bool xi_sync_prox() {
  if (!g.dpy || !xi.open_device || !xi.close_device) return false;
  bool changed = false;
  // Close handles for pen devices that are no longer active.
  for (u32 i = 0; i < xi.prox_devices.len;) {
    XiDevice* d = xi_device(xi.prox_devices[i].source);
    if (d && !d->touch) {
      ++i;
      continue;
    }
    if (xi.prox_devices[i].handle) xi.close_device(g.dpy, xi.prox_devices[i].handle);
    xi.prox_devices.remove_swap(i);
    changed = true;
  }
  // Open handles for newly added pen devices exposing ProximityClass.
  for (const XiDevice& d : xi.devices) {
    if (d.touch) continue;
    bool already = false;
    for (const XiProxDevice& p : xi.prox_devices)
      if (p.source == d.source) already = true;
    if (already) continue;
    XiDeviceHandle* h = xi.open_device(g.dpy, (XID)d.source);
    if (!h) continue;
    int out_type = 0;
    XiEventClass out_class = 0;
    for (int c = 0; c < h->num_classes; ++c) {
      if (h->classes[c].input_class == ProximityClass && h->classes[c].event_type_base) {
        out_type = (int)h->classes[c].event_type_base + 1;  // XI_ProximityOut
        out_class = ((XiEventClass)h->device_id << 8) | (XiEventClass)out_type;
        break;
      }
    }
    if (out_type) {
      xi.prox_devices.push({d.source, h, out_type, out_class});
      changed = true;
    } else {
      xi.close_device(g.dpy, h);
    }
  }
  return changed;
}

static void xi_shutdown() {
  if (g.dpy && xi.close_device) {
    for (XiProxDevice& p : xi.prox_devices)
      if (p.handle) xi.close_device(g.dpy, p.handle);
  }
  xi.prox_devices.clear();
  // Do not dlclose(xi.lib) while g.dpy may still be closed later: libXi registers an
  // XESetCloseDisplay hook on the display during XIQueryVersion.
}

static XiDevice xi_describe(const XiDeviceInfo& dev) {
  XiDevice d = {.source = dev.deviceid};
  bool indirect = false;
  XiAxis abs_pressure, mt_pressure;
  for (int i = 0; i < dev.num_classes; i++) {
    const auto* cls = dev.classes[i];
    if (cls->type == XITouchClass) {
      d.touch = ((const XiTouchClassInfo*)cls)->mode == XIDirectTouch;
      indirect = !d.touch;
    } else if (cls->type == XIValuatorClass) {
      const auto& v = *(const XiValuatorClassInfo*)cls;
      if (v.mode != XIModeAbsolute || !v.label || v.max <= v.min) continue;
      XiAxis axis = {v.number, v.min, v.max};
      if (xi.pressure && v.label == xi.pressure) abs_pressure = axis;
      if (xi.mt_pressure && v.label == xi.mt_pressure) mt_pressure = axis;
      if (xi.tx && v.label == xi.tx) d.tx = axis;
      if (xi.ty && v.label == xi.ty) d.ty = axis;
    }
  }
  if (indirect || (!d.touch && dev.name && strcasestr(dev.name, "touchpad"))) return {};
  // Touchscreens report per-contact force on Abs MT Pressure; prefer it over Abs Pressure.
  d.pressure = d.touch ? (mt_pressure.valid() ? mt_pressure : abs_pressure) : (abs_pressure.valid() ? abs_pressure : mt_pressure);
  d.eraser = dev.name && strcasestr(dev.name, "eraser");
  if (!d.touch && !d.eraser && !d.pressure.valid() && !d.tx.valid() && !d.ty.valid()) return {};
  return d;
}

static bool xi_refresh() {
  if (!xi.query) return false;
  int count = 0;
  XiDeviceInfo* devices = xi.query(g.dpy, XIAllDevices, &count);
  if (!devices) return false;
  Array<XiDevice> next;
  for (int i = 0; i < count; i++) {
    const auto& dev = devices[i];
    if (dev.enabled && dev.use == XISlavePointer) xi_unretire_source(dev.deviceid);
    if (!dev.enabled || dev.use != XISlavePointer) continue;
    XiDevice d = xi_describe(dev);
    if (!d.source) continue;
    if (auto* old = xi_device(d.source)) {
      d.force = old->force;
      d.tilt = old->tilt;
    }
    next.push(d);
  }
  if (xi.release) xi.release(devices);
  for (const XiDevice& old : xi.devices) {
    bool kept = false;
    for (const XiDevice& n : next)
      if (n.source == old.source) kept = true;
    if (!kept) xi_retire_source(old.source);
  }
  bool changed = xi.devices.empty() != next.empty();
  xi.devices = (Array<XiDevice>&&)next;
  bool prox_changed = xi_sync_prox();
  if (changed || prox_changed)
    for (Window* w = g.windows; w; w = w->next)
      if (!w->dead) xi_select(w);
  return true;
}

static void xi_init() {
  int opcode, event, error;
  if (!XQueryExtension(g.dpy, "XInputExtension", &opcode, &event, &error)) return;
  void* lib = dlopen("libXi.so.6", RTLD_LOCAL | RTLD_NOW);
  if (!lib) return;
  auto version = (int (*)(Display*, int*, int*))dlsym(lib, "XIQueryVersion");
  auto select = (int (*)(Display*, XWindow, XiEventMask*, int))dlsym(lib, "XISelectEvents");
  auto query = (XiDeviceInfo * (*)(Display*, int, int*)) dlsym(lib, "XIQueryDevice");
  auto release = (void (*)(XiDeviceInfo*))dlsym(lib, "XIFreeDeviceInfo");
  int major = 2, minor = 2;
  if (!version || !select || !query || !release) {
    dlclose(lib);
    return;
  }
  xi.lib = lib;
  if (version(g.dpy, &major, &minor) != Success || major < 2) return;
  unsigned char bits[xi_mask_len(XI_HierarchyChanged)] = {};
  xi_set_mask(bits, XI_HierarchyChanged);
  xi_set_mask(bits, XI_DeviceChanged);
  XiEventMask mask = {XIAllDevices, (int)sizeof(bits), bits};
  if (select(g.dpy, g.root, &mask, 1) != Success) return;
  xi.select = select;
  xi.query = query;
  xi.release = release;
  xi.grab_device = (int (*)(Display*, int, XWindow, Time, XCursor, int, int, Bool, XiEventMask*))dlsym(lib, "XIGrabDevice");
  xi.ungrab_device = (int (*)(Display*, int, Time))dlsym(lib, "XIUngrabDevice");
  xi.open_device = (XiDeviceHandle * (*)(Display*, XID)) dlsym(lib, "XOpenDevice");
  xi.close_device = (int (*)(Display*, XiDeviceHandle*))dlsym(lib, "XCloseDevice");
  xi.select_ext = (int (*)(Display*, XWindow, XiEventClass*, int))dlsym(lib, "XSelectExtensionEvent");
  xi.opcode = opcode;
  xi.event_base = event;
  xi.error_base = error;
  xi.touch = major > 2 || minor >= 2;
  xi.pressure = XInternAtom(g.dpy, "Abs Pressure", False);
  xi.mt_pressure = XInternAtom(g.dpy, "Abs MT Pressure", False);
  xi.tx = XInternAtom(g.dpy, "Abs Tilt X", False);
  xi.ty = XInternAtom(g.dpy, "Abs Tilt Y", False);
  xi_refresh();
}

static void xi_select(Window* w) {
  if (!w || w->dead) return;
  bool want = !xi.devices.empty();
  if (!xi.opcode || (!want && !w->xi_events && !w->xi_prox_selected)) {
    w->xi_select_pending = false;
    return;
  }
  // Never change a window's delivery level while a button, contact, or drag grab is active:
  // an X11 implicit grab keeps the level it began on, so switching early drops its release.
  if (xi_window_busy(w)) {
    w->xi_select_pending = true;
    return;
  }
  w->xi_select_pending = false;
  // Select only the master stream. Selecting physical devices as well would deliver
  // each attached pen twice. XI2 takes precedence over core button/motion delivery.
  unsigned char bits[xi_mask_len(XI_TouchEnd)] = {};
  const int pointer[] = {XI_ButtonPress, XI_ButtonRelease, XI_Motion, XI_Enter, XI_Leave, XI_DeviceChanged};
  for (int t : pointer) xi_set_mask(bits, t);
  if (xi.touch) {
    xi_set_mask(bits, XI_TouchBegin);
    xi_set_mask(bits, XI_TouchUpdate);
    xi_set_mask(bits, XI_TouchEnd);
  }
  if (!want) memset(bits, 0, sizeof(bits));
  XiEventMask mask = {XIAllMasterDevices, (int)sizeof(bits), bits};
  // Touch selection can asynchronously fail with BadAccess (another client
  // selected touch on this window). Never suppress core crossing events then.
  unsigned long req_serial = g.dpy ? NextRequest(g.dpy) : 0;
  xi.select_serial = req_serial ? req_serial : 1;
  xi.select_failed = false;
  int result = xi.select(g.dpy, w->xwin, &mask, 1);
  if (g.dpy) XSync(g.dpy, False);
  xi.select_serial = 0;
  if (result == Success && !xi.select_failed) {
    if (want != w->xi_events) {
      w->xi_prev_events = w->xi_events;
      w->xi_events = want;
      w->xi_serial = req_serial;
    }
    if (g.dpy && xi.select_ext) {
      if (want && !xi.prox_devices.empty()) {
        Array<XiEventClass> classes;
        for (const XiProxDevice& p : xi.prox_devices) classes.push(p.out_class);
        xi.select_ext(g.dpy, w->xwin, classes.data, (int)classes.len);
        w->xi_prox_selected = true;
      } else if (w->xi_prox_selected) {
        xi.select_ext(g.dpy, w->xwin, nullptr, 0);
        w->xi_prox_selected = false;
      }
    }
  }
}

static u32 xi_slot(Window* w, int source, int detail) {
  for (u32 i = 0; i < w->contacts.len; ++i)
    if (w->contacts[i].source == source && w->contacts[i].detail == detail) return i;
  return w->contacts.len;
}

static void xi_hover_set(Window* w, int source, int master, PointerInfo pointer, V2 pos) {
  for (XiHover& h : w->hover_pens) {
    if (h.source == source) {
      h.master = master;
      h.pointer = pointer;
      h.pos = pos;
      return;
    }
  }
  w->hover_pens.push({source, master, pointer, pos});
}

static void xi_hover_remove(Window* w, int source) {
  for (u32 i = 0; i < w->hover_pens.len;) {
    if (w->hover_pens[i].source == source) w->hover_pens.remove_swap(i);
    else ++i;
  }
}

static void xi_hover_leave(Window* w, int source, int master, bool all_on_master, u8 mods) {
  XWindow xwin = w->xwin;
  Array<XiHover> leaving;
  for (u32 i = 0; i < w->hover_pens.len;) {
    const XiHover& h = w->hover_pens[i];
    bool match = false;
    if (all_on_master) {
      match = h.master == master && (!source || h.source != source) && xi_slot(w, h.source, 0) == w->contacts.len;
    } else if (!source) {
      match = true;
    } else {
      match = h.source == source;
    }
    if (!match) {
      ++i;
      continue;
    }
    leaving.push(h);
    w->hover_pens.remove_swap(i);
  }
  for (const XiHover& h : leaving) {
    if (!window_alive(w, xwin)) break;
    emit(w, {.kind = EventKind::MouseLeave, .mods = mods, .pos = h.pos, .pointer = h.pointer});
  }
}

static bool xi_detach_buttons(Window* w, int source, int master) {
  if (!w->buttons) return false;
  bool cancelled = false;
  for (u32 i = 1; i < IW_COUNT(w->mouse_master); ++i) {
    u8 bit = (u8)(1u << i);
    if (!(w->buttons & bit)) continue;
    bool match = false;
    if (source > 0) match = w->mouse_source[i] == source || w->mouse_master[i] == source;
    else if (master > 0) match = w->mouse_master[i] == master;
    else if (master < 0) match = !(w->xi_buttons & bit);
    else match = true;
    if (!match) continue;
    w->buttons &= (u8)~bit;
    w->xi_buttons &= (u8)~bit;
    w->mouse_master[i] = 0;
    w->mouse_source[i] = 0;
    if (w->drag_source.xi_source == 0 && (u32)w->drag_source.button == i) w->drag_source = {};
    cancelled = true;
  }
  if (cancelled && !w->buttons) w->click = {};
  return cancelled;
}

static void xi_cancel(Window* w, int source, int master, u8 mods, u8 mask) {
  // Detach matching contacts and buttons before emitting so reentrant callbacks cannot cancel
  // newly started input or duplicate cancellations.
  XWindow xwin = w->xwin;
  bool mouse_cancelled = (mask & XiCancelButtons) ? xi_detach_buttons(w, source, master) : false;
  Array<XiContact> cancelled;
  if (mask & XiCancelContacts) {
    for (u32 i = 0; i < w->contacts.len;) {
      XiContact c = w->contacts[i];
      u8 bit = c.pointer.type == PointerType::Touch ? XiCancelTouch : XiCancelPen;
      if (!(mask & bit) || master < 0 || (source && c.source != source) || (master > 0 && c.master != master)) {
        ++i;
        continue;
      }
      w->contacts.remove_swap(i);
      if (w->pointer_click.source == c.source) w->pointer_click = {};
      if (w->drag_source.xi_source == c.source) w->drag_source = {};
      xi_hover_remove(w, c.source);
      cancelled.push(c);
    }
  }
  if (mouse_cancelled && window_alive(w, xwin)) emit(w, {.kind = EventKind::MouseCancel, .mods = mods, .pos = w->mouse});
  for (const XiContact& c : cancelled) {
    if (!window_alive(w, xwin)) break;
    emit(w, {.kind = EventKind::MouseCancel, .mods = mods, .pos = c.pos, .pointer = c.pointer});
    if (!window_alive(w, xwin)) break;
    emit(w, {.kind = EventKind::MouseLeave, .mods = mods, .pos = c.pos, .pointer = c.pointer});
  }
  if (window_alive(w, xwin)) xi_flush_select(w);
}

static void xi_proximity_event(Window* w, const XEvent& ev) {
  bool match = false;
  for (const XiProxDevice& p : xi.prox_devices)
    if (p.out_type && ev.type == p.out_type) match = true;
  if (!match) return;
  const auto& pe = *(const XiProximityNotifyEvent*)&ev;
  int source = (int)pe.deviceid;
  u8 mods = mods_of(pe.state);
  if (drag.active && !drag.released && drag.xi_source == source) {
    drag_leave_target();
    drag_end({});
  }
  if (xi_slot(w, source, 0) < w->contacts.len) xi_cancel(w, source, 0, mods);
  else xi_hover_leave(w, source, 0, false, mods);
}

static bool xi_bit(const unsigned char* mask, int bytes, int n) { return n >= 0 && n / 8 < bytes && xi_mask_is_set(mask, n); }

static void xi_axes(const XiDevice& d, const XiValuatorState& v, PointerInfo& p) {
  const double* values = v.values;
  for (int i = 0; i < v.mask_len * 8; i++) {
    if (!xi_mask_is_set(v.mask, i)) continue;
    double value = *values++;
    if (i == d.pressure.number) p.pressure = (f32)clamp((value - d.pressure.min) / (d.pressure.max - d.pressure.min), 0., 1.);
    // The labeled tablet tilt axes report signed angles, not fractions of the tool's range.
    if (i == d.tx.number) p.tilt.x = (f32)clamp(value, -90., 90.);
    if (i == d.ty.number) p.tilt.y = (f32)clamp(value, -90., 90.);
  }
}

static u32 xi_touch_id() {
  // Only on a new contact: ids remain distinct across windows even after wrap.
  for (;;) {
    if (++xi.next_touch == 0x80000000u) xi.next_touch = 1;
    bool used = false;
    for (Window* w = g.windows; w; w = w->next)
      for (const auto& c : w->contacts) used |= c.pointer.id == xi.next_touch;
    if (!used) return xi.next_touch;
  }
}

static void xi_pointer(Window* w, XiDevice& d, const XiDeviceEvent& e) {
  bool touch = e.evtype == XI_TouchBegin || e.evtype == XI_TouchUpdate || e.evtype == XI_TouchEnd;
  if (touch != d.touch) return;
  bool down = e.evtype == XI_TouchBegin || e.evtype == XI_ButtonPress;
  bool up = e.evtype == XI_TouchEnd || e.evtype == XI_ButtonRelease;
  unsigned bit = 1;
  MouseButton button = MouseButton::Left;
  if (!touch && (down || up)) {
    if (e.detail < 1 || e.detail > 3) return;
    bit = 1u << (e.detail - 1);
    if (e.detail != 1) button = MouseButton::Right;
  }
  int detail = touch ? e.detail : 0;
  u32 slot = xi_slot(w, e.sourceid, detail);
  bool tracked = slot < w->contacts.len;
  unsigned prev_held = tracked ? w->contacts[slot].buttons : 0;
  if ((down && (prev_held & bit)) || (up && !(prev_held & bit)) || (touch && !down && !tracked)) return;
  bool tip = (prev_held & 1) || (!touch && xi_bit(e.buttons.mask, e.buttons.mask_len, 1));
  if (!tracked && !down && !up && tip) return;  // lost grab, no fresh press here
  unsigned held = down ? prev_held | bit : up ? prev_held & ~bit : prev_held;
  if (!touch && (down || up) && e.detail == 1) tip = down;
  PointerInfo p;
  if (touch) {
    // XIDs and touch details are independent domains (and detail may be zero).
    if (tracked) p = w->contacts[slot].pointer;
    else p = {.id = xi_touch_id(), .type = PointerType::Touch, .pressure = 0.5f};
  } else {
    bool barrel = (held & 6) != 0;
    for (int b = 2; b <= 3; ++b)
      if ((!up || e.detail != b) && xi_bit(e.buttons.mask, e.buttons.mask_len, b)) barrel = true;
    p = {.id = 0x80000000u | (u32)d.source,
         .type = PointerType::Pen,
         .pen = (u8)((barrel ? PenBarrel : 0) | (d.eraser ? PenInverted | (tip ? PenEraser : 0) : 0)),
         .pressure = d.pressure.number < 0 && tip ? 0.5f : d.force,
         .tilt = d.tilt};
  }
  xi_axes(d, e.valuators, p);
  if (!touch) {
    d.force = p.pressure;
    d.tilt = p.tilt;
    if (!tip) p.pressure = 0;
  }
  V2 pos = {(f32)e.event_x / w->scale, (f32)e.event_y / w->scale};
  XiContact c = {d.source, e.deviceid, detail, p, pos, held};
  if (held && !tracked) w->contacts.push(c);
  else if (held) w->contacts[slot] = c;
  else if (tracked) w->contacts.remove_swap(slot);
  if (!touch) xi_hover_set(w, d.source, e.deviceid, p, pos);
  // Physical pen buttons 2 and 3 both map to logical Right: emit only the first logical press
  // and last logical release while keeping physical button state and valuators current.
  if (!touch && button == MouseButton::Right && ((down && (prev_held & 6)) || (up && (held & 6)))) {
    if (w->drag_source.xi_source == d.source && w->drag_source.button == MouseButton::Right)
      w->drag_source.button_mask = held & 6u;
    return;
  }
  u8 mods = mods_of(e.mods.effective);
  u8 clicks = 0;
  if (down) {
    if (!touch) w->drag_source = {d.source, e.deviceid, button == MouseButton::Right ? (held & 6u) : 1u, button};
    bool concurrent = w->buttons != 0 || prev_held != 0 || w->contacts.len > 1;
    if (concurrent) {
      w->pointer_click = {};
      clicks = 1;
    } else {
      clicks = count_click(w, w->pointer_click, button, (i32)e.event_x, (i32)e.event_y, e.time, d.source);
    }
  } else if (up) {
    if (!touch && w->drag_source.xi_source == d.source && w->drag_source.button == button) w->drag_source = {};
  } else if (!touch && held && w->drag_source.xi_source == d.source) {
    w->drag_source.button_mask = w->drag_source.button == MouseButton::Right ? (held & 6u) : (held & 1u);
  }
  emit(w, {.kind = down ? EventKind::MouseDown
                   : up ? EventKind::MouseUp
                        : EventKind::MouseMove,
           .mods = mods,
           .button = down || up ? button : MouseButton::None,
           .clicks = clicks,
           .pos = pos,
           .pointer = p});
  if (touch && up && !w->dead) emit(w, {.kind = EventKind::MouseLeave, .mods = mods, .pos = pos, .pointer = p});
  if (up && !w->dead) xi_flush_select(w);
}

static void xi_dispatch(int type, void* data) {
  if (type == XI_HierarchyChanged) {
    auto& h = *(XiHierarchyEvent*)data;
    Array<int> gone;
    for (int i = 0; i < h.num_info; ++i) {
      if (h.info[i].flags & (XISlaveRemoved | XIDeviceDisabled | XISlaveDetached | XIMasterRemoved)) {
        int id = h.info[i].deviceid;
        bool is_master = (h.info[i].flags & XIMasterRemoved) != 0;
        if (!is_master) gone.push(id);
        if (drag.active && !drag.released && (drag.xi_source == id || drag.xi_mouse_source == id || drag.xi_grab_device == id)) {
          drag_leave_target();
          drag_end({});
        }
        for (Window* w = g.windows; w; w = w->next) {
          if (w->dead) continue;
          xi_cancel(w, is_master ? 0 : id, is_master ? id : 0, 0, XiCancelAll);
          if (!w->dead) xi_hover_leave(w, is_master ? 0 : id, is_master ? id : 0, is_master, 0);
        }
      }
    }
    if (!xi_refresh() && !gone.empty()) {
      bool was_empty = xi.devices.empty();
      for (int id : gone) {
        for (u32 i = 0; i < xi.devices.len;) {
          if (xi.devices[i].source == id) {
            xi.devices.remove_swap(i);
            xi_retire_source(id);
          } else {
            ++i;
          }
        }
      }
      bool prox_changed = xi_sync_prox();
      if (was_empty != xi.devices.empty() || prox_changed)
        for (Window* w = g.windows; w; w = w->next)
          if (!w->dead) xi_select(w);
    }
    return;
  }
  if (type == XI_DeviceChanged) {
    const auto& e = *(const XiDeviceChangedEvent*)data;
    if (e.reason == XISlaveSwitch) {
      for (Window* w = g.windows; w; w = w->next)
        if (!w->dead) xi_hover_leave(w, e.sourceid, e.deviceid, true, 0);
    } else if (e.reason == XIDeviceChange) {
      xi_refresh();
    }
    return;
  }
  if (type == XI_Leave || type == XI_Enter) {
    const auto& e = *(XiEnterEvent*)data;
    Window* w = find(e.event);
    if (!w || !xi_accept_event(w, e.serial)) return;
    u8 mods = mods_of(e.mods.effective);
    // A grab by another client takes away the remainder of an active press.
    if (type == XI_Leave && e.mode == XINotifyGrab) {
      xi_cancel(w, 0, e.deviceid, mods, XiCancelAll);
      if (!w->dead) xi_hover_leave(w, 0, e.deviceid, true, mods);
    }
    if (w->dead) return;
    auto* d = xi_device(e.sourceid);
    if (d) {
      if (d->touch) return;
      V2 pos = {(f32)e.event_x / w->scale, (f32)e.event_y / w->scale};
      if (type == XI_Enter) {
        PointerInfo p = {.id = 0x80000000u | (u32)d->source,
                         .type = PointerType::Pen,
                         .pen = (u8)(d->eraser ? PenInverted : 0),
                         .tilt = d->tilt};
        xi_hover_set(w, d->source, e.deviceid, p, pos);
      } else if (xi_slot(w, d->source, 0) == w->contacts.len) {
        xi_hover_leave(w, d->source, 0, false, mods);
      }
      return;
    }
    if (xi_retired(e.sourceid)) return;
    w->mouse_inside = type == XI_Enter;
    if (type == XI_Leave) {
      emit(w, {.kind = EventKind::MouseLeave, .mods = mods, .pos = {(f32)e.event_x / w->scale, (f32)e.event_y / w->scale}});
    }
    return;
  }
  if (type != XI_TouchBegin && type != XI_TouchUpdate && type != XI_TouchEnd && type != XI_ButtonPress &&
      type != XI_ButtonRelease && type != XI_Motion)
    return;
  const auto& e = *(XiDeviceEvent*)data;
  if (drag.active && (type == XI_Motion || type == XI_ButtonPress || type == XI_ButtonRelease)) {
    if (e.flags & XIPointerEmulated) return;
    if (type == XI_Motion) {
      if (!drag.released) drag_motion((i32)e.root_x, (i32)e.root_y, (unsigned)e.mods.effective, e.time);
    } else if (type == XI_ButtonPress) {
      if (!drag.released) {
        drag_leave_target();
        drag_end({});
      }
    } else if (!drag.released && e.detail >= 1 && e.detail <= 3) {
      unsigned bit = 1u << (e.detail - 1);
      if (drag.button_mask & bit) {
        drag.button_mask &= ~bit;
        if (!drag.button_mask) drag_release(e.time);
      }
    }
    return;
  }
  Window* w = find(e.event);
  if (!w || !xi_accept_event(w, e.serial) || !w->shown) return;
  if (e.time) g.last_time = e.time;
  if ((type == XI_Motion || type == XI_ButtonPress) && !(e.flags & XIPointerEmulated)) {
    xi_hover_leave(w, e.sourceid, e.deviceid, true, mods_of(e.mods.effective));
    if (w->dead) return;
  }
  if (auto* d = xi_device(e.sourceid)) {
    if (d->touch && (type == XI_ButtonPress || type == XI_ButtonRelease || type == XI_Motion)) {
      if (e.flags & XIPointerEmulated) return;
      // Some direct devices also provide real mouse buttons.
    } else {
      xi_pointer(w, *d, e);
      return;
    }
  } else if (xi_retired(e.sourceid)) {
    return;
  }
  // Keep the existing mouse click, wheel and drag behavior. Emulated scroll buttons
  // from a regular mouse/touchpad are intentional (not a duplicate touch contact).
  if (type == XI_Motion) {
    w->mouse = {(f32)(int)e.event_x / w->scale, (f32)(int)e.event_y / w->scale};
    emit(w, {.kind = EventKind::MouseMove, .mods = mods_of(e.mods.effective), .pos = w->mouse});
  } else if (type == XI_ButtonPress || type == XI_ButtonRelease) {
    XButtonEvent b = {};
    b.time = e.time;
    b.x = (int)e.event_x;
    b.y = (int)e.event_y;
    b.state = e.mods.effective;
    b.button = e.detail;
    button_event(w, b, type == XI_ButtonPress, e.deviceid, e.sourceid);
  }
}
