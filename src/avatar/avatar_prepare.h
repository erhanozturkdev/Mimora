#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "avatar/avatar.h"

// What a loader does with a model after reading it. The usual order is: guessPart and
// matchMorphs, completeNormals, placeHead, placeEyes.
namespace mimora {

// Finds the expression that a morph target is named after. Understands ARKit's own names with a
// prefix ("blendShape1.jawOpen"), with underscores or spaces, in any case, and with the side
// written as Left, _L, .L or L_. An expression without sides that a file splits into two halves,
// such as browInnerUp_L, belongs to the whole one.
std::optional<Blendshape> matchBlendshape(std::string_view name);

// Sets AvatarMorph::shape everywhere and returns how many different expressions the model has.
std::size_t matchMorphs(AvatarModel& model);

enum class AvatarPart { Other, Skin, Eye, Hair, Teeth };

// From the names in the file. The material's name counts more, because one mesh is often called
// after the whole character.
AvatarPart guessPart(std::string_view meshName, std::string_view materialName);
AvatarSurface surfaceOf(AvatarPart part) noexcept;

// For each vertex, the first vertex at the same place. Files repeat vertices along the seams of
// their pictures.
std::vector<std::uint32_t> weldVertices(const std::vector<AvatarVertex>& vertices);

// Computes the normals that are missing, and those of the morph targets that move something.
void completeNormals(AvatarModel& model);

// The mesh with the most expressions; the first skin where there are none.
std::optional<std::size_t> findHeadMesh(const AvatarModel& model);

// Sets headCentre, headHeight and neck. The mesh may include the neck, the shoulders or a whole
// body. Throws std::runtime_error when it is empty or flat.
void placeHead(AvatarModel& model, std::size_t headMesh);

// Sets eyeCentre and leftEye of every mesh with an eye's material. A mesh with both eyes is split
// into two. Needs headCentre.
void placeEyes(AvatarModel& model);

}  // namespace mimora
