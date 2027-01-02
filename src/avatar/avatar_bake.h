#pragma once

#include <vector>

#include "avatar/avatar.h"

namespace mimora {

// What the renderer knows about the place of a vertex in the resting model.
struct AvatarDetail {
    float curvature = 0.0f;   // 1 / radius, in 1/mm on a head of natural size
    float thickness = 50.0f;  // through to the other side, in mm on a head of natural size
    float occlusion = 1.0f;   // the part of its surroundings that is open, 0 to 1
};

// One list for each mesh. Traces rays, so it takes a moment (0.1 to 1 s) and all processor cores.
std::vector<std::vector<AvatarDetail>> bakeAvatar(const AvatarModel& model);

}  // namespace mimora
