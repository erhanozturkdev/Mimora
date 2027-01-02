// clang-format off
#include <windows.h>
#include <dshow.h>
#include <shellapi.h>
// clang-format on
#include <softcam.h>
#include <wrl/client.h>

#include <opencv2/videoio.hpp>
#include <stdexcept>

#include "video_io/video_devices.h"
#include "video_io/windows_camera.h"

namespace mimora {
namespace {

using Microsoft::WRL::ComPtr;

constexpr const wchar_t* kVirtualCameraName = L"DirectShow Softcam";
constexpr const wchar_t* kVirtualCameraKey =
    L"CLSID\\{AEF3B972-5FA5-4647-9571-358EB472BC9E}\\InprocServer32";

struct ComScope {
    const HRESULT result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    ~ComScope() {
        if (SUCCEEDED(result)) CoUninitialize();
    }
};

std::string toUtf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr);
    result.pop_back();
    return result;
}

class Camera final : public FrameSource {
public:
    Camera(int index, cv::Size size, double fps) {
        // MJPG first: most USB cameras cannot send uncompressed 720p at 30 fps.
        capture_.open(index, cv::CAP_DSHOW,
                      {cv::CAP_PROP_FOURCC, cv::VideoWriter::fourcc('M', 'J', 'P', 'G'),
                       cv::CAP_PROP_FRAME_WIDTH, size.width, cv::CAP_PROP_FRAME_HEIGHT, size.height,
                       cv::CAP_PROP_FPS, static_cast<int>(fps)});
        if (!capture_.isOpened()) capture_.open(index, cv::CAP_DSHOW);
        if (!capture_.isOpened()) {
            throw std::runtime_error("Cannot open the camera; another application may be using it");
        }
    }

    // VideoCapture::read() would hide a failure: while another application holds the camera, it
    // returns a black image once a second.
    bool read(cv::Mat& frame) override {
        return capture_.grab() && capture_.retrieve(frame) && !frame.empty();
    }

private:
    ComScope com_;
    cv::VideoCapture capture_;
};

class DirectShowCamera final : public FrameSink {
public:
    explicit DirectShowCamera(cv::Size size)
        // Rate 0: frames are passed on at once, at the pace of the real camera.
        : camera_(scCreateCamera(size.width, size.height, 0.0f)) {
        if (!camera_) {
            throw std::runtime_error("The virtual camera is already in use by another program");
        }
    }
    ~DirectShowCamera() override { scDeleteCamera(camera_); }
    DirectShowCamera(const DirectShowCamera&) = delete;
    DirectShowCamera& operator=(const DirectShowCamera&) = delete;

    void send(const cv::Mat& frame) override { scSendFrame(camera_, frame.data); }

private:
    scCamera camera_;
};

bool isDirectShowCameraInstalled() {
    wchar_t path[MAX_PATH] = {};
    DWORD size = sizeof(path);
    if (RegGetValueW(HKEY_CLASSES_ROOT, kVirtualCameraKey, nullptr, RRF_RT_REG_SZ, nullptr, path,
                     &size) != ERROR_SUCCESS) {
        return false;
    }
    std::error_code ignored;  // the folder may have been deleted since
    return std::filesystem::exists(path, ignored);
}

// Windows adds its own words after the name of a virtual camera.
bool isOurs(const std::wstring& name) {
    return name == kVirtualCameraName || name.rfind(kWindowsCameraName, 0) == 0;
}

// Applications look for one kind or the other, so both get the same picture.
class VirtualCamera final : public FrameSink {
public:
    explicit VirtualCamera(cv::Size size) {
        if (isDirectShowCameraInstalled()) {
            cameras_.push_back(std::make_unique<DirectShowCamera>(size));
        }
        if (supportsWindowsCamera() && isWindowsCameraInstalled()) {
            cameras_.push_back(createWindowsCamera());
        }
        if (cameras_.empty()) throw std::runtime_error("The virtual camera is not installed");
    }

    void send(const cv::Mat& frame) override {
        for (const auto& camera : cameras_) camera->send(frame);
    }

private:
    std::vector<std::unique_ptr<FrameSink>> cameras_;
};

std::filesystem::path applicationFolder() {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    path.resize(length);
    return std::filesystem::path(path).parent_path();
}

}  // namespace

std::vector<CameraDevice> listCameras() {
    const ComScope com;
    std::vector<CameraDevice> cameras;
    ComPtr<ICreateDevEnum> devices;
    ComPtr<IEnumMoniker> monikers;
    if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&devices))) ||
        devices->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &monikers, 0) != S_OK) {
        return cameras;
    }
    // OpenCV numbers DirectShow cameras in this same order.
    ComPtr<IMoniker> moniker;
    for (int index = 0; monikers->Next(1, moniker.ReleaseAndGetAddressOf(), nullptr) == S_OK;
         ++index) {
        ComPtr<IPropertyBag> properties;
        if (FAILED(moniker->BindToStorage(nullptr, nullptr, IID_PPV_ARGS(&properties)))) continue;
        VARIANT name;
        VariantInit(&name);
        if (SUCCEEDED(properties->Read(L"FriendlyName", &name, nullptr)) && name.vt == VT_BSTR &&
            !isOurs(name.bstrVal)) {
            cameras.push_back({toUtf8(name.bstrVal), index});
        }
        VariantClear(&name);
    }
    return cameras;
}

std::unique_ptr<FrameSource> openCamera(int index, cv::Size size, double fps) {
    return std::make_unique<Camera>(index, size, fps);
}

std::unique_ptr<FrameSink> createVirtualCamera(cv::Size size) {
    return std::make_unique<VirtualCamera>(size);
}

bool isVirtualCameraInstalled() {
    return isDirectShowCameraInstalled() || (supportsWindowsCamera() && isWindowsCameraInstalled());
}

bool isVirtualCameraComplete() {
    return isDirectShowCameraInstalled() &&
           (!supportsWindowsCamera() || isWindowsCameraInstalled());
}

bool installVirtualCamera() {
    const std::filesystem::path folder = applicationFolder();
    std::wstring arguments = L"/s \"" + (folder / L"softcam.dll").wstring() + L"\"";
    if (supportsWindowsCamera()) {
        arguments += L" \"" + (folder / kWindowsCameraFile).wstring() + L"\"";
    }
    SHELLEXECUTEINFOW info = {};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS;
    info.lpVerb = L"runas";
    info.lpFile = L"regsvr32.exe";
    info.lpParameters = arguments.c_str();
    info.nShow = SW_HIDE;
    if (!ShellExecuteExW(&info) || !info.hProcess) return false;
    WaitForSingleObject(info.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(info.hProcess, &code);
    CloseHandle(info.hProcess);
    return code == 0;
}

}  // namespace mimora
