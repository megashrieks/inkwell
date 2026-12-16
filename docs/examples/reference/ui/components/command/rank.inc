#include "ui/components/command.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

// Initials first ("or" finds "Open recent"), then case-sensitive prefixes; the rest hide.
static CommandRank initials(Str label, Str q) {
  auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? char(c + ('a' - 'A')) : c; };
  usize k = 0;
  for (usize i = 0; i < label.len() && k < q.len(); ++i)
    if ((i == 0 || label[i - 1] == ' ') && lower(label[i]) == lower(q[k])) ++k;
  if (k == q.len()) return CommandRank::First;
  return starts_with(label, q) ? CommandRank::Second : CommandRank::Hidden;
}

Node* example() {
  const CommandItem actions[] = {{"Open file", "Files"}, {"Open recent", "Files"}, {"Print", "Files"}};
  return Command({.items = {actions, IW_COUNT(actions)}, .rank = initials});
}
