#pragma once

#include <array>
#include <filesystem>
#include <memory>
#include <opencv2/core.hpp>
#include <optional>

#include "face/face_tracker.h"

namespace mimora {

struct MaskMaterial {
    float gloss = 0.15f;   // strength of highlights, 0 to 1
    float relief = 1.0f;   // how deep the drawing seems to be carved
    bool faceted = false;  // flat, cut faces in place of a smooth surface
    float fur = 0.0f;      // how far hairs reach past the edge, 0 to 1
};

// A mask made ready for painting. The picture is laid out like assets/masks/template.png.
class Mask {
public:
    // `picture` is 8-bit BGRA of any size; where it is transparent the face shows.
    explicit Mask(const cv::Mat& picture, MaskMaterial material = {});

private:
    friend class MaskPainter;
    // One size after the other, each half as large as the one before.
    std::array<cv::Mat, 4> colour_;  // BGRA, already times alpha
    std::array<cv::Mat, 4> slope_;   // of the carved surface along x and y, 32-bit
    MaskMaterial material_;
};

// Keeps the upper part of a mask in one form, as a real one has: it moves with the head, but not
// with the eyelids or with the noise of single points. Around the mouth it follows the face.
class MaskForm {
public:
    FacePoints fit(const FacePoints& seen);

private:
    FacePoints form_;  // measured, in the space of FaceMesh::shape
    int measured_ = 0;
};

// Lays a mask over a face, in the light that falls on that face. For the frames of one video.
class MaskPainter {
public:
    void paint(cv::Mat& frame, const FacePoints& points, const Mask& mask);

private:
    MaskForm form_;
    std::optional<cv::Vec4f> light_;  // steadied over the frames: x, y, z and even light
};

// Paints a mask over the face in a video. The bare face never shows: for a moment without a face
// the mask stays, and after that the whole picture is blurred until there is one again.
class FaceMasker {
public:
    explicit FaceMasker(const std::filesystem::path& models) : tracker_(models) {}

    void apply(cv::Mat& frame, const Mask& mask);

private:
    FaceTracker tracker_;
    MaskPainter painter_;
    FacePoints points_;
    int missing_ = 0;  // frames since the last face
};

// Beyond recognition.
void hidePicture(cv::Mat& frame);

}  // namespace mimora
