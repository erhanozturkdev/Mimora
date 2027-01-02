// The camera as Windows sees it: a Media Foundation source with one video stream. Windows loads
// this into its camera service, not into Mimora.
// clang-format off
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfvirtualcamera.h>
#include <ks.h>
#include <ksmedia.h>
#include <ksproxy.h>
// clang-format on
#include <wrl/client.h>
#include <wrl/implements.h>

#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <thread>

#include "windows_camera/frame_client.h"
#include "windows_camera/media_source.h"
#include "windows_camera/protocol.h"

using Microsoft::WRL::ChainInterfaces;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::MakeAndInitialize;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;

#define RETURN_IF_FAILED(expression)          \
    do {                                      \
        const HRESULT failure = (expression); \
        if (FAILED(failure)) return failure;  \
    } while (false)

namespace mimora::windows_camera {
namespace {

constexpr LONGLONG kFrameTime = 10'000'000 / kFps;  // in 100 ns
constexpr DWORD kStreamId = 0;

HRESULT createMediaType(IMFMediaType** result) {
    ComPtr<IMFMediaType> type;
    RETURN_IF_FAILED(MFCreateMediaType(&type));
    RETURN_IF_FAILED(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
    RETURN_IF_FAILED(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
    RETURN_IF_FAILED(MFSetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, kWidth, kHeight));
    RETURN_IF_FAILED(MFSetAttributeRatio(type.Get(), MF_MT_FRAME_RATE, kFps, 1));
    RETURN_IF_FAILED(MFSetAttributeRatio(type.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1));
    RETURN_IF_FAILED(type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
    RETURN_IF_FAILED(type->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
    RETURN_IF_FAILED(type->SetUINT32(MF_MT_FIXED_SIZE_SAMPLES, TRUE));
    RETURN_IF_FAILED(type->SetUINT32(MF_MT_DEFAULT_STRIDE, kWidth));
    RETURN_IF_FAILED(type->SetUINT32(MF_MT_SAMPLE_SIZE, static_cast<UINT32>(kFrameBytes)));
    RETURN_IF_FAILED(
        type->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(kFrameBytes * 8 * kFps)));
    // What OpenCV's conversion makes.
    RETURN_IF_FAILED(type->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
    RETURN_IF_FAILED(type->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT601));
    *result = type.Detach();
    return S_OK;
}

HRESULT setStreamAttributes(IMFAttributes* attributes) {
    RETURN_IF_FAILED(attributes->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE));
    RETURN_IF_FAILED(attributes->SetUINT32(MF_DEVICESTREAM_STREAM_ID, kStreamId));
    RETURN_IF_FAILED(attributes->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1));
    return attributes->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES,
                                 MFFrameSourceTypes_Color);
}

class Stream final : public RuntimeClass<
                         RuntimeClassFlags<ClassicCom>,
                         ChainInterfaces<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator>> {
public:
    ~Stream() override { shutdown(); }

    HRESULT RuntimeClassInitialize(IMFMediaSource* source) {
        source_ = source;
        wake_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!wake_ || !stop_) return E_OUTOFMEMORY;
        RETURN_IF_FAILED(MFCreateEventQueue(&events_));
        RETURN_IF_FAILED(MFCreateAttributes(&attributes_, 4));
        RETURN_IF_FAILED(setStreamAttributes(attributes_.Get()));
        ComPtr<IMFMediaType> type;
        RETURN_IF_FAILED(createMediaType(&type));
        IMFMediaType* types[] = {type.Get()};
        RETURN_IF_FAILED(MFCreateStreamDescriptor(kStreamId, 1, types, &descriptor_));
        ComPtr<IMFMediaTypeHandler> handler;
        RETURN_IF_FAILED(descriptor_->GetMediaTypeHandler(&handler));
        RETURN_IF_FAILED(handler->SetCurrentMediaType(type.Get()));
        return setStreamAttributes(descriptor_.Get());
    }

    IMFStreamDescriptor* descriptor() const { return descriptor_.Get(); }
    IMFAttributes* attributes() const { return attributes_.Get(); }

