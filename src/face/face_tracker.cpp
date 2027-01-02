#include "face/face_tracker.h"

#include <onnxruntime_cxx_api.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <opencv2/imgproc.hpp>
#include <stdexcept>
#include <utility>

#include "core/onnx_env.h"

namespace mimora {
namespace {

constexpr int kDetectorSize = 128;
constexpr int kLandmarkSize = 256;
constexpr float kMargin = 1.5f;  // the networks want some room around the face

// A square part of the picture, turned so that the eyes are level.
struct Region {
    cv::Point2f centre;
    float size = 0.0f;
    float angle = 0.0f;
};

cv::Mat cut(const cv::Mat& frame, const Region& region, int size, double scale, double offset) {
    const float step = region.size / static_cast<float>(size);
    const float c = std::cos(region.angle) * step;
    const float s = std::sin(region.angle) * step;
    const float half = static_cast<float>(size - 1) / 2.0f;
    const cv::Matx23f transform(c, -s, region.centre.x - half * (c - s),  //
                                s, c, region.centre.y - half * (s + c));
    cv::Mat part, result;
    cv::warpAffine(frame, part, transform, {size, size}, cv::INTER_LINEAR | cv::WARP_INVERSE_MAP);
    cv::cvtColor(part, part, cv::COLOR_BGR2RGB);
    part.convertTo(result, CV_32FC3, scale, offset);
    return result;
}

// The places the detector's 896 answers belong to.
std::vector<cv::Point2f> makeAnchors() {
    std::vector<cv::Point2f> anchors;
    for (const auto& [cells, each] : {std::pair{16, 2}, std::pair{8, 6}}) {
        const auto n = static_cast<float>(cells);
        for (int y = 0; y < cells; ++y) {
            for (int x = 0; x < cells; ++x) {
                const cv::Point2f p((static_cast<float>(x) + 0.5f) / n,
                                    (static_cast<float>(y) + 0.5f) / n);
                anchors.insert(anchors.end(), static_cast<std::size_t>(each), p);
            }
        }
    }
    return anchors;
}

}  // namespace

struct FaceTracker::Impl {
    Ort::Env env = makeQuietEnv();
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    Ort::Session detector{nullptr};
    Ort::Session landmarks{nullptr};
    const std::vector<cv::Point2f> anchors = makeAnchors();
    Region region;
    bool tracking = false;
    FacePoints last;

    void open(Ort::Session& session, const std::filesystem::path& path) {
        if (!std::filesystem::is_regular_file(path)) {
            throw std::runtime_error("File not found: '" + path.u8string() + "'");
        }
        Ort::SessionOptions options;
        options.SetIntraOpNumThreads(2);  // more would take them from the sound
        // The last level would turn the data around for every PRelu, which costs more than it
        // saves.
        options.SetGraphOptimizationLevel(ORT_ENABLE_EXTENDED);
        session = Ort::Session(env, path.c_str(), options);
    }

    std::vector<Ort::Value> run(Ort::Session& session, cv::Mat& image,
                                const std::array<const char*, 2>& outputs) {
        const std::array<std::int64_t, 4> shape{1, image.rows, image.cols, 3};
        const Ort::Value input = Ort::Value::CreateTensor<float>(
            memory, image.ptr<float>(), image.total() * 3, shape.data(), shape.size());
        const char* name = "input";
        return session.Run(Ort::RunOptions{nullptr}, &name, &input, 1, outputs.data(),
                           outputs.size());
    }

    bool find(const cv::Mat& frame) {
        const auto side = static_cast<float>(std::max(frame.cols, frame.rows));
        const auto part = static_cast<float>(std::min(frame.cols, frame.rows));
        const cv::Point2f middle(static_cast<float>(frame.cols) / 2.0f,
                                 static_cast<float>(frame.rows) / 2.0f);
        if (findIn(frame, middle, side)) return true;
        // In the whole picture a face far from the camera is too small to be recognised.
        const cv::Point2f along =
            frame.cols > frame.rows ? cv::Point2f(1.0f, 0.0f) : cv::Point2f(0.0f, 1.0f);
        const float room = (side - part) / 2.0f;
        for (const float place : {0.0f, -1.0f, 1.0f}) {
            if (findIn(frame, middle + along * (place * room), part)) return true;
        }
        return false;
    }

