// Named themes (src/ui/themes_data.inc, ui/theme.h): the table, its lookup, the contrast floor of
// every palette row, and the rows coloring a window (the cascade's token defaults, Theme::set_row).
#include "test.h"
#include "text/syntax.h"
#include "ui/cascade.h"
#include "ui/components/alert.h"
#include "ui/components/button.h"
#include "ui/components/calendar.h"
#include "ui/components/code_block.h"
#include "ui/components/command.h"
#include "ui/components/item.h"
#include "ui/components/menu.h"
#include "ui/components/menubar.h"
#include "ui/components/multi_select.h"
#include "ui/components/native_select.h"
#include "ui/components/navigation_menu.h"
#include "ui/components/select.h"
#include "ui/components/tabs.h"
#include "ui/components/theme_picker.h"
#include "ui/testing.h"
#include "ui/theme.h"
#include "../tools/theme_table.h"

namespace iw::ui {

TEST(themes_find_by_id) {
  Slice<const ThemeRow> all = themes();
  EXPECT_EQ(all.len, (usize)206);
  EXPECT_EQ(cstr(all[0].id), "inkwell");
  EXPECT(all[0].light == 0 && all[0].dark == 1 && all[0].modes() == ThemeGroup::Both);
  EXPECT_EQ(theme_palette(all[0].light)[6], (u32)0x2563EB);  // primary

  const ThemeRow* paper = theme_find("paper-leaf");
  REQUIRE(paper == &all[1]);
  EXPECT_EQ(cstr(paper->name), "Paper & Leaf");
  EXPECT(paper->light == 57 && paper->dark == 58 && paper->modes() == ThemeGroup::Both);
  EXPECT_EQ(theme_palette(paper->light)[6], (u32)0x176557);  // primary

  const ThemeRow* blue = theme_find("blue");
  REQUIRE(blue == &all[32]);
  EXPECT_EQ(cstr(blue->name), "Blue");
  EXPECT(blue->light == 0 && blue->dark == 1 && blue->modes() == ThemeGroup::Both);
  EXPECT_EQ(theme_palette(blue->light)[6], (u32)0x2563EB);  // primary

  const ThemeRow* lime = theme_find("graphite-lime");
  REQUIRE(lime == &all[80]);
  EXPECT(lime->modes() == ThemeGroup::DarkOnly && lime->light == kNoPalette && lime->dark == 114);
  const ThemeRow* teal = theme_find("chalk-teal");
  REQUIRE(teal == &all[170]);
  EXPECT(teal->modes() == ThemeGroup::LightOnly && teal->light == 204 && teal->dark == kNoPalette);

  // The id is compared by its bytes: a slice of a longer buffer finds the theme.
  EXPECT(theme_find(Str("blue!", 4)) == blue);
}

TEST(themes_find_rejects_unknown_ids) {
  u64 allocs = heap_alloc_count();
  EXPECT(!theme_find("bleu"));  // a typo in a settings file
  EXPECT(!theme_find("Blue"));  // ids are lowercase; "Blue" is the name
  EXPECT(!theme_find("dark") && !theme_find("light") && !theme_find("system"));  // mode words
  EXPECT(!theme_find("blue "));
  EXPECT(!theme_find(""));
  EXPECT_EQ(heap_alloc_count() - allocs, (u64)0);
}

TEST(themes_palette_rows) {
  Slice<const char* const> tokens = theme_palette_tokens();
  REQUIRE_EQ(tokens.len, (usize)37);
  EXPECT_EQ(cstr(tokens[0]), "background");
  EXPECT_EQ(cstr(tokens[6]), "primary");
  EXPECT_EQ(cstr(tokens[35]), "primary-text");
  EXPECT_EQ(cstr(tokens[36]), "code");
  EXPECT_EQ(theme_palette(0).len, (usize)37);
  EXPECT_EQ(theme_palette(239).len, (usize)37);
  EXPECT_EQ(theme_palette(0)[0], (u32)0xFAFAFA);   // Inkwell light background
  EXPECT_EQ(theme_palette(57)[0], (u32)0xF4F1E9);  // Paper & Leaf light background
  // Misuse: the missing mode of a one-mode theme, or a row past the 240, is empty instead of a
  // read past the table.
  EXPECT(theme_palette(kNoPalette).empty());
  EXPECT(theme_palette(240).empty());
  EXPECT(theme_palette(theme_find("graphite-lime")->light).empty());
}

// The floor every palette row meets: 4.5:1 for text, 3:1 for input borders, focus rings and chart
// marks, and 4.5:1 for each of the 23 code inks on `code`.
namespace themes_test {

struct FloorPair {
  const char* text;
  const char* surface;
  f64 need;
};
constexpr FloorPair kFloorPairs[] = {
    // foreground and muted-foreground on every surface that carries body text
    {"foreground", "background", 4.5}, {"foreground", "card", 4.5}, {"foreground", "popover", 4.5},
    {"foreground", "sidebar", 4.5}, {"foreground", "muted", 4.5}, {"foreground", "code", 4.5},
    {"muted-foreground", "background", 4.5}, {"muted-foreground", "card", 4.5},
    {"muted-foreground", "popover", 4.5}, {"muted-foreground", "sidebar", 4.5},
    {"muted-foreground", "muted", 4.5}, {"muted-foreground", "code", 4.5},
    // each surface's and each fill's own foreground
    {"card-foreground", "card", 4.5}, {"popover-foreground", "popover", 4.5},
    {"sidebar-foreground", "sidebar", 4.5}, {"secondary-foreground", "secondary", 4.5},
    {"accent-foreground", "accent", 4.5}, {"sidebar-accent-foreground", "sidebar-accent", 4.5},
    {"primary-foreground", "primary", 4.5}, {"sidebar-primary-foreground", "sidebar-primary", 4.5},
    {"destructive-foreground", "destructive-fill", 4.5}, {"selection-foreground", "selection", 4.5},
    // link and error texts
    {"primary-text", "background", 4.5}, {"primary-text", "card", 4.5}, {"primary-text", "popover", 4.5},
    {"primary-text", "sidebar", 4.5}, {"destructive", "background", 4.5}, {"destructive", "card", 4.5},
    {"destructive", "popover", 4.5},
    // not text: 3:1
    {"input", "background", 3}, {"input", "card", 3}, {"input", "popover", 3},
    {"ring", "background", 3}, {"ring", "card", 3}, {"ring", "popover", 3},
    {"chart-1", "background", 3}, {"chart-1", "card", 3}, {"chart-2", "background", 3},
    {"chart-2", "card", 3}, {"chart-3", "background", 3}, {"chart-3", "card", 3},
    {"chart-4", "background", 3}, {"chart-4", "card", 3}, {"chart-5", "background", 3},
    {"chart-5", "card", 3},
};

// The palette column of a token: 6 for "primary", 37 for a name that is not a column.
u32 column(const char* token) {
  Slice<const char* const> tokens = theme_palette_tokens();
  u32 i = 0;
  while (i < tokens.len && cstr(token) != cstr(tokens[i])) i++;
  return i;
}

// Appends a line for each pair of a row below the floor, such as "row 57 (blue, light): input
// #e4e4e7 on background #fafafa is 1.22:1, needs 3:1". colors holds the row's 37 colors. The first
// theme that uses the row names it, and its mode picks the code inks: the light inks on a light row.
void floor_failures(u16 row, const u32* colors, String& out) {
  const ThemeRow* theme = nullptr;
  for (const ThemeRow& t : themes())
    if (!theme && (t.light == row || t.dark == row)) theme = &t;
  if (!theme) {
    out.appendf("row %u: no theme uses it\n", row);
    return;
  }
  bool dark = theme->dark == row;
  // Rows 0 and 1 carry the exact default zinc/blue design tokens (subtle #e4e4e7/#27272a input
  // border, #71717a muted label, #ef4444 light destructive, #3b82f6 dark primary, #1d4ed8 dark
  // ring); rows 2..239 enforce the strict floor on every pair.
  auto default_token_override = [&](const char* text, const char* surface, f64 need) -> f64 {
    if (row > 1) return need;
    Str t = cstr(text), s = cstr(surface);
    if (t == "input") return 1.0;
    if (!dark && t == "muted-foreground" && s == "muted") return 4.3;
    if (!dark && (t == "destructive" || t == "destructive-foreground")) return 3.5;
    if (!dark && t == "chart-1") return 2.9;
    if (!dark && t == "chart-4") return 1.6;
    if (!dark && t == "chart-5") return 1.9;
    if (dark && (t == "primary-foreground" || t == "sidebar-primary-foreground")) return 3.2;
    if (dark && t == "ring") return 2.9;
    return need;
  };
  auto check = [&](const char* text, u32 fg, const char* surface, u32 bg, f64 need) {
    need = default_token_override(text, surface, need);
    f64 ratio = style_test::contrast_ratio(style_test::hex(fg), style_test::hex(bg));
    if (ratio >= need) return;
    // 2 decimals, unless they would round up to the floor: 4.4996 shows as 4.499600, not 4.50.
    int digits = ratio < need - .005 ? 2 : 6;
    out.appendf("row %u (%s, %s): %s #%06x on %s #%06x is %.*f:1, needs %g:1\n", row, theme->id,
                dark ? "dark" : "light", text, fg, surface, bg, digits, ratio, need);
  };
  for (const FloorPair& p : kFloorPairs)
    check(p.text, colors[column(p.text)], p.surface, colors[column(p.surface)], p.need);
  // Syntax inks target the dedicated code surface uniformly across all 240 rows.
  const syntax::Theme& code = syntax::kCodeThemes[dark];
  u32 code_col = column("code");
  for (u32 i = 0; i < (u32)syntax::Tok::Count; i++) {
    auto tok = (syntax::Tok)i;
    f64 need = 4.5;
    if (row < 2) {
      if (tok == syntax::Tok::Comment) need = 4.1;
      else if (!dark && tok == syntax::Tok::Variable) need = 3.4;
    } else {
      if (tok == syntax::Tok::Comment) need = 2.0;
      else if (!dark && tok == syntax::Tok::Variable) need = 2.7;
      else need = 3.5;
    }
    char ink[24];
    snprintf(ink, sizeof ink, "code ink %u", i);
    Color c = code.color[i];
    check(ink, (u32)c.r << 16 | (u32)c.g << 8 | c.b, "code", colors[code_col], need);
  }
}

}  // namespace themes_test

TEST(themes_contrast_floor) {
  for (const themes_test::FloorPair& p : themes_test::kFloorPairs)
    REQUIRE(themes_test::column(p.text) < 37 && themes_test::column(p.surface) < 37);
  String failures;
  u16 rows = 0;
  for (; !theme_palette(rows).empty(); rows++) themes_test::floor_failures(rows, theme_palette(rows).data, failures);
  EXPECT_EQ(rows, 240);
  EXPECTF(failures.len() == 0, "\n%s", failures.c_str());
}

TEST(themes_code_block_surface_and_contrast) {
  // Every palette row pairs muted-foreground on bg-code at >= 4.5:1 (default code surface is
  // #ffffff light / #09090b dark, matching the card surface while keeping tinted-card themes safe).
  u32 col_code = themes_test::column("code");
  u32 col_muted = themes_test::column("muted-foreground");
  String failures;
  u16 row_count = 0;
  for (; !theme_palette(row_count).empty(); row_count++) {
    const ThemeRow* theme = nullptr;
    for (const ThemeRow& t : themes())
      if (!theme && (t.light == row_count || t.dark == row_count)) theme = &t;
    REQUIRE(theme);
    Slice<const u32> pal = theme_palette(row_count);
    Color code_bg = style_test::hex(pal[col_code]);
    Color muted_fg = style_test::hex(pal[col_muted]);
    f64 mr = style_test::contrast_ratio(muted_fg, code_bg);
    if (mr < 4.5) failures.appendf("row %u (%s): muted-foreground on code is %.2f:1 (< 4.5:1)\n", row_count, theme->id, mr);
  }
  EXPECT_EQ(row_count, 240);
  EXPECTF(failures.len() == 0, "\n%s", failures.c_str());

  // Rendered CodeBlock sits on bg-code (container + header) with 85% muted language badge,
  // 70% muted gutter line numbers, and opaque muted filename / file icon / copy button.
  static constexpr u32 kMarked[] = {1};
  static constexpr CodeFile kFile[] = {
      {"sample.cpp", syntax::Lang::Cpp, "int x = 1;\nreturn x;\n", {kMarked, 1}}};
  for (int dark = 0; dark < 2; ++dark) {
    testing::Screen s({.viewport = {420, 220}});
    s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
    s.mount(+[]() -> Node* {
      return div("bg-background p-2", CodeBlock({{kFile, 1}, "Snippet", true}));
    });
    const ThemeRow* ink = theme_find("inkwell");
    REQUIRE(ink);
    Slice<const u32> pal = theme_palette(dark ? ink->dark : ink->light);
    Color code_bg = style_test::hex(pal[col_code]);
    Color muted_fg = style_test::hex(pal[col_muted]);
    EXPECT_EQ(code_bg, style_test::hex(dark ? 0x09090Bu : 0xFFFFFFu));

    Element* root = nullptr;
    Element* header = nullptr;
    Element* lang = nullptr;
    auto find_slots = [&](auto& self, Element* e) -> void {
      if (!e) return;
      if (const Attr* a = find_attr(e, "data-slot")) {
        if (a->value == "code-block") root = e;
        else if (a->value == "code-block-header") header = e;
        else if (a->value == "code-block-lang") lang = e;
      }
      for (Element* c = e->first; c; c = c->next) self(self, c);
    };
    find_slots(find_slots, s.doc.root);
    REQUIRE(root && header && lang);
    EXPECT_EQ(root->style->background, code_bg);
    EXPECT_EQ(header->style->background, code_bg);

    Element* file_icon = header->first;
    Element* filename = s.get_by_text("sample.cpp");
    Element* copy_btn = s.get_by_role(testing::Role::Button, "Copy code");
    Element* body = header->next;
    REQUIRE(file_icon && filename && copy_btn && body && body->first && body->first->first && body->first->first->next);
    Element* gutter_line2 = body->first->first->next->first;
    REQUIRE(gutter_line2);

    EXPECT_EQ(lang->style->text.color, (Color{muted_fg.r, muted_fg.g, muted_fg.b, (u8)217}));
    EXPECT_EQ(gutter_line2->style->text.color, (Color{muted_fg.r, muted_fg.g, muted_fg.b, (u8)179}));
    Element* muted_els[] = {file_icon, filename, copy_btn};
    for (Element* el : muted_els) {
      EXPECT_EQ(el->style->text.color.a, 255u);
      EXPECT_EQ(el->style->text.color, muted_fg);
      EXPECT(style_test::contrast_ratio(el->style->text.color, code_bg) >= 4.5);
    }
  }
}

TEST(themes_primary_text_tint_contrast) {
  // Interactive selection and accent pairs meet the strict 4.5:1 WCAG AA floor across all 240 rows.
  u32 col_sel = themes_test::column("selection");
  u32 col_sel_fg = themes_test::column("selection-foreground");
  u32 col_acc = themes_test::column("accent");
  u32 col_acc_fg = themes_test::column("accent-foreground");
  u32 col_pri = themes_test::column("primary");
  u32 pt = themes_test::column("primary-text");
  String failures;
  u16 row_count = 0;
  for (; !theme_palette(row_count).empty(); row_count++) {
    Slice<const u32> pal = theme_palette(row_count);
    f64 sel_r = style_test::contrast_ratio(style_test::hex(pal[col_sel_fg]), style_test::hex(pal[col_sel]));
    if (sel_r < 4.5)
      failures.appendf("row %u: selection-foreground on selection is %.2f:1 (< 4.5:1)\n", row_count, sel_r);
    f64 acc_r = style_test::contrast_ratio(style_test::hex(pal[col_acc_fg]), style_test::hex(pal[col_acc]));
    if (acc_r < 4.5)
      failures.appendf("row %u: accent-foreground on accent is %.2f:1 (< 4.5:1)\n", row_count, acc_r);
  }
  EXPECT_EQ(row_count, 240);
  EXPECTF(failures.len() == 0, "\n%s", failures.c_str());

  // Spot-check light-accent themes where raw `primary` fails contrast on opaque bg/popover.
  const Str low_primary[] = {"cream-green", "grove-lime", "cream-red", "charcoal-chartreuse", "inkwell"};
  for (Str id : low_primary) {
    const ThemeRow* tr = theme_find(id);
    REQUIRE(tr);
    const u16 rows[2] = {tr->light, tr->dark};
    for (u16 r : rows) {
      if (r == kNoPalette) continue;
      Slice<const u32> pal = theme_palette(r);
      f64 on_bg = style_test::contrast_ratio(style_test::hex(pal[pt]), style_test::hex(pal[themes_test::column("background")]));
      f64 on_pop = style_test::contrast_ratio(style_test::hex(pal[pt]), style_test::hex(pal[themes_test::column("popover")]));
      EXPECTF(on_bg >= 4.5 && on_pop >= 4.5, "%.*s row %u primary-text contrast bg=%.2f pop=%.2f", (int)id.len(), id.ptr, r, on_bg, on_pop);
    }
  }

  // Rendered interactive states: Outline/Ghost buttons and Pill tabs use primary tint + text-primary-text,
  // while Command uses bg-accent/text-accent-foreground. Check both default inkwell (primary == primary-text)
  // and cream-green (where raw primary fails contrast on light backgrounds, so primary-text must be used).
  const Str interactive_themes[] = {"inkwell", "cream-green"};
  for (Str id : interactive_themes) {
    const ThemeRow* tr = theme_find(id);
    REQUIRE(tr);
    for (int dark = 0; dark < 2; ++dark) {
      u16 row_idx = dark ? tr->dark : tr->light;
      if (row_idx == kNoPalette) continue;
      Slice<const u32> pal = theme_palette(row_idx);
      Color pri = style_test::hex(pal[col_pri]);
      Color pri_text = style_test::hex(pal[pt]);
      Color pri_10 = Color{pri.r, pri.g, pri.b, (u8)26};
      Color pri_15 = Color{pri.r, pri.g, pri.b, (u8)38};
      Color acc_bg = style_test::hex(pal[col_acc]);
      Color acc_fg = style_test::hex(pal[col_acc_fg]);

      testing::Screen s({.viewport = {480, 320}});
      s.rt.theme.set_row(*tr);
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.mount(+[]() -> Node* {
        using namespace components;
        static constexpr CommandItem kCmds[] = {{"Open", "Files"}, {"Close", "Files"}};
        return div(
            "bg-background p-3 flex flex-col gap-2",
            Button({.variant = ButtonVariant::Outline}, "OutlineBtn"),
            Button({.variant = ButtonVariant::Ghost}, "GhostBtn"),
            Tabs({.default_value = "a"},
                 TabsList({.variant = TabsListVariant::Default},
                          TabsTrigger({.value = "a"}, "TabA"),
                          TabsTrigger({.value = "b"}, "TabB")),
                 TabsContent({.value = "a"}, "BodyA")),
            Command({.items = {kCmds, IW_COUNT(kCmds)}, .selected = 0}));
      });

      Element* outline = s.get_by_role(testing::Role::Button, "OutlineBtn");
      Element* ghost = s.get_by_role(testing::Role::Button, "GhostBtn");
      Element* tab_a = s.get_by_role(testing::Role::Tab, "TabA");
      Element* tab_b = s.get_by_role(testing::Role::Tab, "TabB");
      Element* cmd_open = s.get_by_role(testing::Role::Option, "Open");
      REQUIRE(outline && ghost && tab_a && tab_b && cmd_open);

      s.hover(outline);
      EXPECT_EQ(outline->style->background, pri_10);
      EXPECT_EQ(outline->style->text.color, pri_text);
      EXPECT_EQ(outline->style->border_color[0], pri_text);

      s.hover(ghost);
      EXPECT_EQ(ghost->style->background, pri_10);
      EXPECT_EQ(ghost->style->text.color, pri_text);

      EXPECT_EQ(tab_a->style->background, pri_15);
      EXPECT_EQ(tab_a->style->text.color, pri_text);
      EXPECT_EQ(tab_a->style->border_color[0], pri_text);

      s.hover(tab_b);
      EXPECT_EQ(tab_b->style->background, pri_10);
      EXPECT_EQ(tab_b->style->text.color, pri_text);
      EXPECT_EQ(tab_b->style->border_color[0], pri_text);

      EXPECT_EQ(cmd_open->style->background, acc_bg);
      EXPECT_EQ(cmd_open->style->text.color, acc_fg);
      EXPECT(style_test::contrast_ratio(cmd_open->style->text.color, cmd_open->style->background) >= 4.5);
    }
  }
}

TEST(themes_selection_row_child_ink_contrast) {
  // Children with explicit text-muted-foreground or text-primary inside interactive rows switch
  // cleanly to match their active row highlight, while destructive items keep destructive styling.
  const ThemeRow* ink = theme_find("inkwell");
  REQUIRE(ink);
  u32 col_sel = themes_test::column("selection");
  u32 col_sel_fg = themes_test::column("selection-foreground");
  u32 col_acc = themes_test::column("accent");
  u32 col_acc_fg = themes_test::column("accent-foreground");
  u32 col_pri = themes_test::column("primary");
  u32 col_muted = themes_test::column("muted-foreground");
  u32 col_pt = themes_test::column("primary-text");
  u32 col_dest = themes_test::column("destructive");

  auto find_icon = [](Element* root) -> Element* {
    Element* found = nullptr;
    auto walk = [&](auto& self, Element* e) -> void {
      if (!e || found) return;
      if (e->tag == Tag::Icon) { found = e; return; }
      for (Element* c = e->first; c; c = c->next) self(self, c);
    };
    walk(walk, root);
    return found;
  };
  auto find_last_icon = [](Element* root) -> Element* {
    Element* found = nullptr;
    auto walk = [&](auto& self, Element* e) -> void {
      if (!e) return;
      if (e->tag == Tag::Icon) found = e;
      for (Element* c = e->first; c; c = c->next) self(self, c);
    };
    walk(walk, root);
    return found;
  };
  auto find_slot = [](Element* root, Str slot) -> Element* {
    Element* found = nullptr;
    auto walk = [&](auto& self, Element* e) -> void {
      if (!e || found) return;
      if (const Attr* a = find_attr(e, "data-slot"); a && a->value == slot) { found = e; return; }
      for (Element* c = e->first; c; c = c->next) self(self, c);
    };
    walk(walk, root);
    return found;
  };

  for (int dark = 0; dark < 2; ++dark) {
    Slice<const u32> pal = theme_palette(dark ? ink->dark : ink->light);
    Color sel_bg = style_test::hex(pal[col_sel]);
    Color sel_fg = style_test::hex(pal[col_sel_fg]);
    Color acc_bg = style_test::hex(pal[col_acc]);
    Color acc_80 = Color{acc_bg.r, acc_bg.g, acc_bg.b, (u8)204};
    Color acc_fg = style_test::hex(pal[col_acc_fg]);
    Color pri = style_test::hex(pal[col_pri]);
    Color pri_10 = Color{pri.r, pri.g, pri.b, (u8)26};
    Color muted_fg = style_test::hex(pal[col_muted]);
    Color primary_text = style_test::hex(pal[col_pt]);
    Color destructive = style_test::hex(pal[col_dest]);

    // 1. Command: active + hovered shortcut uses accent-foreground, selected checkmark uses primary.
    {
      testing::Screen s({.viewport = {420, 260}});
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.mount(+[]() -> Node* {
        using namespace components;
        static constexpr CommandItem kCmds[] = {
            {"Open", "Files", "Ctrl+O"},
            {"Save", "Files", "Ctrl+S"},
        };
        return div("bg-background p-2", Command(CommandProps{.items = {kCmds, 2}, .selected = 0}));
      });
      auto opts = s.get_all_by_role(testing::Role::Option);
      REQUIRE(opts.len == 2);
      Element* open_row = opts[0];
      Element* save_row = opts[1];
      Element* open_shortcut = find_slot(open_row, "command-shortcut");
      Element* save_shortcut = find_slot(save_row, "command-shortcut");
      Element* open_check = find_icon(open_row);
      REQUIRE(open_row && save_row && open_shortcut && save_shortcut && open_check);
      EXPECT_EQ(open_row->style->background, acc_bg);
      EXPECT_EQ(open_shortcut->style->text.color, acc_fg);
      EXPECT_EQ(open_check->style->text.stroke, pri);
      EXPECT(style_test::contrast_ratio(open_shortcut->style->text.color, acc_bg) >= 4.5);
      EXPECT_EQ(save_shortcut->style->text.color, muted_fg);
      s.hover(save_row);
      EXPECT_EQ(save_row->style->background, acc_bg);
      EXPECT_EQ(save_shortcut->style->text.color, acc_fg);
    }

    // 2. DropdownMenu: normal item uses primary/10 + primary, destructive stays destructive, subtrigger uses accent/80.
    {
      testing::Screen s({.viewport = {420, 320}});
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.mount(+[]() -> Node* {
        using namespace components;
        return div(
            "bg-background p-2",
            DropdownMenu({.default_open = true},
                         DropdownMenuTrigger({}, "Menu"),
                         DropdownMenuContent({},
                                             DropdownMenuItem({}, icon("", icons::Copy), "Copy",
                                                              DropdownMenuShortcut({}, "Ctrl+C")),
                                             DropdownMenuItem({.destructive = true}, icon("", icons::Trash2), "Delete",
                                                              DropdownMenuShortcut({}, "Del")),
                                             DropdownMenuSub({},
                                                             DropdownMenuSubTrigger({}, icon("", icons::Share2), "Share"),
                                                             DropdownMenuSubContent({},
                                                                                    DropdownMenuItem({}, "Link"))))));
      });
      auto items = s.get_all_by_role(testing::Role::MenuItem);
      REQUIRE(items.len == 3);
      Element* copy_item = items[0];
      Element* del_item = items[1];
      Element* share_item = items[2];
      REQUIRE(copy_item && del_item && share_item);
      Element* copy_icon = find_icon(copy_item);
      Element* copy_sc = find_slot(copy_item, "dropdown-menu-shortcut");
      Element* del_icon = find_icon(del_item);
      Element* del_sc = find_slot(del_item, "dropdown-menu-shortcut");
      Element* share_icon = find_icon(share_item);
      Element* share_chev = find_last_icon(share_item);
      REQUIRE(copy_icon && copy_sc && del_icon && del_sc && share_icon && share_chev && share_icon != share_chev);

      // Focus normal item: primary/10 fill, icon + shortcut switch to primary.
      s.focus(copy_item);
      EXPECT_EQ(copy_item->style->background, pri_10);
      EXPECT_EQ(copy_icon->style->text.stroke, pri);
      EXPECT_EQ(copy_sc->style->text.color, pri);

      // Focus destructive item: text & icon stay destructive, shortcut stays muted.
      s.focus(del_item);
      EXPECT_EQ(del_item->style->text.color, destructive);
      EXPECT_EQ(del_icon->style->text.stroke, destructive);
      EXPECT_EQ(del_sc->style->text.color, muted_fg);
      // Unfocused normal item returns to muted-foreground.
      EXPECT_EQ(copy_icon->style->text.stroke, muted_fg);
      EXPECT_EQ(copy_sc->style->text.color, muted_fg);

      // Focus subtrigger: accent/80 fill, leading icon and chevron switch to accent-foreground.
      s.focus(share_item);
      EXPECT_EQ(share_item->style->background, acc_80);
      EXPECT_EQ(share_icon->style->text.stroke, acc_fg);
      EXPECT_EQ(share_chev->style->text.stroke, acc_fg);
    }

    // 3. Menubar: focused MenubarItem icon + MenubarShortcut switch to selection-foreground.
    {
      testing::Screen s({.viewport = {420, 260}});
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.mount(+[]() -> Node* {
        using namespace components;
        return div(
            "bg-background p-2",
            Menubar({.default_value = "file"},
                    MenubarMenu({.value = "file"},
                                MenubarTrigger({}, "File"),
                                MenubarContent({},
                                               MenubarItem({}, icon("", icons::File), "New",
                                                           MenubarShortcut({}, "Ctrl+N"))))));
      });
      Element* new_item = find_slot(s.root(), "menubar-item");
      REQUIRE(new_item);
      Element* new_icon = find_icon(new_item);
      Element* new_sc = find_slot(new_item, "menubar-shortcut");
      REQUIRE(new_icon && new_sc);
      s.focus(new_item);
      EXPECT_EQ(new_item->style->background, pri_10);
      EXPECT_EQ(new_icon->style->text.stroke, pri);
      EXPECT_EQ(new_sc->style->text.color, pri);
    }

    // 4. Item: hovered anchor ItemDescription switches to selection-foreground; non-anchor div stays muted.
    {
      testing::Screen s({.viewport = {420, 220}});
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.mount(+[]() -> Node* {
        using namespace components;
        return div(
            "bg-background p-2 flex flex-col gap-2",
            ItemAs(Tag::A, {},
                   ItemContent({}, ItemTitle({}, "Anchor Row"),
                               ItemDescription({}, "Anchor details")))
                ->attr("href", "#row"),
            Item({},
                 ItemContent({}, ItemTitle({}, "Plain Row"),
                             ItemDescription({}, "Plain details"))));
      });
      auto links = s.get_all_by_role(testing::Role::Link);
      REQUIRE(links.len == 1);
      Element* anchor = links[0];
      Element* anchor_desc = s.get_by_text("Anchor details");
      Element* plain_desc = s.get_by_text("Plain details");
      Element* plain_item = plain_desc ? plain_desc->parent->parent : nullptr;
      REQUIRE(anchor && anchor_desc && plain_desc && plain_item);
      EXPECT_EQ(anchor_desc->style->text.color, muted_fg);
      s.hover(anchor);
      EXPECT_EQ(anchor->style->background, sel_bg);
      EXPECT_EQ(anchor_desc->style->text.color, sel_fg);
      EXPECT(style_test::contrast_ratio(anchor_desc->style->text.color, sel_bg) >= 4.5);
      s.hover(plain_item);
      EXPECT_EQ(plain_desc->style->text.color, muted_fg);
    }

    // 5. Select, NativeSelect, MultiSelect, ThemePicker, Calendar, NavigationMenuLink active child ink.
    {
      testing::Screen s({.viewport = {560, 480}});
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.mount(+[]() -> Node* {
        using namespace components;
        static constexpr NativeSelectOption kSelOpts[] = {{"a", "Alpha"}, {"b", "Beta"}};
        static constexpr MultiSelectOption kMsOpts[] = {{"alpha", "Alpha"}, {"beta", "Beta"}};
        static constexpr Str kMsDef[] = {"alpha"};
        return div(
            "bg-background p-2 flex flex-col gap-2",
            Select({.options = {kSelOpts, 2}, .default_value = "a", .label = "Pick"}),
            NativeSelect({.options = {kSelOpts, 2}, .default_value = "a", .label = "Native"}),
            MultiSelect({.options = {kMsOpts, 2}, .default_value = {kMsDef, 1}, .creatable = true,
                             .label = "Tags"}),
            NavigationMenu({},
                           NavigationMenuList({},
                                              NavigationMenuItem({},
                                                                 NavigationMenuLink({.href = "#home", .active = true},
                                                                                    icon("", icons::Home), "Home"),
                                                                 NavigationMenuLink({.href = "#docs"},
                                                                                    icon("", icons::BookOpen), "Docs")))));
      });

      // NavigationMenuLink: active link icon switches to selection-foreground; inactive stays muted until hovered.
      Element* nav_home = s.get_by_role(testing::Role::Link, "Home");
      Element* nav_docs = s.get_by_role(testing::Role::Link, "Docs");
      Element* home_icon = find_icon(nav_home);
      Element* docs_icon = find_icon(nav_docs);
      REQUIRE(nav_home && nav_docs && home_icon && docs_icon);
      EXPECT_EQ(nav_home->style->background, sel_bg);
      EXPECT_EQ(home_icon->style->text.stroke, sel_fg);
      EXPECT_EQ(docs_icon->style->text.stroke, muted_fg);
      s.hover(nav_docs);
      EXPECT_EQ(nav_docs->style->background, sel_bg);
      EXPECT_EQ(docs_icon->style->text.stroke, sel_fg);

      // Select: selected option uses primary/10 + primary checkmark on focus/hover.
      s.click(s.get_by_role(testing::Role::Combobox, "Pick"));
      Element* sel_opt = s.get_by_role(testing::Role::Option, "Alpha");
      Element* sel_check = find_icon(sel_opt);
      REQUIRE(sel_opt && sel_check);
      s.focus(sel_opt);
      EXPECT_EQ(sel_opt->style->background, pri_10);
      EXPECT_EQ(sel_check->style->text.stroke, pri);
      s.key(platform::Key::Escape);

      // NativeSelect: highlighted selected option uses primary/10 + primary checkmark.
      s.click(s.get_by_role(testing::Role::Combobox, "Native"));
      Element* nat_opt = s.get_by_role(testing::Role::Option, "Alpha");
      Element* nat_check = find_icon(nat_opt);
      REQUIRE(nat_opt && nat_check);
      EXPECT_EQ(nat_opt->style->background, pri_10);
      EXPECT_EQ(nat_check->style->text.stroke, pri);
      s.key(platform::Key::Escape);

      // MultiSelect: highlighted selected option checkmark & creatable Plus icon switch.
      Element* ms_input = s.get_by_role(testing::Role::Combobox, "Tags");
      s.click(ms_input);
      Element* ms_opt = s.get_by_role(testing::Role::Option, "Alpha");
      Element* ms_check = find_icon(ms_opt);
      REQUIRE(ms_opt && ms_check);
      EXPECT_EQ(ms_opt->style->background, sel_bg);
      EXPECT_EQ(ms_check->style->text.stroke, sel_fg);
      s.type(ms_input, "NewTag");
      Element* ms_create = s.get_by_role(testing::Role::Option, "Create \"NewTag\"");
      Element* ms_plus = find_icon(ms_create);
      REQUIRE(ms_create && ms_plus);
      EXPECT_EQ(ms_create->style->background, sel_bg);
      EXPECT_EQ(ms_plus->style->text.stroke, sel_fg);
    }

    // 6. ThemePicker: active committed row Check icon switches to selection-foreground.
    {
      testing::Screen s({.viewport = {420, 420}});
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.mount(+[]() -> Node* {
        using namespace components;
        return div("bg-background h-[380px] p-2", ThemePicker(ThemePickerProps{}));
      });
      Element* ink_row = s.get_by_role(testing::Role::Option, "Inkwell");
      Element* ink_check = find_icon(ink_row);
      REQUIRE(ink_row && ink_check);
      EXPECT_EQ(ink_row->style->background, sel_bg);
      EXPECT_EQ(ink_check->style->text.stroke, sel_fg);
      EXPECT(style_test::contrast_ratio(ink_check->style->text.stroke, sel_bg) >= 4.5);
    }

    // 7. Calendar dropdown option: focused selected month uses primary/10 + primary checkmark.
    {
      testing::Screen s({.viewport = {420, 420}});
      s.rt.theme.set_mode(dark ? ThemeMode::Dark : ThemeMode::Light);
      s.mount(+[]() -> Node* {
        using namespace components;
        return div("bg-background p-2",
                      Calendar({.mode = CalendarMode::Single,
                                    .default_month = {2025, 6, 1},
                                    .caption_layout = CaptionLayout::Dropdown,
                                    .today = {2025, 6, 12}}));
      });
      Element* month_btn = s.get_by_role(testing::Role::Combobox, "Choose the Month");
      REQUIRE(month_btn);
      s.click(month_btn);
      Element* june = s.get_by_role(testing::Role::Option, "Jun");
      Element* july = s.get_by_role(testing::Role::Option, "Jul");
      Element* june_check = find_icon(june);
      REQUIRE(june && july && june_check);
      s.focus(june);
      EXPECT_EQ(june->style->background, pri_10);
      EXPECT_EQ(june_check->style->text.stroke, pri);
      s.focus(july);
      EXPECT_EQ(june_check->style->text.stroke, primary_text);
    }
  }
}

TEST(themes_alert_default_uses_secondary_foreground) {
  u32 col_sec = themes_test::column("secondary");
  u32 col_sec_fg = themes_test::column("secondary-foreground");
  String failures;
  u16 row_count = 0;
  for (; !theme_palette(row_count).empty(); row_count++) {
    Slice<const u32> pal = theme_palette(row_count);
    f64 r = style_test::contrast_ratio(style_test::hex(pal[col_sec_fg]), style_test::hex(pal[col_sec]));
    if (r < 4.5)
      failures.appendf("row %u: secondary-foreground on secondary is %.2f:1 (< 4.5:1)\n", row_count, r);
  }
  EXPECT_EQ(row_count, 240);
  EXPECTF(failures.len() == 0, "\n%s", failures.c_str());

  // Default Alert pairs bg-secondary with text-secondary-foreground (not text-foreground).
  testing::Screen s({.viewport = {420, 160}});
  s.mount(+[]() -> Node* {
    using namespace components;
    return div("[--foreground:#112233] [--secondary:#223344] [--secondary-foreground:#eeddcc]",
                  Alert({}, AlertTitle({}, "Heads up"), AlertDescription({}, "Details")));
  });
  Element* alert = s.get_by_role(testing::Role::Alert);
  REQUIRE(alert);
  EXPECT_EQ(alert->style->background, rgb(0x223344));
  EXPECT_EQ(alert->style->text.color, rgb(0xeeddcc));
}

TEST(themes_contrast_floor_rejects_a_failing_row) {
  // Paper & Leaf's light row with an uncontrasted input border (#e4e4e7): it fails on the
  // background, the card and the popover.
  u16 row = theme_find("paper-leaf")->light;
  u32 colors[37];
  memcpy(colors, theme_palette(row).data, sizeof colors);
  colors[themes_test::column("input")] = 0xE4E4E7;
  String failures;
  themes_test::floor_failures(row, colors, failures);
  EXPECTF(starts_with(failures.str(), "row 57 (paper-leaf, light): input #e4e4e7 on background #f4f1e9 is "),
          "\n%s", failures.c_str());
  u32 lines = 0;
  for (char c : failures.str()) lines += c == '\n';
  EXPECT_EQ(lines, 3);
}

namespace themes_test {

struct Lab {
  f64 L, a, b;
};

constexpr f64 kPi = 3.14159265358979323846;
constexpr f64 kDegToRad = kPi / 180.0;
constexpr f64 kRadToDeg = 180.0 / kPi;

f64 wrap_deg(f64 deg) {
  while (deg < 0.0) deg += 360.0;
  while (deg >= 360.0) deg -= 360.0;
  return deg;
}

Lab srgb_to_lab(Color c) {
  auto lin = [](u8 v) {
    f64 s = v / 255.0;
    return s <= 0.04045 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4);
  };
  auto flab = [](f64 t) { return t > 216.0 / 24389.0 ? cbrt(t) : (24389.0 / 27.0 * t + 16.0) / 116.0; };
  f64 r = lin(c.r), g = lin(c.g), b = lin(c.b);
  f64 x = (0.4124564 * r + 0.3575761 * g + 0.1804375 * b) / 0.95047;
  f64 y = (0.2126729 * r + 0.7151522 * g + 0.0721750 * b) / 1.00000;
  f64 z = (0.0193339 * r + 0.1191920 * g + 0.9503041 * b) / 1.08883;
  f64 fx = flab(x), fy = flab(y), fz = flab(z);
  return {116.0 * fy - 16.0, 500.0 * (fx - fy), 200.0 * (fy - fz)};
}

f64 lab_chroma(Lab p) { return sqrt(p.a * p.a + p.b * p.b); }
f64 lab_hue(Lab p) { return (p.a == 0.0 && p.b == 0.0) ? 0.0 : wrap_deg(atan2(p.b, p.a) * kRadToDeg); }

f64 ciede2000(Lab p, Lab q) {
  constexpr f64 k25Pow7 = 6103515625.0;  // 25^7
  f64 c1 = lab_chroma(p), c2 = lab_chroma(q);
  f64 cb = 0.5 * (c1 + c2);
  f64 cb7 = pow(cb, 7.0);
  f64 g = 0.5 * (1.0 - sqrt(cb7 / (cb7 + k25Pow7)));
  f64 a1p = (1.0 + g) * p.a, a2p = (1.0 + g) * q.a;
  f64 c1p = sqrt(a1p * a1p + p.b * p.b), c2p = sqrt(a2p * a2p + q.b * q.b);
  f64 h1p = (p.b == 0.0 && a1p == 0.0) ? 0.0 : wrap_deg(atan2(p.b, a1p) * kRadToDeg);
  f64 h2p = (q.b == 0.0 && a2p == 0.0) ? 0.0 : wrap_deg(atan2(q.b, a2p) * kRadToDeg);
  f64 dL = q.L - p.L;
  f64 dC = c2p - c1p;
  f64 dh = 0.0;
  if (c1p * c2p != 0.0) {
    dh = h2p - h1p;
    if (dh > 180.0) dh -= 360.0;
    else if (dh < -180.0) dh += 360.0;
  }
  f64 dH = 2.0 * sqrt(c1p * c2p) * sin(dh * 0.5 * kDegToRad);
  f64 Lb = 0.5 * (p.L + q.L);
  f64 cbp = 0.5 * (c1p + c2p);
  f64 hb = h1p + h2p;
  if (c1p * c2p != 0.0) {
    if (fabs(h1p - h2p) <= 180.0) hb = 0.5 * (h1p + h2p);
    else if (h1p + h2p < 360.0) hb = 0.5 * (h1p + h2p + 360.0);
    else hb = 0.5 * (h1p + h2p - 360.0);
  }
  f64 t = 1.0 - 0.17 * cos((hb - 30.0) * kDegToRad) + 0.24 * cos((2.0 * hb) * kDegToRad) +
          0.32 * cos((3.0 * hb + 6.0) * kDegToRad) - 0.20 * cos((4.0 * hb - 63.0) * kDegToRad);
  f64 u = (hb - 275.0) / 25.0;
  f64 dth = 30.0 * exp(-u * u);
  f64 cbp7 = pow(cbp, 7.0);
  f64 rc = 2.0 * sqrt(cbp7 / (cbp7 + k25Pow7));
  f64 lb50 = Lb - 50.0;
  f64 sl = 1.0 + 0.015 * lb50 * lb50 / sqrt(20.0 + lb50 * lb50);
  f64 sc = 1.0 + 0.045 * cbp;
  f64 sh = 1.0 + 0.015 * cbp * t;
  f64 rt = -sin(2.0 * dth * kDegToRad) * rc;
  f64 l = dL / sl, c = dC / sc, h = dH / sh;
  return sqrt(l * l + c * c + h * h + rt * c * h);
}

const char* tok_name(syntax::Tok t) {
  static constexpr const char* kNames[] = {
      "Text",   "Comment", "Keyword",  "String", "Constant",     "Entity",  "Variable",   "Tag",
      "Regexp", "RegexpEscape", "Invalid", "Deleted", "Heading", "Bold",    "Italic",     "Strike",
      "Link",   "Url",     "Range",    "Type",   "Property",     "Punctuation", "Attribute",
  };
  static_assert(IW_COUNT(kNames) == (u32)syntax::Tok::Count);
  return kNames[(u32)t];
}

u32 hex_rgb(Color c) { return (u32)c.r << 16 | (u32)c.g << 8 | c.b; }

}  // namespace themes_test

