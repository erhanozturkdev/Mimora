#pragma once

#include <filesystem>
#include <memory>
#include <opencv2/core.hpp>
#include <string>
#include <vector>

namespace mimora {

class FrameSource {
public:
    virtual ~FrameSource() = default;
    // Waits for the next 8-bit BGR frame. Returns false when the source has stopped.
    virtual bool read(cv::Mat& frame) = 0;
};

class FrameSink {
public:
    virtual ~FrameSink() = default;
    // 8-bit BGR, always the size the sink was created with.
    virtual void send(const cv::Mat& frame) = 0;
};

struct CameraDevice {
    std::string name;  // UTF-8
    int index = 0;
};

// Real cameras only; Mimora's own virtual camera is left out.
std::vector<CameraDevice> listCameras();

// Throws std::runtime_error when the camera cannot be opened. Use it from one thread only.
std::unique_ptr<FrameSource> openCamera(int index, cv::Size size, double fps);

// A moving test image at a fixed rate, for use without a camera.
std::unique_ptr<FrameSource> createTestPattern(cv::Size size, double fps);

// The cameras that other applications see. Throws std::runtime_error when another instance has it.
std::unique_ptr<FrameSink> createVirtualCamera(cv::Size size);

// Applications only find the virtual camera after Windows has registered it once.
bool isVirtualCameraInstalled();

// False when only the older kind is registered, which applications such as WhatsApp do not see.
bool isVirtualCameraComplete();

// Registers it. Windows asks the user for administrator permission. Returns false on refusal.
bool installVirtualCamera();

}  // namespace mimora
