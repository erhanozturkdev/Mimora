#include "avatar/liveliness.h"

#include <algorithm>
#include <cmath>

#include "avatar/rotation_filter.h"

namespace mimora {
namespace {

constexpr float kLongestGap = 1.0f;  // seconds; a longer pause starts anew

// How quickly the avatar goes to rest, and how quickly it is back with the face. In seconds.
constexpr float kToRest = 0.35f;
constexpr float kToFace = 0.12f;

constexpr float kClosing = 0.08f;
constexpr float kClosed = 0.04f;
constexpr float kOpening = 0.16f;

void addTo(float& weight, float amount) { weight = std::clamp(weight + amount, 0.0f, 1.0f); }

}  // namespace

void Liveliness::reset() {
    generator_.seed(seed_);
    started_ = false;
    shown_ = {};
    behind_ = {};
    face_ = false;
    glance_ = {};
    eyes_ = true;
    lids_ = 0.0f;
    sway_ = 1.0f;
}

// The standard library's distributions differ between compilers.
float Liveliness::random(float from, float to) {
    return from + (to - from) * static_cast<float>(generator_() / 4294967296.0);
}

void Liveliness::apply(double seconds, bool face, bool eyes, AvatarPose& pose) {
    if (started_ && (seconds < last_ || seconds - last_ > kLongestGap)) reset();
    if (!started_) {
        started_ = true;
        start_ = last_ = seconds;
        face_ = face;
        if (face) shown_ = pose;
        nextGlance_ = seconds + random(0.3f, 1.0f);
    }
    const auto passed = static_cast<float>(seconds - last_);
    last_ = seconds;

    ease(passed, face, pose);
    moveEyes(seconds, face, pose.weights);
    blink(seconds, passed, face && eyes, pose.weights);
    breathe(seconds, passed, face, pose);
}

// Where the target changes, the distance to it is kept and then fades: the movement never jumps,
// and once it has faded the avatar follows the face without being late.
void Liveliness::ease(float passed, bool face, AvatarPose& pose) {
    if (!face) pose = {};
    const cv::Quatf target = cv::Quatf::createFromRotMat(pose.rotation);
    if (face != face_) {
        face_ = face;
        for (std::size_t i = 0; i < kBlendshapeCount; ++i) {
            behind_.weights.values()[i] = shown_.weights.values()[i] - pose.weights.values()[i];
        }
        behind_.position = shown_.position - pose.position;
        behind_.rotation = shown_.rotation * pose.rotation.t();
    }
    const float left = std::exp(-passed / (face ? kToFace : kToRest));
    for (std::size_t i = 0; i < kBlendshapeCount; ++i) {
        float& missing = behind_.weights.values()[i];
        missing *= left;
        addTo(pose.weights.values()[i], missing);
    }
    behind_.position *= left;
    pose.position += behind_.position;
    const cv::Quatf turn = partOf(cv::Quatf::createFromRotMat(behind_.rotation), left);
    behind_.rotation = turn.toRotMat3x3();
    pose.rotation = (turn * target).normalize().toRotMat3x3();
    shown_ = pose;
}

void Liveliness::moveEyes(double seconds, bool face, BlendshapeWeights& weights) {
    while (seconds >= nextGlance_) {
        // The camera sees where the eyes look, so only what is too small for it is added.
        const float reach = face ? 0.03f : 0.12f;
        glance_ = {random(-reach, reach), random(-reach, reach) * 0.6f};
        nextGlance_ += face ? random(0.3f, 1.2f) : random(0.7f, 2.5f);
    }
    // Eyes jump from one place to the next within a frame, so nothing is smoothed.
    const float aside = std::abs(glance_[0]), upright = std::abs(glance_[1]);
    const bool left = glance_[0] > 0.0f, up = glance_[1] > 0.0f;
    addTo(weights[left ? Blendshape::EyeLookOutLeft : Blendshape::EyeLookInLeft], aside);
    addTo(weights[left ? Blendshape::EyeLookInRight : Blendshape::EyeLookOutRight], aside);
    addTo(weights[up ? Blendshape::EyeLookUpLeft : Blendshape::EyeLookDownLeft], upright);
    addTo(weights[up ? Blendshape::EyeLookUpRight : Blendshape::EyeLookDownRight], upright);
}

void Liveliness::blink(double seconds, float passed, bool eyes, BlendshapeWeights& weights) {
    if (eyes_ && !eyes) nextBlink_ = seconds + random(1.0f, 3.0f);
    eyes_ = eyes;
    float lids = 0.0f;
    if (!eyes) {
        while (seconds >= nextBlink_ + kClosing + kClosed + kOpening) {
            nextBlink_ += random(2.0f, 6.0f);
        }
        const auto t = static_cast<float>(seconds - nextBlink_);
        const float open = t < kClosing ? 1.0f - t / kClosing : (t - kClosing - kClosed) / kOpening;
        lids = std::clamp(1.0f - open, 0.0f, 1.0f);
    }
    // Lids that are down when the eyes are seen again open at their usual speed.
    lids_ = std::max(lids, lids_ - passed / kOpening);
    for (const Blendshape shape : {Blendshape::EyeBlinkLeft, Blendshape::EyeBlinkRight}) {
        weights[shape] = std::max(weights[shape], lids_);
    }
}

void Liveliness::breathe(double seconds, float passed, bool face, AvatarPose& pose) {
    // The camera sees most of it when there is a face.
    sway_ += (1.0f - std::exp(-passed / 0.5f)) * ((face ? 0.3f : 1.0f) - sway_);
    const double t = seconds - start_;
    const auto breath = static_cast<float>(std::sin(t * 1.6));  // one in four seconds
    const auto drift = static_cast<float>(std::sin(t * 0.53) + 0.6 * std::sin(t * 0.83 + 1.0));
    pose.position[1] += 0.006f * sway_ * breath;
    const cv::Quatf turn(1.0f, -0.004f * sway_ * breath, 0.006f * sway_ * drift,
                         0.003f * sway_ * drift);
    pose.rotation = turn.normalize().toRotMat3x3() * pose.rotation;
}

}  // namespace mimora
