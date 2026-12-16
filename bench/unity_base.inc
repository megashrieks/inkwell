// The harness and base of every bench executable (unity build). Include it last, after the portable
// implementation files the bench needs (bench/unity_ui.inc includes it for the UI stack): the
// harness, the sampler and base include the OS headers.
#include "perf/flame.cpp"
#include "perf/memory.cpp"
#include "perf/sampler.cpp"
#include "harness.cpp"
#include "base/base.cpp"
