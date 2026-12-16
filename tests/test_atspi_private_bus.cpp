// A disposable daemon on its own Linux abstract socket; never consult a display, a session bus
// address or a user's accessibility registry. The second connection plays registry and reader.
#include "test.h"
#include "ui/atspi_service.h"

namespace iw::test_private_atspi {
using namespace platform;
using namespace ui::atspi;
using ui::testing::Screen;

struct Daemon {
  pid_t pid = -1;
  bool missing = false;
  char address[124]{};
  bool start() {
    snprintf(address, sizeof address, "unix:abstract=inkwell_atspi_%ld_%llu", (long)getpid(), (unsigned long long)time_ns());
    char option[150];
    snprintf(option, sizeof option, "--address=%s", address);
    char* argv[] = {(char*)"dbus-daemon", (char*)"--session",         option, (char*)"--nofork",
                    (char*)"--nopidfile", (char*)"--print-address=1", nullptr};
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC)) return false;
    posix_spawn_file_actions_t actions;
    int err = posix_spawn_file_actions_init(&actions);
    if (!err) {
      err = posix_spawn_file_actions_adddup2(&actions, pipefd[1], STDOUT_FILENO);
      pid_t child;
      if (!err) {
        err = posix_spawnp(&child, argv[0], &actions, nullptr, argv, environ);
        missing = err == ENOENT;
      }
      if (!err) pid = child;
      posix_spawn_file_actions_destroy(&actions);
    }
    close(pipefd[1]);
    pollfd p{pipefd[0], POLLIN, 0};
    char echoed[256];
    ssize_t n = !err && poll(&p, 1, 2000) > 0 ? read(p.fd, echoed, sizeof echoed) : -1;
    close(pipefd[0]);
    return n > 0 && starts_with(Str(echoed, (usize)n), cstr(address));
  }
  ~Daemon() {
    if (pid > 0) {
      kill(pid, SIGCONT); // also clean up a fixture that stopped during the delayed handshake
      kill(pid, SIGTERM);
      while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {
      }
    }
  }
};

static Service* active;
struct Peer {
  DBusApi* d;
  DBusConnection* conn = nullptr;
  Service provider;
  View* view = nullptr;
  bool connected = false;
  ~Peer() {
    if (view) provider.model.detach(view);
    if (connected) {
      provider.reset();
      x11_access_disconnect();
    }
    active = nullptr;
    if (conn) {
      d->connection_close(conn);
      d->connection_unref(conn);
    }
  }
  // Both ends progress on this thread. Always inspect buffered messages before waiting on fds.
  DBusMessage* take(u32 reply, const char* member = nullptr) {
    u64 end = time_ns() + 2'000'000'000ull;
    do {
      bus_queued();
      d->read_write(conn, 0);
      while (auto* m = d->pop_message(conn)) {
        if ((reply && d->get_reply_serial(m) == reply) || (member && cstr(d->get_member(m)) == cstr(member))) return m;
        d->unref(m);
      }
      int fd = -1;
      d->get_unix_fd(conn, &fd);
      pollfd fds[] = {access_pollfd(), {fd, (short)(POLLIN | (d->has_messages_to_send(conn) ? POLLOUT : 0)), 0}};
      if (poll(fds, 2, 20) > 0 && fds[0].revents) access_ready(fds[0].revents);
    } while (time_ns() < end);
    return nullptr;
  }
  template<class Fill> u32 send(DBusMessage* m, Fill fill) {
    if (!m) return 0;
    u32 serial = 0;
    Writer w{d};
    Iter i;
    d->iter_init_append(m, &i);
    fill(w, i);
    if (w.ok) d->send(conn, m, &serial);
    d->unref(m);
    return serial;
  }
  template<class Fill> DBusMessage* call(const char* dest, const char* path, const char* iface, const char* method, Fill fill) {
    u32 serial = send(d->new_method_call(dest, path, iface, method), fill);
    return serial ? take(serial) : nullptr;
  }
  // Own the reply even when a REQUIRE stops the fixture.
  struct Message {
    DBusApi* d;
    DBusMessage* m;
    ~Message() {
      if (m) d->unref(m);
    }
    bool signature(Str sig) const { return m && d->get_type(m) == 2 && cstr(d->get_signature(m)) == sig; }
  };
  String ref_path(DBusMessage* m) {
    Iter i, pair;
    d->iter_init(m, &i);
    d->iter_recurse(&i, &pair);
    d->iter_next(&pair);
    const char* path;
    d->iter_get_basic(&pair, &path);
    return String(cstr(path));
  }
};

