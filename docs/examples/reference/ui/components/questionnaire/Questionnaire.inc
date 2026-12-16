#include "ui/components/form.h"
#include "ui/components/input.h"
#include "ui/components/label.h"
#include "ui/components/questionnaire.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  return Questionnaire(QuestionnaireProps{.on_submit = [] {}, .submit_label = "Save answers"},
      div("flex w-72 flex-col gap-1.5",
          Label({.for_id = "q-workspace"}, "Workspace name"),
          Input({.id = "q-workspace", .default_value = "Studio Docs"})),
      div("flex items-center gap-2",
          Checkbox({.default_checked = true, .id = "q-digest"}),
          Label({.for_id = "q-digest"}, "Include weekly summary")));
}
