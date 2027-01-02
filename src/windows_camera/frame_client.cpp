#include "windows_camera/frame_client.h"

#include "windows_camera/protocol.h"

namespace mimora::windows_camera {
namespace {

constexpr DWORD kAnswerMs = 2000;  // Mimora answers within kFrameWaitMs; it must be stuck

}  // namespace

FrameClient::FrameClient(HANDLE stop)
    : stop_(stop), done_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}

FrameClient::~FrameClient() {
    disconnect();
    if (done_) CloseHandle(done_);
}

bool FrameClient::connect() {
    if (pipe_ != INVALID_HANDLE_VALUE) return true;
    if (!done_) return false;
    wchar_t name[128];
    const DWORD length = GetEnvironmentVariableW(kPipeVariable, name, ARRAYSIZE(name));
    const bool own = length > 0 && length < ARRAYSIZE(name);
    // Whoever owns the pipe may learn who we are, but must not act in our name.
    pipe_ = CreateFileW(
        own ? name : kPipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    return pipe_ != INVALID_HANDLE_VALUE;
}

void FrameClient::disconnect() {
    if (pipe_ != INVALID_HANDLE_VALUE) CloseHandle(pipe_);
    pipe_ = INVALID_HANDLE_VALUE;
}

bool FrameClient::transfer(bool write, void* data, DWORD size) {
    auto* bytes = static_cast<std::uint8_t*>(data);
    while (size > 0) {
        OVERLAPPED work = {};
        work.hEvent = done_;
        ResetEvent(done_);
        const BOOL started = write ? WriteFile(pipe_, bytes, size, nullptr, &work)
                                   : ReadFile(pipe_, bytes, size, nullptr, &work);
        if (!started && GetLastError() != ERROR_IO_PENDING) return false;
        const HANDLE events[] = {stop_, done_};
        if (WaitForMultipleObjects(2, events, FALSE, kAnswerMs) != WAIT_OBJECT_0 + 1) {
            CancelIoEx(pipe_, &work);
        }
        DWORD moved = 0;
        if (!GetOverlappedResult(pipe_, &work, &moved, TRUE) || moved == 0) return false;
        bytes += moved;
        size -= moved;
    }
    return true;
}

bool FrameClient::read(std::uint8_t* frame) {
    if (!connect()) return false;
    std::uint8_t request = 1;
    if (transfer(true, &request, 1) && transfer(false, frame, static_cast<DWORD>(kFrameBytes))) {
        return true;
    }
    disconnect();
    return false;
}

}  // namespace mimora::windows_camera
