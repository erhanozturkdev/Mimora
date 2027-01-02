#pragma once

#include <filesystem>
#include <memory>
#include <opencv2/core.hpp>

#include "avatar/avatar.h"
#include "face/face_mesh.h"

namespace mimora {

// The camera that positions are measured with. A renderer with the same upright angle of view, its
// camera kRestDistance head heights in front of the origin, draws the head as large as it is in
// the picture.
inline constexpr float kCameraView = 0.7854f;  // radians; that of a usual webcam, 45 degrees
inline constexpr float kRestDistance = 2.7f;

struct HeadPlace {
    cv::Matx33f rotation;
    cv::Vec3f position;
};

// Lays the average face over the measured points, by those that expressions move the least.
HeadPlace placeHead(const FacePoints& points, cv::Size picture);

// Reads the expression and the attitude of one face from a video, on the processor.
//
// "Left" is the left of the person, as in ARKit and in MediaPipe: the eye that is on the right in
// a picture that is not mirrored. VideoEngine mirrors its picture only after this step, so frames
// arrive as the camera sees them and a mirrored preview mirrors the avatar along with the rest.
// In a mirrored frame the avatar would do what the frame shows, with the sides exchanged.
class ExpressionTracker {
public:
    // `folder` holds the files of FaceTracker and face_blendshapes.onnx. Throws std::runtime_error.
    explicit ExpressionTracker(const std::filesystem::path& folder);
    ~ExpressionTracker();

    // 8-bit BGR, taken at `seconds` of a clock that never goes back. Returns false and leaves
    // `pose` alone when there is no face.
    bool track(const cv::Mat& bgr, double seconds, AvatarPose& pose);

    // Whether the last frame showed the eyes well enough to tell when they close.
    bool seesEyes() const noexcept;

    // The first second with a face counts as its rest, and so does the second after this call.
    void calibrate();

    void reset();  // the next frame has nothing to do with the last one; the rest is kept

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mimora
