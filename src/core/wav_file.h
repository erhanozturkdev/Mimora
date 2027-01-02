#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace mimora {

struct AudioClip {
    unsigned sampleRate = 0;
    std::vector<float> samples;  // mono
};

// Reads a WAV, FLAC or MP3 file and mixes it down to mono. Throws std::runtime_error.
AudioClip readAudioFile(const std::filesystem::path& path);

// Writes 32-bit float mono WAV. A non-empty `comment` is stored in the file's metadata.
// Throws std::runtime_error.
void writeWavFile(const std::filesystem::path& path, const AudioClip& clip,
                  const std::string& comment = {});

// Reads that comment back; empty when there is none.
std::string readWavComment(const std::filesystem::path& path);

}  // namespace mimora
