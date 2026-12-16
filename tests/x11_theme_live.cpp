// Standalone private-server regression. Run only via tools/test_x11_theme.sh.
#include "base/base.cpp"
#include "platform/platform_x11.cpp"

namespace {
using namespace iw;
namespace p = iw::platform;

struct Settings {
  Display* d;
  XWindow win;
  Atom prop;
  u8 serial = 0;
  void open() {
    d = XOpenDisplay(nullptr);
    IW_CHECK(d);
    win = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 1, 1, 0, 0, 0);
    Atom sel = XInternAtom(d, "_XSETTINGS_S0", False);
    IW_CHECK(!XGetSelectionOwner(d, sel));
    XSetSelectionOwner(d, sel, win, CurrentTime);
    IW_CHECK(XGetSelectionOwner(d, sel) == win);
    prop = XInternAtom(d, "_XSETTINGS_SETTINGS", False);
  }
  void write(Str theme) {
    u8 data[64] = {};
    IW_CHECK(theme.len() <= sizeof data - 40);
    data[8] = data[12] = 1;
    data[4] = data[32] = ++serial;
    data[14] = 13;
    memcpy(data + 16, "Net/ThemeName", 13);
    data[36] = (u8)theme.len();
    memcpy(data + 40, theme.ptr, theme.len());
    XChangeProperty(d, win, prop, prop, 8, PropModeReplace, data, 40 + (((int)theme.len() + 3) & ~3));
    XSync(d, False);
  }
} settings;

struct Listener final : p::App {
  String seen;
  bool nest = false;
  void on_frame(p::Window*) override {}
  void on_event(p::Window*, const p::Event& e) override {
    if (e.kind != p::EventKind::SystemTheme) return;
    bool dark = p::system_theme().dark;
    seen.append(dark ? 'D' : 'L');
    if (dark && nest) {
      nest = false;
      settings.write("Day");
      p::pump();
    }
  }
  void show() {
    auto* w = p::window_create({.width = 64, .height = 48}, this);
    IW_CHECK(w);
    p::window_show(w);
  }
};

bool xsettings(bool nested) {
  settings.write("Day");
  Listener second, first;
  if (nested) {
    (void)p::system_theme();  // isolate delivery from the independent first-show regression
    second.show();
    first.nest = true;
  }
  first.show();
  if (first.seen.len() || second.seen.len()) return false;
  settings.write("Day-dark");
  p::pump();
  if (!nested) {
    if (first.seen.str() != "D") {
      printf("after Day-dark: %s\n", first.seen.c_str());
      return false;
    }
    settings.write("Night-dark");
    p::pump();
  }
  printf("first=%s second=%s\n", first.seen.c_str(), second.seen.c_str());
  return nested ? first.seen.str() == "DL" && second.seen.str() == "DL" : first.seen.str() == "D";
}

