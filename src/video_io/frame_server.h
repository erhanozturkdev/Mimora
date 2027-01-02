#pragma once

#include <windows.h>

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <opencv2/core.hpp>
#include <string>
#include <thread>
#include <vector>

namespace mimora {

// Passes frames to the camera component inside Windows (src/windows_camera) through a pipe that
// only this user and the Windows camera service can open.
class FrameServer {
public:
    // Throws std::runtime_error when the pipe exists already, which means another Mimora runs.
    explicit FrameServer(const std::wstring& pipeName);
    ~FrameServer();
    FrameServer(const FrameServer&) = delete;
    FrameServer& operator=(const FrameServer&) = delete;

    void send(const cv::Mat& bgr);  // in the size of the camera

private:
    void serve(HANDLE pipe);
    bool transfer(HANDLE pipe, HANDLE done, bool write, void* data, DWORD size);

    HANDLE stop_ = nullptr;
    std::vector<HANDLE> pipes_;
    std::vector<std::thread> threads_;

    std::mutex mutex_;
    std::condition_variable changed_;
    std::shared_ptr<const std::vector<std::uint8_t>> frame_;  // NV12
    std::uint64_t number_ = 0;
    bool stopping_ = false;
};

}  // namespace mimora
