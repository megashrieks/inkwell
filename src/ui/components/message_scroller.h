#pragma once
#include "ui/virtual_list.h"

namespace iw::ui::components {

// Oldest row first, newest last. Give the viewport a bounded height. Appends
// follow the end only if already there; scrolling back to the end resumes it.
// As on VirtualList, key identifies rows across prepends (default: index);
// version changes when row content changes, not for each append.
// With recycling on, keep per-message state in the app model keyed by ID.
// For rows with local state, use stable keys and disable recycling:
// MessageScroller({.count = count, .row = row, .key = stable_id,
//                      .recycle = false, .classes = "h-96"});
//
// MessageScroller({.count = chat->messages.len,
//                      .row = [chat](u32 i) {
//                        return Message({}, MessageContent({}, chat->messages[i].text.str()));
//                      },
//                      .key = [chat](u32 i) { return chat->messages[i].id; },
//                      .version = chat->revision, .classes = "h-96"});
struct MessageScrollerProps {
  u32 count = 0;
  Fn<Node*(u32)> row{};
  Fn<u64(u32)> key{};
  bool recycle = true;
  u64 version = 0;
  Str classes;
  VirtualListHandle handle{};
  Str aria_label;
};

inline Node* MessageScroller(const MessageScrollerProps& p) {
  return VirtualList({.count = p.count, .recycle = p.recycle, .stick_to_bottom = true, .row = p.row, .key = p.key,
                          .version = p.version, .classes = p.classes, .handle = p.handle,
                          .role = "log", .aria_label = p.aria_label});
}

}  // namespace iw::ui::components
