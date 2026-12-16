// A backend on a thread of its own (gpu.h create_render_thread).
//
// Packets: the calling (UI) thread collects commands (texture work, resize, vsync, trim, the sync
// calls) and the bytes of texture uploads in a staging packet; a frame, or a call that waits, moves
// them into one of two slots, swapping arrays (and, for submit, the draw list's) so every array
// keeps its capacity and nothing is copied or allocated once warm. The thread runs slots in order:
// commands, then the frame (texture handles translated to the backend's), then wait_frame. A slot
// is free once its wait_frame returns; a display that did not take the frame in time leaves
// display_pending set, and the idle thread asks again (ready() stays false meanwhile). Large uploads
// get a block of their own, freed by the thread once uploaded, so the slots do not keep the largest
// image's size for the life of the window.
//
// Waits of the UI thread (a full queue, finish and the reads, the destructor's join, and a resized
// frame's wait for its present, at most kRtResizeWaitNs: a frame presented in 1 ms is on screen as
// submit returns, one taking 5 ms shows when done) answer the messages sent to its windows
// meanwhile (wake_event_wait): the backend's present or resize may send the window one and block
// until it is answered. They spin first (kRtSyncSpinNs, checking without the lock, a cpu pause
// apart: a finish after a 0.1 ms frame returns without the UI thread sleeping; the resized frame's
// wait does not, see send_frame), then sleep until the thread reaches what they wait for: it wakes
// a sleeping wait then (want), not at each step before. A handler run then may call the wrapper:
// ready() says no until the wait ends (its frame follows: the ready callback), flush leaves the
// work staged for the flush that ends the waiting frame, and finish, read_pixels and memory return
// at once (nothing, no pixels, the last memory measured). So do they in a handler of a message the
// thread sent while the UI thread was not waiting (the app's own loop): the thread waits for the
// handler, which must not wait for it.
//
// Lifetime: the Backend the app holds is a thin facade (RtBackend) over the RenderThread. A
// handler may destroy the facade while one of the wrapper's calls waits below it: the call returns
// at once, and the outermost call ends the thread as it returns (depth). Destroyed from a handler
// of a message the thread sent, the wrapper cannot wait for the thread: it lets the thread go
// (thread_detach), and the thread destroys the backend and frees everything once the handler
// answered. The ready callback never runs once the destruction started.
//
// Thread ownership: the UI side (every Backend method) belongs to the thread that created the
// wrapper, the slots to whichever side RtPacket::side names (switched under mu), the backend and
// the handle table to the thread. Debug builds check each. Each side's fields are a cache line from
// the other's and from the shared ones (static_asserts after RenderThread).
#include "gpu/gpu.h"

namespace iw::gpu {

namespace render_thread_detail {

static thread_local u8 rt_thread_tag;
const void* rt_this_thread() { return &rt_thread_tag; }

constexpr usize kRtLargeUpload = 256 * 1024;      // bytes: an upload this large gets a block of its own
constexpr u64 kRtResizeWaitNs = 2ull * 1000000;    // the most a resized frame waits for its present
constexpr u64 kRtSyncSpinNs = 1ull * 1000000;      // the most another wait spins before it sleeps
constexpr u64 kRtPumpNs = 20ull * 1000;            // a spinning wait answers messages this often
constexpr u32 kRtDisplayWaitMs = 100;              // the wait for the display after a frame
constexpr u32 kRtDisplayRetryMs = 50;              // then each later ask, while idle
constexpr u64 kRtDisplayBackoffNs = 25ull * 1000000;     // between failed asks: from this, doubling,
constexpr u64 kRtDisplayBackoffMaxNs = 250ull * 1000000;  // up to this (stop and packets cut it short)
constexpr u64 kRtForever = ~0ull;

enum class RtOp : u8 { Create, Update, Destroy, Resize, Vsync, Trim, Finish, Read, Memory };

struct RtCmd {
  RtOp op = RtOp::Trim;
  TexFormat format = TexFormat::R8;  // Create, Update
  bool on = false;                   // Vsync
  Texture id = 0;                    // the wrapper's handle
  u32 gen = 0;                       // Create: the handle's generation (texture_failed)
  RectI r;                           // Update, Read; Create and Resize: the size in x1, y1
  usize offset = 0;                  // Update without a block: the copy's offset in RtPacket::bytes
  void* block = nullptr;             // Update: a copy of its own; Read: the caller's pixels
};

enum class RtSide : u8 { Ui, Thread };

// What a wait of the UI thread waits for: a free slot, a packet's frame drawn, a packet done.
enum class RtUntil : u8 { Nothing, Slot, Drawn, Finished };

// A spinning wait's pause between checks: the core's other hardware thread (the render thread,
// maybe) gets the cycles.
IW_INLINE void rt_pause() {
#if defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#elif defined(__aarch64__)
  __builtin_arm_yield();
#endif
}

struct RtPacket {
  DrawList dl;        // the frame (frame true)
  Array<RtCmd> cmds;  // before the frame
  Array<u8> bytes;    // texture uploads' copies
  u64 seq = 0;
  bool frame = false;
  RtSide side = RtSide::Ui;
};

// A wrapper handle as the UI thread knows it.
struct RtTex {
  i32 w = 0, h = 0;
  u32 gen = 0;  // creates of this handle so far: a failure reported for an older one is stale
  TexFormat format = TexFormat::R8;
  bool live = false;
};

struct RtFailed {
  Texture id;
  u32 gen;
};

void rt_copy(DrawList& to, const DrawList& from) {
  to.quads.clear();
  to.quads.append(from.quads.data, from.quads.len);
  to.batches.clear();
  to.batches.append(from.batches.data, from.batches.len);
  to.clips.clear();
  to.clips.append(from.clips.data, from.clips.len);
  to.gradients.clear();
  to.gradients.append(from.gradients.data, from.gradients.len);
  to.layers.clear();
  to.layers.append(from.layers.data, from.layers.len);
  to.damage.clear();
  to.damage.append(from.damage.data, from.damage.len);
  to.move = from.move;
  to.clear = from.clear;
  to.clip = from.clip;
  to.transforms = from.transforms;
  to.layer = from.layer;
}

IW_INLINE usize rt_bpp(TexFormat f) { return f == TexFormat::R8 ? 1 : 4; }

// Fields are grouped by the thread that writes them, a cache line apart (kRtLine bytes between
// groups and around the struct; heap_alloc aligns to 16 only), so a store of one thread never takes
// a line the other reads meanwhile. Example: the thread stored in_backend twice per packet next to
// lost, which the UI reads each frame (surface_check, every texture_update): the UI missed on it
// each frame. lost is now stored only when the device is lost, in_backend on the thread's own line.
constexpr usize kRtLine = 64;

struct RenderThread {
  u8 gap_start[kRtLine];  // the heap block before (the UI's, maybe)

