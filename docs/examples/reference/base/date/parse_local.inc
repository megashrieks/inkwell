#include "base/date.h"

using namespace iw;

bool example(Str entry, Date* date) { return date_parse(entry, kLocaleEnGB, date); }
