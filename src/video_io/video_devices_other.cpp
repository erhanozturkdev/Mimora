// Cameras are only supported on Windows; elsewhere the test pattern is available.
#include <stdexcept>

#include "video_io/video_devices.h"

namespace mimora {

std::vector<CameraDevice> listCameras() { return {}; }

std::unique_ptr<FrameSource> openCamera(int, cv::Size, double) {
    throw std::runtime_error("Cameras are only supported on Windows");
}

std::unique_ptr<FrameSink> createVirtualCamera(cv::Size) {
    throw std::runtime_error("The virtual camera is only supported on Windows");
}

bool isVirtualCameraInstalled() { return false; }

bool isVirtualCameraComplete() { return false; }

bool installVirtualCamera() { return false; }

}  // namespace mimora