  // Set at creation, read by both. The thread sets worker as it starts and clears inner as it exits.
  Backend* inner = nullptr;  // the thread's from creation on
  Fn<void()> on_ready;
  Str name_, device_;
  Slice<const Timing> timings_;
  bool moves = false;
  bool lost = false;  // atomic: the backend's device_lost after the last packet (stored when it changes)
  const void* ui = nullptr;      // the thread that created the wrapper
  const void* worker = nullptr;  // the render thread (written by it, read by it)
  Thread* thread = nullptr;
  u8 gap0[kRtLine];

  // The UI thread's.
  RtPacket staging;    // commands since the last packet
  Array<RtTex> texs;   // per handle - 1
  Stats ui_stats;
  u64 sent = 0;              // seq of the last packet sent
  bool frames_sent = false;  // a frame went (the first one after takeover needs no handshake)
  bool resized = false;      // the next frame waits for its present
  u32 depth = 0;             // wrapper calls running (a handler run in one's wait may call again)
  u32 waits = 0;             // ui_waits running (handlers run in them may call the wrapper)
  bool refused = false;      // ready() said no during a wait
  bool released = false;     // the facade is gone: every call does nothing, the last one ends the thread
  bool read_pending = false; // a read the release cut short: the thread may still write the caller's pixels
  u64 layers_seq = 0;        // the last packet with a frame that drew through layers
  u64 staged_bytes = 0;      // bytes texture_update copied (tests)
  u64 ui_blocks = 0;         // ui_wait's blocking waits (tests)
  u64 ui_pumps = 0;          // ui_wait's wake_event_wait calls: its sleeps, and a spin's message checks (tests)
  u64 ui_spins = 0;          // ui_wait's spin checks, a cpu pause apart (tests)
  u64 resize_wait_ns = kRtResizeWaitNs;  // tests set it (rt_set_resize_wait)
  u64 sync_spin_ns = kRtSyncSpinNs;      // tests set it (rt_set_sync_spin)
  GpuMemory mem_last;        // the last memory measured (memory() where it cannot wait)
  u8 gap1[kRtLine];

