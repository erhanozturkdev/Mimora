#include "face/face_mesh.h"

namespace mimora {
namespace {

// Written by tools/convert_face_models.py. MediaPipe, Copyright 2020 The MediaPipe Authors,
// Apache License 2.0.
#include "face/face_mesh_data.inc"

}  // namespace

const FaceMesh& FaceMesh::get() {
    static const FaceMesh mesh = [] {
        FaceMesh m;
        for (const auto& v : kVertices) {
            m.shape.emplace_back(v[0], v[1], v[2]);
            m.texture.emplace_back(v[3], v[4]);
        }
        for (const auto& t : kTriangles) m.triangles.push_back({t[0], t[1], t[2]});
        return m;
    }();
    return mesh;
}

const std::vector<int> kFaceRim = {10,  338, 297, 332, 284, 251, 389, 356, 454, 323, 361, 288,
                                   397, 365, 379, 378, 400, 377, 152, 148, 176, 149, 150, 136,
                                   172, 58,  132, 93,  234, 127, 162, 21,  54,  103, 67,  109};
const std::vector<int> kEyes[2] = {
    {33, 246, 161, 160, 159, 158, 157, 173, 133, 155, 154, 153, 145, 144, 163, 7},
    {263, 466, 388, 387, 386, 385, 384, 398, 362, 382, 381, 380, 374, 373, 390, 249}};
const std::vector<int> kBrows[2] = {{70, 63, 105, 66, 107, 55, 65, 52, 53, 46},
                                    {300, 293, 334, 296, 336, 285, 295, 282, 283, 276}};
const std::vector<int> kLips = {61,  185, 40,  39,  37,  0,  267, 269, 270, 409,
                                291, 375, 321, 405, 314, 17, 84,  181, 91,  146};

}  // namespace mimora
