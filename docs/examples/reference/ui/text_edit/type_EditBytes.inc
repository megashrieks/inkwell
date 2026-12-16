#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

Str example(const TextRecord& record) { return record.inserted.len() ? record.inserted.str() : record.removed.str(); }