  // Shared, under mu.
  Mutex mu;
  CondVar work;         // the thread: a packet came, or stop
  WakeEvent ui_wake;    // the UI: what its sleeping wait waits for was reached (want), the thread exited
  RtPacket slots[2];
  u32 head = 0;         // slots[head] is the oldest packet
  RtUntil want = RtUntil::Nothing;  // what the UI's sleeping wait waits for (the thread clears it as it wakes it)
  u64 want_seq = 0;
  u64 ui_wakes = 0;         // the thread woke a sleeping wait (tests)
  bool stop = false;
  bool exited = false;      // the thread is done with the backend (destroyed) and the slots
  bool abandoned = false;   // the UI let the thread go: it frees everything as it exits
  bool notify = false;      // ready() said no: call on_ready once the slots are empty
  bool display_pending = false;  // the display has not taken the last frame yet (wait_frame timed out)
  Stats shared_stats;
  u64 stats_seq = 0;            // the packet after which shared_stats was taken
  Array<RtFailed> failed;       // creates the backend failed (not for a lost device)
  bool* failures_out = nullptr; // the facade's Backend::failures_pending_ (null once it is gone)
  u64 wakes = 0;          // the thread woke from its wait (tests: an idle thread never does)
  u64 thread_allocs = 0;  // heap allocations the thread made running packets (tests)
  bool read_ok = false;   // Read's result (here, not the caller's stack: a release cuts its wait short)
  GpuMemory mem_out;      // Memory's result
  // The ready callback, under cb_mu: off once the destruction started (none runs after it).
  Mutex cb_mu;
  bool cb_off = false;
  u8 gap2[kRtLine];

  // Shared, stored under mu with release, and read without it too (reached): a spinning wait polls
  // this line, which changes only as they do.
  u32 count = 0;     // packets queued or running
  u64 drawn = 0;     // seq of the last packet whose frame (if any) was rendered
  u64 finished = 0;  // seq of the last packet done, wait_frame included
  u8 gap3[kRtLine];

  // The render thread's.
  bool in_backend = false;  // atomic: the thread is in a call of the backend (which may send the UI a message)
  Array<Texture> handles;   // per wrapper handle - 1: the backend's (0: none, or its create failed)
  u8 gap4[kRtLine];         // the next heap block (the UI's, maybe)

  void own(const char* what) {
    if (IW_DEBUG && rt_this_thread() != ui)
      IW_PANIC("gpu render thread: %s called from a thread other than the one that created it", what);
  }

  static void free_blocks(RtPacket& p) {
    for (RtCmd& c : p.cmds)
      if (c.op == RtOp::Update && c.block) heap_free(c.block);
    p.cmds.clear();
  }

  void ready_call() {
    MutexLock l(cb_mu);
    if (!cb_off && on_ready) on_ready();
  }

  // ------------------------------------------------------------------------------------------
  // Lifetime (UI side)

  void enter() { depth++; }
  // Last in each call that may wait: `this` may be gone after it.
  void leave() {
    if (--depth == 0 && released) teardown();
  }

  // The facade's destructor.
  void release() {
    own("the destructor");
    {
      MutexLock l(cb_mu);  // a callback running on the thread finishes first
      cb_off = true;
    }
    released = true;
    {
      MutexLock l(mu);
      stop = true;
      failures_out = nullptr;  // the facade's: gone as this returns
    }
    cond_wake_one(&work);
    if (depth == 0) teardown();
  }

  // The thread may be waiting for the answer of the message being handled (a handler of a message
  // it sent): waiting for the thread here would deadlock until the send times out.
  bool thread_blocked() const { return in_sent_message() && __atomic_load_n(&in_backend, __ATOMIC_ACQUIRE); }

  void teardown() {
    Thread* th = thread;
    bool let_go = false;
    {
      MutexLock l(mu);
      if (!exited && !read_pending && thread_blocked()) {
        // The thread finishes the call it is in once the handler returns, destroys the backend
        // and frees all this: nothing of `this` after the lock is released.
        abandoned = true;
        let_go = true;
      }
    }
    if (let_go) {
      thread_detach(th);
      return;
    }
    for (;;) {
      {
        MutexLock l(mu);
        if (exited) break;
      }
      wake_event_wait(&ui_wake, kRtForever);  // answers the messages the backend's destructor sends
    }
    thread_join(th);
    // Packets the thread never ran (processed ones are cleared): their large copies.
    for (RtPacket& p : slots) free_blocks(p);
    free_blocks(staging);
    heap_delete(this);
  }
  // ------------------------------------------------------------------------------------------
  // UI side

  // finish, read_pixels and memory do not wait: from a handler run during one of the wrapper's
  // waits, or of a message the thread sent (it waits for the answer).
  bool nonblocking() const { return waits || thread_blocked(); }

  // Without the lock: count, drawn and finished are stored with release.
  bool reached(RtUntil until, u64 seq) const {
    switch (until) {
      case RtUntil::Slot: return __atomic_load_n(&count, __ATOMIC_ACQUIRE) < 2;
      case RtUntil::Drawn: return __atomic_load_n(&drawn, __ATOMIC_ACQUIRE) >= seq;
      case RtUntil::Finished: return __atomic_load_n(&finished, __ATOMIC_ACQUIRE) >= seq;
      case RtUntil::Nothing: break;
    }
    return true;
  }

