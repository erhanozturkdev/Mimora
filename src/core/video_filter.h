#pragma once

#include <opencv2/core.hpp>

namespace mimora {

enum class VideoEffect { None, Grayscale, Blur, Pixelate, Cartoon, Invert };

// Any number of effects on top of each other. Blur and Pixelate replace each other, because only
// one of them would be seen.
class VideoEffects {
public:
    VideoEffects() = default;
    VideoEffects(VideoEffect effect) { toggle(effect); }
    static VideoEffects fromBits(unsigned bits);

    bool has(VideoEffect effect) const { return (bits_ & bit(effect)) != 0; }
    bool empty() const { return bits_ == 0; }
    void toggle(VideoEffect effect);  // None removes all
    unsigned bits() const { return bits_; }
    bool operator==(const VideoEffects& other) const { return bits_ == other.bits_; }
    bool operator!=(const VideoEffects& other) const { return bits_ != other.bits_; }

private:
    static unsigned bit(VideoEffect effect) {
        return effect == VideoEffect::None ? 0u : 1u << (static_cast<unsigned>(effect) - 1);
    }
    unsigned bits_ = 0;
};

struct VideoSettings {
    VideoEffects effects;
    bool mirror = false;
};

// Scales `source` to fit `size`, keeping its proportions; the rest is black. 8-bit BGR.
void fitFrame(const cv::Mat& source, cv::Mat& target, cv::Size size);

// Applies the settings in place. 8-bit BGR.
void applyVideoSettings(cv::Mat& frame, const VideoSettings& settings);

}  // namespace mimora