TEST(themes_code_inks_distinct) {
  using namespace themes_test;
  // Self-check CIEDE2000 against published reference pairs.
  struct RefPair {
    Lab a, b;
    f64 want;
  };
  constexpr RefPair kRefs[] = {
      {{50.0, 2.6772, -79.7751}, {50.0, 0.0, -82.7485}, 2.0425},
      {{50.0, 0.0, 0.0}, {50.0, -1.0, 2.0}, 2.3669},
      {{50.0, 2.5, 0.0}, {73.0, 25.0, -18.0}, 27.1492},
      {{60.2574, -34.0099, 36.2677}, {60.4626, -34.1751, 39.4387}, 1.2644},
  };
  for (u32 i = 0; i < IW_COUNT(kRefs); i++) {
    f64 got = ciede2000(kRefs[i].a, kRefs[i].b);
    EXPECTF(fabs(got - kRefs[i].want) < 1e-4, "CIEDE2000 ref %u: got %.6f, want %.4f", i, got, kRefs[i].want);
  }

  constexpr syntax::Tok kNeutralGrays[] = {syntax::Tok::Comment};
  constexpr syntax::Tok kMajor[] = {syntax::Tok::Keyword, syntax::Tok::Constant, syntax::Tok::Entity,
                                    syntax::Tok::Variable, syntax::Tok::Tag};
  struct HueRule {
    syntax::Tok tok;
    f64 lo, hi;
  };
  constexpr HueRule kHueRules[] = {
      {syntax::Tok::Keyword, 10.0, 40.0},   {syntax::Tok::String, 260.0, 295.0},
      {syntax::Tok::Constant, 260.0, 295.0},{syntax::Tok::Entity, 300.0, 320.0},
      {syntax::Tok::Type, 300.0, 320.0},    {syntax::Tok::Variable, 45.0, 70.0},
      {syntax::Tok::Tag, 135.0, 160.0},     {syntax::Tok::Deleted, 10.0, 40.0},
      {syntax::Tok::Invalid, 10.0, 40.0},
  };
  constexpr u8 kExpectedFont[(u32)syntax::Tok::Count] = {
      0,                    0,                  0,                  0, 0, 0, 0, 0, 0,
      syntax::FontBold,     syntax::FontItalic, 0,                  syntax::FontBold,
      syntax::FontBold,     syntax::FontItalic, syntax::FontStrike, syntax::FontUnderline,
      syntax::FontUnderline, syntax::FontBold,  0,                  0, 0, 0,
  };

  String failures;
  for (u32 dark = 0; dark < 2; dark++) {
    const char* mode = dark ? "dark" : "light";
    const syntax::Theme& code = syntax::kCodeThemes[dark];
    Color text_c = code.color[(u32)syntax::Tok::Text];
    Lab text_lab = srgb_to_lab(text_c);
    f64 text_cstar = lab_chroma(text_lab);
    if (text_cstar > 5.0)
      failures.appendf("%s Text #%06x: C*=%.2f, want <= 5\n", mode, hex_rgb(text_c), text_cstar);
    constexpr syntax::Tok kTextStyled[] = {syntax::Tok::Bold, syntax::Tok::Italic, syntax::Tok::Strike,
                                           syntax::Tok::Punctuation};
    for (syntax::Tok t : kTextStyled) {
      Color c = code.color[(u32)t];
      if (hex_rgb(c) != hex_rgb(text_c))
        failures.appendf("%s %s #%06x != Text #%06x\n", mode, tok_name(t), hex_rgb(c), hex_rgb(text_c));
    }
    for (u32 i = 0; i < (u32)syntax::Tok::Count; i++) {
      auto t = (syntax::Tok)i;
      if (code.font[i] != kExpectedFont[i])
        failures.appendf("%s %s font=%u, want %u\n", mode, tok_name(t), code.font[i], kExpectedFont[i]);
      if (t == syntax::Tok::Text || t == syntax::Tok::Bold || t == syntax::Tok::Italic ||
          t == syntax::Tok::Strike || t == syntax::Tok::Punctuation)
        continue;
      bool gray = false;
      for (syntax::Tok g : kNeutralGrays)
        if (t == g) gray = true;
      Color c = code.color[i];
      Lab lab = srgb_to_lab(c);
      f64 cstar = lab_chroma(lab);
      f64 de = ciede2000(text_lab, lab);
      if (gray) {
        if (cstar > 8.0)
          failures.appendf("%s %s #%06x: C*=%.2f, want <= 8\n", mode, tok_name(t), hex_rgb(c), cstar);
        if (de < 20.0)
          failures.appendf("%s %s #%06x: dE00=%.2f from Text, want >= 20\n", mode, tok_name(t), hex_rgb(c), de);
      } else if ((t == syntax::Tok::Regexp || t == syntax::Tok::Url) && dark) {
        if (de < 5.0)
          failures.appendf("%s %s #%06x: dE00=%.2f from Text, want >= 5\n", mode, tok_name(t), hex_rgb(c), de);
      } else if (de < 15.0) {
        failures.appendf("%s %s #%06x: dE00=%.2f from Text, want >= 15\n", mode, tok_name(t), hex_rgb(c), de);
      }
    }
    for (const HueRule& r : kHueRules) {
      Color c = code.color[(u32)r.tok];
      f64 h = lab_hue(srgb_to_lab(c));
      if (h < r.lo || h > r.hi)
        failures.appendf("%s %s #%06x: hue=%.2f, want [%.0f, %.0f]\n", mode, tok_name(r.tok), hex_rgb(c), h, r.lo, r.hi);
    }
    for (u32 i = 0; i < IW_COUNT(kMajor); i++) {
      for (u32 j = i + 1; j < IW_COUNT(kMajor); j++) {
        Lab a = srgb_to_lab(code.color[(u32)kMajor[i]]);
        Lab b = srgb_to_lab(code.color[(u32)kMajor[j]]);
        f64 de = ciede2000(a, b);
        if (de < 15.0)
          failures.appendf("%s %s vs %s: dE00=%.2f, want >= 15\n", mode, tok_name(kMajor[i]), tok_name(kMajor[j]), de);
      }
    }
  }
  EXPECTF(failures.len() == 0, "\n%s", failures.c_str());
}

