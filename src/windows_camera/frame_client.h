#pragma once

#include <windows.h>

#include <cstdint>

namespace mimora::windows_camera {

// Gets frames from Mimora. Used by one thread.
class FrameClient {
public:
    // `stop` ends any waiting.
    explicit FrameClient(HANDLE stop);
    ~FrameClient();
    FrameClient(const FrameClient&) = delete;
    FrameClient& operator=(const FrameClient&) = delete;

    // Fills in kFrameBytes. Returns false when Mimora is not running or `stop` is set.
    bool read(std::uint8_t* frame);

private:
    bool connect();
    void disconnect();
    bool transfer(bool write, void* data, DWORD size);

    HANDLE stop_;
    HANDLE done_;
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
};

}  // namespace mimora::windows_camera