    HRESULT start() {
        const std::lock_guard<std::mutex> lock(control_);
        if (!source_) return MF_E_SHUTDOWN;
        if (state_ != MF_STREAM_STATE_RUNNING) {
            endWork();
            ResetEvent(stop_);
            try {
                worker_ = std::thread([this] { work(); });
            } catch (...) {
                return E_OUTOFMEMORY;
            }
            state_ = MF_STREAM_STATE_RUNNING;
        }
        return events_->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr);
    }

    HRESULT stop() {
        const std::lock_guard<std::mutex> lock(control_);
        if (!source_) return MF_E_SHUTDOWN;
        if (state_ == MF_STREAM_STATE_STOPPED) return S_OK;
        endWork();
        state_ = MF_STREAM_STATE_STOPPED;
        return events_->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
    }

    void shutdown() {
        const std::lock_guard<std::mutex> lock(control_);
        endWork();
        state_ = MF_STREAM_STATE_STOPPED;
        if (events_) events_->Shutdown();
        source_ = nullptr;
        if (wake_) CloseHandle(wake_);
        if (stop_) CloseHandle(stop_);
        wake_ = stop_ = nullptr;
    }

    // IMFMediaEventGenerator
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override {
        return events_->BeginGetEvent(callback, state);
    }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override {
        return events_->EndGetEvent(result, event);
    }
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override {
        return events_->GetEvent(flags, event);
    }
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status,
                            const PROPVARIANT* content) override {
        return events_->QueueEventParamVar(type, extended, status, content);
    }

    // IMFMediaStream
    STDMETHODIMP GetMediaSource(IMFMediaSource** source) override {
        if (!source) return E_POINTER;
        const std::lock_guard<std::mutex> lock(control_);
        if (!source_) return MF_E_SHUTDOWN;
        source_->AddRef();
        *source = source_;
        return S_OK;
    }
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** descriptor) override {
        return descriptor_.CopyTo(descriptor);
    }
    STDMETHODIMP RequestSample(IUnknown* token) override {
        const std::lock_guard<std::mutex> lock(control_);
        if (!source_) return MF_E_SHUTDOWN;
        if (state_ != MF_STREAM_STATE_RUNNING) return MF_E_INVALIDREQUEST;
        {
            const std::lock_guard<std::mutex> requestLock(requestMutex_);
            requests_.emplace_back(token);
        }
        SetEvent(wake_);
        return S_OK;
    }

    // IMFMediaStream2
    STDMETHODIMP SetStreamState(MF_STREAM_STATE state) override {
        if (state == MF_STREAM_STATE_RUNNING) return start();
        if (state == MF_STREAM_STATE_STOPPED) return stop();
        return MF_E_INVALID_STATE_TRANSITION;
    }
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* state) override {
        if (!state) return E_POINTER;
        const std::lock_guard<std::mutex> lock(control_);
        *state = state_;
        return S_OK;
    }

private:
    // Needs control_.
    void endWork() {
        if (stop_) SetEvent(stop_);
        if (worker_.joinable()) worker_.join();
        const std::lock_guard<std::mutex> lock(requestMutex_);
        requests_.clear();
    }

    void work() {
        FrameClient client(stop_);
        const HANDLE events[] = {stop_, wake_};
        while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            for (;;) {
                ComPtr<IUnknown> token;
                {
                    const std::lock_guard<std::mutex> lock(requestMutex_);
                    if (requests_.empty()) break;
                    token = requests_.front();
                    requests_.pop_front();
                }
                const HRESULT result = deliver(client, token.Get());
                if (WaitForSingleObject(stop_, 0) == WAIT_OBJECT_0) return;
                if (FAILED(result)) {
                    events_->QueueEventParamVar(MEError, GUID_NULL, result, nullptr);
                    return;
                }
            }
        }
    }

    HRESULT deliver(FrameClient& client, IUnknown* token) {
        ComPtr<IMFMediaBuffer> buffer;
        RETURN_IF_FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(kFrameBytes), &buffer));
        BYTE* data = nullptr;
        RETURN_IF_FAILED(buffer->Lock(&data, nullptr, nullptr));
        if (!client.read(data)) {
            // Mimora is closed: plain dark grey, never the last image of the user.
            constexpr std::size_t kPixels = std::size_t{kWidth} * kHeight;
            std::memset(data, 40, kPixels);
            std::memset(data + kPixels, 128, kFrameBytes - kPixels);
            WaitForSingleObject(stop_, kFrameWaitMs);
        }
        RETURN_IF_FAILED(buffer->Unlock());
        RETURN_IF_FAILED(buffer->SetCurrentLength(static_cast<DWORD>(kFrameBytes)));

        ComPtr<IMFSample> sample;
        RETURN_IF_FAILED(MFCreateSample(&sample));
        RETURN_IF_FAILED(sample->AddBuffer(buffer.Get()));
        RETURN_IF_FAILED(sample->SetSampleTime(MFGetSystemTime()));
        RETURN_IF_FAILED(sample->SetSampleDuration(kFrameTime));
        if (token) RETURN_IF_FAILED(sample->SetUnknown(MFSampleExtension_Token, token));
        return events_->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
    }

    std::mutex control_;
    IMFMediaSource* source_ = nullptr;  // owns this stream; null after shutdown
    MF_STREAM_STATE state_ = MF_STREAM_STATE_STOPPED;
    ComPtr<IMFMediaEventQueue> events_;
    ComPtr<IMFAttributes> attributes_;
    ComPtr<IMFStreamDescriptor> descriptor_;

    std::thread worker_;
    HANDLE wake_ = nullptr;
    HANDLE stop_ = nullptr;
    std::mutex requestMutex_;
    std::deque<ComPtr<IUnknown>> requests_;
};

