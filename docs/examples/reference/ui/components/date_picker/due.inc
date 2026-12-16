#include "ui/components/date_picker.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

constexpr Date kToday{2026, 6, 8};

Node* example() {
  StateHandle<Date> due = use_state(Date{2026, 6, 12});
  return div("flex items-center gap-3",
                DatePicker({.single = {.value = due.get(),
                                                            .on_value_change = [due](Date d) { due.set(d); }},
                                                 .today = kToday,
                                                 .disabled = {.before = kToday}}),
                txt("text-sm text-muted-foreground",
                        fmt("Days left: %lld", (long long)days_between(due.get(), kToday))));
}
