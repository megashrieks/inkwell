#pragma once
// Headless PNGs of the playground (debug builds' --screenshot, and the tests): the app mounted on a
// CPU canvas with the tools asked for, captured by the apps' shared capture code (its options:
// --size, --scale, --theme, --mode, --state, --element, --at, --frames), plus the playground's own:
//   --tool inspector|events|hud   opens that tool
//   --timing                      shows the HUD with wall-clock frame and stage times
//   --inspect SELECTOR            the inspector shows that element (a test id, #id, text=, role=), also
//                                 beside --tool hud; not with --tool events (they share the dock)
//   --classes TEXT                typed into the class editor's element classes (/classes)
#include "app.h"
#include "../screenshot.h"

namespace playground::shots {

struct Options {
  capture::Options capture;
  Str tool;
  Str inspect;
  Str classes;
  bool timing = false;
};

inline bool parse(Options& o, Slice<const char* const> args, String& err) {
  Array<const char*> rest;
  for (usize i = 0; i < args.len; i++) {
    Str key = cstr(args[i]);
    if (key == "--timing") {
      o.timing = true;
      continue;
    }
    if (key != "--tool" && key != "--inspect" && key != "--classes") {
      rest.push(args[i]);
      if (i + 1 < args.len) rest.push(args[++i]);  // shared capture options take one value
      continue;
    }
    if (++i == args.len || !*args[i] || starts_with(cstr(args[i]), "--")) {
      err.appendf("%.*s needs a value; see --screenshot <route> <out.png> [options]", (int)key.len(), key.ptr);
      return false;
    }
    Str v = cstr(args[i]);
    if (key == "--tool") {
      if (v != "inspector" && v != "events" && v != "hud") {
        err.appendf("--tool '%s': use inspector, events or hud", args[i]);
        return false;
      }
      o.tool = v;
    } else if (key == "--inspect") {
      o.inspect = v;
    } else {
      o.classes = v;
    }
  }
  if (o.tool == "events" && o.inspect.len()) {
    err.append("--inspect shows the inspector, which shares the dock with the event log: drop --tool events");
    return false;
  }
  return capture::parse(o.capture, rest.slice(), err);
}

// Mounts the playground on s at the router's page and applies the options: the tools, the inspected
// element, the typed classes. tools and router outlive s. False (with err) when the page is missing.
inline bool prepare(testing::Screen& s, Tools& tools, Router& router, Str path, const Options& o, String& err) {
  // Scroll restoration shows overlay scrollbars until a real time: the fake clock starts there.
  s.clock = time_ns();
  tools.timing = o.timing ? StageTiming::On : StageTiming::Off;
  tools_attach(&tools, &s.rt);
  s.mount(Playground, PlaygroundProps{&router, &tools});
  if (s.errors) return false;
  if (s.query_by_role(testing::Role::Heading, "Nothing here")) {
    err.appendf("no playground page at '%.*s'", (int)path.len(), path.ptr);
    return false;
  }
  // The HUD floats; the dock holds the inspector (also for --inspect) or the event log.
  if (o.timing || o.tool == "hud") tools_set_hud(&tools, true);
  if (o.tool == "inspector" || o.tool == "events" || o.inspect.len()) tools_set_dock(&tools, true, o.tool == "events");
  s.act();
  if (o.inspect.len()) {
    Element* el = capture::select(s, o.inspect, err);
    if (!el) return false;
    tools_select(&tools, el);
    s.act();
  }
  if (o.classes.len()) {
    Element* area = s.query_by_label_text("Element classes");
    if (!area) {
      err.append("--classes types into the class editor: use the route /classes");
      return false;
    }
    s.click(area);
    s.key(platform::Key::A, platform::ModCtrl);
    s.key(platform::Key::Backspace);
    s.type(area, o.classes);
  }
  return true;
}

// Renders the page at path (a playground route such as /components/button) into png.
inline bool render(Str path, const Options& o, Arena& arena, Slice<const u8>& png, String& err) {
  Router router(routes::kTable, {.initial = path});
  Tools tools;  // outlives the screen render_png makes, as the router does
  capture::Options capture;  // o.capture's (an Array: no copy constructor)
  capture.width = o.capture.width;
  capture.height = o.capture.height;
  capture.scale = o.capture.scale;
  capture.mode = o.capture.mode;
  capture.theme = o.capture.theme;
  capture.state = o.capture.state;
  capture.element = o.capture.element;
  capture.times.append(o.capture.times.data, o.capture.times.len);
  capture.fail_on_unknown_classes = o.classes.empty();  // typed classes may be unknown on purpose
  bool ok = capture::render_png(capture, arena, png, err, [&](testing::Screen& s) { prepare(s, tools, router, path, o, err); });
  return ok && !err.len();
}

// Every page: the overview, the sections, each component page (gallery pages and the
// playground's own).
template<class F> void each_page(F f) {
  for (const Route* r : routes::kTable) {
    if (r == &routes::Component || r == &routes::Missing) continue;
    String p("/");
    if (!r->index) p.append(r->path);
    f(p.str());
  }
  for (const gallery::NavItem& it : gallery::kNavItems) {
    if (it.route->index) continue;
    String p("/components/");
    p.append(it.route->path);
    f(p.str());
  }
  for (const ExtraComponent& c : kExtraComponents) {
    String p("/components/");
    p.append(c.path);
    f(p.str());
  }
}

// A page's file name: its path with '/' as '-' ("components-button"), the overview's "overview".
inline String file_name(Str path) {
  String name;
  for (char c : sub(path, 1)) name.append(c == '/' ? '-' : c);
  if (!name.len()) name.append("overview");
  return name;
}

inline int command(
    Slice<const char* const> args, String& err,
    capture::Output save = capture::write_png) {
  if (args.len < 2 || !*args[0] || starts_with(cstr(args[0]), "--") || !*args[1] || starts_with(cstr(args[1]), "--")) {
    err.append("usage: playground --screenshot ROUTE OUT.png [options] or --screenshot all DIRECTORY");
    return 2;
  }
  Options o;
  if (!parse(o, {args.data + 2, args.len - 2}, err)) return 2;
  Str route = cstr(args[0]), out = cstr(args[1]);
  auto shoot = [&](Str path, Str file) {
    ArenaScope scope(scratch());
    Slice<const u8> png;
    if (!render(path, o, scratch(), png, err)) {
      err.appendf(" (playground route '%.*s')", (int)path.len(), path.ptr);
      return 1;
    }
    if (!save(file, png)) {
      err.appendf("cannot write '%.*s'; create the parent directory and check permissions and disk space", (int)file.len(), file.ptr);
      return 1;
    }
    return 0;
  };
  if (route != "all") {
    String path;
    if (!starts_with(route, "/")) path.append('/');
    path.append(route);
    return shoot(path.str(), out);
  }
  if (!dir_create(out)) {
    err.appendf("cannot create directory '%s'; choose a writable --screenshot all destination", args[1]);
    return 1;
  }
  int status = 0;
  each_page([&](Str path) {
    if (status) return;
    String file(out);
    file.append('/');
    file.append(file_name(path).str());
    file.append(".png");
    status = shoot(path, file.str());
  });
  return status;
}

}  // namespace playground::shots