ISOLATED_TEST(ui_atspi_private_bus_roundtrip) {
  Daemon daemon;
  bool started = daemon.start();
  if (daemon.missing) return test::skip("dbus-daemon unavailable for private AT-SPI fixture");
  REQUIRE(started);
  Screen screen;
  screen.mount(ui::test_atspi::controls);
  DBusApi* d = dbus_lib();
  REQUIRE(d);
  Peer peer{d};
  peer.conn = d->open_private(daemon.address, nullptr);
  REQUIRE(peer.conn);
  d->set_exit_on_disconnect(peer.conn, 0);
  REQUIRE(d->bus_register(peer.conn, nullptr));
  using Reply = Peer::Message;
  const char* own_name = d->bus_get_unique_name(peer.conn);
  Reply acquired{d, peer.call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
                              [](Writer& w, Iter& i) {
                                u32 flags = 4;
                                w.string(i, registry);
                                w.basic(i, 'u', &flags);
                              })};
  REQUIRE(acquired.signature("u"));
  Iter i;
  u32 outcome = 0;
  d->iter_init(acquired.m, &i);
  d->iter_get_basic(&i, &outcome);
  REQUIRE(outcome == 1);
  d->bus_add_match(peer.conn, "type='signal',interface='org.a11y.atspi.Event.Object'", nullptr);

  active = &peer.provider;
  REQUIRE(kill(daemon.pid, SIGSTOP) == 0);
  int stopped = 0;
  REQUIRE(waitpid(daemon.pid, &stopped, WUNTRACED) == daemon.pid && WIFSTOPPED(stopped));
  REQUIRE(x11_access_connect(
      daemon.address, [](AccessBus* b) { EXPECT(b && active->start(b)); }, [](DBusMessage* m) { active->message(m); },
      [] { active->reset(); }));
  peer.connected = true;
  // The actual server cannot answer yet. Dispatch a posted UI callback without initializing X11.
  g.wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  REQUIRE(g.wake_fd >= 0);
  REQUIRE(pthread_mutex_init(&g.post_lock, nullptr) == 0);
  bool posted = false;
  post([&posted] { posted = true; });
  run_posted();
  EXPECT(posted && !active->bus);
  pthread_mutex_destroy(&g.post_lock);
  close(g.wake_fd);
  g.wake_fd = -1;
  peer.view = active->model.attach(&screen.doc, &screen.rt.text_input);
  active->model.activate(peer.view, true);
  REQUIRE(kill(daemon.pid, SIGCONT) == 0);
  Reply embed{d, peer.take(0, "Embed")};
  REQUIRE(embed.m && cstr(d->get_signature(embed.m)) == "(so)");
  EXPECT_EQ(peer.ref_path(embed.m).str(), cstr(root_path));
  const char* app = d->get_sender(embed.m);
  peer.send(d->new_method_return(embed.m), [&](Writer& w, Iter& a) { w.ref(a, own_name, root_path); });
  Reply snapshot{d, peer.take(0, "GetRegisteredEvents")};
  REQUIRE(snapshot.m);
  EXPECT_EQ(screen.doc.access, nullptr);
  peer.send(d->new_method_return(snapshot.m), [&](Writer& w, Iter& a) {
    w.container(a, 'a', "(ss)", [&](Iter& list) {
      w.container(list, 'r', nullptr, [&](Iter& event) {
        w.string(event, own_name);
        w.string(event, "Object:StateChanged:focused");
      });
    });
  });
  auto at_zero = [](Writer& w, Iter& a) {
    i32 index = 0;
    w.basic(a, 'i', &index);
  };
  auto empty = [](Writer&, Iter&) {};
  Reply document{d, peer.call(app, root_path, accessible, "GetChildAtIndex", at_zero)};
  REQUIRE(document.signature("(so)"));
  String document_path = peer.ref_path(document.m);
  Reply button{d, peer.call(app, document_path.c_str(), accessible, "GetChildAtIndex", at_zero)};
  REQUIRE(button.signature("(so)"));
  String path = peer.ref_path(button.m);
  Reply role{d, peer.call(app, path.c_str(), accessible, "GetRole", empty)};
  REQUIRE(role.signature("u"));
  u32 got_role = 0;
  d->iter_init(role.m, &i);
  d->iter_get_basic(&i, &got_role);
  EXPECT_EQ(got_role, 43);
  Reply name{d, peer.call(app, path.c_str(), properties, "Get", [](Writer& w, Iter& a) {
               w.string(a, accessible);
               w.string(a, "Name");
             })};
  REQUIRE(name.signature("v"));
  Iter value;
  const char* text = nullptr;
  d->iter_init(name.m, &i);
  d->iter_recurse(&i, &value);
  REQUIRE(d->iter_get_arg_type(&value) == 's');
  d->iter_get_basic(&value, &text);
  EXPECT_EQ(cstr(text), "Save");
  REQUIRE(active->model.listening);
  screen.focus(screen.get_by_role(ui::Role::Button, "Save"));
  peer.view->finish_input();
  Reply signal{d, peer.take(0, "StateChanged")};
  REQUIRE(signal.m && cstr(d->get_signature(signal.m)) == "siiva{sv}");
  EXPECT_EQ(cstr(d->get_path(signal.m)), path.str());
  i32 on = 0;
  d->iter_init(signal.m, &i);
  d->iter_get_basic(&i, &text);
  d->iter_next(&i);
  d->iter_get_basic(&i, &on);
  EXPECT_EQ(cstr(text), "focused");
  EXPECT_EQ(on, 1);
  // Replace the registry without replacing the bus. The new owner must get its own Embed and
  // snapshot. An empty snapshot must not inherit the original reader's focus interest.
  Peer second{d};
  second.conn = d->open_private(daemon.address, nullptr);
  REQUIRE(second.conn);
  d->set_exit_on_disconnect(second.conn, 0);
  REQUIRE(d->bus_register(second.conn, nullptr));
  Reply released{d, peer.call(bus_name, bus_path, bus_name, "ReleaseName", [](Writer& w, Iter& a) { w.string(a, registry); })};
  REQUIRE(released.signature("u"));
  Reply barrier{d, peer.call(app, root_path, accessible, "GetRole", empty)};
  REQUIRE(barrier.signature("u"));
  EXPECT(!active->model.listening && !active->owner.len());
  Reply acquired2{d, second.call(bus_name, bus_path, bus_name, "RequestName", [](Writer& w, Iter& a) {
                    u32 flags = 4;
                    w.string(a, registry);
                    w.basic(a, 'u', &flags);
                  })};
  REQUIRE(acquired2.signature("u"));
  Reply embed2{d, second.take(0, "Embed")};
  REQUIRE(embed2.m && cstr(d->get_signature(embed2.m)) == "(so)");
  const char* owner2 = d->bus_get_unique_name(second.conn);
  EXPECT(cstr(owner2) != cstr(own_name));
  second.send(d->new_method_return(embed2.m), [&](Writer& w, Iter& a) { w.ref(a, owner2, root_path); });
  Reply snapshot2{d, second.take(0, "GetRegisteredEvents")};
  REQUIRE(snapshot2.m);
  second.send(d->new_method_return(snapshot2.m), [](Writer& w, Iter& a) { w.container(a, 'a', "(ss)", [](Iter&) {}); });
  Reply barrier2{d, second.call(app, root_path, accessible, "GetRole", empty)};
  REQUIRE(barrier2.signature("u"));
  EXPECT_EQ(active->owner.str(), cstr(owner2));
  EXPECT(!active->model.listening);
  screen.ui.unmount();
  Reply stale{d, peer.call(app, path.c_str(), accessible, "GetRole", empty)};
  REQUIRE(stale.m);
  EXPECT_EQ(cstr(d->get_error_name(stale.m)), "org.freedesktop.DBus.Error.UnknownObject");
}
}  // namespace iw::test_private_atspi
