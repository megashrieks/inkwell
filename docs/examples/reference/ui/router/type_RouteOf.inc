#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
constexpr RouteOf<NoteParams> note = route<NoteParams>({.path = "/notes/:id"});
