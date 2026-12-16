#pragma once
#include "example.h"
#include "ui/components/multi_select.h"

namespace gallery {

inline Node* MultiSelectExamples() {
  using namespace iw::ui::components;
  static constexpr MultiSelectOption frameworks[] = {
      {"core", "Core UI"},     {"layout", "Layout Engine"}, {"paint", "GPU Paint"},
      {"text", "Text Shaping"}, {"a11y", "Accessibility"},  {"legacy", "Legacy Renderer", true},
  };
  static constexpr MultiSelectOption tags[] = {
      {"p0", "P0"}, {"visual", "Visual"}, {"perf", "Performance"}, {"docs", "Docs"},
  };
  static constexpr Str initial_frameworks[] = {"core", "paint"};
  static constexpr Str initial_tags[] = {"p0", "visual"};
  auto picked = use_state_with([] {
    iw::ui::components::detail::MultiSelectValues init;
    init.items.push(String("core"));
    init.items.push(String("text"));
    return init;
  });
  const Array<String>& cur = picked.get().items;
  Str* cur_strs = cur.len ? alloc<Str>(cur.len) : nullptr;
  for (u32 i = 0; i < cur.len; ++i) cur_strs[i] = cur[i].str();
  return div(
      kExampleList,
      example("Default",
          div("w-full max-w-md",
                 MultiSelect({.options = {frameworks, IW_COUNT(frameworks)},
                                  .default_value = {initial_frameworks, IW_COUNT(initial_frameworks)},
                                  .placeholder = "Select subsystems...",
                                  .label = "Subsystems"}))),
      example("Creatable tags",
          div("w-full max-w-md",
                 MultiSelect({.options = {tags, IW_COUNT(tags)},
                                  .default_value = {initial_tags, IW_COUNT(initial_tags)},
                                  .creatable = true,
                                  .placeholder = "Type a tag and press Enter or comma...",
                                  .label = "Issue tags"}))),
      example("Controlled (max 3)",
          div("flex w-full max-w-md flex-col gap-2",
                 MultiSelect({.options = {frameworks, IW_COUNT(frameworks)},
                                  .value = Slice<const Str>{cur_strs, cur.len},
                                  .max_selected = 3,
                                  .placeholder = "Pick up to 3...",
                                  .label = "Controlled subsystems",
                                  .on_value_change =
                                      [picked](Slice<const Str> next) {
                                        iw::ui::components::detail::MultiSelectValues copy;
                                        copy.items.reserve((u32)next.len);
                                        for (Str s : next) copy.items.push(String(s));
                                        picked.set(move(copy));
                                      }}),
                 el(Tag::P, "text-xs text-muted-foreground", fmt("Selected: %u / 3", cur.len)))));
}

inline Node* MultiSelectPage() {
  return page(section("Multi Select",
                          "Select multiple items as removable pills, filter by typing, press Backspace to remove the "
                          "last pill, or create custom tags with Enter or comma.",
                          component(MultiSelectExamples)));
}

}  // namespace gallery
