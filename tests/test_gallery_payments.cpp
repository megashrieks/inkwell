#include "test.h"
#include "../apps/gallery/virtual_list_demo.h"

namespace gallery::test_payments {

TEST(gallery_payments_random_access_matches_original_rows) {
  // A far row can be addressed without initializing or scanning a runtime row collection.
  static_assert(payment_at(9999).amount_cents() == 48210);
  char email[40], id[9];
  constexpr u32 rows[] = {9999, 0};
  for (u32 row : rows) {
    Payment p = payment_at(row);
    EXPECT_EQ(p.status(), row ? 2 : 3);
    EXPECT_EQ(p.email().write(email), row ? Str("ivy858@example.com") : Str("ivy479@example.com"));
    EXPECT_EQ(p.id(id), row ? Str("cmdmsb73") : Str("vla6y8ra"));
  }
}

// The gallery's data table order (DataTableOrder with the payments' keys and filter).
static void payments_order(DataTableOrder& order, u32 column, SortDirection dir, Str filter) {
  TableSort sort{.column = column, .direction = dir};
  order.build(kPayments, Slice<const TableSort>(&sort, dir == SortDirection::None ? 0 : 1), filter,
              [](u32 item, Str query) { return payment_matches(item, query); },
              [](u32 item, u32 col) { return payment_sort_key(item, col); }, {});
}

TEST(gallery_payments_default_order_is_implicit_and_filtered_sort_keeps_row_ids) {
  DataTableOrder order;
  payments_order(order, 0, SortDirection::None, {});
  EXPECT_EQ(order.size(), kPayments);
  EXPECT(order.items.data == nullptr);
  EXPECT_EQ(order.at(9999), 9999);

  payments_order(order, 2, SortDirection::Ascending, "silas439@");
  REQUIRE_EQ(order.size(), 3);
  EXPECT_EQ(order.at(0), 4986);
  EXPECT_EQ(order.at(1), 6980);
  EXPECT_EQ(order.at(2), 9);

  // Equal emails keep item order, in either direction (the sort is stable).
  payments_order(order, 1, SortDirection::Descending, "silas439@");
  REQUIRE_EQ(order.size(), 3);
  EXPECT_EQ(order.at(0), 9);
  EXPECT_EQ(order.at(1), 4986);
  EXPECT_EQ(order.at(2), 6980);
  payments_order(order, 0, SortDirection::None, "no matches");
  EXPECT_EQ(order.size(), 0);
  payments_order(order, 0, SortDirection::None, {});
  EXPECT_EQ(order.at(4986), 4986);

  payments_order(order, 1, SortDirection::Ascending, {});
  REQUIRE_EQ(order.size(), kPayments);
  char prev[40]{}, next[40];
  for (u32 i = 0; i < order.size(); ++i) {
    payment_at(order.at(i)).email().write(next);
    REQUIRE(strcmp(prev, next) <= 0);
    strcpy(prev, next);
  }
}
}  // namespace gallery::test_payments
