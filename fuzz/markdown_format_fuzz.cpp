// libFuzzer target: markdown (format/markdown_format.h) is untrusted input (pasted text, opened files).
// The first byte picks the state: even, every plugin; odd, only blocks and marks. The rest is the
// markdown. The decoded document must pass check() and survive the JSON, binary and chunk round
// trips; encoding it as markdown and decoding that must give a valid document again.
#include "format_fuzz.h"

using namespace iw;
using namespace iw::fuzz;

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
  if (size == 0) return 0;
  const model::EditorState* state = format_state(data[0] % 2 == 0);
  format::Decoded d = format::deserialize(*state, &format::kMarkdownFormat, Str((const char*)data + 1, size - 1));
  if (!d.doc) return 0;
  expect_document(*state, d.doc.get(), "markdown");
  format::Encoded e = format::serialize(*state, &format::kMarkdownFormat, d.doc.get());
  format::Decoded again = format::deserialize(*state, &format::kMarkdownFormat, e.data.str());
  if (!again.doc) IW_PANIC("markdown: encoded markdown does not decode: %s", again.error ? again.error : "");
  expect_valid(again.doc.get(), "markdown again");
  return 0;
}

#include "format_unity.inc"