    // Looks at a square part of the picture.
    bool findIn(const cv::Mat& frame, cv::Point2f middle, float side) {
        cv::Mat input = cut(frame, {middle, side, 0.0f}, kDetectorSize, 1.0 / 127.5, -1.0);
        const auto result = run(detector, input, {"regressors", "classificators"});
        const float* scores = result[1].GetTensorData<float>();
        const auto best =
            static_cast<std::size_t>(std::max_element(scores, scores + anchors.size()) - scores);
        if (scores[best] < 0.0f) return false;  // less likely than not

        // Box centre, box size, then six points of which the first two are the eyes.
        const float* box = result[0].GetTensorData<float>() + best * 16;
        const auto place = [&](int i) {
            const cv::Point2f p(box[i] / kDetectorSize, box[i + 1] / kDetectorSize);
            return (p + anchors[best] - cv::Point2f(0.5f, 0.5f)) * side + middle;
        };
        const cv::Point2f eyes = place(6) - place(4);
        region = {place(0), std::max(box[2], box[3]) / kDetectorSize * side * kMargin,
                  std::atan2(eyes.y, eyes.x)};
        return true;
    }

    // Where the face will be looked for in the next frame.
    void follow(const FacePoints& points) {
        const cv::Point3f eyes = points[263] - points[33];
        const float angle = std::atan2(eyes.y, eyes.x);
        const float c = std::cos(angle), s = std::sin(angle);
        std::vector<cv::Point2f> level;
        for (const cv::Point3f& p : points)
            level.emplace_back(p.x * c + p.y * s, p.y * c - p.x * s);
        float left = level[0].x, right = left, top = level[0].y, bottom = top;
        for (const cv::Point2f& p : level) {
            left = std::min(left, p.x);
            right = std::max(right, p.x);
            top = std::min(top, p.y);
            bottom = std::max(bottom, p.y);
        }
        const float x = (left + right) / 2.0f, y = (top + bottom) / 2.0f;
        region = {
            {x * c - y * s, x * s + y * c}, std::max(right - left, bottom - top) * kMargin, angle};
    }

    // Holds still what hardly moves, without lagging behind what does.
    void steady(FacePoints& points) {
        if (!last.empty()) {
            const float still = region.size / kMargin * 0.02f;
            for (std::size_t i = 0; i < points.size(); ++i) {
                const cv::Point3f step = points[i] - last[i];
                points[i] =
                    last[i] + step * std::clamp(std::hypot(step.x, step.y) / still, 0.35f, 1.0f);
            }
        }
        last = points;
    }
};

FaceTracker::FaceTracker(const std::filesystem::path& folder) : impl_(std::make_unique<Impl>()) {
    impl_->open(impl_->detector, folder / "face_detector.onnx");
    impl_->open(impl_->landmarks, folder / "face_landmarks.onnx");
}

FaceTracker::~FaceTracker() = default;

void FaceTracker::reset() {
    impl_->tracking = false;
    impl_->last.clear();
}

bool FaceTracker::track(const cv::Mat& frame, FacePoints& points, FacePoints* exact) {
    Impl& d = *impl_;
    if (!d.tracking) {
        d.last.clear();
        if (!d.find(frame)) return false;
    }
    cv::Mat input = cut(frame, d.region, kLandmarkSize, 1.0 / 255.0, 0.0);
    const auto result = d.run(d.landmarks, input, {"Identity", "Identity_1"});
    if (result[1].GetTensorData<float>()[0] < 0.0f) {
        // The face moved too far, or it is gone: look over the whole picture before giving up.
        const bool followed = d.tracking;
        reset();
        return followed && track(frame, points, exact);
    }
    const float* values = result[0].GetTensorData<float>();
    const float scale = d.region.size / kLandmarkSize;
    const float c = std::cos(d.region.angle) * scale, s = std::sin(d.region.angle) * scale;
    const auto place = [&](FacePoints& to, std::size_t count) {
        to.resize(count);
        for (std::size_t i = 0; i < count; ++i) {
            const float x = values[i * 3] - kLandmarkSize / 2.0f;
            const float y = values[i * 3 + 1] - kLandmarkSize / 2.0f;
            to[i] = {d.region.centre.x + x * c - y * s, d.region.centre.y + x * s + y * c,
                     values[i * 3 + 2] * scale};
        }
    };
    place(points, FaceMesh::kPoints);
    if (exact) place(*exact, kAllPoints);
    d.follow(points);
    d.steady(points);
    d.tracking = true;
    return true;
}

}  // namespace mimora
