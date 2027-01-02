// The camera component, loaded here instead of inside Windows.
// clang-format off
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
// clang-format on
#include <gtest/gtest.h>
#include <wrl/client.h>

#include <chrono>
#include <string>

#include "video_io/frame_server.h"
#include "windows_camera/protocol.h"

using Microsoft::WRL::ComPtr;
using namespace mimora;

namespace {

struct WindowsCamera : testing::Test {
    std::wstring pipe = L"\\\\.\\pipe\\Mimora.Test." + std::to_wstring(GetCurrentProcessId());
    HMODULE library = nullptr;
    ComPtr<IMFActivate> activate;
    ComPtr<IMFMediaSource> source;
    ComPtr<IMFSourceReader> reader;

    void SetUp() override {
        SetEnvironmentVariableW(windows_camera::kPipeVariable, pipe.c_str());
        ASSERT_HRESULT_SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        ASSERT_HRESULT_SUCCEEDED(MFStartup(MF_VERSION));
        library = LoadLibraryW(L"mimora_camera.dll");
        ASSERT_NE(library, nullptr);
        const auto getClass = reinterpret_cast<HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**)>(
            reinterpret_cast<void*>(GetProcAddress(library, "DllGetClassObject")));
        ASSERT_NE(getClass, nullptr);
        ComPtr<IClassFactory> factory;
        ASSERT_HRESULT_SUCCEEDED(getClass(windows_camera::kClassId, IID_PPV_ARGS(&factory)));
        ASSERT_HRESULT_SUCCEEDED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&activate)));
        ASSERT_HRESULT_SUCCEEDED(activate->ActivateObject(IID_PPV_ARGS(&source)));
        ASSERT_HRESULT_SUCCEEDED(
            MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, &reader));
    }
    void TearDown() override {
        reader.Reset();
        if (source) source->Shutdown();
        source.Reset();
        activate.Reset();
        MFShutdown();
        CoUninitialize();
    }

    // Brightness in the middle of the next image, or -1.
    int readLuma() {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        const HRESULT result =
            reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr,
                               &flags, nullptr, &sample);
        ComPtr<IMFMediaBuffer> buffer;
        BYTE* data = nullptr;
        DWORD size = 0;
        if (FAILED(result) || !sample || FAILED(sample->ConvertToContiguousBuffer(&buffer)) ||
            FAILED(buffer->Lock(&data, nullptr, &size))) {
            return -1;
        }
        const int luma =
            size == windows_camera::kFrameBytes
                ? data[windows_camera::kWidth * (windows_camera::kHeight / 2 + 1) - 100]
                : -1;
        buffer->Unlock();
        return luma;
    }
    int waitForLuma(int low, int high) {
        int luma = -1;
        for (int i = 0; i < 40; ++i) {
            luma = readLuma();
            if (luma >= low && luma <= high) break;
        }
        return luma;
    }
};

cv::Mat grey(int value) {
    return cv::Mat(windows_camera::kHeight, windows_camera::kWidth, CV_8UC3,
                   cv::Scalar::all(value));
}

}  // namespace

TEST_F(WindowsCamera, ShowsWhatMimoraSends) {
    EXPECT_EQ(waitForLuma(40, 40), 40);  // Mimora is not running
    {
        FrameServer server(pipe);
        server.send(grey(255));
        EXPECT_GE(waitForLuma(230, 240), 230);
        server.send(grey(0));
        EXPECT_LE(waitForLuma(10, 20), 20);
        EXPECT_GE(readLuma(), 0);  // the last image again when there is no new one
    }
    // The user's last image must not stay.
    EXPECT_EQ(waitForLuma(40, 40), 40);
    FrameServer again(pipe);
    again.send(grey(255));
    EXPECT_GE(waitForLuma(230, 240), 230);
}

TEST_F(WindowsCamera, KeepsUpWithTheCamera) {
    FrameServer server(pipe);
    std::atomic<bool> stop{false};
    std::thread sender([&] {
        for (int i = 0; !stop; ++i) {
            server.send(grey(i % 2 ? 50 : 200));
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
        }
    });
    readLuma();
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 30; ++i) EXPECT_GE(readLuma(), 0);
    const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
    stop = true;
    sender.join();
    EXPECT_GT(time.count(), 0.6);
    EXPECT_LT(time.count(), 2.0);
}

TEST_F(WindowsCamera, StopsAndStartsAgain) {
    FrameServer server(pipe);
    server.send(grey(255));
    EXPECT_GE(waitForLuma(230, 240), 230);
    reader.Reset();  // shuts the source down, too
    source.Reset();
    ASSERT_HRESULT_SUCCEEDED(activate->ShutdownObject());
    ASSERT_HRESULT_SUCCEEDED(activate->ActivateObject(IID_PPV_ARGS(&source)));
    ASSERT_HRESULT_SUCCEEDED(MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, &reader));
    EXPECT_GE(waitForLuma(230, 240), 230);
}

TEST(FrameServer, RefusesASecondMimora) {
    const std::wstring pipe =
        L"\\\\.\\pipe\\Mimora.Test.Two." + std::to_wstring(GetCurrentProcessId());
    const FrameServer first(pipe);
    EXPECT_THROW(FrameServer second(pipe), std::runtime_error);
}
