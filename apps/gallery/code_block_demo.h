#pragma once
#include "example.h"
#include "ui/components/code_block.h"

namespace gallery {
inline Node* CodeBlockPage() {
  static constexpr u32 focus[] = {2};
  static constexpr CodeFile choices[] = {
      {"greet.py", syntax::Lang::Python, "def greet(name):\n    return f'Hello, {name}'", {focus, 1}},
      {"greet.ts",
       syntax::Lang::TypeScript,
       "export function greet(name: string) {\n  return 'Hello, ' + name;\n}",
       {focus, 1}}};
  static constexpr CodeFile settings[] = {{"settings.json", syntax::Lang::Json, "{\n  \"lineNumbers\": true\n}", {}}};
  static constexpr CodeFile long_file[]={{"schedule.py",syntax::Lang::Python,
      "def schedule(tasks, limit):\n"
      "    \"\"\"Select tasks in priority order until the remaining time budget is exhausted.\"\"\"\n"
      "    pending = sorted(tasks, key=priority)\n"
      "    used = 0\n"
      "    result = []\n"
      "\n"
      "    for task in pending:\n"
      "        if task.paused:\n"
      "            continue\n"
      "        cost = task.minutes\n"
      "        if cost + used > limit:\n"
      "            continue\n"
      "        result.append(task)\n"
      "        used += cost\n"
      "\n"
      "    return result\n"
      "\n"
      "\n"
      "def priority(task):\n"
      "    return task.rank, task.name\n"
      "\n"
      "\n"
      "def describe(tasks):\n"
      "    for task in tasks:\n"
      "        yield task.name\n"
      "\n"
      "plan = schedule(today, limit=90)\n"
      "print(*describe(plan), sep='\\n')",{}}};
  auto* light = div("w-full bg-background",CodeBlock({{settings,1},"Preferences",true,true}));
  const auto tokens = ui_tokens();
  for (const auto& token : tokens)
    if(token.dark) light->var(fmt("--%s",token.name),cstr(token.light));
  auto* opposite = div("w-full",
      div("block dark:hidden",div("dark w-full bg-background",CodeBlock({{settings,1},"Preferences",true}))),
      div("hidden dark:block",light));
  struct Sample { Str label; syntax::Tok tok; };
  static constexpr Sample inks[] = {{"Keyword",syntax::Tok::Keyword},{"String",syntax::Tok::String},{"Number",syntax::Tok::Constant},
    {"Comment",syntax::Tok::Comment},{"Function",syntax::Tok::Entity},{"Type",syntax::Tok::Type},{"Property",syntax::Tok::Property},
    {"Punctuation",syntax::Tok::Punctuation},{"Tag",syntax::Tok::Tag},{"Attribute",syntax::Tok::Attribute},
    {"Heading",syntax::Tok::Heading},{"Link",syntax::Tok::Link},{"Strike",syntax::Tok::Strike}};
  auto* palette = div("flex flex-wrap gap-2",repeat(IW_COUNT(inks),[&](u32 i) {
    u32 k=(u32)inks[i].tok;
    u8 font=syntax::kCodeThemes[0].font[k];
    // The treatments code blocks draw: bold in the bold mono face, italic as the slant, and lines.
    text::ColorRun ink{.from=0,.to=(u32)inks[i].label.len(),.light=syntax::kCodeThemes[0].color[k],
                      .dark=syntax::kCodeThemes[1].color[k],.oblique=font&syntax::FontItalic ? 1u : 0u,
                      .underline=font&syntax::FontUnderline ? 1u : 0u,.strike=font&syntax::FontStrike ? 1u : 0u,
                      .weight=font&syntax::FontBold ? text::kRunBolder : 0u};
    return div("inline-flex items-center rounded-none border bg-card px-2.5 py-1 font-mono text-xs leading-4 font-medium",
                  txt("",inks[i].label,{&ink,1}))->data("slot","palette-chip");
  }));
  return div("mx-auto flex w-full max-w-4xl flex-col gap-10 px-6 py-6",
      div("flex flex-col gap-1",el(Tag::H1,"text-2xl font-semibold","Code Block"),
             txt("text-sm text-muted-foreground","Read, switch, and copy highlighted source.")),
      example("Read-only snippet",CodeBlock({{settings,1},{},true})),
      example("Language switch and line focus",CodeBlock({{choices,2},"Greeting",true})),
      example("Opposite surface",opposite),example("Syntax palette",palette),
      example("Scrolling and expansion",div("w-full max-w-md",CodeBlock({{long_file,1},{},true}))->data("testid","code-scrolling")));
}
}  // namespace gallery
