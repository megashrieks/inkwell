#include "ui/components/pagination.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Pagination({},
      PaginationContent({},
          PaginationItem({}, PaginationPrevious({.disabled = true})),
          PaginationItem({}, PaginationLink({.active = true, .href = "#page-1"}, "1")),
          PaginationItem({}, PaginationLink({.href = "#page-2"}, "2")),
          PaginationItem({}, PaginationLink({.href = "#page-3"}, "3")),
          PaginationItem({}, PaginationEllipsis()),
          PaginationItem({}, PaginationLink({.href = "#page-12"}, "12")),
          PaginationItem({}, PaginationNext({.href = "#page-2"}))));
}
