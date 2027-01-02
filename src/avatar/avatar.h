#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <opencv2/core.hpp>
#include <optional>
#include <string>
#include <vector>

#include "avatar/blendshapes.h"

// What passes between the parts of the avatar: tracker -> pose -> renderer <- model.
// Model space is that of glTF: metres, right-handed, x to the character's left, y up, and the face
// looks along +z.
namespace mimora {

// How the face is held in one frame.
struct AvatarPose {
    BlendshapeWeights weights;
    cv::Matx33f rotation = cv::Matx33f::eye();  // of the head, in model space
    // Of the head's middle against the picture's, in head heights; z is towards the camera.
    cv::Vec3f position{0.0f, 0.0f, 0.0f};
};

struct AvatarVertex {
    cv::Vec3f position;
    cv::Vec3f normal;
    cv::Vec4f tangent;  // w is the direction of the bitangent, 0 where the file has no tangents
    cv::Vec2f texture;
    float head = 1.0f;  // how much it turns with the head: 1 on the face, 0 on the shoulders
};

// Moves the vertices by weight * delta. Empty normals mean that they are not moved.
struct AvatarMorph {
    std::string name;                  // as in the file
    std::optional<Blendshape> shape;   // none: the renderer leaves it at rest
    std::vector<cv::Vec3f> positions;  // one for each vertex
    std::vector<cv::Vec3f> normals;
};

// Drawn: a cartoon whose pictures already hold their light; it only gets a hint of the room's.
enum class AvatarSurface { Plain, Skin, Eye, Hair, Drawn };

struct AvatarMaterial {
    AvatarSurface surface = AvatarSurface::Plain;
    cv::Vec4f colour{1.0f, 1.0f, 1.0f, 1.0f};  // linear, multiplies the picture
    float metallic = 0.0f;
    float roughness = 0.6f;
    float alphaCutoff = 0.0f;  // above 0: cut out where the picture is more transparent
    bool blended = false;      // drawn last, from back to front
    bool doubleSided = false;
    // 8-bit BGRA pictures; empty where the file has none.
    cv::Mat colourMap;
    cv::Mat normalMap;
    cv::Mat roughnessMap;  // glTF: green is roughness, blue is metallic
};

struct AvatarMesh {
    std::vector<AvatarVertex> vertices;
    std::vector<std::uint32_t> triangles;  // three each, counter-clockwise in front
    std::vector<AvatarMorph> morphs;
    std::size_t material = 0;
    // Turns with the head. Shoulders and clothes do not.
    bool followsHead = true;
    // An eye that has no morph targets for looking around is turned about this point.
    std::optional<cv::Vec3f> eyeCentre;
    bool leftEye = false;
};

struct AvatarModel {
    std::vector<AvatarMesh> meshes;  // all placed in model space, node transforms applied
    std::vector<AvatarMaterial> materials;
    cv::Vec3f neck{0.0f, 0.0f, 0.0f};  // the head turns about this point
    cv::Vec3f headCentre{0.0f, 0.0f, 0.0f};
    float headHeight = 0.24f;
};

}  // namespace mimora
