//
// Geometry.hpp: plain floating-point box types shared by the trackers.
//
// The trackers only need axis-aligned boxes with float coordinates. Keeping the
// type here avoids pulling an imaging library into tracker headers that never
// touch pixels.
//
#pragma once
#include <algorithm>

namespace tracking {

struct PointF {
    float x{0.0f};
    float y{0.0f};
};

// Top-left anchored axis-aligned box with float coordinates.
struct RectF {
    float x{0.0f};
    float y{0.0f};
    float width{0.0f};
    float height{0.0f};

    [[nodiscard]] float area() const noexcept { return width * height; }
    [[nodiscard]] bool empty() const noexcept { return width <= 0.0f || height <= 0.0f; }
};

// Intersection of two boxes; empty (zero width or height) when they do not overlap.
[[nodiscard]] inline RectF intersect(const RectF &a, const RectF &b) noexcept {
    const float x1 = std::max(a.x, b.x);
    const float y1 = std::max(a.y, b.y);
    const float x2 = std::min(a.x + a.width, b.x + b.width);
    const float y2 = std::min(a.y + a.height, b.y + b.height);
    return RectF{x1, y1, std::max(0.0f, x2 - x1), std::max(0.0f, y2 - y1)};
}

[[nodiscard]] inline float intersectionArea(const RectF &a, const RectF &b) noexcept { return intersect(a, b).area(); }

} // namespace tracking
