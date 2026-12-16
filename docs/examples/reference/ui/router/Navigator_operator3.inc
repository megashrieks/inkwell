#include "ui/router.h"

using namespace iw;
using namespace iw::ui;

struct NoteParams { Str id; };
constexpr auto note = route<NoteParams>({.path = "/notes/:id"});
void example(Navigator& nav) { nav(note, {.id = "23"}); }
