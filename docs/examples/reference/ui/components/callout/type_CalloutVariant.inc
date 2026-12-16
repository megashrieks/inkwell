#include "ui/components/callout.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

auto example() {
  (void)callout_icon_classes(CalloutVariant::Tip);
  (void)callout_default_icon(CalloutVariant::Warning);
  (void)callout_variant_name(CalloutVariant::Danger);
  return callout_classes(CalloutVariant::Info);
}