  // Waits until `until` holds for packet seq or timeout_ns passed (false), answering the messages
  // sent to the thread's windows meanwhile. Spins first, at most spin_ns: checks without the lock,
  // a cpu pause apart, and answers messages every kRtPumpNs (e.g. a finish after a 0.1 ms frame:
  // the UI thread keeps its core, its caches warm for the next frame's build). Then sleeps until
  // the thread wakes it, which it does once it reached what the wait waits for (want), or until a
  // message or the timeout. False at once once released, or where the thread waits for this thread.
  bool ui_wait(RtUntil until, u64 seq, u64 timeout_ns, u64 spin_ns) {
    if (reached(until, seq)) return true;
    if (released || thread_blocked()) return false;
    u64 start = time_ns();
    bool ok = false;
    waits++;
    if (spin_ns) {
      u64 spin_end = start + min(spin_ns, timeout_ns), pumped = start;
      u32 i = 0;
      while (!released) {
        i++;
        if (reached(until, seq)) {
          ok = true;
          break;
        }
        rt_pause();
        if (i % 16) continue;
        u64 now = time_ns();
        if (now >= spin_end) break;
        if (now - pumped >= kRtPumpNs) {
          pumped = now;
          ui_pumps++;
          (void)wake_event_wait(&ui_wake, 0);  // answers the messages sent meanwhile, never sleeps
        }
      }
      ui_spins += i;
    }
    bool slept = false;
    while (!ok && !released) {
      u64 spent = time_ns() - start;
      if (spent >= timeout_ns) break;
      {
        MutexLock l(mu);
        ok = reached(until, seq);
        if (!ok) {
          want = until;
          want_seq = seq;
        }
      }
      if (ok) break;
      slept = true;
      ui_blocks++;
      ui_pumps++;
      (void)wake_event_wait(&ui_wake, timeout_ns - spent);
    }
    if (slept) {
      // The thread clears want as it sets the event (under mu). Cleared, the event may still be
      // set (the wait ended on a message or the timeout meanwhile): reset, it would end the next
      // wait's sleep for nothing.
      bool stale;
      {
        MutexLock l(mu);
        stale = want == RtUntil::Nothing;
        want = RtUntil::Nothing;
      }
      if (stale) {
        ui_pumps++;
        (void)wake_event_wait(&ui_wake, 0);
      }
    }
    if (--waits == 0 && refused && !released) {
      // A handler's ready() said no; the thread calls on_ready when it empties the slots, unless it
      // did already.
      refused = false;
      bool call;
      {
        MutexLock l(mu);
        call = notify && count == 0 && !display_pending;
        if (call) notify = false;
      }
      if (call) ready_call();
    }
    return ok;
  }

  // Moves the staged commands and the frame (dl's buffers swapped, or copy copied), if any, into a
  // free slot and wakes the thread. Waits only while both slots are busy. 0: nothing sent (released
  // meanwhile, or a handler the thread waits for: the work stays staged).
  u64 send(DrawList* dl, const DrawList* copy = nullptr) {
    if (!ui_wait(RtUntil::Slot, 0, kRtForever, sync_spin_ns)) return 0;
    RtPacket* p;
    {
      MutexLock l(mu);
      IW_ASSERT(count < 2);  // only the thread changes it meanwhile, downwards
      p = &slots[(head + count) % 2];
    }
    IW_ASSERT(p->side == RtSide::Ui && p->cmds.len == 0 && p->bytes.len == 0);
    swap(p->cmds, staging.cmds);
    swap(p->bytes, staging.bytes);
    p->seq = ++sent;
    p->frame = dl || copy;
    if (dl ? dl->layers.len : copy ? copy->layers.len : 0) layers_seq = p->seq;
    if (dl) swap(p->dl, *dl);
    else if (copy) rt_copy(p->dl, *copy);
    {
      MutexLock l(mu);
      p->side = RtSide::Thread;
      __atomic_store_n(&count, count + 1, __ATOMIC_RELEASE);
    }
    cond_wake_one(&work);
    return p->seq;
  }

  bool wait_finished(u64 seq) { return seq && ui_wait(RtUntil::Finished, seq, kRtForever, sync_spin_ns); }

  void send_frame(DrawList* dl, const DrawList* copy) {
    // A frame from a handler run while the wrapper waits (its caller ignored ready()): it would go
    // ahead of the frame the wait is for. Release builds drop it.
    IW_ASSERT(!waits);
    if (waits) return;
    u64 seq = send(dl, copy);
    if (!seq) return;
    frames_sent = true;
    if (!resized) return;
    resized = false;
    // The window has its new size already: wait a moment for this frame's present, as when the UI
    // thread presented it itself (no frame at the old size shows after it). A present slower than
    // the wait (a 1080p swap chain resized in 5 ms) shows when done; ready() is false until then.
    // The wait sleeps from the start, woken as the frame is drawn: the present takes 0.5 ms or more,
    // and a spin through it (checking messages every 20 us) took the cycles and power the render
    // thread needs for it, two threads busy on a laptop's few fast cores, where the wake-up costs
    // tens of us once.
    (void)ui_wait(RtUntil::Drawn, seq, resize_wait_ns, 0);
  }

