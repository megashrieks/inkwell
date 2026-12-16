#pragma once
// The live utility class editor: type classes, the element updates. Class strings of components
// are compile-time constants; this tool is the exception: the text typed is the element's class
// string, compiled at run time by classes_compile (ui/classes.h: each distinct string is compiled
// once and cached; the cascade's sweep frees the sets nothing uses anymore) and interned by the
// tree like any other. Under the preview: what the compiler made of the string (rules, unknown
// classes, conflicts class merge resolved) and the computed style the cascade gave the element.
#include "controls.h"
#include "style_view.h"
#include "tools.h"
#include "ui/diagnostics_internal.h"  // detail::classes_suggest, internal: the editor's "did you mean"

namespace playground {

enum class ExampleContent : u8 { None, Text, Paragraph, Boxes, Label, Count };
constexpr Str kExampleContentNames[] = {"none", "text", "paragraph", "boxes", "label"};
static_assert(IW_COUNT(kExampleContentNames) == (u32)ExampleContent::Count);

// What the editor shows: a parent and the element inside it, and the element's content.
struct ClassExample {
  Str name;
  Str parent;
  Str target;
  ExampleContent content = ExampleContent::Text;
};

inline constexpr ClassExample kClassPresets[] = {
    {"Card", "flex min-h-56 items-center justify-center", "w-72 rounded-xl border bg-card p-6 text-card-foreground shadow-sm",
     ExampleContent::Paragraph},
    {"Button", "flex min-h-40 items-center justify-center",
     "inline-flex h-9 items-center justify-center gap-2 rounded-md bg-primary px-4 py-2 text-sm font-medium "
     "text-primary-foreground shadow-xs transition-all hover:bg-primary/90",
     ExampleContent::Label},
    {"Flex row", "h-48 w-full rounded-lg border border-dashed p-4", "flex h-full items-center justify-between gap-4",
     ExampleContent::Boxes},
    {"Grid", "w-full rounded-lg border border-dashed p-4", "grid grid-cols-3 gap-3", ExampleContent::Boxes},
    {"Ring and shadow", "flex min-h-56 items-center justify-center",
     "size-24 rounded-2xl bg-primary shadow-xl ring-4 ring-primary/30 ring-offset-4 ring-offset-background",
     ExampleContent::None},
    {"Transform", "flex min-h-56 items-center justify-center", "size-24 rotate-12 scale-110 skew-x-6 rounded-lg bg-emerald-500",
     ExampleContent::None},
    {"Hover transition", "flex min-h-56 items-center justify-center",
     "size-24 rounded-lg bg-sky-500 transition-all duration-300 hover:scale-125 hover:rotate-6 hover:bg-violet-500",
     ExampleContent::None},
    {"Animation", "flex min-h-56 items-center justify-center", "size-16 animate-bounce rounded-full bg-rose-500",
     ExampleContent::None},
    {"Truncate", "w-64", "truncate text-sm", ExampleContent::Paragraph},
    {"Line clamp", "w-64", "line-clamp-3 text-sm", ExampleContent::Paragraph},
    {"Dark variant", "flex min-h-40 items-center justify-center",
     "rounded-md border bg-white p-4 text-sm text-black dark:bg-zinc-900 dark:text-white", ExampleContent::Text},
};

constexpr Str kExampleBox = "flex size-12 items-center justify-center rounded-md bg-primary/80 text-xs font-medium text-primary-foreground";

// The content of an example's element.
inline Node* example_content(ExampleContent c) {
  switch (c) {
    case ExampleContent::None: return nullptr;
    case ExampleContent::Text: return txt("", "The quick brown fox");
    case ExampleContent::Paragraph:
      return txt("", "The quick brown fox jumps over the lazy dog. Pack my box with five dozen liquor jugs. "
                         "How vexingly quick daft zebras jump.");
    case ExampleContent::Boxes:
      return fragment(div(kExampleBox, "1"), div(kExampleBox, "2"), div(kExampleBox, "3"));
    case ExampleContent::Label: return txt("", "Button");
    case ExampleContent::Count: break;
  }
  return nullptr;
}

// classes with every whitespace-separated token equal to from replaced by to.
inline String replace_class_token(Str classes, Str from, Str to) {
  String out;
  usize i = 0;
  while (i < classes.len()) {
    usize start = i;
    while (i < classes.len() && classes[i] > ' ') i++;
    Str token = sub(classes, start, i - start);
    out.append(token == from ? to : token);
    start = i;
    while (i < classes.len() && classes[i] <= ' ') i++;
    out.append(sub(classes, start, i - start));
  }
  return out;
}

// The class compiler's nearest class for an unknown one. Each lookup scans every utility name:
// counted, so the tests can check the editor does not repeat them for an unchanged string.
inline u32 g_class_suggestion_lookups = 0;
inline u32 suggest_class(Str token, char* out, u32 cap) {
  g_class_suggestion_lookups++;
  return iw::ui::detail::classes_suggest(token, out, cap);
}

// Replaces the index-th unknown class of the string target holds by the class compiler's
// suggestion. Looked up again at the click, so the handler keeps no pointer into a frame.
inline void apply_class_suggestion(StateHandle<String> target, u32 index) {
  String current = target.get().clone();
  Str unknown[16];
  u32 n = min<u32>(classes_unknown(classes_compile(current.str()), unknown, IW_COUNT(unknown)), IW_COUNT(unknown));
  if (index >= n) return;
  char fix[96];
  u32 len = suggest_class(unknown[index], fix, sizeof fix);
  if (len) target.set(replace_class_token(current.str(), unknown[index], Str(fix, len)));
}

// The suggestions for the first 16 unknown classes of a set (len 0: nothing near).
struct ClassSuggestions {
  u8 len[16] = {};
  char text[16][96];
};

// What the class compiler made of a string. With target, each unknown class the compiler has a
// near match for gets a "did you mean" button that puts the match in place.
inline Node* class_diagnostics(Str classes, const StateHandle<String>* target = nullptr) {
  const ClassSet* cs = classes_compile(classes);
  Str unknown[16];
  u32 total = classes_unknown(cs, unknown, IW_COUNT(unknown));
  u32 rules = cs->rule_count + cs->contrib_count;
  // Looked up once per class string (a set per distinct string): the editor renders again on every
  // frame its element moves, and each lookup scans every utility name.
  const ClassSuggestions& fixes = use_memo(
      [&] {
        ClassSuggestions s;
        for (u32 i = 0; i < min<u32>(total, IW_COUNT(unknown)); i++) s.len[i] = (u8)suggest_class(unknown[i], s.text[i], sizeof s.text[i]);
        return s;
      },
      cs);
  auto unknown_badge = [&](const Str& u, u32 i) -> Node* {
    u32 len = fixes.len[i];
    const char* fix = fixes.text[i];
    Node* badge = Badge({.variant = BadgeVariant::Destructive}, str(u));
    if (!len) return div("flex items-center", badge)->key(i);
    Node* hint = target ? Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Xs, .classes = "font-mono",
                                      .on_click = [t = *target, i] { apply_class_suggestion(t, i); }},
                                 fmt("did you mean %.*s?", (int)len, fix))
                        : txt("text-muted-foreground", fmt("did you mean %.*s?", (int)len, fix));
    return div("flex items-center gap-1", badge, hint->test_id("class-suggestion"))->key(i);
  };
  return div(
      "flex flex-col gap-2 text-xs",
      div("flex flex-wrap gap-x-4 gap-y-1 text-muted-foreground",
             txt("", fmt("%u utilities", cs->utilities))->test_id("class-utilities"),
             txt("", fmt("%u rule%s (%u for descendants)", rules, rules == 1 ? "" : "s", cs->contrib_count)),
             cs->merged ? txt("", fmt("%u replaced by later classes (class merge)", cs->merged)) : nullptr,
             cs->ignored ? txt("", fmt("%u accepted without effect", cs->ignored)) : nullptr,
             cs->unsupported ? txt("", fmt("%u with unsupported selectors", cs->unsupported)) : nullptr,
             cs->deps & DepSelfState ? txt("", "reacts to its state") : nullptr,
             cs->deps & DepDark ? txt("", "dark: variant") : nullptr,
             cs->deps & DepViewport ? txt("", "breakpoints") : nullptr),
      total ? div("flex flex-wrap items-center gap-1", txt("text-destructive", fmt("%u unknown:", total)),
                 map(Slice<const Str>(unknown, min<u32>(total, IW_COUNT(unknown))), unknown_badge))
              ->test_id("class-unknown")
        : nullptr);
}

