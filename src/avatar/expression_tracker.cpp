#include "avatar/expression_tracker.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

#include "avatar/one_euro_filter.h"
#include "avatar/rotation_filter.h"
#include "core/onnx_env.h"
#include "face/face_tracker.h"

namespace mimora {
namespace {

// Tuned at 30 frames a second: a blink keeps 97% of its depth and is under 10 ms late.
constexpr OneEuroOptions kWeightFilter{1.0f, 3.0f, 6.0f};
constexpr OneEuroOptions kPlaceFilter{0.7f, 6.0f, 3.0f};

constexpr double kRestSeconds = 1.0;
constexpr std::size_t kRestFrames = 10;
constexpr float kMostRest = 0.7f;    // a face that seems to rest further than this does not rest
constexpr float kClosedEye = 0.75f;  // the network seldom goes further, even for a shut eye
constexpr float kLongestGap = 0.5f;  // seconds; what was before says nothing about now

constexpr float kCmPerHead = 24.0f;
const cv::Vec3d kHeadMiddle(0.0, -2.6, 1.0);  // between crown and chin, in FaceMesh's shape

// Points and weights by which MediaPipe places its own face model (geometry_pipeline_metadata).
constexpr std::pair<int, double> kSteadyPoints[] = {
    {4, 0.0709},   {6, 0.0321},   {10, 0.0084},  {33, 0.0587},  {54, 0.0077},  {67, 0.0091},
    {117, 0.0098}, {119, 0.0146}, {121, 0.0186}, {127, 0.0052}, {129, 0.1206}, {132, 0.0056},
    {133, 0.0533}, {136, 0.0669}, {143, 0.0148}, {147, 0.0143}, {198, 0.0255}, {205, 0.0473},
    {263, 0.0587}, {284, 0.0077}, {297, 0.0091}, {346, 0.0098}, {348, 0.0146}, {350, 0.0186},
    {356, 0.0052}, {358, 0.1206}, {361, 0.0056}, {362, 0.0533}, {365, 0.0669}, {372, 0.0148},
    {376, 0.0143}, {420, 0.0255}, {425, 0.0473}};

// From here to the output names: MediaPipe's face_blendshapes_graph.cc, Apache License 2.0.
constexpr std::array<int, 146> kNetworkPoints{
    0,   1,   4,   5,   6,   7,   8,   10,  13,  14,  17,  21,  33,  37,  39,  40,  46,  52,  53,
    54,  55,  58,  61,  63,  65,  66,  67,  70,  78,  80,  81,  82,  84,  87,  88,  91,  93,  95,
    103, 105, 107, 109, 127, 132, 133, 136, 144, 145, 146, 148, 149, 150, 152, 153, 154, 155, 157,
    158, 159, 160, 161, 162, 163, 168, 172, 173, 176, 178, 181, 185, 191, 195, 197, 234, 246, 249,
    251, 263, 267, 269, 270, 276, 282, 283, 284, 285, 288, 291, 293, 295, 296, 297, 300, 308, 310,
    311, 312, 314, 317, 318, 321, 323, 324, 332, 334, 336, 338, 356, 361, 362, 365, 373, 374, 375,
    377, 378, 379, 380, 381, 382, 384, 385, 386, 387, 388, 389, 390, 397, 398, 400, 402, 405, 409,
    415, 454, 466, 468, 469, 470, 471, 472, 473, 474, 475, 476, 477};

constexpr std::array<std::string_view, 52> kNetworkNames{
    "_neutral",         "browDownLeft",      "browDownRight",      "browInnerUp",
    "browOuterUpLeft",  "browOuterUpRight",  "cheekPuff",          "cheekSquintLeft",
    "cheekSquintRight", "eyeBlinkLeft",      "eyeBlinkRight",      "eyeLookDownLeft",
    "eyeLookDownRight", "eyeLookInLeft",     "eyeLookInRight",     "eyeLookOutLeft",
    "eyeLookOutRight",  "eyeLookUpLeft",     "eyeLookUpRight",     "eyeSquintLeft",
    "eyeSquintRight",   "eyeWideLeft",       "eyeWideRight",       "jawForward",
    "jawLeft",          "jawOpen",           "jawRight",           "mouthClose",
    "mouthDimpleLeft",  "mouthDimpleRight",  "mouthFrownLeft",     "mouthFrownRight",
    "mouthFunnel",      "mouthLeft",         "mouthLowerDownLeft", "mouthLowerDownRight",
    "mouthPressLeft",   "mouthPressRight",   "mouthPucker",        "mouthRight",
    "mouthRollLower",   "mouthRollUpper",    "mouthShrugLower",    "mouthShrugUpper",
    "mouthSmileLeft",   "mouthSmileRight",   "mouthStretchLeft",   "mouthStretchRight",
    "mouthUpperUpLeft", "mouthUpperUpRight", "noseSneerLeft",      "noseSneerRight"};

constexpr bool allNamesAreKnown() {
    for (std::size_t i = 1; i < kNetworkNames.size(); ++i) {
        if (!findBlendshape(kNetworkNames[i])) return false;
    }
    return true;
}
static_assert(allNamesAreKnown());

struct Fit {
    cv::Matx33d rotation;
    double scale = 1.0;
    cv::Vec3d offset;
};

// The turn, size and place that bring FaceMesh's shape closest to the points (Umeyama, 1991).
template <typename Points>
Fit fitShape(const Points& measured) {
    const FacePoints& shape = FaceMesh::get().shape;
    double total = 0.0;
    cv::Vec3d from, to;
    for (std::size_t i = 0; i < measured.size(); ++i) {
        const auto& [point, weight] = kSteadyPoints[i];
        from += weight * cv::Vec3d(cv::Point3d(shape[static_cast<std::size_t>(point)]));
        to += weight * measured[i];
        total += weight;
    }
    from *= 1.0 / total;
    to *= 1.0 / total;
    cv::Matx33d together = cv::Matx33d::zeros();
    double spread = 0.0;
    for (std::size_t i = 0; i < measured.size(); ++i) {
        const auto& [point, weight] = kSteadyPoints[i];
        const cv::Vec3d a = cv::Vec3d(cv::Point3d(shape[static_cast<std::size_t>(point)])) - from;
        together += weight * (measured[i] - to) * a.t();
        spread += weight * a.dot(a);
    }
    cv::Matx31d w;
    cv::Matx33d u, vt;
    cv::SVD::compute(together, w, u, vt);
    // Never a mirror image.
    const double side = cv::determinant(u * vt) < 0.0 ? -1.0 : 1.0;
    Fit fit;
    fit.rotation = u * cv::Matx33d::diag({1.0, 1.0, side}) * vt;
    fit.scale = (w(0) + w(1) + side * w(2)) / spread;
    fit.offset = to - fit.scale * (fit.rotation * from);
    return fit;
}

}  // namespace

HeadPlace placeHead(const FacePoints& points, cv::Size picture) {
    const double focal = picture.height / 2.0 / std::tan(kCameraView / 2.0);
    const cv::Vec3d middle(picture.width / 2.0, picture.height / 2.0, 0.0);
    std::array<cv::Vec3d, std::size(kSteadyPoints)> flat, solid;
    for (std::size_t i = 0; i < flat.size(); ++i) {
        const cv::Point3f& p = points[static_cast<std::size_t>(kSteadyPoints[i].first)];
        flat[i] = cv::Vec3d(p.x, p.y, p.z) - middle;
    }
    // The points are pixels, all as if they were equally far away. Knowing roughly how far that
    // is, they can be put back on their rays from the camera, which tells the distance better.
    Fit fit = fitShape(flat);
    double distance = focal / std::max(fit.scale, 1e-6);
    double depth = fit.offset[2];
    for (int i = 0; i < 10; ++i) {
        const double pixelsPerCm = focal / distance;
        for (std::size_t k = 0; k < flat.size(); ++k) {
            const double z = distance + (flat[k][2] - depth) / pixelsPerCm;
            solid[k] = {flat[k][0] * z / focal, flat[k][1] * z / focal, z};
        }
        fit = fitShape(solid);
        depth += (fit.offset[2] - distance) * pixelsPerCm;
        distance = std::clamp(fit.offset[2] / std::max(fit.scale, 1e-6), 1.0, 1e6);
    }
    // Pictures have y downwards and z away from the camera; model space has neither.
    const cv::Matx33d flip = cv::Matx33d::diag({1.0, -1.0, -1.0});
    const cv::Vec3d head =
        flip * (fit.offset * (1.0 / fit.scale) + fit.rotation * kHeadMiddle) * (1.0 / kCmPerHead);
    return {cv::Matx33f(flip * fit.rotation * flip),
            {static_cast<float>(head[0]), static_cast<float>(head[1]),
             static_cast<float>(head[2]) + kRestDistance}};
}

struct ExpressionTracker::Impl {
    explicit Impl(const std::filesystem::path& folder) : face(folder) {
        const std::filesystem::path path = folder / "face_blendshapes.onnx";
        if (!std::filesystem::is_regular_file(path)) {
            throw std::runtime_error("File not found: '" + path.u8string() + "'");
        }
        Ort::SessionOptions options;
        options.SetIntraOpNumThreads(2);
        options.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
        network = Ort::Session(env, path.c_str(), options);
    }

