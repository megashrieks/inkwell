#pragma once
#include "example.h"
#include "art/artwork.h"
#include "ui/images.h"

namespace gallery {

// Names are process-wide. Overlapping mounts share one registration until the last unmount.
template<const Str& Name> struct GalleryImageUse {
  inline static u32 mounts = 0;
  explicit GalleryImageUse(Slice<const u8> bytes) { if (!mounts++) image_register(Name, bytes); }
  explicit GalleryImageUse(void (*load)()) { if (!mounts++) load(); }
  GalleryImageUse(const GalleryImageUse&) { ++mounts; }
  ~GalleryImageUse() { if (!--mounts) image_unregister(Name); }
};

inline constexpr Str kCoastImage = "gallery:pattern", kHeadlandImage = "gallery:headland", kInvalidImage = "gallery:invalid";

template<art::Scene Scene, const Str& Name> Str gallery_art(Site site = Site()) {
  HookScope scope(site);
  auto* pictures = use_context(art::kArtwork);
  if (!pictures) pictures = &art::headless_artwork();
  pictures->start();
  auto bytes = pictures->view(Scene);
  if (bytes.empty()) {
    auto ready = use_state(false);
    use_effect([pictures, ready] {
      pictures->watch(Scene, ready);
      return [pictures, ready] { pictures->unwatch(Scene, ready); };
    }, pictures);
    return {};  // Do not probe a file for a name that has not been registered yet.
  }
  use_state_with([&] { return GalleryImageUse<Name>(bytes); });
  return Name;
}

inline Str gallery_picture() {
  static constexpr u8 invalid[] = {'n', 'o', 't', ' ', 'a', 'n', ' ', 'i', 'm', 'a', 'g', 'e'};
  use_state_with([] { return GalleryImageUse<kInvalidImage>({invalid, sizeof invalid}); });
  return gallery_art<art::Scene::Coast, kCoastImage>();
}

inline Str gallery_portrait() {
  return gallery_art<art::Scene::Headland, kHeadlandImage>();
}

inline Node* ImagesDemo() {
  Str picture = gallery_picture();
  auto broken = use_state(false);
  Str src = broken.get() ? Str("gallery:invalid") : picture;
  ImageStatus status = use_image_status(src);
  if (src.empty()) status = ImageStatus::Loading;
  auto tile = [&](Str label, Str classes) {
    return example(label, img(classes, src, label));
  };
  return div("flex flex-col gap-4",
                Button({.classes = "w-fit", .on_click = [broken] { broken.set(!broken.get()); }},
                       broken.get() ? Str("Show image") : Str("Try invalid image")),
                txt("text-sm", image_status_name(status))->attr("aria-live", "polite"),
                div("grid grid-cols-2 gap-10 md:grid-cols-3",
                       tile("Contain", "size-32 rounded-md bg-muted object-contain"),
                       tile("Cover, right", "size-32 rounded-full bg-muted object-cover object-right"),
                       tile("Fill", "size-32 rounded-md bg-muted object-fill"),
                       tile("Natural size", "size-32 rounded-md bg-muted object-none object-left-top"),
                       tile("Scale down", "size-32 rounded-md bg-muted object-scale-down")));
}

}  // namespace gallery
