#pragma once
#include "scene_jpeg.h"
#include "platform/platform.h"
#include "ui/tree.h"

namespace gallery::art {

// The host outlives its mounted UI. Only the producer writes the streams; after publication
// their storage is immutable until this owner joins the producer and releases it.
class Artwork {
  using Listener = ui::StateHandle<bool>;
  using Post = Fn<void(Fn<void()>)>;
  struct Slot {
    Array<u8> bytes;
    Array<Listener> listeners;
  } slots[2];
  Mutex mutex;  // Orders shutdown against stream publication; never held while encoding or joining.
  SceneCancel cancel;
  Fn<void()> init_worker;
  Post post;
  Thread* worker = nullptr;
  bool started = false;

  void generate(Scene scene) {
    if (cancel.requested()) return;
    auto bytes = scene_jpeg(scene, cancel);
    Slot& slot = slots[(u32)scene];
    Array<Listener> listeners;
    {
      MutexLock lock(mutex);
      if (cancel.requested()) return;
      slot.bytes = move(bytes);
      listeners = move(slot.listeners);
    }
    // Nothing to schedule on the overview. A queued delivery owns no window or Artwork pointer.
    for (Listener h : listeners) post([h] { if (h.alive()) h.set(true); });
  }

 public:
  explicit Artwork(Fn<void()> init = nullptr, Post post_task = platform::post) : init_worker(init), post(post_task) {}
  ~Artwork() {
    {
      MutexLock lock(mutex);
      cancel.request();
    }
    join();
  }
  void start() {
    if (started) return;
    started = true;
    worker = thread_try_start([this] {
      if (init_worker) init_worker();
      generate(Scene::Coast);
      generate(Scene::Headland);
    }, "gallery artwork");
  }
  void join() {
    if (worker) thread_join(worker);
    worker = nullptr;
  }
  Slice<const u8> view(Scene scene) {
    Slot& s = slots[(u32)scene];
    // Called on the UI thread. Without a producer, draw only the first time this scene is requested.
    if (started && !worker && s.bytes.empty()) generate(scene);
    MutexLock lock(mutex);
    return s.bytes.slice();
  }
  void watch(Scene scene, Listener h) {
    Slot& s = slots[(u32)scene];
    {
      MutexLock lock(mutex);
      if (s.bytes.empty()) { s.listeners.push(h); return; }
    }
    // Publication between the render and its effect: re-render without waiting for another post.
    h.set(true);
  }
  void unwatch(Scene scene, Listener h) {
    Slot& s = slots[(u32)scene];
    MutexLock lock(mutex);
    for (u32 i = 0; i < s.listeners.len; ++i) {
      if (s.listeners[i].index == h.index && s.listeners[i].gen == h.gen) { s.listeners.remove_swap(i); return; }
    }
  }
};

inline const ui::Context<Artwork*> kArtwork;

// Screens have no native task pump. Only an artwork route needs to wait, and only once.
inline Artwork& headless_artwork() {
  struct Ready : Artwork { Ready() { start(); join(); } };
  static Ready pictures;
  return pictures;
}

}  // namespace gallery::art