  Texture texture_create(i32 w, i32 h, TexFormat format) {
    own("texture_create");
    if (released || w <= 0 || h <= 0 || w > kRenderThreadMaxTexture || h > kRenderThreadMaxTexture || device_lost()) return 0;
    u32 i = 0;
    while (i < texs.len && texs[i].live) i++;
    if (i == texs.len) texs.push({});
    RtTex& t = texs[i];
    t.w = w;
    t.h = h;
    t.format = format;
    t.live = true;
    t.gen++;
    RtCmd c;
    c.op = RtOp::Create;
    c.format = format;
    c.id = i + 1;
    c.gen = t.gen;
    c.r = {0, 0, w, h};
    staging.cmds.push(c);
    return i + 1;
  }

  bool device_lost() { return __atomic_load_n(&lost, __ATOMIC_ACQUIRE); }

  // pixels is r's first texel; the rows are copied packed (r.w() texels apart), so an upload stages
  // its own texels only.
  void texture_update(Texture t, RectI r, const void* pixels, i32 stride) {
    own("texture_update");
    if (released || r.empty() || device_lost()) return;  // a lost device's creates return 0: their updates do nothing
    IW_CHECK(t && t <= texs.len && texs[t - 1].live);
    const RtTex& x = texs[t - 1];
    IW_CHECK(r.x0 >= 0 && r.y0 >= 0 && r.x1 <= x.w && r.y1 <= x.h && stride >= r.w());
    usize bpp = rt_bpp(x.format), row = (usize)r.w() * bpp, size = row * (usize)r.h();
    RtCmd c;
    c.op = RtOp::Update;
    c.format = x.format;
    c.id = t;
    c.r = r;
    u8* dst;
    if (size > kRtLargeUpload) {
      dst = (u8*)heap_alloc(size);
      c.block = dst;
    } else {
      c.offset = staging.bytes.len;
      dst = staging.bytes.push_uninit((u32)size);
    }
    const u8* src = (const u8*)pixels;
    for (i32 y = 0; y < r.h(); y++) memcpy(dst + (usize)y * row, src + (usize)y * (usize)stride * bpp, row);
    staged_bytes += size;
    staging.cmds.push(c);
  }

  void texture_destroy(Texture t) {
    own("texture_destroy");
    if (released || !t || t > texs.len || !texs[t - 1].live) return;
    texs[t - 1].live = false;
    RtCmd c;
    c.op = RtOp::Destroy;
    c.id = t;
    staging.cmds.push(c);
  }

  // One per call, newest first. No lock while none is flagged (texture_failures_pending): the flag
  // changes under mu, so a failure pushed meanwhile flags itself again.
  Texture texture_failed() {
    own("texture_failed");
    if (released || !__atomic_load_n(failures_out, __ATOMIC_ACQUIRE)) return 0;
    MutexLock l(mu);
    Texture t = 0;
    while (!t && failed.len) {
      RtFailed f = failed.last();
      failed.pop();
      if (f.id <= texs.len && texs[f.id - 1].live && texs[f.id - 1].gen == f.gen) t = f.id;
    }
    __atomic_store_n(failures_out, failed.len != 0, __ATOMIC_RELEASE);
    return t;
  }

  void resize(V2i size) {
    own("resize");
    if (released) return;
    RtCmd c;
    c.op = RtOp::Resize;
    c.r = {0, 0, size.x, size.y};
    staging.cmds.push(c);
    resized = frames_sent;  // the first frame (a takeover) has nothing on screen at the old size
  }

  void set_vsync(bool on) {
    own("set_vsync");
    if (released) return;
    RtCmd c;
    c.op = RtOp::Vsync;
    c.on = on;
    staging.cmds.push(c);
  }

  void trim() {
    own("trim");
    if (released) return;
    RtCmd c;
    c.op = RtOp::Trim;
    staging.cmds.push(c);
  }

  // A dl without damage draws nothing: its commands go with the next packet.
  void render(const DrawList& dl) {
    own("render");
    if (released || dl.damage.empty()) return;
    send_frame(nullptr, &dl);
  }

  void submit(DrawList& dl) {
    own("submit");
    if (!released && !dl.damage.empty()) send_frame(&dl, nullptr);
  }

  void flush() {
    own("flush");
    if (!released && !waits && staging.cmds.len) send(nullptr);
  }

