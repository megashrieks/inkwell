// Checked by clang -verify: use_editor names what init must return when it gets the state itself.
#include "editor/editor_view.h"

namespace iw::editor {
ui::Node* EditorInitMisuse(const model::StateConfig& config) {
  // expected-error@editor/editor_view.h:* {{use_editor(init): init() must return a model::StateRef, for example from model::state_create}}
  EditorHandle ed = use_editor(model::state_create(config));
  return editor_view(ed);
}
}  // namespace iw::editor
