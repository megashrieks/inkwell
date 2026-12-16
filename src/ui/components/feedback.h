#pragma once
// Spinner (inkwell ui spinner.tsx: a spinning Loader2 with role status) and Skeleton
// (skeleton.tsx: a pulsing placeholder block). Both animate with the compiler's keyframes (ui/anim.h):
// infinite animations that stop asking for frames while their element is off screen.
#include "ui/components/common.h"
#include "ui/icons.h"

namespace iw::ui::components {

constexpr Str kSpinner = "size-4 animate-spin text-primary-text";
constexpr Str kSkeleton = "animate-pulse rounded-md bg-primary/10";

struct SpinnerProps {
  Str classes;
};

inline Node* Spinner(const SpinnerProps& p = {}) {
  return icon(detail::merge(kSpinner, p.classes), icons::Loader2)->role("status")->aria("label", "Loading");
}

struct SkeletonProps {
  Str classes;  // its size and shape (h-4 w-[250px], size-12 rounded-full)
};

inline Node* Skeleton(const SkeletonProps& p = {}) {
  return div(detail::merge(kSkeleton, p.classes))->data("slot", "skeleton");
}

}  // namespace iw::ui::components
