#include "test.h"
#include "ui/components/accordion.h"
#include "ui/components/attachment.h"
#include "ui/components/dialog.h"
#include "ui/components/pagination.h"
#include "ui/anim.h"
#include "ui/overlay.h"
#include "ui/testing.h"

namespace consumer_examples {
namespace scratch_borrow {
#include "../docs/examples/reference/base/memory/scratch.inc"
static_assert(iw::is_same<decltype(example()), iw::Arena&>);
}
namespace accordion {
#include "../docs/examples/reference/ui/components/accordion/type_AccordionProps.inc"
}
namespace attachment {
#include "../docs/examples/reference/ui/components/attachment/type_AttachmentProps.inc"
}
namespace sheet {
#include "../docs/examples/reference/ui/components/dialog/type_SheetContentProps.inc"
}
namespace pages {
#include "../docs/examples/reference/ui/components/pagination/pages.inc"
}
namespace presence {
#include "../docs/examples/reference/ui/anim/type_PresenceProps.inc"
}
namespace modal {
#include "../docs/examples/reference/ui/overlay/type_ModalProps.inc"
}
namespace anchored {
#include "../docs/examples/reference/ui/overlay/type_AnchoredProps.inc"
}

TEST(consumer_reference_paginator) {
  using namespace iw::ui;
  testing::Screen screen;
  screen.mount(pages::example);
  screen.click(screen.get_by_role(Role::Link, "Go to next page"));
  auto* sixth = screen.get_by_role(Role::Link, "6");
  REQUIRE(sixth);
  const Attr* current = find_attr(sixth, "aria-current");
  REQUIRE(current);
  EXPECT(current->value == "page");
}

TEST(consumer_reference_sheet) {
  using namespace iw::ui;
  testing::Screen screen;
  screen.mount(sheet::example);
  auto* trigger = screen.get_by_role(Role::Button, "Share");
  REQUIRE(trigger);
  screen.click(trigger);
  EXPECT(screen.query_by_text("Share Groceries"));
}

TEST(consumer_reference_examples) {
  using namespace iw::ui::testing;
  Screen screen;
  screen.mount(accordion::example);
  EXPECT(screen.query_by_text("Three drafts and a shopping list."));
  EXPECT(!screen.query_by_text("Forty photos from the trip."));
  auto* trigger = screen.get_by_role(Role::Button, "Photos");
  REQUIRE(trigger);
  screen.click(trigger);
  EXPECT(screen.query_by_text("Forty photos from the trip."));

  Screen second;
  second.mount(attachment::example);
  EXPECT(second.query_by_text("notes.txt"));
}

// The layer examples pass their component the child it shows. The root's child is not enough: a
// library call mounts a component of its own, which does not see the example's children.
TEST(consumer_reference_layer_examples) {
  using namespace iw::ui;
  testing::Screen presence_screen;
  presence_screen.mount(presence::example);
  EXPECT(presence_screen.query_by_text("Presence panel"));
  testing::Screen modal_screen;
  modal_screen.mount(modal::example);
  EXPECT(modal_screen.query_by_text("Confirm archive"));
  testing::Screen anchored_screen;
  anchored_screen.mount(anchored::example);
  EXPECT(anchored_screen.query_by_text("Anchored panel"));
}
}  // namespace consumer_examples
