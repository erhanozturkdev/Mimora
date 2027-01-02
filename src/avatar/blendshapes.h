#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace mimora {

// The 52 expressions of Apple's ARKit, in ARKit's alphabetical order. A model's morph targets are
// matched by name, never by place, because files order them differently.
enum class Blendshape : std::size_t {
    BrowDownLeft,
    BrowDownRight,
    BrowInnerUp,
    BrowOuterUpLeft,
    BrowOuterUpRight,
    CheekPuff,
    CheekSquintLeft,
    CheekSquintRight,
    EyeBlinkLeft,
    EyeBlinkRight,
    EyeLookDownLeft,
    EyeLookDownRight,
    EyeLookInLeft,
    EyeLookInRight,
    EyeLookOutLeft,
    EyeLookOutRight,
    EyeLookUpLeft,
    EyeLookUpRight,
    EyeSquintLeft,
    EyeSquintRight,
    EyeWideLeft,
    EyeWideRight,
    JawForward,
    JawLeft,
    JawOpen,
    JawRight,
    MouthClose,
    MouthDimpleLeft,
    MouthDimpleRight,
    MouthFrownLeft,
    MouthFrownRight,
    MouthFunnel,
    MouthLeft,
    MouthLowerDownLeft,
    MouthLowerDownRight,
    MouthPressLeft,
    MouthPressRight,
    MouthPucker,
    MouthRight,
    MouthRollLower,
    MouthRollUpper,
    MouthShrugLower,
    MouthShrugUpper,
    MouthSmileLeft,
    MouthSmileRight,
    MouthStretchLeft,
    MouthStretchRight,
    MouthUpperUpLeft,
    MouthUpperUpRight,
    NoseSneerLeft,
    NoseSneerRight,
    TongueOut,  // MediaPipe does not measure this one, so it stays 0
};

inline constexpr std::size_t kBlendshapeCount = 52;

inline constexpr std::array<std::string_view, kBlendshapeCount> kBlendshapeNames{
    "browDownLeft",      "browDownRight",      "browInnerUp",         "browOuterUpLeft",
    "browOuterUpRight",  "cheekPuff",          "cheekSquintLeft",     "cheekSquintRight",
    "eyeBlinkLeft",      "eyeBlinkRight",      "eyeLookDownLeft",     "eyeLookDownRight",
    "eyeLookInLeft",     "eyeLookInRight",     "eyeLookOutLeft",      "eyeLookOutRight",
    "eyeLookUpLeft",     "eyeLookUpRight",     "eyeSquintLeft",       "eyeSquintRight",
    "eyeWideLeft",       "eyeWideRight",       "jawForward",          "jawLeft",
    "jawOpen",           "jawRight",           "mouthClose",          "mouthDimpleLeft",
    "mouthDimpleRight",  "mouthFrownLeft",     "mouthFrownRight",     "mouthFunnel",
    "mouthLeft",         "mouthLowerDownLeft", "mouthLowerDownRight", "mouthPressLeft",
    "mouthPressRight",   "mouthPucker",        "mouthRight",          "mouthRollLower",
    "mouthRollUpper",    "mouthShrugLower",    "mouthShrugUpper",     "mouthSmileLeft",
    "mouthSmileRight",   "mouthStretchLeft",   "mouthStretchRight",   "mouthUpperUpLeft",
    "mouthUpperUpRight", "noseSneerLeft",      "noseSneerRight",      "tongueOut"};

// One weight for each expression, 0 (rest) to 1 (as far as it goes).
class BlendshapeWeights {
public:
    constexpr float& operator[](Blendshape shape) noexcept {
        return values_[static_cast<std::size_t>(shape)];
    }
    constexpr float operator[](Blendshape shape) const noexcept {
        return values_[static_cast<std::size_t>(shape)];
    }
    constexpr std::array<float, kBlendshapeCount>& values() noexcept { return values_; }
    constexpr const std::array<float, kBlendshapeCount>& values() const noexcept { return values_; }

private:
    std::array<float, kBlendshapeCount> values_{};
};

constexpr std::optional<Blendshape> findBlendshape(std::string_view name) noexcept {
    for (std::size_t i = 0; i < kBlendshapeCount; ++i) {
        if (kBlendshapeNames[i] == name) return static_cast<Blendshape>(i);
    }
    return std::nullopt;
}

}  // namespace mimora
