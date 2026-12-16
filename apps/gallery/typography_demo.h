#pragma once
#include "section.h"
#include "ui/components/code_block.h"

namespace gallery {

#include "recipes/typography_text.inc"
#include "recipes/typography_table.inc"
#include "recipes/typography_runs.inc"

inline Node* TypographyPage() {
  // Embed the compiled examples themselves so copied recipes cannot drift from the preview.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
  static constexpr char prose[] = {
#embed "recipes/typography_text.inc"
  };
  static constexpr char table[] = {
#embed "recipes/typography_table.inc"
  };
  static constexpr char styled[] = {
#embed "recipes/typography_runs.inc"
  };
#pragma clang diagnostic pop
  static constexpr CodeFile recipes[] = {
      {"field_notes.cpp", syntax::Lang::Cpp, {prose, sizeof(prose)}, {}},
      {"measurements.cpp", syntax::Lang::Cpp, {table, sizeof(table)}, {}},
      {"styled_runs.cpp", syntax::Lang::Cpp, {styled, sizeof(styled)}, {}}};
  return page(section("Typography",
              "Use semantic elements and utility classes to give a document structure, and runs to style words "
              "inside one paragraph.",
              FieldNotes(), TrackMeasurements(), StyledRuns()),
      section("Recipes", "Copy the field notes, the table or the styled paragraph to use its styles in another document.",
              CodeBlock({.files = {recipes, 1}, .title = "Field notes"}),
              CodeBlock({.files = {recipes + 1, 1}, .title = "Track measurements"}),
              CodeBlock({.files = {recipes + 2, 1}, .title = "Styled runs"})));
}

}  // namespace gallery
