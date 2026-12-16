#include "format/json.h"
#include "model/model.h"
#include "ui/router.h"

using namespace iw::ui;
Node* Shell() { return div("flex"); }
inline constexpr Route Root = {.path = "/", .component = Shell};

int main() {
  const Route* routes[] = {&Root};
  Router router(routes);
  iw::Arena arena{};
  iw::json::Value settings;
  bool matched = iw::json::parse(R"({"route":"/"})", arena, &settings) &&
                 settings.find("route").string() == router.location().path;
  iw::arena_destroy(arena);
  // The document model links from the same library object.
  matched = matched && iw::model::mem_stats().live_objects >= 0;
  return matched ? 0 : 1;
}
