# 0002: Raise the x86-64 release instruction baseline

**Date:** 2026-12-06. **Status:** Approved; [Windows landing](https://github.com/megashrieks/inkwell/issues/207#issuecomment-7472454116).

**Context and decision.** CPU raster is sensitive to generated code. The [sign-off](https://github.com/megashrieks/inkwell/issues/207#issuecomment-7464465993) approves x86-64-v2, not profile-guided optimization. Adding profile feedback in the same change was deferred: evaluate its runtime benefit and training/build cost separately, as described in the [experiment](../dev/pgo-experiment.md).

**Why and evidence.** The [Windows comparison](https://github.com/megashrieks/inkwell/issues/207#issuecomment-7470931004) interleaved five runs per side after warm-up. The landing reports the CPU raster frame at 408 us before and 152 us after. This is evidence for that workload and host, not a prediction for every renderer or architecture.

**Example.** On Windows, checking the processor in an ordinary application initializer would be too late if startup code itself used v2 instructions. The [verified entry path](https://github.com/megashrieks/inkwell/issues/207#issuecomment-7471934262) uses a separately compiled baseline entry to check CPUID before calling the normal runtime entry. Keep that boundary intact when changing [startup](../../src/platform/x86_64_v2.cpp).
