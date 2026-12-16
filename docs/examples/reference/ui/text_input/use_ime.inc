#include "ui/text_input.h"

using namespace iw;
using namespace iw::ui;

// A cell editor that draws its own text: the value, then the preedit underlined with the caret
// after it. It saves when focus leaves, committing any active preedit first.
struct Cell {
  String value;
  Composition preedit;
  String saved;
};

Node* example() {
  auto cell = use_state_with([] {
    Cell c;
    c.value.append("Quarterly notes");
    c.saved.append("Quarterly notes");
    return c;
  });
  Ref<Element*> view = use_ref<Element*>(nullptr), preedit = use_ref<Element*>(nullptr);
  Ime ime = use_ime(view, {
      .caret_rect = [preedit] {
        Element* e = preedit.get();
        return e ? Rect{e->rect.x1, e->rect.y0, e->rect.x1, e->rect.y1} : Rect{};
      },
      .on_composition_change = [cell](const Preedit& p) {
        cell.update([&](Cell& v) { composition_update(&v.preedit, p); });
      },
      .on_composition_commit = [cell](Str text) { cell.update([&](Cell& v) { v.value.append(text); }); },
  });
  const Cell& c = cell.get();
  return div(
      "flex flex-col gap-1.5",
      div("flex items-center h-8 px-2.5 border border-border rounded-md bg-background text-sm text-foreground",
             txt("", c.value.str()),
             txt("underline", c.preedit.text.str())->ref(preedit))
          ->ref(view)
          ->tab_index(0)
          ->on_text([cell](Event& e) { cell.update([&](Cell& v) { v.value.append(e.text); }); })
          ->on_blur([ime, cell] {
            ime.commit();  // else the commit comes after Blur
            cell.update([](Cell& v) {
              v.saved.clear();
              v.saved.append(v.value.str());
            });
          }),
      txt("text-xs text-muted-foreground", c.saved.str()));
}
