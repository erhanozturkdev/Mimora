#pragma once

#include <string>
#include <vector>

namespace mimora {

struct AudioDevice {
    std::string name;  // UTF-8
    std::string id;    // opaque backend identifier
    bool isDefault = false;
};

// True for either end of VB-Cable ("CABLE Input" for playback, "CABLE Output" for recording).
bool isVirtualCable(const AudioDevice& device);

// Index of the microphone to preselect, or -1. Never picks VB-Cable: that would be a feedback loop.
int preferredInput(const std::vector<AudioDevice>& inputs);

// Index of VB-Cable's playback end, or -1 when VB-Cable is not installed.
int preferredOutput(const std::vector<AudioDevice>& outputs);

}  // namespace mimora