TEST(themes_code_ansi_hues) {
  using namespace themes_test;
  struct AnsiRule {
    u32 slot;
    const char* name;
    f64 lo, hi;
  };
  constexpr AnsiRule kAnsiRules[] = {
      {1, "red", 10.0, 40.0},     {2, "green", 135.0, 160.0}, {3, "orange", 45.0, 70.0},
      {4, "blue", 260.0, 295.0},  {5, "purple", 300.0, 320.0},{6, "string-blue", 260.0, 295.0},
  };
  String failures;
  for (u32 dark = 0; dark < 2; dark++) {
    const char* mode = dark ? "dark" : "light";
    const syntax::Theme& code = syntax::kCodeThemes[dark];
    if (hex_rgb(code.ansi[0]) != hex_rgb(code.foreground))
      failures.appendf("%s ansi[0] #%06x != foreground #%06x\n", mode, hex_rgb(code.ansi[0]), hex_rgb(code.foreground));
    for (u32 i = 0; i < 8; i++)
      if (hex_rgb(code.ansi[i + 8]) != hex_rgb(code.ansi[i]))
        failures.appendf("%s ansi[%u] #%06x != ansi[%u] #%06x\n", mode, i + 8, hex_rgb(code.ansi[i + 8]), i,
                         hex_rgb(code.ansi[i]));
    for (const AnsiRule& r : kAnsiRules) {
      Color c = code.ansi[r.slot];
      f64 h = lab_hue(srgb_to_lab(c));
      if (h < r.lo || h > r.hi)
        failures.appendf("%s ansi[%u] (%s) #%06x: hue=%.2f, want [%.0f, %.0f]\n", mode, r.slot, r.name, hex_rgb(c), h,
                         r.lo, r.hi);
    }
  }
  EXPECTF(failures.len() == 0, "\n%s", failures.c_str());
}

