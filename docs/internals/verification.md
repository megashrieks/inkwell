# Ownership and verification

## Choose storage by lifetime

Use [scratch arenas](../../src/base/memory.h) for temporary work whose pointers do not escape the scope. Keep retained data in storage owned by the subsystem that frees it. [Size-class pools](../../src/base/size_pool_internal.h) carve reusable small blocks from slabs rather than requiring a general heap allocation for each object. Freeing a block for reuse need not return committed pages to the OS.

Example: [`thread_join_reclaims_scratch_commits`](../../tests/test_base.cpp) samples arena committed bytes, allocates 128 KiB from a worker's scratch arena and joins the worker. The count must return to the original value, not just stop growing.

## Count the caller when splitting work

Keep tree mutation on the UI thread. Independent CPU raster work can use the [parked pool](../../src/base/parked_pool.h): the configured thread count includes the caller, and the batch completes before its inputs can be reused. Creating a graphics device on a worker does not move UI state there.

Example: [`parked_pool_caller_counts_as_one_thread`](../../tests/test_base.cpp) checks that zero threads is invalid. With the serial configuration, a batch of zero items calls nothing and a batch of one executes exactly once.

## Test through the production path

Use a private [Screen](../../src/ui/testing.h) when the bug involves targeting, layout or focus. Calling the handler directly cannot catch an overlapping element intercepting a click. Run just the named regression with `build.bat tests ui_screen_clicks_land_where_hit_testing_says -v` from the root.

Example: [`ui_screen_clicks_land_where_hit_testing_says`](../../tests/test_ui_screen.cpp) clicks (20,20) on an uncovered button and (100,60) on its covered area. The observed log is `under;veil;`, not two button clicks.

## Fuzz a decoder and replay the input

A [fuzz target](../../fuzz/font_fuzz.cpp) should consume bytes through the real decoder and exercise downstream users of accepted input. The [runner](../../tools/fuzz.ps1) keeps a corpus across runs and saves failures separately. Reproduce the exact artifact before reducing it or converting it into a regression test.

Example: from the root, `tools\fuzz.ps1 -Target font -Seconds 30` seeds the font target and exercises glyph lookup, outline extraction and path fill. Replay a saved input by passing its path as the sole argument to `build\fuzz\font_fuzz.exe`.

## Measure work first; attribute bytes separately

Use [frame counters](../../src/ui/runtime.h) to distinguish more work from slower work. For timing, hold release options, input, machine and power source fixed, warm both sides, interleave samples and report variation with the revision pair. A different number of useful frames invalidates the comparison. Reference timing belongs in the coordinated measurement slot.

Example: compare `heap_alloc_count()` on the thread doing the work before and after the same warmed interaction. That delta counts calls, not bytes. For resident bytes on Windows, use [`tools\memmap.ps1 -ProcessId 1234`](../../tools/memmap.ps1) with the measured release process's PID. Keep private resident bytes, committed memory and live heap bytes separate: driver mappings need not appear on the library heap.

For Markdown, `build.bat tests md_pathological -v` prints two independent counts around each `md::parse`. All 24 growth cases exercise both counters: each count must be nonzero at both sizes, and quadrupling the repeated input must stay below 10x in **both**. Reparsing every bracket suffix is a quadratic control for both counters.

- **Steps:** control-flow edge visits in the test parser object, including scanner loop revisits. Link that object first so out-of-line copies of shared templates such as array growth and integer-map probing come from the traced object when the linker takes the first definition. Compare within one executable: inlining and linker choices can change the count, preemption cannot.
- **Bulk bytes:** logical spans processed by the parser's `memchr` (through the hit, or the whole range on a miss), `memcmp` (through the first mismatch or the equal span), `memcpy` (length copied), and UTF-8 encoding (bytes written). Test hooks in the shared hash and decoder also count the length hashed, including string keys hashed from map templates, and each input byte inspected by the decoder, even on invalid UTF-8. These are work units, not hardware memory traffic.

The counters do not measure everything below the parser. `String::append` and allocation (including reallocation and arena growth) are out-of-line shared runtime operations: the parser's call count cannot reveal copied or allocator-internal bytes, and those internals aren't instrumented. Compiler-generated copies and bulk operations inside container headers aren't parser call sites either. No counter is present in the shipped library.
