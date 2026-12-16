#pragma once
#include "ui/classes.h"

namespace iw::ui::detail {
// Test-only recipients keyed by the document, never by the most recently created Screen.
using UnknownClassSink = Fn<void(const Element*, const ClassSet*)>;
void set_unknown_class_sink(const Document* doc, UnknownClassSink sink);
const ClassSet* compile_element_classes(Classes classes, bool& fresh);
bool unknown_class_logging();
void report_unknown_classes(const ClassSet* set, Str owner);
// A known class near an unknown one, for "did you mean" diagnostics (the unknown-class log and the
// playground's class editor; not public API): the utility after the last variant is replaced by the
// nearest utility name (edit distance under 3, ties to the alphabetically first), the variants and the
// important mark stay. Writes it and a terminating 0 to out (cap bytes) and returns its length; 0 when
// nothing is near, the utility is known (an unknown variant) or it does not fit. Compares against every
// utility name: for diagnostics and tools, not per frame.
//   char buf[96];
//   detail::classes_suggest("hover:bg-primry", buf, sizeof buf);  // "hover:bg-primary"
u32 classes_suggest(Str token, char* out, u32 cap);

inline constexpr const char* kTagNames[] = {
    "div",   "span",    "text",  "icon",     "img",   "button", "input",   "textarea", "label",   "a",
    "p",     "h1",      "h2",    "h3",       "h4",    "h5",     "h6",      "ul",       "ol",      "li",
    "nav",   "header",  "footer", "main",    "section", "aside", "article", "form",    "fieldset", "legend",
    "table", "caption", "thead", "tbody",    "tfoot", "tr",     "th",      "td",       "code",    "pre",
    "kbd",   "hr",      "strong", "em",      "small", "blockquote", "dialog",
};
static_assert(IW_COUNT(kTagNames) == (usize)Tag::Count, "a name per tag");
}

#if IW_DEBUG
namespace iw::gpu { struct DrawList; }
namespace iw::ui {
struct Ui;
namespace detail {
u64 prepare_render_highlights(Ui& ui, u64 now, bool& move_pixels);
void draw_render_highlights(Ui& ui, gpu::DrawList&);
void append_component_attribution(String& out, const Component* owner);
void append_element_attribution(String& out, const Element* el);
bool first_unknown_classes(Component* owner, Str classes);
bool describe_act_loop(Ui& ui, String& out, String& newly_warned);
}
}
#endif
