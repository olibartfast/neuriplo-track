//
// MaskOverlap.cpp: binary-mask overlap implementation.
//
#include "MaskOverlap.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace tracking {
namespace {

// Reduces whatever the postprocessor produced to a single-channel 0/255 mask.
bool toBinaryMask(const neuriplo_tasks::Image &source, neuriplo_tasks::Image &binary) {
    if (source.empty() || source.channels() != 1) {
        return false;
    }

    const neuriplo_tasks::Image single = source.pixelType() == neuriplo_tasks::PixelType::UInt8
                                             ? source
                                             : source.convertedTo(neuriplo_tasks::PixelType::UInt8);

    // Producers emit 0/255, but binarising makes the intersection below correct
    // for any non-zero encoding.
    binary = neuriplo_tasks::Image(single.width(), single.height(), 1, neuriplo_tasks::PixelType::UInt8);
    const std::uint8_t *src = single.data<std::uint8_t>();
    std::uint8_t *dst = binary.data<std::uint8_t>();
    const std::size_t count = single.totalPixels();
    for (std::size_t i = 0; i < count; ++i) {
        dst[i] = src[i] != 0 ? 255 : 0;
    }
    return true;
}

// Copies a box-sized crop of a binarised mask into a fresh owning image.
neuriplo_tasks::Image cropMask(const neuriplo_tasks::Image &binary, int x, int y, int width, int height) {
    neuriplo_tasks::Image crop(width, height, 1, neuriplo_tasks::PixelType::UInt8);
    for (int row = 0; row < height; ++row) {
        const std::uint8_t *src = binary.ptr<std::uint8_t>(y + row) + x;
        std::uint8_t *dst = crop.ptr<std::uint8_t>(row);
        std::copy(src, src + width, dst);
    }
    return crop;
}

int countNonZero(const neuriplo_tasks::Image &mask) {
    int count = 0;
    for (int row = 0; row < mask.height(); ++row) {
        const std::uint8_t *pixels = mask.ptr<std::uint8_t>(row);
        for (int col = 0; col < mask.width(); ++col) {
            if (pixels[col] != 0) {
                ++count;
            }
        }
    }
    return count;
}

} // namespace

MaskRegion maskRegionFrom(const neuriplo_tasks::InstanceSegmentation &segmentation) {
    MaskRegion region;

    if (segmentation.mask.empty()) {
        return region;
    }

    neuriplo_tasks::Image binary;
    if (!toBinaryMask(neuriplo_tasks::toImage(segmentation.mask), binary)) {
        return region;
    }

    const int box_x = segmentation.bbox.x;
    const int box_y = segmentation.bbox.y;
    const int box_width = segmentation.bbox.width;
    const int box_height = segmentation.bbox.height;

    if (box_width > 0 && box_height > 0 && box_x >= 0 && box_y >= 0 && box_x + box_width <= binary.width() &&
        box_y + box_height <= binary.height()) {
        // The expected case: a full-frame mask whose foreground lies inside the
        // detection box.
        region.mask = cropMask(binary, box_x, box_y, box_width, box_height);
        region.origin_x = box_x;
        region.origin_y = box_y;
    } else if (box_width == binary.width() && box_height == binary.height()) {
        // Already cropped to the box by the producer.
        region.mask = std::move(binary);
        region.origin_x = box_x;
        region.origin_y = box_y;
    } else {
        // Unrecognised geometry: use the mask as given, anchored at the origin.
        region.mask = std::move(binary);
        region.origin_x = 0;
        region.origin_y = 0;
    }

    region.foreground = countNonZero(region.mask);
    return region;
}

float maskIoU(const MaskRegion &a, const MaskRegion &b) {
    if (a.empty() || b.empty()) {
        return 0.0f;
    }

    const RectF overlap = intersect(a.bounds(), b.bounds());
    const int overlap_x = static_cast<int>(overlap.x);
    const int overlap_y = static_cast<int>(overlap.y);
    const int overlap_width = static_cast<int>(overlap.width);
    const int overlap_height = static_cast<int>(overlap.height);
    if (overlap_width <= 0 || overlap_height <= 0) {
        return 0.0f;
    }

    const int a_x = overlap_x - a.origin_x;
    const int b_x = overlap_x - b.origin_x;
    int intersection_area = 0;
    for (int row = 0; row < overlap_height; ++row) {
        const std::uint8_t *a_row = a.mask.ptr<std::uint8_t>(overlap_y - a.origin_y + row) + a_x;
        const std::uint8_t *b_row = b.mask.ptr<std::uint8_t>(overlap_y - b.origin_y + row) + b_x;
        for (int col = 0; col < overlap_width; ++col) {
            if (a_row[col] != 0 && b_row[col] != 0) {
                ++intersection_area;
            }
        }
    }

    if (intersection_area == 0) {
        return 0.0f;
    }

    const int union_area = a.foreground + b.foreground - intersection_area;
    return union_area > 0 ? static_cast<float>(intersection_area) / static_cast<float>(union_area) : 0.0f;
}

float blendOverlap(float box_iou, const MaskRegion &a, const MaskRegion &b, float mask_weight) {
    if (mask_weight <= 0.0f || a.empty() || b.empty()) {
        return box_iou;
    }

    const float weight = std::min(mask_weight, 1.0f);
    return (1.0f - weight) * box_iou + weight * maskIoU(a, b);
}

} // namespace tracking
