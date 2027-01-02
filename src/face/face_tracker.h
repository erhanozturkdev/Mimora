#pragma once

#include <filesystem>
#include <memory>
#include <opencv2/core.hpp>

#include "face/face_mesh.h"

namespace mimora {

// Finds one face and follows its points from frame to frame, on the processor.
class FaceTracker {
public:
    // `folder` holds face_detector.onnx and face_landmarks.onnx. Throws std::runtime_error.
    explicit FaceTracker(const std::filesystem::path& folder);
    ~FaceTracker();

    static constexpr std::size_t kAllPoints = FaceMesh::kPoints + 10;

    // 8-bit BGR. Returns false when there is no face. `exact` receives the points as they were
    // measured, not held still, and after those of the mesh five for each iris: its middle and
    // its edge, first of the eye that is on the left in the picture.
    bool track(const cv::Mat& frame, FacePoints& points, FacePoints* exact = nullptr);

    void reset();  // the next frame has nothing to do with the last one

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mimora
