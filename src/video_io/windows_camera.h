#pragma once

#include <filesystem>
#include <memory>

#include "video_io/video_devices.h"

namespace mimora {

// The virtual camera of Windows 11, for applications such as WhatsApp that do not look for
// DirectShow cameras. Other applications see it while the sink exists.
std::unique_ptr<FrameSink> createWindowsCamera();

bool supportsWindowsCamera();
bool isWindowsCameraInstalled();

constexpr const wchar_t* kWindowsCameraName = L"Mimora";
constexpr const wchar_t* kWindowsCameraFile = L"mimora_camera.dll";

}  // namespace mimora
