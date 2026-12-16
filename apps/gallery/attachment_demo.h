#pragma once
#include "images_demo.h"
#include "platform/platform_util.h"

namespace gallery {

inline Str attachment_checker() {
  static constexpr Str name = "gallery:attachment-checker";
  constexpr auto load = [] {
    static constexpr u8 pixels[] = {40, 100, 140, 255, 240, 190, 100, 255,
                                   240, 190, 100, 255, 40, 100, 140, 255};
    ArenaScope scope(scratch());
    image_register(name, platform::util::png_encode_rgba(scratch(), pixels, 2, 2, 8));
  };
  use_state_with([&] { return GalleryImageUse<name>(+load); });
  return name;
}

inline Node* AttachmentExamples() {
  return div(kExampleList,
                example("Image preview", Attachment({.name = "Checkerboard.png", .preview_src = attachment_checker()})),
                example("Name only", Attachment({.name = "Notes.txt"})));
}

}  // namespace gallery
