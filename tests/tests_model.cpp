// Model and JSON tests (src/model, src/format): one translation unit of the tests executable (tests.cpp).
#include "test_hooks.h"
#include "test.h"
#include <stdio.h>
#include <stdlib.h>

#include "test_json.cpp"
#include "test_markdown.cpp"
#include "test_model.cpp"
#include "test_model_transform.cpp"
#include "test_model_text.cpp"
#include "test_model_selection.cpp"
#include "test_model_commands.cpp"
#include "test_model_history.cpp"
#include "test_model_props.cpp"
#include "test_model_bench.cpp"
#include "test_model_plugins.cpp"
#include "test_model_tables.cpp"
// Formats (src/format: JSON envelope, plain text, binary, markdown, HTML).
#include "test_format.cpp"
#include "test_format_html.cpp"
#include "test_format_markdown.cpp"
#include "test_format_binary.cpp"

#include "format/json.cpp"
#include "model/core.cpp"
#include "model/schema.cpp"
#include "model/fragment.cpp"
#include "model/node.cpp"
#include "model/step.cpp"
#include "model/transform.cpp"
#include "model/text.cpp"
#include "model/regex.cpp"
#include "model/selection.cpp"
#include "model/caret.cpp"
#include "model/state.cpp"
#include "model/commands.cpp"
#include "model/keymap.cpp"
#include "model/inputrules.cpp"
#include "model/history.cpp"
namespace iw::test_model {
static bool history_shares_item_buffer(const EditorState& a, const EditorState& b) {
  auto& old = model::history_of(a, nullptr)->undo_stack.buf;
  return old && old.get() == model::history_of(b, nullptr)->undo_stack.buf.get();
}
static u32 history_capacity(const EditorState& state) {
  auto& buf = model::history_of(state, nullptr)->undo_stack.buf;
  return buf ? buf->items.cap : 0;
}
}
#include "model/serialize.cpp"
#include "model/perf.cpp"
#include "model/plugins/basics.cpp"
#include "model/plugins/code.cpp"
#include "model/plugins/links.cpp"
#include "model/plugins/lists.cpp"
#include "model/plugins/quote.cpp"
#include "model/plugins/suggest.cpp"
#include "model/plugins/tablemap.cpp"
#include "model/plugins/tables.cpp"
#include "model/plugins/tables_paste.cpp"
#include "model/plugins/toggle.cpp"
#include "format/format.cpp"
#include "format/dom.cpp"
#include "format/html.cpp"
#include "format/markdown_format.cpp"
#include "format/binary.cpp"