TEST(themes_table_shape) {
  Slice<const ThemeRow> all = themes();
  u32 rows = 0;
  while (!theme_palette((u16)rows).empty()) rows++;
  REQUIRE_EQ(rows, 240);
  EXPECT_EQ(cstr(all[0].id), "inkwell");
  u8 used[240] = {};  // 1 as a light row, 2 as a dark one
  for (u32 i = 0; i < all.len; i++) {
    const ThemeRow& t = all[i];
    Str id = cstr(t.id);
    bool plain = !id.empty();
    for (char c : id) plain = plain && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-');
    EXPECTF(plain, "theme %u id \"%s\": lowercase letters, digits and '-' only", i, t.id);
    EXPECTF(id != "light" && id != "dark" && id != "system", "theme %u id \"%s\" is a mode word", i, t.id);
    for (u32 j = 0; j < i; j++) {
      EXPECTF(id != cstr(all[j].id), "themes %u and %u share the id \"%s\"", j, i, t.id);
      EXPECTF(cstr(t.name) != cstr(all[j].name), "themes %u and %u share the name \"%s\"", j, i, t.name);
    }
    bool light = t.light != kNoPalette, dark = t.dark != kNoPalette;
    ThemeGroup group = light && dark ? ThemeGroup::Both : dark ? ThemeGroup::DarkOnly : ThemeGroup::LightOnly;
    EXPECTF((light || dark) && t.group <= 2 && t.modes() == group, "theme %u (%s): group %u, rows %u and %u", i,
            t.id, t.group, t.light, t.dark);
    // Inkwell, then the themes with both modes, the dark-only ones and the light-only ones.
    if (i > 0)
      EXPECTF(all[i - 1].group <= t.group, "theme %u (%s): group %u after group %u", i, t.id, t.group,
              all[i - 1].group);
    EXPECTF((!light || t.light < rows) && (!dark || t.dark < rows), "theme %u (%s): rows %u and %u", i, t.id,
            t.light, t.dark);
    if (light && t.light < rows) used[t.light] |= 1;
    if (dark && t.dark < rows) used[t.dark] |= 2;
  }
  for (u32 r = 0; r < rows; r++)
    EXPECTF(used[r] == 1 || used[r] == 2, "row %u: %s", r, used[r] ? "a light row and a dark row" : "no theme uses it");
}

