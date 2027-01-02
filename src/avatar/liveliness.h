#pragma once

#include <cstdint>
#include <random>

#include "avatar/avatar.h"

namespace mimora {

// Small movements that a camera misses, and what the avatar does while there is no face. The same
// seed and the same times always give the same movements.
class Liveliness {
public:
    explicit Liveliness(std::uint32_t seed = 1) : seed_(seed) { reset(); }

    // Call for every frame, with the results of ExpressionTracker::track and seesEyes. Without a
    // face `pose` is not read: the avatar eases from its last pose to rest. It blinks by itself
    // only while `eyes` is false.
    void apply(double seconds, bool face, bool eyes, AvatarPose& pose);

    void reset();

private:
    float random(float from, float to);
    void ease(float passed, bool face, AvatarPose& pose);
    void moveEyes(double seconds, bool face, BlendshapeWeights& weights);
    void blink(double seconds, float passed, bool eyes, BlendshapeWeights& weights);
    void breathe(double seconds, float passed, bool face, AvatarPose& pose);

    std::uint32_t seed_;
    std::mt19937 generator_;
    double start_ = 0.0;
    double last_ = 0.0;
    bool started_ = false;

    AvatarPose shown_;   // without the small movements
    AvatarPose behind_;  // what is still missing from shown_ to its target
    bool face_ = false;

    double nextGlance_ = 0.0;
    cv::Vec2f glance_;  // to the character's left and up

    bool eyes_ = true;
    double nextBlink_ = 0.0;
    float lids_ = 0.0f;
    float sway_ = 1.0f;
};

}  // namespace mimora
