#pragma once

#include <filesystem>

#include "avatar/avatar.h"

namespace mimora {

// Reads a character from a .glb or .vrm file and makes it ready for the renderer: arms lowered,
// everything below the chest cut off, expressions matched. Throws std::runtime_error when the file
// is damaged, needs a decoder that Mimora lacks, or has none of the expressions.
AvatarModel loadAvatar(const std::filesystem::path& file);

}  // namespace mimora