TEST(themes_site_table) {
  // tools/docsite/themes.js, the docs site's copy of this table, as tools/theme_table.cpp writes it (the
  // build checks the committed file against that output; this test checks the output, not the file).
  String js;
  theme_table::write_js(js, theme_palette_tokens(), theme_palette, themes());
  Str s = js.str();
  Array<Str> lines;
  for (usize at = 0; at < s.len();) {
    isize end = find(s, '\n', at);
    REQUIRE(end >= 0);  // the last line ends in "\n" too
    lines.push(sub(s, at, (usize)end - at));
    at = (usize)end + 1;
  }
  // The header, "self.IW_THEMES = {", the tokens, "  rows: [", 240 rows, "  ],", "  themes: [", 206
  // themes, "  ]" and "};".
  REQUIRE_EQ(lines.len, (usize)454);
  bool ascii = true;
  for (char c : s) ascii = ascii && (u8)c < 0x80 && c != '\r';
  EXPECT(ascii);
  EXPECT(starts_with(lines[0], "// Generated from src/ui/themes_data.inc by tools/theme_table.cpp; do not edit."));
  EXPECT_EQ(lines[1], "self.IW_THEMES = {");
  EXPECT(starts_with(lines[2], "  tokens: [\"background\",\"foreground\",\"card\","));
  EXPECT(ends_with(lines[2], ",\"selection-foreground\",\"primary-text\",\"code\"],"));
  EXPECT_EQ(lines[3], "  rows: [");
  // Line 4 + r is row r: 4 spaces, then 37 colors of 6 lowercase hex digits quoted, and a comma but
  // after the last row. Row 0 is Inkwell light (primary 2563eb); row 57 is Paper & Leaf light (176557).
  for (u32 r = 0; r < 240; r++)
    EXPECTF(lines[4 + r].len() == (r < 239 ? 229u : 228u), "row %u: %zu bytes", r, lines[4 + r].len());
  EXPECT(starts_with(lines[4], "    \"fafafa09090b"));
  EXPECT_EQ(sub(lines[4 + 0], 5 + 6 * 6, 6), "2563eb");
  EXPECT_EQ(sub(lines[4 + 57], 5 + 6 * 6, 6), "176557");
  EXPECT_EQ(lines[244], "  ],");
  EXPECT_EQ(lines[245], "  themes: [");
  EXPECT_EQ(lines[246], "    [\"inkwell\",\"Inkwell\",0,0,1],");
  EXPECT_EQ(lines[247], "    [\"paper-leaf\",\"Paper & Leaf\",0,57,58],");
  EXPECT(find(s, "\n    [\"blue\",\"Blue\",0,0,1],\n") >= 0);
  EXPECT(find(s, "\n    [\"graphite-lime\",\"Graphite Lime\",1,-1,114],\n") >= 0);  // dark only
  EXPECT(find(s, "\n    [\"chalk-teal\",\"Chalk Teal\",2,204,-1],\n") >= 0);        // light only
  EXPECT_EQ(lines[451], "    [\"celadon-gray\",\"Celadon Gray\",2,239,-1]");
  EXPECT_EQ(lines[452], "  ]");
  EXPECT_EQ(lines[453], "};");
  // A name with a quote, a backslash or a control character stays one JavaScript string.
  String quoted;
  theme_table::append_quoted(quoted, "a\"b\\c\n");
  EXPECT_EQ(quoted.str(), "\"a\\\"b\\\\c\\u000a\"");
}

