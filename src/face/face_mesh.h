#pragma once

#include <array>
#include <opencv2/core.hpp>
#include <vector>

namespace mimora {

// A place in the picture; z grows away from the camera, in pixels as well.
using FacePoints = std::vector<cv::Point3f>;

// The fixed net between the points of a face, from MediaPipe's canonical face model.
struct FaceMesh {
    static constexpr std::size_t kPoints = 468;

    FacePoints shape;                           // an average face, in centimetres
    std::vector<cv::Point2f> texture;           // place of each point in a mask picture, 0 to 1
    std::vector<std::array<int, 3>> triangles;  // their front is towards the camera

    static const FaceMesh& get();
};

// Points around the whole face, one eye, one brow or the lips.
extern const std::vector<int> kFaceRim;
extern const std::vector<int> kEyes[2];
extern const std::vector<int> kBrows[2];
extern const std::vector<int> kLips;

}  // namespace mimora
