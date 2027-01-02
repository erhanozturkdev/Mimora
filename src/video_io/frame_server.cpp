// clang-format off
#include <windows.h>
#include <sddl.h>
// clang-format on

#include "video_io/frame_server.h"

#include <algorithm>
#include <chrono>
#include <opencv2/imgproc.hpp>
#include <stdexcept>

#include "windows_camera/protocol.h"

namespace mimora {
namespace {

namespace protocol = windows_camera;

constexpr int kClients = 4;  // Windows opens the camera once for all applications, or a few times

// This user, the camera service (LS) and Windows itself (SY), nobody else.
PSECURITY_DESCRIPTOR createAccess() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return nullptr;
    alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
    DWORD size = 0;
    LPWSTR sid = nullptr;
    const bool known =
        GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size) &&
        ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &sid);
    CloseHandle(token);
    if (!known) return nullptr;
    const std::wstring text =
        std::wstring(L"D:P(A;;GA;;;") + sid + L")(A;;GRGW;;;LS)(A;;GRGW;;;SY)";
    LocalFree(sid);
    PSECURITY_DESCRIPTOR access = nullptr;
    ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(), SDDL_REVISION_1, &access,
                                                         nullptr);
    return access;
}

std::vector<std::uint8_t> toNv12(const cv::Mat& bgr) {
    cv::Mat planar;
    cv::cvtColor(bgr, planar, cv::COLOR_BGR2YUV_I420);
    const std::size_t pixels = bgr.total();
    std::vector<std::uint8_t> result(protocol::kFrameBytes);
    std::copy_n(planar.data, pixels, result.data());
    const std::uint8_t* u = planar.data + pixels;
    const std::uint8_t* v = u + pixels / 4;
    std::uint8_t* out = result.data() + pixels;
    for (std::size_t i = 0; i < pixels / 4; ++i) {
        out[2 * i] = u[i];
        out[2 * i + 1] = v[i];
    }
    return result;
}

}  // namespace

FrameServer::FrameServer(const std::wstring& pipeName)
    : stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
    SECURITY_ATTRIBUTES security = {sizeof(security), createAccess(), FALSE};
    if (stop_ && security.lpSecurityDescriptor) {
        for (int i = 0; i < kClients; ++i) {
            const HANDLE pipe = CreateNamedPipeW(
                pipeName.c_str(),
                PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED |
                    (i == 0 ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_REJECT_REMOTE_CLIENTS, kClients,
                static_cast<DWORD>(protocol::kFrameBytes), 64, 0, &security);
            if (pipe == INVALID_HANDLE_VALUE) break;
            pipes_.push_back(pipe);
        }
    }
    LocalFree(security.lpSecurityDescriptor);
    if (pipes_.empty()) {
        if (stop_) CloseHandle(stop_);
        throw std::runtime_error("The virtual camera is already in use by another program");
    }
    for (const HANDLE pipe : pipes_) threads_.emplace_back([this, pipe] { serve(pipe); });
}

FrameServer::~FrameServer() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    changed_.notify_all();
    SetEvent(stop_);
    for (std::thread& thread : threads_) thread.join();
    for (const HANDLE pipe : pipes_) CloseHandle(pipe);
    CloseHandle(stop_);
}

void FrameServer::send(const cv::Mat& bgr) {
    auto frame = std::make_shared<const std::vector<std::uint8_t>>(toNv12(bgr));
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        frame_ = std::move(frame);
        ++number_;
    }
    changed_.notify_all();
}

bool FrameServer::transfer(HANDLE pipe, HANDLE done, bool write, void* data, DWORD size) {
    auto* bytes = static_cast<std::uint8_t*>(data);
    while (size > 0) {
        OVERLAPPED work = {};
        work.hEvent = done;
        ResetEvent(done);
        const BOOL started = write ? WriteFile(pipe, bytes, size, nullptr, &work)
                                   : ReadFile(pipe, bytes, size, nullptr, &work);
        if (!started && GetLastError() != ERROR_IO_PENDING) return false;
        const HANDLE events[] = {stop_, done};
        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
            CancelIoEx(pipe, &work);
        }
        DWORD moved = 0;
        if (!GetOverlappedResult(pipe, &work, &moved, TRUE) || moved == 0) return false;
        bytes += moved;
        size -= moved;
    }
    return true;
}

void FrameServer::serve(HANDLE pipe) {
    const HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!done) return;
    while (WaitForSingleObject(stop_, 0) != WAIT_OBJECT_0) {
        OVERLAPPED work = {};
        work.hEvent = done;
        ResetEvent(done);
        bool connected = ConnectNamedPipe(pipe, &work) != FALSE;
        if (!connected) {
            const DWORD error = GetLastError();
            connected = error == ERROR_PIPE_CONNECTED;
            if (error == ERROR_IO_PENDING) {
                const HANDLE events[] = {stop_, done};
                if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) {
                    CancelIoEx(pipe, &work);
                }
                DWORD ignored = 0;
                connected = GetOverlappedResult(pipe, &work, &ignored, TRUE) != FALSE;
            } else if (!connected) {
                WaitForSingleObject(stop_, 100);
            }
        }
        std::uint64_t sent = 0;
        std::uint8_t request = 0;
        while (connected && transfer(pipe, done, false, &request, 1)) {
            std::shared_ptr<const std::vector<std::uint8_t>> frame;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                changed_.wait_for(lock, std::chrono::milliseconds(protocol::kFrameWaitMs),
                                  [&] { return stopping_ || number_ != sent; });
                frame = frame_;
                sent = number_;
            }
            if (!frame) break;
            connected = transfer(pipe, done, true, const_cast<std::uint8_t*>(frame->data()),
                                 static_cast<DWORD>(frame->size()));
        }
        DisconnectNamedPipe(pipe);
    }
    CloseHandle(done);
}

}  // namespace mimora
