#include "ui/a11y.h"

using namespace iw;
using namespace iw::ui;

bool example(const Document* doc, const Element* item) {
  const AccessProps props = access_props(doc, item);
  return props.range.has && !props.range.indeterminate && !(access_states(doc, item) & AxDisabled);
}
bool announces(const Element* node) { return access_live(node) != LiveSetting::Off; }
