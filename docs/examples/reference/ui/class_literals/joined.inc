#include "ui/class_literals.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::class_literals;

inline constexpr Str size = "text-sm";
inline constexpr Str weight = "font-bold";
constexpr Str heading = joined<size, weight>;
