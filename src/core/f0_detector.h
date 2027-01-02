#pragma once

#include <cstddef>
#include <vector>

namespace mimora {

// Finds the pitch of a voice: YIN for every frame, then the smoothest path through the frames.
// Input is 16 kHz mono; the result has one value in Hz per 10 ms, or 0 where there is no pitch.
std::vector<float> detectF0(const std::vector<float>& audio16k);

constexpr std::size_t kF0Hop = 160;  // samples at 16 kHz

// Takes the small trembling and single wrong frames out of a pitch curve, and bridges gaps of up to
// 20 ms. A voice model sings every tremble, and the more so the further the voice is moved.
// Real movements, such as the melody of a sentence, stay.
void steadyF0(std::vector<float>& f0);

}  // namespace mimora