  bool ready() {
    own("ready");
    if (released) return false;
    if (waits) {  // the frame the wait is for goes first; the ready callback follows it
      MutexLock l(mu);
      notify = true;
      refused = true;
      return false;
    }
    if (resized) return true;  // the resized frame goes now (it waits for its present)
    MutexLock l(mu);
    if (count == 0 && !display_pending) return true;
    notify = true;
    return false;
  }

  bool read_pixels(RectI r, u8* rgba) {
    own("read_pixels");
    if (released || nonblocking()) return false;
    RtCmd c;
    c.op = RtOp::Read;
    c.r = r;
    c.block = rgba;
    staging.cmds.push(c);
    u64 seq = send(nullptr);
    if (!wait_finished(seq)) {
      // Released meanwhile: the read may still run, into rgba, before the thread stops; the
      // teardown waits for that (the caller's pixels are still there). Never sent: drop it.
      if (seq) read_pending = true;
      else if (staging.cmds.len && staging.cmds.last().op == RtOp::Read) staging.cmds.pop();
      return false;
    }
    MutexLock l(mu);
    return read_ok;
  }

  void finish() {
    own("finish");
    if (released || nonblocking()) return;
    RtCmd c;
    c.op = RtOp::Finish;
    staging.cmds.push(c);
    wait_finished(send(nullptr));
  }

  GpuMemory memory() {
    own("memory");
    if (released) return {};
    if (nonblocking()) return mem_last;
    RtCmd c;
    c.op = RtOp::Memory;
    staging.cmds.push(c);
    if (wait_finished(send(nullptr))) {
      MutexLock l(mu);
      mem_last = mem_out;
    }
    return mem_last;
  }

  // The stats after the last packet the thread ran, with the layer target of a frame still on its
  // way: a frame drawing through layers holds at least one (the runtime arms its idle trim on it).
  // A trim counts once the thread ran it: staged or running, the targets are still there.
  const Stats& stats() {
    own("stats");
    MutexLock l(mu);
    ui_stats = shared_stats;
    if (stats_seq < layers_seq) ui_stats.layers = max(ui_stats.layers, 1u);
    return ui_stats;
  }

  // ------------------------------------------------------------------------------------------
  // Render thread side

  Texture handle(Texture id) const { return id && id <= handles.len ? handles[id - 1] : 0; }
  void busy(bool on) { __atomic_store_n(&in_backend, on, __ATOMIC_RELEASE); }

  // True when a create failed (the UI hears of it through texture_failures_pending and texture_failed).
  bool exec(RtPacket& p, RtCmd& c) {
    switch (c.op) {
      case RtOp::Create: {
        Texture h = inner->texture_create(c.r.x1, c.r.y1, c.format);
        while (handles.len < c.id) handles.push(0);
        handles[c.id - 1] = h;
        if (h || inner->device_lost()) break;
        log_info("gpu render thread: a %d x %d texture could not be created", c.r.x1, c.r.y1);
        MutexLock l(mu);
        failed.push({c.id, c.gen});
        if (failures_out) __atomic_store_n(failures_out, true, __ATOMIC_RELEASE);
        return true;
      }
      case RtOp::Update: {
        const u8* copy = c.block ? (const u8*)c.block : p.bytes.data + c.offset;
        if (Texture h = handle(c.id)) inner->texture_update(h, c.r, copy, c.r.w());
        if (c.block) {
          heap_free(c.block);
          c.block = nullptr;
        }
        break;
      }
      case RtOp::Destroy:
        if (Texture h = handle(c.id)) {
          inner->texture_destroy(h);
          handles[c.id - 1] = 0;
        }
        break;
      case RtOp::Resize: inner->resize({c.r.x1, c.r.y1}); break;
      case RtOp::Vsync: inner->set_vsync(c.on); break;
      case RtOp::Trim: inner->trim(); break;
      case RtOp::Finish: inner->finish(); break;
      case RtOp::Read: {
        bool ok = inner->read_pixels(c.r, (u8*)c.block);
        MutexLock l(mu);
        read_ok = ok;
        break;
      }
      case RtOp::Memory: {
        GpuMemory m = inner->memory();
        MutexLock l(mu);
        mem_out = m;
        break;
      }
    }
    return false;
  }

  // The display took the last frame after all (asked again while idle): the ready callback, if
  // ready() said no meanwhile.
  void display_retry(u64* backoff) {
    busy(true);
    bool shown = inner->wait_frame(kRtDisplayRetryMs);
    busy(false);
    if (!shown) {
      *backoff = *backoff ? min(*backoff * 2, kRtDisplayBackoffMaxNs) : kRtDisplayBackoffNs;
      return;
    }
    *backoff = 0;
    bool call;
    {
      MutexLock l(mu);
      display_pending = false;
      call = notify && count == 0;
      if (call) notify = false;
    }
    if (call) ready_call();
  }

