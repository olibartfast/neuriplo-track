//
// CvImage.hpp: conversion between cv::Mat and neuriplo_tasks::Image.
//
// OpenCV remains the video I/O and drawing library in the application, and
// BoTSORT's Re-ID model is written against cv::Mat. This header is the single
// boundary where those callers meet the tracker library's OpenCV-free image
// type. It is internal to the trackers target, not part of the public headers.
//
#pragma once
#include <cstring>
#include <neuriplo/tasks/core/image.hpp>
#include <neuriplo/tasks/core/image_matrix.hpp>
#include <opencv2/core/mat.hpp>
#include <stdexcept>

namespace tracking {

[[nodiscard]] inline neuriplo_tasks::PixelType pixelTypeFromCvDepth(int depth) {
    switch (depth) {
    case CV_8U:
        return neuriplo_tasks::PixelType::UInt8;
    case CV_32F:
        return neuriplo_tasks::PixelType::Float32;
    case CV_32S:
        return neuriplo_tasks::PixelType::Int32;
    default:
        throw std::invalid_argument("OpenCV image depth is not representable as PixelType");
    }
}

[[nodiscard]] inline int cvDepthFromPixelType(neuriplo_tasks::PixelType type) {
    switch (type) {
    case neuriplo_tasks::PixelType::UInt8:
        return CV_8U;
    case neuriplo_tasks::PixelType::Float32:
        return CV_32F;
    case neuriplo_tasks::PixelType::Int32:
        return CV_32S;
    }
    throw std::invalid_argument("PixelType is not representable as an OpenCV depth");
}

// Copies a cv::Mat into the owning image type. The source must be continuous;
// frames from cv::VideoCapture and freshly allocated masks are.
[[nodiscard]] inline neuriplo_tasks::Image toImage(const cv::Mat &mat) {
    if (mat.empty()) {
        return {};
    }
    if (!mat.isContinuous()) {
        throw std::invalid_argument("Cannot convert a non-contiguous cv::Mat to Image");
    }

    neuriplo_tasks::Image image(mat.cols, mat.rows, mat.channels(), pixelTypeFromCvDepth(mat.depth()));
    const std::size_t row_bytes = image.stride();
    for (int row = 0; row < mat.rows; ++row) {
        std::memcpy(image.raw() + static_cast<std::size_t>(row) * row_bytes, mat.ptr(row), row_bytes);
    }
    return image;
}

[[nodiscard]] inline cv::Mat toCvMat(const neuriplo_tasks::ImageView &view) {
    if (view.empty()) {
        return {};
    }
    cv::Mat mat(view.height(), view.width(), CV_MAKETYPE(cvDepthFromPixelType(view.pixelType()), view.channels()));
    std::memcpy(mat.data, view.raw(), view.sizeBytes());
    return mat;
}

[[nodiscard]] inline cv::Mat toCvMat(const neuriplo_tasks::Image &image) { return toCvMat(image.view()); }

[[nodiscard]] inline neuriplo_tasks::ImageMatrix toImageMatrix(const cv::Mat &mat) {
    return neuriplo_tasks::fromImage(toImage(mat));
}

} // namespace tracking
