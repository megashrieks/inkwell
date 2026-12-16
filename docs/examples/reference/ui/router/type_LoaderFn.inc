#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

constexpr LoaderFn count = +[](const LoaderArgs&, Load result) { result.resolve(7); };
