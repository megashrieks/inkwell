#include "ui/components/button.h"
#include "ui/components/item.h"
#include "ui/icons.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  struct Person {
    Str name, email;
  };
  static constexpr Person kPeople[] = {
      {"Nora Kim", "nora@example.com"},
      {"Devon Park", "devon@example.com"},
      {"Tessa Reid", "tessa@example.com"},
  };
  return ItemGroup({},
      repeat(3, [&](u32 i) {
        return fragment(
            Item({},
                 ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::User)),
                 ItemContent({}, ItemTitle({}, kPeople[i].name),
                             ItemDescription({}, kPeople[i].email)),
                 ItemActions({},
                             Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm},
                                    icon("", icons::Plus))
                                 ->aria("label", "Invite"))),
            i + 1 < 3 ? ItemSeparator() : nullptr);
      }));
}