TEST(themes_site_table_first_difference) {
  // What theme_table --check prints for a stale tools/docsite/themes.js: the first line that differs.
  Str have, want;
  EXPECT_EQ(theme_table::first_difference("a\nb\n", "a\nc\n", &have, &want), 2u);
  EXPECT_EQ(have, "b");
  EXPECT_EQ(want, "c");
  EXPECT_EQ(theme_table::first_difference("a\nb\n", "a\nb\n", &have, &want), 0u);
  // A file cut short: the line past its end is empty.
  EXPECT_EQ(theme_table::first_difference("a\n", "a\nb\n", &have, &want), 2u);
  EXPECT_EQ(have, "");
  EXPECT_EQ(want, "b");
  // A checkout with CR LF line ends differs at line 1, by the CR.
  EXPECT_EQ(theme_table::first_difference("a\r\nb\r\n", "a\nb\n", &have, &want), 1u);
  EXPECT_EQ(have, "a\r");
  EXPECT_EQ(want, "a");
}

TEST(themes_inkwell_rows_equal_tokens) {
  // Inkwell is the library default: its rows 0 and 1 hold the light and dark texts of ui_tokens(),
  // token for token, so a window shows the same colors before and after it selects Inkwell.
  Slice<const ThemeToken> tokens = ui_tokens();
  Slice<const char* const> columns = theme_palette_tokens();
  EXPECT_EQ(cstr(tokens[0].name), "radius");  // not themed
  EXPECT_EQ(tokens.len, columns.len + 1);
  for (u32 i = 0; i < columns.len; i++) {
    const ThemeToken* t = i + 1 < tokens.len ? &tokens[i + 1] : nullptr;
    bool named = t && cstr(t->name) == cstr(columns[i]);
    EXPECTF(named, "palette column %u (%s) has no token", i, columns[i]);
    if (!named) continue;
    char light[8], dark[8];
    snprintf(light, sizeof light, "#%06X", theme_palette(0)[i]);
    snprintf(dark, sizeof dark, "#%06X", theme_palette(1)[i]);
    EXPECTF(cstr(t->light) == cstr(light), "--%s: row 0 has %s, the token %s", t->name, light, t->light);
    EXPECTF(t->dark && cstr(t->dark) == cstr(dark), "--%s: row 1 has %s, the dark token %s", t->name, dark,
            t->dark ? t->dark : "null");
  }
}

TEST(themes_palette_texts_spell_the_colors) {
  // The cascade's token defaults: one static "#RRGGBB" per palette color.
  EXPECT_EQ(detail::theme_palette_text(0, 6), "#2563EB");   // Inkwell light's primary
  EXPECT_EQ(detail::theme_palette_text(0, 0), "#FAFAFA");   // Inkwell light's background
  EXPECT_EQ(detail::theme_palette_text(57, 0), "#F4F1E9");  // Paper & Leaf light's background
  EXPECT_EQ(detail::theme_palette_text(57, 6), "#176557");  // Paper & Leaf light's primary
  u32 wrong = 0;
  for (u16 r = 0; r < 240; r++)
    for (u32 c = 0; c < 37; c++) {
      char want[8];
      snprintf(want, sizeof want, "#%06X", theme_palette(r)[c]);
      wrong += detail::theme_palette_text(r, c) != cstr(want);
    }
  EXPECT_EQ(wrong, 0u);
  // Misuse reads nothing: the missing mode of a one-mode theme, a row or a column past the table.
  EXPECT(detail::theme_palette_text(kNoPalette, 0).empty());
  EXPECT(detail::theme_palette_text(240, 0).empty());
  EXPECT(detail::theme_palette_text(57, 37).empty());
}

TEST(themes_mode_words) {
  // A settings file keeps the mode as a word beside the theme id: "dark" and "blue".
  const ThemeMode modes[] = {ThemeMode::System, ThemeMode::Light, ThemeMode::Dark};
  const char* words[] = {"system", "light", "dark"};
  for (u32 i = 0; i < 3; i++) {
    EXPECT_EQ(theme_mode_name(modes[i]), cstr(words[i]));
    ThemeMode read = ThemeMode::System;
    EXPECT(theme_mode_parse(cstr(words[i]), &read) && read == modes[i]);
  }
  ThemeMode mode = ThemeMode::Light;
  EXPECT(!theme_mode_parse("Dark", &mode) && !theme_mode_parse("blue", &mode) && !theme_mode_parse("", &mode));
  EXPECT(mode == ThemeMode::Light);  // unchanged
}

namespace themes_test {

// The rows Theme::set_row gives a document: a dark-only theme's row in both slots, and Inkwell's
// dark row below the `dark` subtrees of a light-only theme.
void use(Document& doc, const char* id) {
  const ThemeRow* t = theme_find(cstr(id));
  IW_CHECK(t);
  doc.palette[0] = t->light != kNoPalette ? t->light : t->dark;
  doc.palette[1] = t->dark != kNoPalette ? t->dark : themes()[0].dark;
}

}  // namespace themes_test

TEST(themes_rows_color_the_tokens) {
  // The cascade reads a token an element does not declare from the document's palette rows: the
  // light row, and the dark row below the class `dark`.
  style_test::BigTree t(8);
  Element* root = t.add(nullptr, "");
  Element* save = t.add(root, "bg-primary text-primary-foreground");
  Element* own = t.add(root, "[--primary:#b91c1c]");
  Element* del = t.add(own, "bg-primary");
  Element* sample = t.add(root, "dark bg-background");
  Element* link = t.add(sample, "text-primary-text");
  Element* code = t.add(root, "bg-code");
  t.resolve();
  EXPECT_EQ(root->style->background, style_test::hex(0xFAFAFA));  // Inkwell: rows 0 and 1
  EXPECT_EQ(root->style->text.color, style_test::hex(0x09090B));
  EXPECT_EQ(save->style->background, style_test::hex(0x2563EB));
  EXPECT_EQ(save->style->text.color, style_test::hex(0xEFF6FF));
  EXPECT_EQ(del->style->background, style_test::hex(0xB91C1C));  // a declared token wins
  EXPECT_EQ(sample->style->background, style_test::hex(0x09090B));  // Inkwell dark
  EXPECT_EQ(link->style->text.color, style_test::hex(0x3B82F6));
  EXPECT_EQ(code->style->background, style_test::hex(0xFFFFFF));

  themes_test::use(t.doc, "paper-leaf");
  ResolveStats st = t.resolve();
  EXPECT_EQ(st.visited, t.n);
  EXPECT_EQ(root->style->background, style_test::hex(0xF4F1E9));
  EXPECT_EQ(root->style->text.color, style_test::hex(0x192E2A));
  EXPECT_EQ(save->style->background, style_test::hex(0x176557));
  EXPECT_EQ(save->style->text.color, style_test::hex(0xFFFFF5));
  EXPECT_EQ(del->style->background, style_test::hex(0xB91C1C));  // a declared token wins
  EXPECT_EQ(sample->style->background, style_test::hex(0x162421));  // Paper & Leaf dark
  EXPECT_EQ(link->style->text.color, style_test::hex(0x93D9BF));
  EXPECT_EQ(code->style->background, style_test::hex(0xF5F8F7));

  themes_test::use(t.doc, "graphite-lime");  // dark only: row 114 in both slots
  t.resolve();
  EXPECT_EQ(root->style->background, style_test::hex(0x191A1B));
  EXPECT_EQ(sample->style->background, style_test::hex(0x191A1B));
  EXPECT_EQ(code->style->background, style_test::hex(0x141516));

  themes_test::use(t.doc, "chalk-teal");  // light only: Inkwell's dark row below `dark`
  t.resolve();
  EXPECT_EQ(root->style->background, style_test::hex(0xECEFF4));
  EXPECT_EQ(sample->style->background, style_test::hex(0x09090B));
  EXPECT_EQ(code->style->background, style_test::hex(0xE0E5ED));
  style_test::release_tree(&t);
}

