// Only this test object is built with trace-pc, so parser loops (including rescans) count as work.
#include "test_hooks.h"
#include "markdown_work.h"
#include "format/markdown.h"
#include "format/markdown_entities.h"
#include "format/markdown_fold.h"
#include "format/markdown_punct.h"

// Wrap the parser's calls, not declarations in the headers or unrelated template definitions.
#define memchr ::iw::test_markdown::counted_memchr
#define memcpy ::iw::test_markdown::counted_memcpy
#define memcmp ::iw::test_markdown::counted_memcmp
#define utf8_encode ::iw::test_markdown::counted_utf8_encode
#include "format/markdown.cpp"
#undef utf8_encode
#undef memcmp
#undef memcpy
#undef memchr
