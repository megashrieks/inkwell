inline Node* StyledRuns() {
  // One Text, styled by byte ranges of its UTF-8 string: sorted, nonoverlapping, on character
  // boundaries. A field left at zero keeps the paragraph's own color, weight and font.
  constexpr Str note = "Mix the plaster before H2O pools in the print, then label the cast with track_id. A round "
                       "print's area grows with r2. Casts are due Friday Monday; the guide calls a trail שביל.";
  const text::ColorRun runs[] = {
      {.from = 16, .to = 22, .weight = text::kRunBolder},              // before: one step bolder
      {.from = 24, .to = 25, .position = text::RunPosition::Sub},      // the 2 of H2O
      {.from = 72, .to = 80, .family = text::RunFamily::Mono},         // track_id: the theme's code font
      {.from = 115, .to = 116, .position = text::RunPosition::Super},  // the 2 of r2
      {.from = 132, .to = 138, .light = rgb(0x5f6b63), .dark = rgb(0xa9b6ab), .strike = 1},     // Friday: gray, struck
      {.from = 151, .to = 156, .light = rgb(0x1f5f8b), .dark = rgb(0x9ccbe8), .underline = 1},  // guide: underlined
      {.from = 171, .to = 179, .weight = text::kRunBolder},            // the Hebrew word: 4 letters, 8 bytes
  };
  return el(Tag::P, "leading-7", txt("", note, {runs, IW_COUNT(runs)}));
}
