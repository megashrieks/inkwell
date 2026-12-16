#pragma once
// Sampling profiler: a thread interrupts the profiled thread at a fixed rate, records its call stack
// and lets it run on. After the run the addresses are symbolized (functions, inlined functions
// included) and aggregated into collapsed stacks, the input of flame graphs (perf/flame.h):
//
//   perf::sampler_start({.hz = 2000});  // samples the calling thread
//   workload();
//   perf::sampler_stop();
//   String folded;
//   perf::sampler_fold(&folded);        // symbolizes: slow, so after the measurement
//   file_write("build/perf/x.folded", folded.str().ptr, folded.len());
//
// Collapsed stacks are one line per distinct stack: its frames from the root (main) to the leaf,
// separated by ';', a space and the number of samples. Lines starting with '#' carry metadata
// ("# hz 2000"), which flame graphs show and differential graphs use to compare runs per sample.
//
// Windows x64: the sampler thread suspends the thread (SuspendThread, GetThreadContext), unwinds
// its stack with the modules' unwind tables (RtlVirtualUnwind: exact without frame pointers) and
// resumes it. Nothing in that window takes a lock the suspended thread could hold: function tables
// are looked up in a copy of the module list made at start (refreshed outside the window when an
// address falls outside it) and the frames go to a stack buffer. Symbols come from the PDBs next to
// the executables through DbgHelp (loaded at fold time), with inlined frames.
// Linux: a per-thread timer signal (SIGPROF) walks the frame pointer chain in the signal handler,
// so the code needs frame pointers (build.sh bench compiles with -fno-omit-frame-pointer). Folding
// symbolizes with llvm-symbolizer when installed (inlined frames, demangled names), otherwise with
// the executables' symbol tables (function names only).
// macOS: not yet (sampler_start fails).
//
// One sampling run at a time per process. The cost while sampling is the interruption: about
// 10-40 us per sample on Windows (sampler_stats().paused_ms measures it), a few us on Linux; none
// when the sampler is not running.
#include "base/base.h"

namespace iw::perf {

struct SamplerOptions {
  u32 hz = 1000;         // samples per second (Windows reaches about 2-4 kHz with its high resolution timer)
  u32 max_depth = 192;   // deeper stacks keep their max_depth frames nearest the leaf
};

// Starts sampling the calling thread. False (with *err set) when this platform has no sampler or a
// run is active.
bool sampler_start(const SamplerOptions& o = {}, String* err = nullptr);
// Stops sampling. The samples stay until the next sampler_start.
void sampler_stop();
bool sampler_running();
// Skips samples while paused (the timer keeps running): benchmarks interleave paused and sampled
// stretches to measure what sampling costs the workload.
void sampler_pause(bool paused);

struct SamplerStats {
  u64 samples = 0;
  u64 failed = 0;      // interruptions that captured no stack
  u64 truncated = 0;   // stacks cut at max_depth
  f64 seconds = 0;     // length of the run
  f64 hz = 0;          // achieved rate
  f64 paused_ms = 0;   // time the thread spent stopped for sampling (Windows; 0 elsewhere)
  f64 paused_us_max = 0;
};
SamplerStats sampler_stats();

// Symbolizes the samples and appends them as collapsed stacks to out, metadata lines first. Frames
// above the first one named root are dropped (null: keep every frame). False with *err set when no
// symbols could be loaded (frames are written as addresses then).
bool sampler_fold(String* out, const char* root = "main", String* err = nullptr);
// The source lines where the samples' leaf frames were (file:line and function, inlined functions
// resolved), most samples first, each with its share: what to look at inside a hot function.
// Appends at most top lines. Call after sampler_fold (it reuses its symbols).
void sampler_hot_lines(String* out, u32 top = 40);

}  // namespace iw::perf
