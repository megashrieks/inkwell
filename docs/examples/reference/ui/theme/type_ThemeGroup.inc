#include "ui/theme.h"

using namespace iw;
using namespace iw::ui;

auto example(const ThemeRow& theme) { return theme.modes() == ThemeGroup::DarkOnly; }
