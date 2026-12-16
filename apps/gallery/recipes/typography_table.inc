inline Node* TrackMeasurements() {
  constexpr Str row = "m-0 border-t p-0 even:bg-muted";
  constexpr Str heading = "border px-4 py-2 text-left font-bold [&[align=center]]:text-center [&[align=right]]:text-right";
  constexpr Str cell = "border px-4 py-2 text-left [&[align=center]]:text-center [&[align=right]]:text-right";
  return div("my-6 w-full overflow-y-auto",
      el(Tag::Table, "w-full",
            el(Tag::THead, "",
                  el(Tag::Tr, row,
                        el(Tag::Th, heading, "Track")->attr("scope", "col"),
                        el(Tag::Th, heading, "Width")->attr("scope", "col"))),
            el(Tag::TBody, "",
                  el(Tag::Tr, row, el(Tag::Td, cell, "Hare"), el(Tag::Td, cell, "3 cm")),
                  el(Tag::Tr, row, el(Tag::Td, cell, "Otter"), el(Tag::Td, cell, "6 cm"))))
          ->aria("label", "Track measurements"));
}