class Source final
    : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                          ChainInterfaces<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>,
                          IMFGetService, IKsControl, IMFSampleAllocatorControl> {
public:
    ~Source() override { Shutdown(); }

    HRESULT RuntimeClassInitialize() {
        RETURN_IF_FAILED(MFCreateEventQueue(&events_));
        RETURN_IF_FAILED((MakeAndInitialize<Stream>(&stream_, this)));
        IMFStreamDescriptor* streams[] = {stream_->descriptor()};
        RETURN_IF_FAILED(MFCreatePresentationDescriptor(1, streams, &presentation_));
        RETURN_IF_FAILED(presentation_->SelectStream(0));

        RETURN_IF_FAILED(MFCreateAttributes(&attributes_, 1));
        ComPtr<IMFSensorProfileCollection> profiles;
        RETURN_IF_FAILED(MFCreateSensorProfileCollection(&profiles));
        ComPtr<IMFSensorProfile> profile;
        RETURN_IF_FAILED(MFCreateSensorProfile(KSCAMERAPROFILE_Legacy, 0, nullptr, &profile));
        RETURN_IF_FAILED(profile->AddProfileFilter(kStreamId, L"((RES==;FRT<=30,1;SUT==))"));
        RETURN_IF_FAILED(profiles->AddProfile(profile.Get()));
        return attributes_->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, profiles.Get());
    }

    // IMFMediaEventGenerator
    STDMETHODIMP BeginGetEvent(IMFAsyncCallback* callback, IUnknown* state) override {
        return events_->BeginGetEvent(callback, state);
    }
    STDMETHODIMP EndGetEvent(IMFAsyncResult* result, IMFMediaEvent** event) override {
        return events_->EndGetEvent(result, event);
    }
    STDMETHODIMP GetEvent(DWORD flags, IMFMediaEvent** event) override {
        return events_->GetEvent(flags, event);
    }
    STDMETHODIMP QueueEvent(MediaEventType type, REFGUID extended, HRESULT status,
                            const PROPVARIANT* content) override {
        return events_->QueueEventParamVar(type, extended, status, content);
    }

    // IMFMediaSource
    STDMETHODIMP GetCharacteristics(DWORD* characteristics) override {
        if (!characteristics) return E_POINTER;
        *characteristics = MFMEDIASOURCE_IS_LIVE;
        return S_OK;
    }
    STDMETHODIMP CreatePresentationDescriptor(IMFPresentationDescriptor** result) override {
        return presentation_->Clone(result);
    }
    STDMETHODIMP Start(IMFPresentationDescriptor* presentation, const GUID* format,
                       const PROPVARIANT* position) override {
        if (!presentation || !position) return E_INVALIDARG;
        if (format && *format != GUID_NULL) return MF_E_UNSUPPORTED_TIME_FORMAT;
        const std::lock_guard<std::mutex> lock(mutex_);
        if (closed_) return MF_E_SHUTDOWN;
        BOOL selected = FALSE;
        ComPtr<IMFStreamDescriptor> descriptor;
        RETURN_IF_FAILED(presentation->GetStreamDescriptorByIndex(0, &selected, &descriptor));

        PROPVARIANT time = {};
        time.vt = VT_I8;
        time.hVal.QuadPart = MFGetSystemTime();
        if (selected) {
            ComPtr<IUnknown> stream;
            RETURN_IF_FAILED(stream_.As(&stream));
            RETURN_IF_FAILED(events_->QueueEventParamUnk(known_ ? MEUpdatedStream : MENewStream,
                                                         GUID_NULL, S_OK, stream.Get()));
            known_ = true;
            RETURN_IF_FAILED(events_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &time));
            return stream_->start();
        }
        RETURN_IF_FAILED(stream_->stop());
        return events_->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &time);
    }
    STDMETHODIMP Stop() override {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (closed_) return MF_E_SHUTDOWN;
        RETURN_IF_FAILED(stream_->stop());
        return events_->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, nullptr);
    }
    STDMETHODIMP Pause() override { return MF_E_INVALID_STATE_TRANSITION; }
    STDMETHODIMP Shutdown() override {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (closed_) return MF_E_SHUTDOWN;
        closed_ = true;
        if (stream_) stream_->shutdown();
        if (events_) events_->Shutdown();
        return S_OK;
    }

    // IMFMediaSourceEx
    STDMETHODIMP GetSourceAttributes(IMFAttributes** attributes) override {
        return attributes_.CopyTo(attributes);
    }
    STDMETHODIMP GetStreamAttributes(DWORD stream, IMFAttributes** attributes) override {
        if (!attributes) return E_POINTER;
        if (stream != kStreamId) return MF_E_INVALIDSTREAMNUMBER;
        *attributes = stream_->attributes();
        (*attributes)->AddRef();
        return S_OK;
    }
    STDMETHODIMP SetD3DManager(IUnknown*) override { return S_OK; }  // frames stay in memory

    // IMFGetService
    STDMETHODIMP GetService(REFGUID, REFIID, void** object) override {
        if (object) *object = nullptr;
        return MF_E_UNSUPPORTED_SERVICE;
    }

    // IKsControl: no brightness, zoom or other controls.
    STDMETHODIMP KsProperty(PKSPROPERTY, ULONG, void*, ULONG, ULONG*) override { return noSet(); }
    STDMETHODIMP KsMethod(PKSMETHOD, ULONG, void*, ULONG, ULONG*) override { return noSet(); }
    STDMETHODIMP KsEvent(PKSEVENT, ULONG, void*, ULONG, ULONG*) override { return noSet(); }

    // IMFSampleAllocatorControl
    STDMETHODIMP SetDefaultAllocator(DWORD, IUnknown*) override { return S_OK; }
    STDMETHODIMP GetAllocatorUsage(DWORD stream, DWORD* input,
                                   MFSampleAllocatorUsage* usage) override {
        if (!input || !usage) return E_POINTER;
        *input = stream;
        *usage = MFSampleAllocatorUsage_UsesCustomAllocator;
        return S_OK;
    }