    FaceTracker face;
    Ort::Env env = makeQuietEnv();
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Session network{nullptr};
    FacePoints steady, points;

    bool eyes = false;
    double last = 0.0;  // when there was a face
    bool followed = false;
    OneEuroFilters<kBlendshapeCount> weightFilter{kWeightFilter};
    OneEuroFilters<3> positionFilter{kPlaceFilter};
    RotationFilter rotationFilter{kPlaceFilter};

    bool resting = true;  // the rest is being measured
    double restTime = 0.0;
    std::vector<BlendshapeWeights> restFrames;
    BlendshapeWeights rest;

    void forget() {
        followed = false;
        weightFilter.reset();
        positionFilter.reset();
        rotationFilter.reset();
    }

    BlendshapeWeights readExpression() {
        std::array<float, kNetworkPoints.size() * 2> input;
        for (std::size_t i = 0; i < kNetworkPoints.size(); ++i) {
            const cv::Point3f& p = points[static_cast<std::size_t>(kNetworkPoints[i])];
            input[i * 2] = p.x;
            input[i * 2 + 1] = p.y;
        }
        const std::array<std::int64_t, 3> shape{1, kNetworkPoints.size(), 2};
        const Ort::Value value = Ort::Value::CreateTensor<float>(memory, input.data(), input.size(),
                                                                 shape.data(), shape.size());
        const char* in = "input";
        const char* out = "StatefulPartitionedCall:0";
        const auto result = network.Run(Ort::RunOptions{nullptr}, &in, &value, 1, &out, 1);
        const float* found = result[0].GetTensorData<float>();
        BlendshapeWeights weights;
        for (std::size_t i = 1; i < kNetworkNames.size(); ++i) {
            weights[*findBlendshape(kNetworkNames[i])] = found[i];
        }
        return weights;
    }

