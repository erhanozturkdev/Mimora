#pragma once

#include <filesystem>
#include <string>

#include "core/audio_processor.h"
#include "core/block_transform.h"

namespace mimora {

// Stored in every file whose voice was changed, so that it can be recognised later.
inline constexpr const char* kSyntheticComment =
    "Synthetic audio: this voice was modified by software (Mimora)";

// Both run over a file in live-sized blocks and remove the delay of the effect, so that the result
// lines up with the input. The output is 48 kHz mono. Throw std::runtime_error on file errors.
void processFile(const std::filesystem::path& input, const std::filesystem::path& output,
                 AudioProcessor& processor, const std::string& comment = {});
void processFile(const std::filesystem::path& input, const std::filesystem::path& output,
                 BlockTransform& transform, const std::string& comment = {});

}  // namespace mimora
