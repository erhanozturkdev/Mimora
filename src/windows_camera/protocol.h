#pragma once

#include <guiddef.h>

#include <cstddef>

// What Mimora and the camera component inside Windows agree on.
//
// The component asks for a frame by writing one byte into the pipe. Mimora answers with the next
// NV12 frame, or with the last one again when no new frame comes within kFrameWaitMs.
namespace mimora::windows_camera {

// {6F0B1B7E-3C52-4E0B-9C0D-5D2B8A1F47C3}
inline constexpr GUID kClassId = {
    0x6f0b1b7e, 0x3c52, 0x4e0b, {0x9c, 0x0d, 0x5d, 0x2b, 0x8a, 0x1f, 0x47, 0xc3}};
inline constexpr wchar_t kClassIdText[] = L"{6F0B1B7E-3C52-4E0B-9C0D-5D2B8A1F47C3}";
inline constexpr wchar_t kClassKey[] =
    L"SOFTWARE\\Classes\\CLSID\\{6F0B1B7E-3C52-4E0B-9C0D-5D2B8A1F47C3}";

inline constexpr wchar_t kPipeName[] = L"\\\\.\\pipe\\Mimora.Camera.1";
// Tests use their own pipe, so that they never meet a running Mimora.
inline constexpr wchar_t kPipeVariable[] = L"MIMORA_CAMERA_PIPE";

// Raise it when the pipe changes; an older component is then installed again.
inline constexpr unsigned kVersion = 1;

inline constexpr unsigned kWidth = 1280;
inline constexpr unsigned kHeight = 720;
inline constexpr unsigned kFps = 30;
inline constexpr std::size_t kFrameBytes = std::size_t{kWidth} * kHeight * 3 / 2;
inline constexpr unsigned kFrameWaitMs = 100;

}  // namespace mimora::windows_camera
