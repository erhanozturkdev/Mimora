#pragma once

#include <cmath>
#include <opencv2/core.hpp>
#include <opencv2/core/quaternion.hpp>

#include "avatar/one_euro_filter.h"

namespace mimora {

// The turn from no rotation (share 0) to `rotation` (share 1), the short way round.
inline cv::Quatf partOf(cv::Quatf rotation, float share) {
    if (rotation.w < 0.0f) rotation = -rotation;
    const cv::Vec3f axis(rotation.x, rotation.y, rotation.z);
    const auto length = static_cast<float>(cv::norm(axis));
    if (length < 1e-7f) return {1.0f, 0.0f, 0.0f, 0.0f};
    const float half = std::atan2(length, rotation.w) * share;
    const cv::Vec3f part = axis * (std::sin(half) / length);
    return {std::cos(half), part[0], part[1], part[2]};
}

inline float angleOf(const cv::Quatf& rotation) {
    return 2.0f * std::atan2(std::hypot(rotation.x, rotation.y, rotation.z), std::abs(rotation.w));
}

// The One Euro filter along the arc between two rotations. Its options count in radians.
class RotationFilter {
public:
    explicit RotationFilter(OneEuroOptions options = {}) noexcept : options_(options) {}

    cv::Matx33f operator()(const cv::Matx33f& rotation, float seconds) {
        const cv::Quatf target = cv::Quatf::createFromRotMat(rotation).normalize();
        if (!started_) {
            started_ = true;
            speed_ = {};
            value_ = target;
        } else if (seconds > 0.0f) {
            const cv::Quatf step = target * value_.conjugate();
            // The speed keeps its direction, so that trembling to and fro cancels out.
            const cv::Quatf whole = partOf(step, 1.0f);
            const float sine = std::hypot(whole.x, whole.y, whole.z);
            const cv::Vec3f speed = cv::Vec3f(whole.x, whole.y, whole.z) *
                                    (sine > 1e-7f ? angleOf(whole) / sine / seconds : 0.0f);
            speed_ += share(options_.derivativeCutoff, seconds) * (speed - speed_);
            const float cutoff =
                options_.minCutoff + options_.beta * static_cast<float>(cv::norm(speed_));
            value_ = (partOf(step, share(cutoff, seconds)) * value_).normalize();
        }
        return value_.toRotMat3x3(cv::QUAT_ASSUME_UNIT);
    }

    void reset() noexcept { started_ = false; }

private:
    static float share(float cutoff, float seconds) noexcept {
        const float r = 6.2831853f * cutoff * seconds;
        return r / (r + 1.0f);
    }

    OneEuroOptions options_;
    bool started_ = false;
    cv::Quatf value_;
    cv::Vec3f speed_;
};

}  // namespace mimora
