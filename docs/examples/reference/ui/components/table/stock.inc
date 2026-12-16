#include "ui/components/table.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return div("w-96",
      Table({},
          TableCaption({}, "Shelf count by room."),
          TableHeader({},
              TableRow({},
                  TableHead({}, "Shelf"),
                  TableHead({}, "Section"),
                  TableHead({.classes = "text-end"}, "Books"))),
          TableBody({},
              TableRow({},
                  TableCell({.classes = "font-medium"}, "West"),
                  TableCell({}, "Essays"),
                  TableCell({.classes = "text-end"}, "12")),
              TableRow({},
                  TableCell({.classes = "font-medium"}, "North"),
                  TableCell({}, "Reference"),
                  TableCell({.classes = "text-end"}, "28"))->data("state", "selected"),
              TableRow({},
                  TableCell({.classes = "font-medium"}, "South"),
                  TableCell({}, "Poetry"),
                  TableCell({.classes = "text-end"}, "15"))),
          TableFooter({},
              TableRow({},
                  TableCell({}, "Total")->attr("colspan", "2"),
                  TableCell({.classes = "text-end"}, "55")))));
}

