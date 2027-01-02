#include "core/video_filter.h"

#include <algorithm>
#include <cmath>
#include <opencv2/imgproc.hpp>

namespace mimora {
namespace {

void cartoon(cv::Mat& frame) {
    // Smoothing at half size looks the same and is several times faster.
    cv::Mat small, smooth, gray, edges;
    cv::resize(frame, small, {}, 0.5, 0.5, cv::INTER_AREA);
    cv::bilateralFilter(small, smooth, 5, 40, 5);
    cv::medianBlur(small, gray, 5);
    cv::cvtColor(gray, gray, cv::COLOR_BGR2GRAY);
    cv::adaptiveThreshold(gray, edges, 255, cv::ADAPTIVE_THRESH_MEAN_C, cv::THRESH_BINARY, 9, 4);

    // Few brightness steps give the flat, drawn look.
    static const cv::Mat steps = [] {
        cv::Mat table(1, 256, CV_8U);
        for (int i = 0; i < 256; ++i) {
            table.at<uchar>(i) = cv::saturate_cast<uchar>((i + 16) / 32 * 32);
        }
        return table;
    }();
    cv::LUT(smooth, steps, smooth);
    smooth.setTo(cv::Scalar::all(0), edges == 0);
    cv::resize(smooth, frame, frame.size(), 0, 0, cv::INTER_LINEAR);
}

}  // namespace

void VideoEffects::toggle(VideoEffect effect) {
    if (effect == VideoEffect::None) {
        bits_ = 0;
        return;
    }
    bits_ ^= bit(effect);
    if (!has(effect)) return;
    if (effect == VideoEffect::Blur) bits_ &= ~bit(VideoEffect::Pixelate);
    if (effect == VideoEffect::Pixelate) bits_ &= ~bit(VideoEffect::Blur);
}

VideoEffects VideoEffects::fromBits(unsigned bits) {
    VideoEffects effects;
    for (const VideoEffect effect :
         {VideoEffect::Grayscale, VideoEffect::Blur, VideoEffect::Pixelate, VideoEffect::Cartoon,
          VideoEffect::Invert}) {
        if (bits & bit(effect)) effects.toggle(effect);
    }
    return effects;
}

void fitFrame(const cv::Mat& source, cv::Mat& target, cv::Size size) {
    if (source.size() == size) {
        source.copyTo(target);
        return;
    }
    const double scale = std::min(static_cast<double>(size.width) / source.cols,
                                  static_cast<double>(size.height) / source.rows);
    const cv::Size fitted(std::clamp(cvRound(source.cols * scale), 1, size.width),
                          std::clamp(cvRound(source.rows * scale), 1, size.height));
    target.create(size, CV_8UC3);
    target.setTo(cv::Scalar::all(0));
    cv::Mat inner = target(
        cv::Rect({(size.width - fitted.width) / 2, (size.height - fitted.height) / 2}, fitted));
    cv::resize(source, inner, fitted, 0, 0, scale < 1.0 ? cv::INTER_AREA : cv::INTER_LINEAR);
}

void applyVideoSettings(cv::Mat& frame, const VideoSettings& settings) {
    if (settings.mirror) cv::flip(frame, frame, 1);
    // The order is fixed: the lines of the cartoon are looked for in the untouched picture, and
    // what hides the picture comes last.
    const VideoEffects& effects = settings.effects;
    if (effects.has(VideoEffect::Cartoon)) cartoon(frame);
    if (effects.has(VideoEffect::Grayscale)) {
        cv::Mat gray;
        cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);
        cv::cvtColor(gray, frame, cv::COLOR_GRAY2BGR);
    }
    if (effects.has(VideoEffect::Invert)) cv::bitwise_not(frame, frame);
    if (effects.has(VideoEffect::Blur)) {
        cv::Mat small;
        cv::resize(frame, small, {}, 0.25, 0.25, cv::INTER_AREA);
        cv::GaussianBlur(small, small, {0, 0}, 4.0);
        cv::resize(small, frame, frame.size(), 0, 0, cv::INTER_LINEAR);
    }
    if (effects.has(VideoEffect::Pixelate)) {
        const int block = std::max(2, frame.cols / 64);
        cv::Mat small;
        cv::resize(frame, small, {std::max(1, frame.cols / block), std::max(1, frame.rows / block)},
                   0, 0, cv::INTER_AREA);
        cv::resize(small, frame, frame.size(), 0, 0, cv::INTER_NEAREST);
    }
}

}  // namespace mimora