  // Under mu, after count, drawn or finished moved: wakes the UI's sleeping wait if what it waits
  // for was just reached (a finish sleeping for its packet is not woken as the frame before it is
  // drawn). Set under mu: a wait that finds want cleared knows the event was set.
  void wake_waiter() {
    if (want == RtUntil::Nothing || !reached(want, want_seq)) return;
    want = RtUntil::Nothing;
    ui_wakes++;
    wake_event_set(&ui_wake);
  }

  void run() {
    worker = rt_this_thread();
    profile_thread_name("render");
    u64 backoff = 0;  // before the next ask for the display, while it has not taken the last frame
    for (;;) {
      RtPacket* p = nullptr;
      bool retry = false;
      {
        MutexLock l(mu);
        while (!stop && count == 0) {
          if (display_pending) {
            if (backoff) (void)cond_wait_for(&work, &mu, backoff);  // stop or a packet cut it short
            if (stop || count) break;
            retry = true;
            break;
          }
          cond_wait(&work, &mu);
          wakes++;
        }
        if (stop) break;
        if (!retry) {
          p = &slots[head];
          IW_ASSERT(p->side == RtSide::Thread);
        }
      }
      if (retry) {
        display_retry(&backoff);
        continue;
      }
      IW_ASSERT(rt_this_thread() == worker);
      u64 allocs = heap_alloc_count();
      bool create_failed = false;
      busy(true);
      {
        IW_ZONE("render thread packet");
        for (RtCmd& c : p->cmds) create_failed |= exec(*p, c);
        if (p->frame) {
          for (Batch& b : p->dl.batches) {
            b.gray = handle(b.gray);
            b.image = handle(b.image);
          }
          inner->render(p->dl);
        }
      }
      Stats s = inner->stats();
      bool now_lost = inner->device_lost();
      bool was_lost = __atomic_load_n(&lost, __ATOMIC_RELAXED);  // only this thread stores it
      if (now_lost != was_lost) __atomic_store_n(&lost, now_lost, __ATOMIC_RELEASE);  // the UI reads its line each frame
      {
        MutexLock l(mu);
        __atomic_store_n(&drawn, p->seq, __ATOMIC_RELEASE);
        shared_stats = s;
        stats_seq = p->seq;
        wake_waiter();
      }
      bool shown = !p->frame || inner->wait_frame(kRtDisplayWaitMs);
      busy(false);
      backoff = 0;
      p->cmds.clear();
      p->bytes.clear();
      bool call;
      {
        MutexLock l(mu);
        thread_allocs += heap_alloc_count() - allocs;
        p->side = RtSide::Ui;
        head = (head + 1) % 2;
        __atomic_store_n(&count, count - 1, __ATOMIC_RELEASE);
        __atomic_store_n(&finished, p->seq, __ATOMIC_RELEASE);
        if (p->frame) display_pending = !shown;
        bool idle = notify && count == 0 && !display_pending;
        call = idle || (now_lost && !was_lost) || create_failed;
        if (idle) notify = false;
        wake_waiter();
      }
      if (call) ready_call();
    }
    busy(true);
    heap_delete(inner);  // may send the UI thread a message (a swap chain's window)
    inner = nullptr;
    busy(false);
    bool orphan;
    {
      MutexLock l(mu);
      exited = true;
      orphan = abandoned;
    }
    if (orphan) {  // the UI thread let go: nobody else frees this
      for (RtPacket& q : slots) free_blocks(q);
      free_blocks(staging);
      heap_delete(this);
      return;
    }
    wake_event_set(&ui_wake);
  }
};

// Each group of RenderThread's fields is a cache line from the next, wherever the struct starts: the
// last byte of field a and the first of field b are at least kRtLine bytes apart.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Winvalid-offsetof"
#define IW_RT_LINES_APART(a, b)                                                                     \
  static_assert(offsetof(RenderThread, b) >= offsetof(RenderThread, a) + sizeof(RenderThread::a) + \
                                                 kRtLine - 1,                                      \
                #a " and " #b " may share a cache line")
IW_RT_LINES_APART(thread, staging);       // read by both | the UI's
IW_RT_LINES_APART(mem_last, mu);          // the UI's | shared under mu
IW_RT_LINES_APART(cb_off, count);         // shared under mu | polled by a spinning wait
IW_RT_LINES_APART(finished, in_backend);  // polled | the render thread's
static_assert(offsetof(RenderThread, inner) >= kRtLine - 1, "inner and the heap block before may share a cache line");
static_assert(sizeof(RenderThread) >= offsetof(RenderThread, handles) + sizeof(RenderThread::handles) + kRtLine - 1,
              "handles and the next heap block may share a cache line");
#undef IW_RT_LINES_APART
#pragma clang diagnostic pop

// The Backend the app holds. Calls that may wait keep the RenderThread alive across a handler
// that destroys this facade: they use only the local pointer after the call (never `this`).
struct RtBackend final : Backend {
  RenderThread* rt;
  explicit RtBackend(RenderThread* r) : rt(r) {
    MutexLock l(r->mu);
    r->failures_out = &failures_pending_;
  }
  ~RtBackend() override { rt->release(); }

  Str name() override { return rt->name_; }
  Str device() override { return rt->device_; }
  Slice<const Timing> init_timings() override { return rt->timings_; }
  bool moves_pixels() override { return rt->moves; }
  bool device_lost() override { return rt->device_lost(); }
  Texture texture_create(i32 w, i32 h, TexFormat format) override { return rt->texture_create(w, h, format); }
  void texture_update(Texture t, RectI r, const void* pixels, i32 stride) override { rt->texture_update(t, r, pixels, stride); }
  void texture_destroy(Texture t) override { rt->texture_destroy(t); }
  Texture texture_failed() override { return rt->texture_failed(); }
  void resize(V2i size) override { rt->resize(size); }
  void set_vsync(bool on) override { rt->set_vsync(on); }
  void trim() override { rt->trim(); }
  bool ready() override { return rt->ready(); }
  const Stats& stats() override { return rt->stats(); }

  void render(const DrawList& dl) override {
    RenderThread* r = rt;
    r->enter();
    r->render(dl);
    r->leave();
  }
  void submit(DrawList& dl) override {
    RenderThread* r = rt;
    r->enter();
    r->submit(dl);
    r->leave();
  }
  void flush() override {
    RenderThread* r = rt;
    r->enter();
    r->flush();
    r->leave();
  }
  void finish() override {
    RenderThread* r = rt;
    r->enter();
    r->finish();
    r->leave();
  }
  bool read_pixels(RectI rect, u8* rgba) override {
    RenderThread* r = rt;
    r->enter();
    bool ok = r->read_pixels(rect, rgba);
    r->leave();
    return ok;
  }
  GpuMemory memory() override {
    RenderThread* r = rt;
    r->enter();
    GpuMemory m = r->memory();
    r->leave();
    return m;
  }
};

// Tests: a wrapper's counters (taken under its lock).
static RenderThread* rt_of(Backend* b) { return static_cast<RtBackend*>(b)->rt; }
u64 rt_wakes(Backend* b) {
  RenderThread* r = rt_of(b);
  MutexLock l(r->mu);
  return r->wakes;
}
u64 rt_thread_allocs(Backend* b) {
  RenderThread* r = rt_of(b);
  MutexLock l(r->mu);
  return r->thread_allocs;
}
bool rt_resize_waits(Backend* b) { return rt_of(b)->resized; }
u64 rt_staged_bytes(Backend* b) { return rt_of(b)->staged_bytes; }
u64 rt_ui_blocks(Backend* b) { return rt_of(b)->ui_blocks; }
u64 rt_ui_pumps(Backend* b) { return rt_of(b)->ui_pumps; }
u64 rt_ui_spins(Backend* b) { return rt_of(b)->ui_spins; }
// The most a resized frame waits for its present from now on; returns the last one.
u64 rt_set_resize_wait(Backend* b, u64 ns) {
  RenderThread* r = rt_of(b);
  u64 last = r->resize_wait_ns;
  r->resize_wait_ns = ns;
  return last;
}
// The most finish, read_pixels, memory and a full queue spin before they sleep from now on; returns
// the last one.
u64 rt_set_sync_spin(Backend* b, u64 ns) {
  RenderThread* r = rt_of(b);
  u64 last = r->sync_spin_ns;
  r->sync_spin_ns = ns;
  return last;
}
u64 rt_ui_wakes(Backend* b) {
  RenderThread* r = rt_of(b);
  MutexLock l(r->mu);
  return r->ui_wakes;
}

}  // namespace render_thread_detail

Backend* create_render_thread(Backend* b, const RenderThreadOptions& options) {
  using render_thread_detail::RenderThread;
  RenderThread* r = heap_new<RenderThread>();
  r->inner = b;
  r->on_ready = options.ready;
  r->name_ = b->name();
  r->device_ = b->device();
  r->timings_ = b->init_timings();
  r->moves = b->moves_pixels();
  r->ui = render_thread_detail::rt_this_thread();
  r->ui_stats = r->shared_stats = b->stats();
  r->lost = b->device_lost();
  r->thread = thread_try_start([r] { r->run(); }, "render");
  if (!r->thread) {  // no thread to be had: the backend stays on the caller's
    log_info("gpu render thread: cannot start a thread, rendering on the caller's");
    r->inner = nullptr;
    heap_delete(r);
    return b;
  }
  return heap_new<render_thread_detail::RtBackend>(r);
}

}  // namespace iw::gpu