constexpr const char* portal = "org.freedesktop.portal.Desktop";
struct Service {
  p::DBusApi* api = nullptr;
  p::DBusMessage* call = nullptr;
  ~Service() {
    if (call) api->unref(call);
    if (api) p::theme_bus_drop(api);
  }
  void open() {
    api = p::dbus_load();
    IW_CHECK(api);
    api->conn = api->bus_get_private(0, nullptr);
    IW_CHECK(api->conn);
    api->set_exit_on_disconnect(api->conn, 0);
  }
  bool receive() {
    api->read_write(api->conn, 0);
    while (auto* msg = api->pop_message(api->conn)) {
      if (api->get_type(msg) == 1) {
        call = msg;
        return true;
      }
      api->unref(msg);
    }
    return false;
  }
  void signal_scheme(void* lib, u32 scheme) {
    auto make = (p::DBusMessage* (*)(const char*, const char*, const char*))dlsym(lib, "dbus_message_new_signal");
    IW_CHECK(make);
    auto* msg = make("/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "SettingChanged");
    p::DBusMessageIter args, v;
    api->iter_init_append(msg, &args);
    const char* fields[] = {"org.freedesktop.appearance", "color-scheme"};
    for (const char*& field : fields) api->iter_append_basic(&args, p::kDBusString, &field);
    api->iter_open_container(&args, p::kDBusVariant, "u", &v);
    api->iter_append_basic(&v, p::kDBusUint32, &scheme);
    api->iter_close_container(&args, &v);
    IW_CHECK(api->send(api->conn, msg, nullptr));
    api->flush(api->conn);
    api->unref(msg);
  }
  void answer(void* lib, u32 scheme, bool with_accent = false) {
    auto make = (p::DBusMessage* (*)(p::DBusMessage*))dlsym(lib, "dbus_message_new_method_return");
    IW_CHECK(make && call);
    auto* msg = make(call);
    p::DBusMessageIter args, spaces, space, keys;
    api->iter_init_append(msg, &args);
    api->iter_open_container(&args, p::kDBusArray, "{sa{sv}}", &spaces);
    api->iter_open_container(&spaces, p::kDBusDictEntry, nullptr, &space);
    const char* ns = "org.freedesktop.appearance";
    api->iter_append_basic(&space, p::kDBusString, &ns);
    api->iter_open_container(&space, p::kDBusArray, "{sv}", &keys);
    p::dbus_dict_entry(api, &keys, scratch(), "color-scheme", p::kDBusUint32, "u", &scheme);
    if (with_accent) {
      p::DBusMessageIter entry, variant, channels;
      api->iter_open_container(&keys, p::kDBusDictEntry, nullptr, &entry);
      const char* key = "accent-color";
      api->iter_append_basic(&entry, p::kDBusString, &key);
      api->iter_open_container(&entry, p::kDBusVariant, "(ddd)", &variant);
      api->iter_open_container(&variant, p::kDBusStruct, nullptr, &channels);
      double accent[] = {230.0 / 255, 180.0 / 255, 80.0 / 255};
      for (double c : accent) api->iter_append_basic(&channels, p::kDBusDouble, &c);
      api->iter_close_container(&variant, &channels);
      api->iter_close_container(&entry, &variant);
      api->iter_close_container(&keys, &entry);
    }
    api->iter_close_container(&space, &keys);
    api->iter_close_container(&spaces, &space);
    api->iter_close_container(&args, &spaces);
    IW_CHECK(api->send(api->conn, msg, nullptr));
    api->flush(api->conn);
    api->unref(msg);
    api->unref(call);
    call = nullptr;
  }
};

template<class Check> bool until(Check check) {
  for (u64 end = time_ns() + 3000000000ull;;) {
    p::pump();
    if (check()) return true;
    if (time_ns() >= end) return false;
    usleep(1000);
  }
}

bool ownership() {
  void* lib = dlopen("libdbus-1.so.3", RTLD_NOW | RTLD_LOCAL);
  IW_CHECK(lib);
  auto acquire = (int (*)(p::DBusConnection*, const char*, unsigned, p::DBusError*))dlsym(lib, "dbus_bus_request_name");
  auto release = (int (*)(p::DBusConnection*, const char*, p::DBusError*))dlsym(lib, "dbus_bus_release_name");
  auto owned = (u32 (*)(p::DBusConnection*, const char*, p::DBusError*))dlsym(lib, "dbus_bus_name_has_owner");
  IW_CHECK(acquire && release && owned);
  Service a{}, b{};
  a.open();
  b.open();
  IW_CHECK(acquire(a.api->conn, portal, 1, nullptr) == 1);
  settings.write("Day-dark");
  IW_CHECK(p::init());
  Listener app;
  (void)p::system_theme();
  app.show();
  if (!until([&] { return a.receive(); })) return false;
  a.signal_scheme(lib, 2);  // the existing owner's live setting must not wait for its held ReadAll
  if (!until([&] { return app.seen.str() == "L"; })) return false;
  a.answer(lib, 1, true);  // older dark snapshot fills only the previously unsignalled accent
  if (!until([&] { return p::system_theme().accent == rgb(0xe6b450); })) return false;
  printf("after current snapshot: %s\n", app.seen.c_str());
  if (app.seen.str() != "LL" || p::system_theme().dark) return false;
  IW_CHECK(release(a.api->conn, portal, nullptr) == 1);
  if (!until([&] { return app.seen.str() == "LLD"; })) {
    printf("after service loss: %s\n", app.seen.c_str());
    return false;
  }
  IW_CHECK(acquire(a.api->conn, portal, 1, nullptr) == 1);
  if (!until([&] { return a.receive(); })) return false;  // leave A's new ReadAll outstanding
  IW_CHECK(acquire(b.api->conn, portal, 2, nullptr) == 1);
  if (!until([&] { return b.receive(); })) return false;
  a.answer(lib, 2, true);
  // A synchronous call on A fences the old reply at the daemon before we pump the app.
  IW_CHECK(owned(a.api->conn, portal, nullptr));
  pollfd fd = {p::theme_fd(), POLLIN, 0};
  if (poll(&fd, 1, 3000) != 1) return false;
  p::pump();
  if (app.seen.str() != "LLD" || !p::system_theme().dark || p::system_theme().accent.a) return false;
  b.answer(lib, 2);
  bool ok = until([&] { return app.seen.str() == "LLDL"; });
  printf("portal transitions=%s\n", app.seen.c_str());
  return ok;
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 2 || !getenv("IW_PRIVATE_THEME_FIXTURE") || !getuid()) return 2;
  XInitThreads();
  if (!strcmp(argv[1], "auth")) {
    Display* d = XOpenDisplay(nullptr);
    if (d) XCloseDisplay(d);
    return d ? 0 : 1;
  }
  settings.open();
  if (!strcmp(argv[1], "portal")) return ownership() ? 0 : 1;
  IW_CHECK(p::init());
  return xsettings(!strcmp(argv[1], "nested")) ? 0 : 1;
}
