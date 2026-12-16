#pragma once
#include "example.h"

namespace gallery {

inline Node* InputGroupExamples() {
  auto password = use_state(false);
  auto search = [&](Str placeholder) {
    return InputGroupInput({.placeholder = placeholder, .type = "search"})->aria("label", placeholder);
  };
  auto text = [&](Str s, InputGroupAlign align) {
    return InputGroupAddon({.align = align}, InputGroupText({}, s));
  };
  static constexpr NativeSelectOption engines[] = {{"docs", "Docs"}, {"issues", "Issues"}};
  return div(kExampleList,
      example("Icon", InputGroup({}, search("Search"), InputGroupAddon({}, icon("", icons::Search)),
                                          text("12 results", InputGroupAlign::InlineEnd))),
      example("Text", InputGroup({}, InputGroupInput({.placeholder = "0.00"})->aria("label", "Price"),
                                          text("$", InputGroupAlign::InlineStart), text("USD", InputGroupAlign::InlineEnd))),
      example("Button", InputGroup({},
          InputGroupInput({.placeholder = "Enter password", .type = password.get() ? Str("text") : Str("password")})
              ->aria("label", "Password"),
          InputGroupAddon({.align = InputGroupAlign::InlineEnd},
              InputGroupButton({.on_click = [password] { password.set(!password.get()); }}, password.get() ? Str("Hide") : Str("Show"))))),
      example("Kbd", InputGroup({}, search("Find a command"), InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                                Kbd({}, "Ctrl K")))),
      example("Dropdown", InputGroup({}, search("Search in"), InputGroupAddon({.align = InputGroupAlign::InlineEnd},
          NativeSelect({.options = {engines, IW_COUNT(engines)}, .size = NativeSelectSize::Sm, .label = "Search in"})))),
      example("Spinner", InputGroup({}, search("Searching"), InputGroupAddon({.align = InputGroupAlign::InlineEnd}, Spinner()))),
      example("Textarea", InputGroup({}, InputGroupTextarea({.placeholder = "Write a comment"})->aria("label", "Comment"),
          text("Comment", InputGroupAlign::BlockStart), text("Markdown supported", InputGroupAlign::BlockEnd))),
      example("Custom Input", InputGroup({}, Textarea({.placeholder = "Custom textarea"})
          ->aria("label", "Custom textarea")->data("slot", "input-group-control"), text("Notes", InputGroupAlign::BlockEnd))),
      example("Invalid", InputGroup({}, InputGroupInput({.placeholder = "0.00", .id = "invalid-price",
                                                                      .invalid = true})->aria("label", "Price required"),
                                        text("USD", InputGroupAlign::InlineEnd))->test_id("invalid-price-group")),
      example("RTL", InputGroup({}, search("بحث"), InputGroupAddon({}, icon("", icons::Search)))->attr("dir", "rtl")));
}

}  // namespace gallery
