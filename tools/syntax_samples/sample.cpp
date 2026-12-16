#include <vector>
#include <string>
#include "base/core.h"

namespace app {

// A shape with an area.
class Shape {
 public:
  virtual ~Shape() = default;
  virtual double area() const = 0;
};

template<typename T> struct Box final : Shape {
  T width = 0, height = 0;
  explicit Box(T w, T h) : width(w), height(h) {}
  double area() const override { return static_cast<double>(width * height); }
};

enum class Mode : unsigned char { Fast, Exact };

constexpr int kLimit = 1'000'000;
inline constexpr const char* kName = "boxes";

auto make_boxes(int n, Mode mode) -> std::vector<Box<int>> {
  std::vector<Box<int>> out;
  out.reserve(static_cast<size_t>(n));
  for (int i = 0; i < n && i < kLimit; i++) {
    out.push_back(Box<int>{i, i + 1});
  }
  if (mode == Mode::Exact && out.empty()) {
    throw std::runtime_error("no boxes");
  }
  return out;
}

}  // namespace app

int main() {
  using namespace app;
  auto boxes = make_boxes(10, Mode::Fast);
  double total = 0.0;
  for (const auto& b : boxes) total += b.area();
  std::string label = std::to_string(total) + " units";
  const char* raw = R"(raw "string" \n)";
  bool ok = !boxes.empty() && raw != nullptr;
  return ok ? 0 : 1;
}
