#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
NoteParams example(Params params) { return params.as<NoteParams>(); }
