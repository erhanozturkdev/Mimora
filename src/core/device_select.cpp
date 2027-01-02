#include "core/device_select.h"

namespace mimora {
namespace {

bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

}  // namespace

bool isVirtualCable(const AudioDevice& device) {
    // Users can rename the endpoint, but the driver name in parentheses stays.
    return contains(device.name, "CABLE Input") || contains(device.name, "CABLE Output") ||
           contains(device.name, "VB-Audio Virtual Cable");
}

int preferredInput(const std::vector<AudioDevice>& inputs) {
    int first = -1;
    for (std::size_t i = 0; i < inputs.size(); ++i) {
        if (isVirtualCable(inputs[i])) continue;
        if (inputs[i].isDefault) return static_cast<int>(i);
        if (first < 0) first = static_cast<int>(i);
    }
    return first;
}

int preferredOutput(const std::vector<AudioDevice>& outputs) {
    // Windows may name the usual end after its own language, such as "Głośniki". The driver has a
    // second end for 16 channels, which is only the last resort.
    int translated = -1;
    int wide = -1;
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        if (contains(outputs[i].name, "CABLE Input")) return static_cast<int>(i);
        if (!isVirtualCable(outputs[i])) continue;
        int& found = contains(outputs[i].name, "CABLE In 16") ? wide : translated;
        if (found < 0) found = static_cast<int>(i);
    }
    return translated >= 0 ? translated : wide;
}

}  // namespace mimora