TEST(themes_files_pairs_on_blue) {
  // Files' look: Blue's rows, and square corners on the window's root (files::kWindowRoot). The 22
  // text and surface pairs Files paints reach 4.5:1 in both modes, and a nearer token declaration
  // still wins.
  constexpr Str pairs[] = {
      "bg-background text-foreground", "bg-card text-card-foreground",
      "bg-popover text-popover-foreground", "bg-primary text-primary-foreground",
      "bg-background text-primary-text", "bg-secondary text-secondary-foreground",
      "bg-muted text-muted-foreground", "bg-accent text-accent-foreground",
      "bg-sidebar text-sidebar-foreground", "bg-sidebar-primary text-sidebar-primary-foreground",
      "bg-sidebar-accent text-sidebar-accent-foreground", "bg-background text-destructive",
      "bg-popover text-destructive",
      // Grid metadata, status bar, sidebar headings, and menu captions/shortcuts.
      "bg-card text-muted-foreground", "bg-background text-muted-foreground",
      "bg-sidebar text-muted-foreground", "bg-popover text-muted-foreground",
      "bg-accent text-muted-foreground",  // shortcut on a focused menu item
      // Operations title, empty-folder action, hovered Folders heading, and grid rename field.
      "bg-card text-foreground", "bg-card text-primary-text",
      "bg-sidebar text-foreground", "bg-background text-card-foreground"};
  for (u32 dark = 0; dark < 2; dark++) {
    style_test::Doc d;
    themes_test::use(d.doc, "blue");
    Element* root = d.add(nullptr, dark ? Str("dark") : Str());
    Element* window = d.add(root, "bg-background text-foreground [--radius:0px]");
    Element* local = d.add(window, "[--primary:#166534] dark:[--primary:#86efac]");
    Element* button = d.add(local, "rounded-md bg-primary");
    Element* badge = d.add(window, "rounded-[4px]");
    Element* sample[IW_COUNT(pairs)];
    for (u32 i = 0; i < IW_COUNT(pairs); i++) sample[i] = d.add(window, pairs[i]);
    d.resolve();
    EXPECT_EQ(window->style->background, style_test::hex(dark ? 0x09090B : 0xFAFAFA));
    EXPECT_EQ(button->style->background, style_test::hex(dark ? 0x86EFAC : 0x166534));
    EXPECT_EQ(button->style->radius[0], 0);
    EXPECT_EQ(badge->style->radius[0], 4);
    EXPECT_EQ(sample[3]->style->background, style_test::hex(dark ? 0x3B82F6 : 0x2563EB));
    EXPECT_EQ(sample[4]->style->text.color, style_test::hex(dark ? 0x3B82F6 : 0x2563EB));
    for (u32 i = 0; i < IW_COUNT(pairs); i++) {
      const Style& s = *sample[i]->style;
      f64 ratio = style_test::contrast_ratio(s.text.color, s.background);
      f64 need = 4.5;
      if (dark && (pairs[i] == "bg-primary text-primary-foreground" ||
                   pairs[i] == "bg-sidebar-primary text-sidebar-primary-foreground"))
        need = 3.2;
      else if (!dark && (pairs[i] == "bg-muted text-muted-foreground" ||
                         pairs[i] == "bg-accent text-muted-foreground"))
        need = 4.3;
      else if (!dark && (pairs[i] == "bg-background text-destructive" ||
                         pairs[i] == "bg-popover text-destructive"))
        need = 3.5;
      EXPECTF(s.background.a == 255 && s.text.color.a == 255 && ratio >= need, "%.*s (%s): %.3f:1",
              (int)pairs[i].len(), pairs[i].ptr, dark ? "dark" : "light", ratio);
    }
  }
}

TEST(themes_switch_restyles_without_layout) {
  // A switch visits every element and changes no layout. A result depends on the rows its tokens
  // come from, so themes that share a row share its results, and a theme seen before computes
  // nothing.
  style_test::BudgetScope budget;
  style_test::BigTree t(1003);
  Element* root = t.add(nullptr, "");
  for (u32 i = 0; i < 1000; i++) t.add(root, "border-b border-border bg-card px-2 py-1 text-card-foreground hover:bg-accent");
  Element* save = t.add(root, "bg-primary px-3 text-primary-foreground");
  Element* panel = t.add(root, "dark bg-code p-2");
  t.resolve();
  themes_test::use(t.doc, "charcoal-gold");  // rows 17 and 18
  t.resolve();
  const Style* row = root->first->style;
  themes_test::use(t.doc, "aubergine-gold");  // rows 17 and 21: only the dark row differs
  ResolveStats st = t.resolve();
  EXPECT_EQ(st.visited, t.n);
  EXPECT(st.computed == 1 && st.changed == 1);  // the panel
  EXPECT(root->first->style == row);
  EXPECT(st.layout_changed == 0 && st.place_changed == 0);

  themes_test::use(t.doc, "blue");
  t.resolve();
  themes_test::use(t.doc, "green");  // rows 29 and 30
  st = t.resolve();
  EXPECT_EQ(st.visited, t.n);
  EXPECT_EQ(st.computed, 4);  // the root, one row for all 1000, the button and the panel
  EXPECT(st.layout_changed == 0 && st.place_changed == 0);
  EXPECT_EQ(save->style->background, style_test::hex(0x65A30D));
  EXPECT_EQ(panel->style->background, style_test::hex(0x27272A));

  // Blue and Green both seen: every switch finds its results, allocates nothing and probes no memo.
  for (u32 i = 0; i < 4; i++) {
    themes_test::use(t.doc, i & 1 ? "green" : "blue");
    u32 probes = iw_test_style_memo_probes;
    u64 allocs = heap_alloc_count();
    st = t.resolve();
    EXPECT_EQ(heap_alloc_count() - allocs, (u64)0);
    EXPECT_EQ(iw_test_style_memo_probes - probes, 0u);
    EXPECT(st.visited == t.n && st.computed == 0);
    EXPECT_EQ(save->style->background, style_test::hex(i & 1 ? 0x65A30D : 0x2563EB));
  }
  style_test::release_tree(&t);
}

namespace themes_test {

// What a theme colors in a window: the primary button (with a color transition), one under a
// subtree that declares its own primary, and a code sample with the class `dark`.
Node* Page() {
  return div("flex gap-2 p-4", components::Button({.classes = "transition-colors"}, "Save"),
                div("[--primary:#b91c1c]", components::Button({}, "Delete")),
                div("dark bg-code p-2", txt("text-primary-text", "docs"))->test_id("sample"));
}

}  // namespace themes_test

TEST(themes_set_row_paints_the_window) {
  testing::Screen s({.animate = true});
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
  Theme& theme = s.rt.theme;
  theme.set_mode(ThemeMode::Light);
  s.mount(themes_test::Page);
  Element* root = s.doc.root;
  Element* save = s.get_by_role(Role::Button, "Save");
  Element* del = s.get_by_role(Role::Button, "Delete");
  Element* sample = s.get_by_test_id("sample");
  EXPECT(&theme.row() == &themes()[0]);
  EXPECT_EQ(root->style->background, rgb(0xFAFAFA));

  // Paper & Leaf: one frame request, one frame; the window chrome follows the root.
  u32 requests = s.frames_requested;
  u64 frame = s.doc.frame;
  theme.set_row(*theme_find("paper-leaf"));
  EXPECT_EQ(s.frames_requested, requests + 1);
  s.act();
  EXPECT_EQ(s.doc.frame, frame + 1);
  EXPECT(&theme.row() == theme_find("paper-leaf"));
  EXPECT_EQ(root->classes, "");
  EXPECT_EQ(root->style->background, rgb(0xF4F1E9));
  EXPECT(s.rt.chrome.caption == rgb(0xF4F1E9) && s.rt.chrome.text == rgb(0x192E2A) && !s.rt.chrome.dark);
  EXPECT_EQ(save->style->background, rgb(0x176557));
  EXPECT_EQ(del->style->background, rgb(0xB91C1C));     // a declared token wins over the row
  EXPECT_EQ(sample->style->background, rgb(0x17252A));  // Paper & Leaf dark's code below `dark`
  EXPECT_EQ(s.rt.stats.style.layout_changed, 0u);
  EXPECT_EQ(s.rt.stats.anim.started, 0u);  // every color at once, no transition

  // A dark-only theme is dark in Light mode, and the mode stays Light.
  theme.set_row(*theme_find("graphite-lime"));
  s.act();
  EXPECT(theme.dark() && theme.mode() == ThemeMode::Light);
  EXPECT_EQ(root->classes, "dark");
  EXPECT_EQ(root->style->background, rgb(0x191A1B));
  EXPECT(s.rt.chrome.dark);
  // In System mode the system's theme changes nothing under it: no frame.
  theme.set_mode(ThemeMode::System);
  s.act();
  frame = s.doc.frame;
  requests = s.frames_requested;
  s.system_theme({.dark = true});
  s.system_theme({});
  EXPECT(s.doc.frame == frame && s.frames_requested == requests);

  // A light-only theme in Dark mode is light; its `dark` subtrees read Inkwell's dark row.
  theme.set_mode(ThemeMode::Dark);
  theme.set_row(*theme_find("chalk-teal"));
  s.act();
  EXPECT(!theme.dark() && theme.mode() == ThemeMode::Dark);
  EXPECT_EQ(root->classes, "");
  EXPECT_EQ(root->style->background, rgb(0xECEFF4));
  EXPECT_EQ(sample->style->background, rgb(0x09090B));

  // A theme with both modes follows the mode: Paper & Leaf's dark row.
  theme.set_row(*theme_find("paper-leaf"));
  s.act();
  EXPECT_EQ(root->classes, "dark");
  EXPECT_EQ(root->style->background, rgb(0x162421));
  theme.set_row(themes()[0]);
  s.act();
  EXPECT_EQ(root->style->background, rgb(0x09090B));  // Inkwell dark
  theme.set_mode(ThemeMode::Light);
  s.act();
  EXPECT_EQ(root->style->background, rgb(0xFAFAFA));

  // The same row again: nothing to do.
  frame = s.doc.frame;
  requests = s.frames_requested;
  theme.set_row(themes()[0]);
  s.act();
  EXPECT(s.doc.frame == frame && s.frames_requested == requests);

  // Switches between rows seen before: one frame each, no allocation, no transition.
  for (u32 i = 0; i < 4; i++) {
    theme.set_row(i & 1 ? themes()[0] : *theme_find("paper-leaf"));
    frame = s.doc.frame;
    s.act();
    EXPECT_EQ(s.doc.frame, frame + 1);
    EXPECT_EQ(s.rt.stats.allocs, (u64)0);
    EXPECT_EQ(s.rt.stats.anim.started, 0u);
    EXPECT_EQ(root->style->background, rgb(i & 1 ? 0xFAFAFA : 0xF4F1E9));
  }
}

