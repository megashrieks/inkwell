// libFuzzer target: the JSON envelope (format/format.h kJsonFormat) is untrusted input (files on
// disk, pasted editor data). The first byte picks the state: even, every plugin; odd, only blocks
// and marks (unknown types become placeholders). The rest is the text. When it decodes, the
// document must pass check() and survive the JSON, binary and chunk round trips.
#include "format_fuzz.h"

using namespace iw;
using namespace iw::fuzz;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  const model::EditorState* state = format_state(data[0] % 2 == 0);
  format::Decoded d = format::deserialize(*state, &format::kJsonFormat, Str((const char*)data + 1, size - 1));
  if (d.doc) expect_document(*state, d.doc.get(), "envelope");
  return 0;
}

#include "format_unity.inc"
