#pragma once
#include "ui/images.h"

namespace iw::ui::components {

struct AttachmentProps {
  Str name;
  Str preview_src = {};
};

// Attachment({.name = "Checkerboard.png", .preview_src = "attachment:checker"})
// Attachment({.name = "Notes.txt"})
// Call directly: both strings are copied into render storage before return.
inline Node* Attachment(const AttachmentProps& p) {
#if IW_DEBUG
  if (p.name.empty()) IW_PANIC("Attachment: name is empty; provide a display name");
#endif
  Node* preview = p.preview_src.empty() ? nullptr
      : img("size-12 shrink-0 rounded-none bg-muted object-contain", str(p.preview_src))->aria("hidden", "true");
  return div("inline-flex w-fit max-w-full items-center gap-2 rounded-none border border-border bg-card px-3 py-2",
                preview, txt("min-w-0 wrap-break-word text-sm font-medium", str(p.name)))
      ->data("slot", "attachment");
}

}  // namespace iw::ui::components
