// MultiSelect tests (src/ui/components/multi_select.h).
#include "test.h"
#include "ui/components/multi_select.h"
#include "ui/testing.h"
#include "../apps/gallery/multi_select_demo.h"

namespace {
using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using iw::platform::Key;
using iw::ui::testing::Screen;

static constexpr MultiSelectOption kMsOptions[] = {
    {"ui", "UI"},
    {"layout", "Layout"},
    {"paint", "Paint"},
    {"legacy", "Legacy", true},
};

Node* ms_count_pills(const Screen& s, Array<Element*>& out) {
  out.clear();
  for (Element* e : s.query_all_by_role(Role::Button))
    if (const Attr* slot = find_attr(e, "data-slot"); slot && slot->value == "multi-select-remove") out.push(e);
  return nullptr;
}

struct MsLog {
  Array<String>* last = nullptr;
  bool creatable = false;
  u32 max_selected = 0;
  bool seed = false;
  Str label = "Subsystems";
};

static Node* MsHost(const MsLog& p) {
  static constexpr Str init[] = {"ui"};
  Array<String>* out = p.last;
  return MultiSelect({.options = {kMsOptions, IW_COUNT(kMsOptions)},
                          .default_value = p.seed ? Slice<const Str>(init, IW_COUNT(init)) : Slice<const Str>{},
                          .creatable = p.creatable,
                          .max_selected = p.max_selected,
                          .label = p.label,
                          .on_value_change = [out](Slice<const Str> next) {
                            out->clear();
                            for (Str v : next) out->push(String(v));
                          }});
}

TEST(ui_multi_select_select_filter_and_remove_pills) {
  Screen s;
  Array<String> last;
  s.mount(MsHost, MsLog{.last = &last, .seed = true, .label = "Subsystems"});
  Element* input = s.get_by_role(Role::Combobox, "Subsystems");
  Array<Element*> removes;
  ms_count_pills(s, removes);
  EXPECT_EQ(removes.len, 1u);

  // Focusing opens the popup and filters by typing.
  s.click(input);
  REQUIRE(s.query_by_role(Role::ListBox));
  s.type(input, "pai");
  auto opts = s.query_all_by_role(Role::Option);
  EXPECT_EQ(opts.len, 1u);
  s.key(Key::Enter);
  EXPECT_EQ(last.len, 2u);
  EXPECT_EQ(last[0].str(), Str("ui"));
  EXPECT_EQ(last[1].str(), Str("paint"));

  // Clicking a pill's remove X removes that pill while keeping the rest.
  Element* rm_ui = s.get_by_role(Role::Button, "Remove UI");
  s.click(rm_ui);
  EXPECT_EQ(last.len, 1u);
  EXPECT_EQ(last[0].str(), Str("paint"));

  // Backspace on empty query removes the last pill.
  s.focus(input);
  s.key(Key::Backspace);
  EXPECT_EQ(last.len, 0u);
  ms_count_pills(s, removes);
  EXPECT_EQ(removes.len, 0u);

  // Escape closes the dropdown.
  s.key(Key::Escape);
  EXPECT(!s.query_by_role(Role::ListBox));
}

TEST(ui_multi_select_creatable_and_max_selected) {
  Screen s;
  Array<String> last;
  s.mount(MsHost, MsLog{.last = &last, .creatable = true, .max_selected = 2, .label = "Tags"});
  Element* input = s.get_by_role(Role::Combobox, "Tags");
  s.click(input);
  // Comma splits and creates a custom pill.
  s.type(input, "custom-a,");
  EXPECT_EQ(last.len, 1u);
  EXPECT_EQ(last[0].str(), Str("custom-a"));

  // Enter creates a second custom pill.
  s.type(input, "custom-b");
  s.key(Key::Enter);
  EXPECT_EQ(last.len, 2u);
  EXPECT_EQ(last[1].str(), Str("custom-b"));

  // At max_selected == 2, attempting to add a third is blocked.
  s.type(input, "custom-c");
  s.key(Key::Enter);
  EXPECT_EQ(last.len, 2u);
}

TEST(ui_multi_select_controlled_and_gallery_page) {
  Screen s;
  s.mount(gallery::MultiSelectPage);
  Element* ctrl = s.get_by_role(Role::Combobox, "Controlled subsystems");
  s.click(ctrl);
  REQUIRE(s.query_by_role(Role::ListBox));
  // Controlled demo starts with 2 selected ("core", "text") and max_selected = 3.
  Element* layout_opt = s.get_by_role(Role::Option, "Layout Engine");
  s.click(layout_opt);
  EXPECT(s.query_by_text("Selected: 3 / 3") != nullptr);
  // Clicking an already-selected option unselects it.
  s.click(s.get_by_role(Role::Option, "Layout Engine"));
  EXPECT(s.query_by_text("Selected: 2 / 3") != nullptr);
}

TEST(ui_multi_select_synchronous_unmount_in_callbacks_and_focus) {
  struct Props {
    Screen* screen;
    u32* calls;
    bool creatable;
    bool seed;
    bool unmount_on_change;
    bool unmount_on_focus_in;
    bool unmount_on_sibling_blur;
    bool operator==(const Props&) const = default;
  };
  auto Host = +[](const Props& p) -> Node* {
    static constexpr Str init[] = {"ui"};
    auto show = use_state(true);
    Screen* sc = p.screen;
    u32* calls = p.calls;
    auto hide = [sc, calls, show] {
      (*calls)++;
      show.set(false);
      sc->ui.render();
    };
    Node* sibling = p.unmount_on_sibling_blur
                        ? el(Tag::Input, "w-24")
                              ->attr("type", "text")
                              ->aria("label", "Sibling")
                              ->on(EventType::Blur, [hide](Event&) { hide(); })
                        : nullptr;
    Node* ms = show.get()
                   ? MultiSelect({.options = {kMsOptions, IW_COUNT(kMsOptions)},
                                      .default_value = p.seed ? Slice<const Str>(init, IW_COUNT(init)) : Slice<const Str>{},
                                      .creatable = p.creatable,
                                      .label = "UnmountTest",
                                      .on_value_change =
                                          [unmount = p.unmount_on_change, hide](Slice<const Str>) {
                                            if (unmount) hide();
                                          }})
                         ->key("ms")
                   : div("", "Gone")->key("gone");
    Node* wrap = div("p-4 flex flex-col gap-2", sibling, ms);
    if (p.unmount_on_focus_in)
      wrap->on(EventType::FocusIn, [hide](Event&) { hide(); });
    return wrap;
  };

  // 1. Enter on open option with query clears query after toggle_value.
  {
    Screen s;
    u32 calls = 0;
    s.mount(Host, Props{&s, &calls, false, false, true, false, false});
    Element* input = s.get_by_role(Role::Combobox, "UnmountTest");
    s.click(input);
    s.type(input, "pai");
    s.key(Key::Enter);
    EXPECT_EQ(calls, 1u);
    EXPECT(s.query_by_text("Gone") != nullptr);
  }
  // 2. Enter in creatable fallback after Escape closes popup.
  {
    Screen s;
    u32 calls = 0;
    s.mount(Host, Props{&s, &calls, true, false, true, false, false});
    Element* input = s.get_by_role(Role::Combobox, "UnmountTest");
    s.click(input);
    s.type(input, "brandnew");
    s.key(Key::Escape);
    s.key(Key::Enter);
    EXPECT_EQ(calls, 1u);
    EXPECT(s.query_by_text("Gone") != nullptr);
  }
  // 3. Comma input calls add_tokens then updates query/open/highlight.
  {
    Screen s;
    u32 calls = 0;
    s.mount(Host, Props{&s, &calls, true, false, true, false, false});
    Element* input = s.get_by_role(Role::Combobox, "UnmountTest");
    s.click(input);
    s.type(input, "alpha,");
    EXPECT_EQ(calls, 1u);
    EXPECT(s.query_by_text("Gone") != nullptr);
  }
  // 4. Pill remove button click calls remove_value.
  {
    Screen s;
    u32 calls = 0;
    s.mount(Host, Props{&s, &calls, false, true, true, false, false});
    Element* rm = s.get_by_role(Role::Button, "Remove UI");
    s.click(rm);
    EXPECT_EQ(calls, 1u);
    EXPECT(s.query_by_text("Gone") != nullptr);
  }
  // 5. Backspace on empty query calls remove_last.
  {
    Screen s;
    u32 calls = 0;
    s.mount(Host, Props{&s, &calls, false, true, true, false, false});
    Element* input = s.get_by_role(Role::Combobox, "UnmountTest");
    s.focus(input);
    s.key(Key::Backspace);
    EXPECT_EQ(calls, 1u);
    EXPECT(s.query_by_text("Gone") != nullptr);
  }
  // 6. Option click with query calls toggle_value then clears query.
  {
    Screen s;
    u32 calls = 0;
    s.mount(Host, Props{&s, &calls, false, false, true, false, false});
    Element* input = s.get_by_role(Role::Combobox, "UnmountTest");
    s.click(input);
    s.type(input, "lay");
    Element* opt = s.get_by_role(Role::Option, "Layout");
    s.click(opt);
    EXPECT_EQ(calls, 1u);
    EXPECT(s.query_by_text("Gone") != nullptr);
  }
  // 7. Control pointer_down focus(...) unmounts via FocusIn handler.
  {
    Screen s;
    u32 calls = 0;
    s.mount(Host, Props{&s, &calls, false, true, false, true, false});
    Element* pill_text = s.get_by_text("UI");
    REQUIRE(pill_text);
    s.click(pill_text);
    EXPECT_EQ(calls, 1u);
    EXPECT(s.query_by_text("Gone") != nullptr);
  }
  // 8. Control pointer_down focus(...) unmounts via sibling Blur handler.
  {
    Screen s;
    u32 calls = 0;
    s.mount(Host, Props{&s, &calls, false, true, false, false, true});
    Element* sib = s.get_by_role(Role::Textbox, "Sibling");
    s.focus(sib);
    Element* pill_text = s.get_by_text("UI");
    REQUIRE(pill_text);
    s.click(pill_text);
    EXPECT_EQ(calls, 1u);
    EXPECT(s.query_by_text("Gone") != nullptr);
  }
}

TEST(ui_multi_select_canonical_options_and_disabled_rejection) {
  // H3: creatable=true rejects disabled options via Enter, Escape+Enter, and comma,
  // and canonicalizes enabled case-variant matches to o.value without duplicating pills.
  {
    Screen s;
    Array<String> last;
    s.mount(MsHost, MsLog{.last = &last, .creatable = true, .seed = true, .label = "Canon"});
    Element* input = s.get_by_role(Role::Combobox, "Canon");
    s.click(input);

    // Disabled option via Enter while open: rejected.
    s.type(input, "legacy");
    s.key(Key::Enter);
    EXPECT_EQ(last.len, 0u);
    Array<Element*> removes;
    ms_count_pills(s, removes);
    EXPECT_EQ(removes.len, 1u);

    // Disabled option via Escape + Enter: rejected.
    s.key(Key::Escape);
    s.key(Key::Enter);
    EXPECT_EQ(last.len, 0u);
    ms_count_pills(s, removes);
    EXPECT_EQ(removes.len, 1u);

    // Clear query, then disabled option via comma input: rejected, enabled canonicalized.
    s.click(input);
    for (u32 i = 0; i < 6; ++i) s.key(Key::Backspace);
    s.type(input, "Legacy, Layout,");
    EXPECT_EQ(last.len, 2u);
    EXPECT_EQ(last[0].str(), Str("ui"));
    EXPECT_EQ(last[1].str(), Str("layout"));

    // Case-variant duplicate via comma ("UI," when "ui" is already selected): rejected.
    s.type(input, "UI,");
    EXPECT_EQ(last.len, 2u);
    EXPECT_EQ(last[0].str(), Str("ui"));
    EXPECT_EQ(last[1].str(), Str("layout"));

    // Case-variant duplicate via Escape + Enter ("UI" when "ui" is already selected): rejected.
    s.type(input, "UI");
    s.key(Key::Escape);
    s.key(Key::Enter);
    EXPECT_EQ(last.len, 2u);
    ms_count_pills(s, removes);
    EXPECT_EQ(removes.len, 2u);

    // Clear query, then enabled case-variant match via Escape + Enter ("PAINT"): canonicalized to "paint".
    s.click(input);
    s.key(Key::Backspace);
    s.key(Key::Backspace);
    s.type(input, "PAINT");
    s.key(Key::Escape);
    s.key(Key::Enter);
    EXPECT_EQ(last.len, 3u);
    EXPECT_EQ(last[2].str(), Str("paint"));
  }

  // H3: creatable=false rejects disabled option via Enter and Escape+Enter.
  {
    Screen s;
    Array<String> last;
    s.mount(MsHost, MsLog{.last = &last, .creatable = false, .seed = false, .label = "Strict"});
    Element* input = s.get_by_role(Role::Combobox, "Strict");
    s.click(input);
    s.type(input, "legacy");
    s.key(Key::Enter);
    EXPECT_EQ(last.len, 0u);
    s.key(Key::Escape);
    s.key(Key::Enter);
    EXPECT_EQ(last.len, 0u);
  }
}

TEST(ui_multi_select_keyboard_highlight_initial_and_disabled_row0) {
  auto highlighted_label = [](const Screen& s) -> String {
    for (Element* opt : s.query_all_by_role(Role::Option))
      if (find_attr(opt, "data-highlighted")) return testing::text_content(opt);
    return {};
  };

  // M6: Opening via click highlights row 0 ("UI"), so the first ArrowDown moves to row 1 ("Layout").
  {
    Screen s;
    Array<String> last;
    s.mount(MsHost, MsLog{.last = &last, .label = "Nav"});
    Element* input = s.get_by_role(Role::Combobox, "Nav");
    s.click(input);
    REQUIRE(s.query_by_role(Role::ListBox));
    EXPECT_EQ(highlighted_label(s).str(), Str("UI"));
    s.key(Key::Down);
    EXPECT_EQ(highlighted_label(s).str(), Str("Layout"));
    s.key(Key::Enter);
    EXPECT_EQ(last.len, 1u);
    EXPECT_EQ(last[0].str(), Str("layout"));
  }

  // M6: Filtering when row 0 is disabled highlights the first enabled row ("Layout"),
  // so the first ArrowDown advances to the next enabled row ("Lint").
  {
    static constexpr MultiSelectOption kDisabledFirst[] = {
        {"legacy", "Legacy", true},
        {"layout", "Layout"},
        {"lint", "Lint"},
    };
    struct Props {
      Array<String>* last;
      bool operator==(const Props&) const = default;
    };
    auto Host = +[](const Props& p) -> Node* {
      Array<String>* out = p.last;
      return MultiSelect({.options = {kDisabledFirst, IW_COUNT(kDisabledFirst)},
                              .label = "DisabledFirst",
                              .on_value_change = [out](Slice<const Str> next) {
                                out->clear();
                                for (Str v : next) out->push(String(v));
                              }});
    };
    Screen s;
    Array<String> last;
    s.mount(Host, Props{&last});
    Element* input = s.get_by_role(Role::Combobox, "DisabledFirst");
    s.click(input);
    s.type(input, "l");
    EXPECT_EQ(highlighted_label(s).str(), Str("Layout"));
    s.key(Key::Down);
    EXPECT_EQ(highlighted_label(s).str(), Str("Lint"));
    s.key(Key::Enter);
    EXPECT_EQ(last.len, 1u);
    EXPECT_EQ(last[0].str(), Str("lint"));
  }
}

}  // namespace
