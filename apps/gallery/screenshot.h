#pragma once
// Gallery-only command, also exercised directly by the tests. No window system initialization.
#include "gallery_app.h"
#include "../screenshot.h"

namespace gallery::shots {

inline Node* CaptureCalendar() {
  return calendar_page([]() { return calendar_examples({2025, 6, 12}); });
}

inline Str filename(const Route* route) { return route->index ? Str("overview") : route->path; }

inline int command(
    Slice<const char* const> args, String& err,
    capture::Output save = capture::write_png) {
  if (args.len < 2 || !*args[0] || !*args[1] || starts_with(cstr(args[1]), "--")) {
    err.append("usage: gallery --screenshot ROUTE OUT.png [options] or --screenshot all DIRECTORY");
    return 2;
  }
  capture::Options o;
  if (!capture::parse(o, {args.data + 2, args.len - 2}, err)) return 2;
  Str name = cstr(args[0]), out = cstr(args[1]);
  bool all = name == "all";
  if (starts_with(name, "/")) name = sub(name, 1);
  if (name.empty()) name = "overview";
  if (all && !dir_create(out)) {
    err.appendf("cannot create directory '%s'; choose a writable --screenshot all destination", args[1]);
    return 1;
  }
  for (const Route* r : routes::kTable) {
    if (r->path == "*" || (!all && filename(r) != name)) continue;
    String path("/"), file(out);
    path.append(r->path);
    if (all) {
      file.append('/');
      file.append(filename(r));
      file.append(".png");
    }
    Route calendar = routes::Calendars;
    calendar.component = CaptureCalendar;
    const Route* table[IW_COUNT(routes::kTable)];
    for (usize i = 0; i < IW_COUNT(table); i++)
      table[i] = routes::kTable[i] == &routes::Calendars ? &calendar : routes::kTable[i];
    Router router(table, {.initial = path.str()});
    int status = capture::capture_and_save("gallery", path.str(), file.str(), o, err, save, [&](testing::Screen& s) {
      s.mount(Gallery, GalleryProps{.router = &router, .stats = false});
    });
    if (status) return status;
    if (!all) return 0;
  }
  if (all) return 0;
  err.appendf("unknown gallery route '%s'. Valid routes: /", args[0]);
  for (const Route* r : routes::kTable)
    if (r->path != "*") {
      err.append(", ");
      err.append(filename(r));
    }
  err.append(", all");
  return 2;
}

}  // namespace gallery::shots
