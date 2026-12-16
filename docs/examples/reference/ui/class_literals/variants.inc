#include "ui/class_literals.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::class_literals;

inline constexpr Str base = "rounded";
inline constexpr Str tones[] = {"bg-primary", "bg-muted"};
constexpr auto choices = variants<base, tones>();
