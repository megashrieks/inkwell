#pragma once
#include "ui/components/button.h"

namespace iw::ui::components {

struct QuestionnaireProps {
  Fn<void()> on_submit;
  Str submit_label = "Submit";
};

#if IW_DEBUG
namespace detail {
inline thread_local u32 questionnaire_missing_submits = 0;

inline Node* questionnaire_fields(const bool& has_submit) {
  auto warned = use_ref(false);
  if (!has_submit && !warned.get()) {
    warned.set(true);
    ++questionnaire_missing_submits;
    log_info("warning: QuestionnaireProps::on_submit is missing; pass a callback to submit the current answers");
  }
  return fragment(children());
}
}  // namespace detail
#endif

// Fields own no questionnaire state. Read the caller's answers only on activation:
//   Questionnaire({.on_submit = [grid, labels] { save(grid.get(), labels.get()); }}, grid_field, labels_field)
template<typename... C> Node* Questionnaire(const QuestionnaireProps& props, C&&... questions) {
  Node* submit = Button({.disabled = !props.on_submit, .on_click = props.on_submit}, props.submit_label)->attr("type", "button");
  constexpr Str classes = "flex flex-col items-start gap-4";
#if IW_DEBUG
  return div(classes, component(detail::questionnaire_fields, bool(props.on_submit), forward<C>(questions)..., submit))
      ->data("slot", "questionnaire");
#else
  return div(classes, forward<C>(questions)..., submit)->data("slot", "questionnaire");
#endif
}

}  // namespace iw::ui::components