    // The middle value of each weight, which a blink or a word does not disturb.
    void measureRest(const BlendshapeWeights& weights, float seconds) {
        restFrames.push_back(weights);
        restTime += seconds;
        std::vector<float> sorted(restFrames.size());
        const auto middle = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2);
        for (std::size_t i = 0; i < kBlendshapeCount; ++i) {
            for (std::size_t k = 0; k < sorted.size(); ++k) sorted[k] = restFrames[k].values()[i];
            std::nth_element(sorted.begin(), middle, sorted.end());
            rest.values()[i] = std::min(*middle, kMostRest);
        }
        if (restTime >= kRestSeconds && restFrames.size() >= kRestFrames) {
            resting = false;
            restFrames.clear();
        }
    }

    void subtractRest(BlendshapeWeights& weights) const {
        for (std::size_t i = 0; i < kBlendshapeCount; ++i) {
            const auto shape = static_cast<Blendshape>(i);
            const bool blink =
                shape == Blendshape::EyeBlinkLeft || shape == Blendshape::EyeBlinkRight;
            const float most = blink ? std::max(kClosedEye, rest[shape] + 0.2f) : 1.0f;
            weights[shape] =
                std::clamp((weights[shape] - rest[shape]) / (most - rest[shape]), 0.0f, 1.0f);
        }
    }
};

ExpressionTracker::ExpressionTracker(const std::filesystem::path& folder)
    : impl_(std::make_unique<Impl>(folder)) {}

ExpressionTracker::~ExpressionTracker() = default;

bool ExpressionTracker::seesEyes() const noexcept { return impl_->eyes; }

void ExpressionTracker::calibrate() {
    impl_->resting = true;
    impl_->restTime = 0.0;
    impl_->restFrames.clear();
}

void ExpressionTracker::reset() {
    impl_->face.reset();
    impl_->eyes = false;
    impl_->forget();
}

bool ExpressionTracker::track(const cv::Mat& bgr, double seconds, AvatarPose& pose) {
    Impl& d = *impl_;
    if (!d.face.track(bgr, d.steady, &d.points)) {
        d.eyes = false;
        d.forget();
        return false;
    }
    auto passed = d.followed ? static_cast<float>(seconds - d.last) : 0.0f;
    if (passed > kLongestGap) {
        d.forget();
        passed = 0.0f;
    }
    d.last = seconds;
    d.followed = true;

    const HeadPlace head = placeHead(d.points, bgr.size());
    // Where the face looks: to the person's left, and up.
    const float aside = head.rotation(0, 2);
    const float up = head.rotation(1, 2);
    BlendshapeWeights weights = d.readExpression();
    if (d.resting && std::abs(aside) < 0.4f && std::abs(up) < 0.5f) d.measureRest(weights, passed);
    d.subtractRest(weights);

    // The nose hides the far eye of a turned head, and a lowered head hides both.
    float& left = weights[Blendshape::EyeBlinkLeft];
    float& right = weights[Blendshape::EyeBlinkRight];
    if (aside > 0.5f) left = right;
    if (aside < -0.5f) right = left;
    d.eyes = std::abs(aside) < 0.85f && std::abs(up) < 0.6f;
    if (!d.eyes) left = right = 0.0f;

    d.weightFilter.apply(weights.values(), passed);
    pose.weights = weights;
    pose.rotation = d.rotationFilter(head.rotation, passed);
    std::array<float, 3> position{head.position[0], head.position[1], head.position[2]};
    d.positionFilter.apply(position, passed);
    pose.position = {position[0], position[1], position[2]};
    return true;
}

}  // namespace mimora