struct ClassEditorProps {
  const ClassExample* initial = nullptr;  // null: the first preset
  bool operator==(const ClassEditorProps&) const = default;
};

inline Node* ClassEditor(const ClassEditorProps& p) {
  Tools* tools = use_context(kToolsContext);
  const ClassExample& init = p.initial ? *p.initial : kClassPresets[0];
  StateHandle<String> target = use_state_with([&] { return String(init.target); });
  StateHandle<String> parent = use_state_with([&] { return String(init.parent); });
  StateHandle<ExampleContent> content = use_state(init.content);
  Ref<Element*> el = use_ref<Element*>(nullptr);
  // The computed style shows once the frame resolved it: the end of the frame compares it with what
  // the table shows, and renders again when it changed.
  StateHandle<u64> shown = use_state((u64)0);
  use_frame_watcher(tools, [el, shown] {
    const Element* e = el.get();
    u64 sig = e ? (u64)(uintptr_t)e->style ^ ((u64)(uintptr_t)e << 1) ^ (u64)e->state * 0x9E3779B97F4A7C15ull : 0;
    if (e) {
      u32 bits[4];
      memcpy(bits, &e->rect, sizeof bits);
      for (u32 b : bits) sig = (sig ^ b) * 0x100000001B3ull;
    }
    shown.set(sig);
  });
  (void)shown.get();
  Str classes = target.get().str();
  auto load = [&](const ClassExample& ex, u32 i) {
    const ClassExample* exp = &ex;  // kClassPresets: static storage
    return Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Xs,
                       .on_click = [target, parent, content, exp] {
                         target.set(String(exp->target));
                         parent.set(String(exp->parent));
                         content.set(exp->content);
                       }},
                  ex.name)
        ->key(i);
  };
  Node* editor = div(
      "flex min-w-0 flex-col gap-4",
      div("grid gap-2", Label({.for_id = "class-editor-target"}, "Element classes"),
             Textarea({.classes = "min-h-24 font-mono text-xs md:text-xs", .placeholder = "flex items-center gap-2 ...",
                           .id = "class-editor-target", .value = classes,
                           .on_input = [target](Event& e) { target.set(String(e.text)); }})),
      div("grid gap-2", Label({.for_id = "class-editor-parent"}, "Parent classes"),
             Input({.classes = "h-8 font-mono text-xs md:text-xs", .id = "class-editor-parent", .value = parent.get().str(),
                        .on_input = [parent](Event& e) { parent.set(String(e.text)); }})),
      OptionsControl("content", kExampleContentNames, content),
      control_row("presets", div("flex flex-wrap gap-1.5", map(Slice<const ClassExample>(kClassPresets, IW_COUNT(kClassPresets)), load))),
      tools ? Button({.variant = ButtonVariant::Secondary, .size = ButtonSize::Sm, .classes = "self-start",
                          .on_click = [tools, target] {
                            TextInputHost& h = tools->rt->text_input.host;
                            if (h.clipboard_write) h.clipboard_write(target.get().str(), platform::Selection::Clipboard);
                          }},
                     icon("", icons::Copy), "Copy classes")
            : nullptr);
  Node* preview = div(
      "flex min-w-0 flex-col gap-4",
      div("min-h-64 overflow-auto rounded-xl border bg-background p-6",
             div(parent.get().str(), div(classes, example_content(content.get()))->ref(el)->test_id("class-target"))
                 ->test_id("class-parent"))
          ->test_id("class-stage"),
      class_diagnostics(classes, &target),
      div("rounded-lg border p-3", style_table(el.get(), tools ? &tools->rt->doc : nullptr))->test_id("class-style"));
  return div("grid gap-8 lg:grid-cols-2", editor, preview);
}

inline Node* ClassEditorPage() {
  const Location& loc = use_location();
  const ClassExample* initial = loc.state ? (const ClassExample*)(uintptr_t)loc.state : nullptr;
  return page(page_header("utility class editor",
                          "Type classes and the element updates as you type: the string is compiled at run time, like a "
                          "component's class string is at its first use. Hover and focus variants work on the preview."),
              component(ClassEditor, ClassEditorProps{initial})->key((u64)loc.key));
}

}  // namespace playground
