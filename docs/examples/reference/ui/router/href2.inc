#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
constexpr auto note = route<NoteParams>({.path = "/notes/:id"});
Str example() { return href(note, {.id = "23"}); }
