# 0001: Fill a known-size array tail directly

**Date:** 2026-12-06. **Status:** Approved; [#208](https://github.com/megashrieks/inkwell/issues/208) is closed.

**Context and decision.** A loop with a known output count was paying the cost of individual pushes. The [decision](https://github.com/megashrieks/inkwell/issues/208#issuecomment-7464466378) rejected a new writer API: use the existing [`Array::push_uninit`](../../src/base/array.h), document it, point repeated single pushes to it in debug builds and convert measured hot loops. No aliasing flag change was approved.

**Why and evidence.** The [corrected paired measurement](https://github.com/megashrieks/inkwell/issues/158#issuecomment-7465528948) reports `array_push` at 2.17 us versus a 272.8 ns hand baseline (7.95 times, pass 2). That is the benchmark motivating the change, not a 7.95 times speedup for every converted caller.

**Example.** For an `Array<u32>`, obtain all output slots with `u32* p = out.push_uninit(n);` and assign each `p[i]` before reading it. The [construction clarification](https://github.com/megashrieks/inkwell/issues/208#issuecomment-7473820935) distinguishes this plain-data case from objects that need construction: use constructing pushes or construct in place, not assignment into raw storage.