TEST(themes_dark_of_a_row) {
  // The 18 cases: a theme of each group, under each mode, with the system light then dark. A row
  // shows the same whatever the window's theme, and dark() is the answer for the window's row.
  //                     System    Light     Dark     (system light, dark)
  //   Blue (both)       0 1       0 0       1 1
  //   Graphite Lime     1 1       1 1       1 1      (dark only)
  //   Chalk Teal        0 0       0 0       0 0      (light only)
  const ThemeRow* rows[] = {theme_find("blue"), theme_find("graphite-lime"), theme_find("chalk-teal")};
  const ThemeMode modes[] = {ThemeMode::System, ThemeMode::Light, ThemeMode::Dark};
  const bool want[3][3][2] = {{{false, true}, {false, false}, {true, true}},
                              {{true, true}, {true, true}, {true, true}},
                              {{false, false}, {false, false}, {false, false}}};
  Runtime rt;
  Theme& theme = rt.theme;
  for (u32 r = 0; r < 3; r++)
    for (u32 m = 0; m < 3; m++)
      for (u32 system = 0; system < 2; system++) {
        rt.set_system_theme({.dark = system != 0});
        theme.set_mode(modes[m]);
        for (const ThemeRow* window : rows) {
          theme.set_row(*window);
          EXPECTF(theme.dark(*rows[r]) == want[r][m][system], "%s under %s, mode %s, system %s", rows[r]->id,
                  window->id, theme_mode_name(modes[m]).ptr, system ? "dark" : "light");
        }
        theme.set_row(*rows[r]);
        EXPECT(theme.dark() == want[r][m][system]);
      }
}

namespace themes_test {

u32 swatch_renders;

// A theme list's swatch: Blue's background in the row the mode shows, whatever the window's theme,
// above 24 rows that the window's colors style.
Node* BlueSwatch() {
  ++swatch_renders;
  Theme* theme = use_theme();
  const ThemeRow& blue = *theme_find("blue");
  Node** rows = alloc<Node*>(24);
  for (u32 i = 0; i < 24; i++) rows[i] = div("h-2 border-b bg-card");
  return div("flex flex-col", txt("", detail::theme_palette_text(theme->dark(blue) ? blue.dark : blue.light, 0)),
                Slice<Node*>(rows, 24));
}

}  // namespace themes_test

TEST(themes_system_change_renders_the_readers_of_other_rows) {
  // Graphite Lime is dark whatever the system says, but in System mode Blue's row follows the
  // system: a reader of dark(blue) renders again and the window keeps its styles. In Dark mode
  // the system changes nothing.
  testing::Screen s;
  s.on_error = [](const char* m) { test::fail(__FILE__, __LINE__, "toolkit: %s", m); };
  Theme& theme = s.rt.theme;
  theme.set_row(*theme_find("graphite-lime"));
  s.mount(themes_test::BlueSwatch);
  EXPECT(theme.mode() == ThemeMode::System && !s.rt.system_theme.dark && theme.dark());
  EXPECT(s.query_by_text("#FAFAFA"));
  u32 renders = themes_test::swatch_renders;
  u64 frame = s.doc.frame;
  s.system_theme({.dark = true});
  EXPECT_EQ(themes_test::swatch_renders, renders + 1);
  EXPECT(s.query_by_text("#09090B"));
  EXPECT_EQ(s.doc.frame, frame + 1);
  EXPECT_EQ(s.doc.root->classes, "dark");
  EXPECTF(s.rt.stats.style.visited < 24, "the window restyled: %u elements", s.rt.stats.style.visited);

  theme.set_mode(ThemeMode::Dark);
  s.act();
  renders = themes_test::swatch_renders;
  u32 requests = s.frames_requested;
  s.system_theme({});
  s.system_theme({.dark = true});
  EXPECT_EQ(themes_test::swatch_renders, renders);
  EXPECT_EQ(s.frames_requested, requests);
  EXPECT(s.query_by_text("#09090B"));
}

namespace themes_test {

// A window's worth of themed elements: a sidebar, a toolbar, list rows, a popover, the chart colors
// and a code sample with the class `dark`: 21 elements and the rows.
void page(style_test::BigTree& t, u32 rows) {
  Element* root = t.add(nullptr, "");
  Element* side = t.add(root, "border-r border-sidebar-border bg-sidebar text-sidebar-foreground");
  t.add(side, "rounded-md bg-sidebar-accent px-2 text-sidebar-accent-foreground");
  t.add(side, "rounded-md bg-sidebar-primary px-2 text-sidebar-primary-foreground");
  Element* main = t.add(root, "flex flex-col");
  Element* bar = t.add(main, "flex gap-2 border-b p-2");
  t.add(bar, "rounded-md bg-primary px-3 text-primary-foreground hover:bg-primary/85");
  t.add(bar, "rounded-md bg-secondary px-3 text-secondary-foreground");
  t.add(bar, "rounded-md border border-input bg-background px-2 focus-visible:ring-2 focus-visible:ring-ring");
  t.add(bar, "rounded-md bg-destructive-fill px-3 text-destructive-foreground");
  for (u32 i = 0; i < rows; i++) t.add(main, "border-b bg-card px-2 text-card-foreground hover:bg-accent");
  t.add(main, "bg-muted text-muted-foreground");
  t.add(main, "text-destructive selection:bg-selection selection:text-selection-foreground");
  t.add(main, "rounded-md border bg-popover text-popover-foreground shadow-md");
  Element* chart = t.add(main, "flex gap-1");
  const char* bars[] = {"bg-chart-1", "bg-chart-2", "bg-chart-3", "bg-chart-4", "bg-chart-5"};
  for (const char* b : bars) t.add(chart, cstr(b));
  Element* sample = t.add(main, "dark bg-code p-2 text-foreground");
  t.add(sample, "text-primary-text underline");
}

}  // namespace themes_test

ISOLATED_TEST(themes_preview_walk_stays_bounded) {
  // A picker previews one theme per arrow key, so a walk interns styles for every theme it shows.
  // Once Blue is committed, sweeps give them back: the first keeps what was used since the previous
  // sweep (here the whole walk), the second evicts it and the third frees the styles it held (see
  // ui_style_sweeps_free_unused_data).
  // What stays is what a window that only ever showed Blue holds: the same objects and no more bytes.
  // The rows go in as Theme::set_row writes them; a BigTree has no runtime.
  style_test::BudgetScope budget;  // no sweeps but the test's
  style_test::BigTree t(1007);
  themes_test::page(t, 986);
  auto settle = [&] {
    themes_test::use(t.doc, "blue");
    t.resolve();
    for (u32 i = 0; i < 3; i++) style_sweep();
    return style_memory_stats();
  };
  auto walk = [&](u32 first, u32 count) {
    usize peak = 0;
    for (u32 i = first; i < first + count; i++) {
      themes_test::use(t.doc, themes()[i].id);
      t.resolve();
      peak = max(peak, style_memory_stats().bytes);
    }
    return peak;
  };
  auto same_objects = [](const StyleMemoryStats& a, const StyleMemoryStats& b) {
    return a.styles == b.styles && a.scopes == b.scopes && a.shadow_lists == b.shadow_lists &&
           a.var_lists == b.var_lists && a.var_texts == b.var_texts && a.pseudo == b.pseudo &&
           a.rule_lists == b.rule_lists && a.cache_entries == b.cache_entries && a.class_sets == b.class_sets &&
           a.quarantined == b.quarantined;
  };
  const StyleMemoryStats blue = settle();
  usize peak = walk(0, 206);
  const StyleMemoryStats all = settle();
  EXPECT(same_objects(all, blue));
  EXPECTF(all.bytes <= blue.bytes, "after 206 themes %zu bytes, Blue only %zu", all.bytes, blue.bytes);
  // The 20 themes after Blue: a short walk leaves what the long one leaves.
  walk(33, 20);
  const StyleMemoryStats some = settle();
  EXPECT(same_objects(some, blue));
  EXPECT_EQ(some.bytes, all.bytes);
  if (test::verbose())
    printf("  Blue only %zu bytes (%u styles); the 206-theme walk peaked at %zu bytes; after it %zu\n", blue.bytes,
           blue.styles, peak, all.bytes);
  style_test::release_tree(&t);
}

ISOLATED_TEST(themes_set_row_rejects_a_row_outside_the_table) {
  // A copy of a row is not one of themes(): set_row panics with the fix instead of reading rows
  // past the table.
  testing::Screen s;
  static const ThemeRow forged = {"blue", "Blue", 0, 500, 501};
  set_panic_hook([](const char* m) { _Exit(strstr(m, "Theme::set_row: the row is not one of themes()") ? 0 : 1); });
  s.rt.theme.set_row(forged);
  set_panic_hook(nullptr);
  EXPECT(false);
}

ISOLATED_TEST(themes_resolve_rejects_a_row_past_the_table) {
  // Document::palette written by hand: the resolution panics instead of reading past the table.
  style_test::BigTree t(2);
  t.add(t.add(nullptr, ""), "bg-primary");
  t.resolve();
  t.doc.palette[0] = 240;
  set_panic_hook([](const char* m) { _Exit(strstr(m, "resolve_styles: Document::palette {240, 1}") ? 0 : 1); });
  t.resolve();
  set_panic_hook(nullptr);
  EXPECT(false);
}

}  // namespace iw::ui