private:
    static HRESULT noSet() { return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND); }

    std::mutex mutex_;
    bool closed_ = false;
    bool known_ = false;  // the stream was announced
    ComPtr<IMFMediaEventQueue> events_;
    ComPtr<IMFAttributes> attributes_;
    ComPtr<IMFPresentationDescriptor> presentation_;
    ComPtr<Stream> stream_;
};

// IMFActivate is also a set of attributes; those calls go to a plain one.
class Activate final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
                                           ChainInterfaces<IMFActivate, IMFAttributes>> {
public:
    HRESULT RuntimeClassInitialize() {
        RETURN_IF_FAILED(MFCreateAttributes(&all_, 2));
        return all_->SetGUID(MFT_TRANSFORM_CLSID_Attribute, kClassId);
    }

    STDMETHODIMP ActivateObject(REFIID id, void** result) override {
        if (!result) return E_POINTER;
        *result = nullptr;
        const std::lock_guard<std::mutex> lock(mutex_);
        if (!source_) RETURN_IF_FAILED(MakeAndInitialize<Source>(&source_));
        return source_.CopyTo(id, result);
    }
    STDMETHODIMP ShutdownObject() override {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (source_) source_->Shutdown();
        source_.Reset();
        return S_OK;
    }
    STDMETHODIMP DetachObject() override {
        const std::lock_guard<std::mutex> lock(mutex_);
        source_.Reset();
        return S_OK;
    }

    STDMETHODIMP GetItem(REFGUID k, PROPVARIANT* v) override { return all_->GetItem(k, v); }
    STDMETHODIMP GetItemType(REFGUID k, MF_ATTRIBUTE_TYPE* t) override {
        return all_->GetItemType(k, t);
    }
    STDMETHODIMP CompareItem(REFGUID k, REFPROPVARIANT v, BOOL* r) override {
        return all_->CompareItem(k, v, r);
    }
    STDMETHODIMP Compare(IMFAttributes* o, MF_ATTRIBUTES_MATCH_TYPE t, BOOL* r) override {
        return all_->Compare(o, t, r);
    }
    STDMETHODIMP GetUINT32(REFGUID k, UINT32* v) override { return all_->GetUINT32(k, v); }
    STDMETHODIMP GetUINT64(REFGUID k, UINT64* v) override { return all_->GetUINT64(k, v); }
    STDMETHODIMP GetDouble(REFGUID k, double* v) override { return all_->GetDouble(k, v); }
    STDMETHODIMP GetGUID(REFGUID k, GUID* v) override { return all_->GetGUID(k, v); }
    STDMETHODIMP GetStringLength(REFGUID k, UINT32* n) override {
        return all_->GetStringLength(k, n);
    }
    STDMETHODIMP GetString(REFGUID k, LPWSTR v, UINT32 n, UINT32* used) override {
        return all_->GetString(k, v, n, used);
    }
    STDMETHODIMP GetAllocatedString(REFGUID k, LPWSTR* v, UINT32* n) override {
        return all_->GetAllocatedString(k, v, n);
    }
    STDMETHODIMP GetBlobSize(REFGUID k, UINT32* n) override { return all_->GetBlobSize(k, n); }
    STDMETHODIMP GetBlob(REFGUID k, UINT8* v, UINT32 n, UINT32* used) override {
        return all_->GetBlob(k, v, n, used);
    }
    STDMETHODIMP GetAllocatedBlob(REFGUID k, UINT8** v, UINT32* n) override {
        return all_->GetAllocatedBlob(k, v, n);
    }
    STDMETHODIMP GetUnknown(REFGUID k, REFIID id, LPVOID* v) override {
        return all_->GetUnknown(k, id, v);
    }
    STDMETHODIMP SetItem(REFGUID k, REFPROPVARIANT v) override { return all_->SetItem(k, v); }
    STDMETHODIMP DeleteItem(REFGUID k) override { return all_->DeleteItem(k); }
    STDMETHODIMP DeleteAllItems() override { return all_->DeleteAllItems(); }
    STDMETHODIMP SetUINT32(REFGUID k, UINT32 v) override { return all_->SetUINT32(k, v); }
    STDMETHODIMP SetUINT64(REFGUID k, UINT64 v) override { return all_->SetUINT64(k, v); }
    STDMETHODIMP SetDouble(REFGUID k, double v) override { return all_->SetDouble(k, v); }
    STDMETHODIMP SetGUID(REFGUID k, REFGUID v) override { return all_->SetGUID(k, v); }
    STDMETHODIMP SetString(REFGUID k, LPCWSTR v) override { return all_->SetString(k, v); }
    STDMETHODIMP SetBlob(REFGUID k, const UINT8* v, UINT32 n) override {
        return all_->SetBlob(k, v, n);
    }
    STDMETHODIMP SetUnknown(REFGUID k, IUnknown* v) override { return all_->SetUnknown(k, v); }
    STDMETHODIMP LockStore() override { return all_->LockStore(); }
    STDMETHODIMP UnlockStore() override { return all_->UnlockStore(); }
    STDMETHODIMP GetCount(UINT32* n) override { return all_->GetCount(n); }
    STDMETHODIMP GetItemByIndex(UINT32 i, GUID* k, PROPVARIANT* v) override {
        return all_->GetItemByIndex(i, k, v);
    }
    STDMETHODIMP CopyAllItems(IMFAttributes* o) override { return all_->CopyAllItems(o); }

private:
    std::mutex mutex_;
    ComPtr<IMFAttributes> all_;
    ComPtr<Source> source_;
};

}  // namespace

HRESULT createActivate(REFIID id, void** result) {
    ComPtr<Activate> activate;
    RETURN_IF_FAILED(MakeAndInitialize<Activate>(&activate));
    return activate.CopyTo(id, result);
}

}  // namespace mimora::windows_camera
