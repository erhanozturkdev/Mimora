#pragma once

#include <array>
#include <opencv2/core.hpp>
#include <vector>

// The light of the avatar's photo studio, computed once from formulas: a large soft box, a fill
// light, two strips behind the head and a dark room.
namespace mimora {

struct AvatarStudio {
    static constexpr int kCubeSize = 128;
    static constexpr int kCubeLevels = 7;  // each for a roughness of level / (kCubeLevels - 1)

    // [level * 6 + face], CV_16FC4. RGB is everything but the soft box; A is the soft box alone,
    // because only that one casts a shadow.
    std::vector<cv::Mat> cube;
    // Diffuse light without the soft box, as spherical harmonics; includes the 1 / pi.
    std::array<cv::Vec3f, 9> diffuse;
    cv::Vec3f keyDirection;  // towards the soft box
    float keyDiffuse = 0.0f;
    cv::Vec3f rimDirection;  // towards the brighter strip
    float rimDiffuse = 0.0f;

    // Scale and offset of a mirror's reflectivity. x: cosine to the viewer, y: roughness. CV_16FC2.
    cv::Mat reflection;
    // How light spreads under skin. x: cosine to the light, -1 to 1; y: kMaxCurvature * y is the
    // curvature. CV_16FC4.
    static constexpr float kMaxCurvature = 0.25f;  // in 1/mm
    cv::Mat skin;

    // The fine relief of skin, repeating without a seam. CV_8UC4: R and G are the slope, B is a
    // tint, A is the roughness; 128 is neutral.
    static constexpr float kPoresWidth = 40.0f;  // in mm
    cv::Mat pores;

    static const AvatarStudio& get();
};

}  // namespace mimora
