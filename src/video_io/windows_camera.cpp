// clang-format off
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfvirtualcamera.h>
// clang-format on

#include "video_io/windows_camera.h"

#include <wrl/client.h>

#include <thread>

#include "video_io/frame_server.h"
#include "windows_camera/protocol.h"

namespace mimora {
namespace {

using Microsoft::WRL::ComPtr;
using CreateFunction = decltype(&MFCreateVirtualCamera);

// Windows 10 does not have it.
CreateFunction createFunction() {
    static const HMODULE library =
        LoadLibraryExW(L"mfsensorgroup.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return library ? reinterpret_cast<CreateFunction>(
                         reinterpret_cast<void*>(GetProcAddress(library, "MFCreateVirtualCamera")))
                   : nullptr;
}

class WindowsCamera final : public FrameSink {
public:
    WindowsCamera()
        : server_(windows_camera::kPipeName),
          stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
          // Starting it can take a second.
          thread_([this] { show(); }) {}
    ~WindowsCamera() override {
        SetEvent(stop_);
        thread_.join();
        CloseHandle(stop_);
    }
    WindowsCamera(const WindowsCamera&) = delete;
    WindowsCamera& operator=(const WindowsCamera&) = delete;

    void send(const cv::Mat& frame) override { server_.send(frame); }

private:
    void show() const {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
        if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
            ComPtr<IMFVirtualCamera> camera;
            // Windows removes it when Mimora ends, however that happens.
            HRESULT result = createFunction()(MFVirtualCameraType_SoftwareCameraSource,
                                              MFVirtualCameraLifetime_Session,
                                              MFVirtualCameraAccess_CurrentUser, kWindowsCameraName,
                                              windows_camera::kClassIdText, nullptr, 0, &camera);
            if (SUCCEEDED(result)) result = camera->Start(nullptr);
            if (FAILED(result)) {
                const std::wstring message =
                    L"Mimora: Windows camera error " + std::to_wstring(result) + L"\n";
                OutputDebugStringW(message.c_str());
            }
            WaitForSingleObject(stop_, INFINITE);
            if (camera) {
                camera->Remove();
                camera->Shutdown();
            }
            camera.Reset();
            MFShutdown();
        }
        CoUninitialize();
    }

    FrameServer server_;
    HANDLE stop_;
    std::thread thread_;
};

}  // namespace

std::unique_ptr<FrameSink> createWindowsCamera() { return std::make_unique<WindowsCamera>(); }

bool supportsWindowsCamera() { return createFunction() != nullptr; }

bool isWindowsCameraInstalled() {
    DWORD version = 0;
    DWORD size = sizeof(version);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, windows_camera::kClassKey, L"Version", RRF_RT_REG_DWORD,
                     nullptr, &version, &size) != ERROR_SUCCESS ||
        version != windows_camera::kVersion) {
        return false;
    }
    wchar_t path[MAX_PATH] = {};
    size = sizeof(path);
    const std::wstring server = std::wstring(windows_camera::kClassKey) + L"\\InprocServer32";
    std::error_code ignored;
    return RegGetValueW(HKEY_LOCAL_MACHINE, server.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, path,
                        &size) == ERROR_SUCCESS &&
           std::filesystem::exists(path, ignored);
}

}  // namespace mimora
