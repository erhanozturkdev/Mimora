#include "audio_io/audio_engine.h"

#include <miniaudio.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>

#include "core/audio_bridge.h"
#include "core/peak_limiter.h"

namespace mimora {
namespace {

// Asked of the driver; devices that cannot go this low fall back to their own minimum (often 10
// ms).
constexpr ma_uint32 kRequestedPeriodFrames = 240;
constexpr ma_uint32 kPeriods = 2;

void check(ma_result result, const char* action) {
    if (result != MA_SUCCESS) {
        throw AudioError(std::string(action) + ": " + ma_result_description(result),
                         result == MA_ACCESS_DENIED);
    }
}

ma_device_id parseId(const std::string& id) {
    ma_device_id parsed;
    if (id.size() != sizeof(parsed)) throw AudioError("No device selected", false);
    std::memcpy(&parsed, id.data(), sizeof(parsed));
    return parsed;
}

std::vector<AudioDevice> convert(const ma_device_info* infos, ma_uint32 count) {
    std::vector<AudioDevice> devices;
    for (ma_uint32 i = 0; i < count; ++i) {
        AudioDevice device;
        device.name = infos[i].name;
        device.id.assign(reinterpret_cast<const char*>(&infos[i].id), sizeof(infos[i].id));
        device.isDefault = infos[i].isDefault != MA_FALSE;
        devices.push_back(std::move(device));
    }
    return devices;
}

double framesToMs(double frames, double rate) { return 1000.0 * frames / rate; }

}  // namespace

struct AudioEngine::Impl {
    using Clock = std::chrono::steady_clock;

    ma_context context{};
    ma_device capture{};
    ma_device playback{};
    bool captureReady = false;
    bool playbackReady = false;

    std::unique_ptr<AudioBridge> bridge;
    AudioProcessor* processor = nullptr;
    PeakLimiter limiter;
    double inputPeriodMs = 0.0;
    double outputPeriodMs = 0.0;
    double outputBufferMs = 0.0;

    // Playback thread only.
    Clock::time_point lastCallback{};

    std::atomic<std::uint64_t> framesPlayed{0};
    std::atomic<std::uint64_t> lateCallbacks{0};
    std::atomic<float> inputPeak{0.0f};
    std::atomic<bool> stopping{false};
    std::atomic<bool> deviceLost{false};

    static void onCapture(ma_device* device, void*, const void* input, ma_uint32 frames) {
        auto& self = *static_cast<Impl*>(device->pUserData);
        const auto* samples = static_cast<const float*>(input);
        float peak = 0.0f;
        for (ma_uint32 i = 0; i < frames; ++i) peak = std::max(peak, std::fabs(samples[i]));
        float seen = self.inputPeak.load(std::memory_order_relaxed);
        while (peak > seen && !self.inputPeak.compare_exchange_weak(seen, peak)) {
        }
        self.bridge->push(samples, frames);
    }

    static void onPlayback(ma_device* device, void* output, const void*, ma_uint32 frames) {
        auto& self = *static_cast<Impl*>(device->pUserData);
        const auto now = Clock::now();
        if (self.lastCallback != Clock::time_point{}) {
            const std::chrono::duration<double, std::milli> gap = now - self.lastCallback;
            if (gap.count() > self.outputBufferMs) {
                self.lateCallbacks.fetch_add(1, std::memory_order_relaxed);
            }
        }
        self.lastCallback = now;

        auto* samples = static_cast<float*>(output);
        self.bridge->pull(samples, frames);
        self.processor->process(samples, frames);
        self.limiter.process(samples, frames);
        self.framesPlayed.fetch_add(frames, std::memory_order_relaxed);
    }

    static void onNotification(const ma_device_notification* notification) {
        auto& self = *static_cast<Impl*>(notification->pDevice->pUserData);
        if (notification->type == ma_device_notification_type_stopped && !self.stopping) {
            self.deviceLost = true;
        }
    }

    ma_device_config deviceConfig(ma_device_type type) {
        ma_device_config config = ma_device_config_init(type);
        config.sampleRate = kSampleRate;
        config.periodSizeInFrames = kRequestedPeriodFrames;
        config.periods = kPeriods;
        config.performanceProfile = ma_performance_profile_low_latency;
        config.noFixedSizedCallback = MA_TRUE;  // avoids an extra intermediate buffer
        config.notificationCallback = onNotification;
        config.pUserData = this;
        config.wasapi.usage = ma_wasapi_usage_pro_audio;
        config.wasapi.noAutoStreamRouting = MA_TRUE;  // never jump to the speakers silently
        return config;
    }

    void close() noexcept {
        stopping = true;
        if (captureReady) ma_device_uninit(&capture);
        if (playbackReady) ma_device_uninit(&playback);
        captureReady = playbackReady = false;
        bridge.reset();
    }
};

AudioEngine::AudioEngine(Backend backend) : impl_(std::make_unique<Impl>()) {
#ifdef _WIN32
    const ma_backend system = ma_backend_wasapi;
    const ma_backend* systemBackends = &system;
#else
    const ma_backend* systemBackends = nullptr;
#endif
    const ma_backend null = ma_backend_null;
    const ma_backend* backends = backend == Backend::Null ? &null : systemBackends;
    check(ma_context_init(backends, backends ? 1 : 0, nullptr, &impl_->context),
          "Cannot open the audio system");
}

AudioEngine::~AudioEngine() {
    stop();
    ma_context_uninit(&impl_->context);
}

AudioEngine::Devices AudioEngine::devices() {
    ma_device_info* outputs = nullptr;
    ma_device_info* inputs = nullptr;
    ma_uint32 outputCount = 0;
    ma_uint32 inputCount = 0;
    check(ma_context_get_devices(&impl_->context, &outputs, &outputCount, &inputs, &inputCount),
          "Cannot list audio devices");
    return {convert(inputs, inputCount), convert(outputs, outputCount)};
}

void AudioEngine::start(const EngineConfig& config, AudioProcessor& processor) {
    stop();
    Impl& self = *impl_;
    const ma_device_id inputId = parseId(config.inputId);
    const ma_device_id outputId = parseId(config.outputId);

    self.processor = &processor;
    self.lastCallback = {};
    self.framesPlayed = 0;
    self.lateCallbacks = 0;
    self.inputPeak = 0.0f;
    self.stopping = false;
    self.deviceLost = false;
    processor.prepare(kSampleRate);
    self.limiter.reset();

    try {
        ma_device_config capture = self.deviceConfig(ma_device_type_capture);
        capture.capture.pDeviceID = &inputId;
        capture.capture.format = ma_format_f32;
        capture.capture.channels = 1;
        capture.dataCallback = Impl::onCapture;
        check(ma_device_init(&self.context, &capture, &self.capture), "Cannot open the microphone");
        self.captureReady = true;

        ma_device_config playback = self.deviceConfig(ma_device_type_playback);
        playback.playback.pDeviceID = &outputId;
        playback.playback.format = ma_format_f32;
        playback.playback.channels = 1;
        playback.dataCallback = Impl::onPlayback;
        check(ma_device_init(&self.context, &playback, &self.playback),
              "Cannot open the output device");
        self.playbackReady = true;

        const auto& in = self.capture.capture;
        const auto& out = self.playback.playback;
        self.inputPeriodMs = framesToMs(in.internalPeriodSizeInFrames, in.internalSampleRate);
        self.outputPeriodMs = framesToMs(out.internalPeriodSizeInFrames, out.internalSampleRate);
        self.outputBufferMs = self.outputPeriodMs * out.internalPeriods;
#ifdef _WIN32
        // In low-latency mode Windows picks the real buffer size; it can exceed period * count.
        if (self.context.backend == ma_backend_wasapi) {
            self.outputBufferMs = framesToMs(self.playback.wasapi.actualBufferSizeInFramesPlayback,
                                             out.internalSampleRate);
        }
#endif

        const auto toFrames = [](double ms) {
            return static_cast<std::size_t>(std::ceil(ms * kSampleRate / 1000.0));
        };
        self.bridge = std::make_unique<AudioBridge>(
            kSampleRate,
            AudioBridge::safeTarget(toFrames(self.inputPeriodMs), toFrames(self.outputPeriodMs),
                                    toFrames(config.safetyMs)));

        check(ma_device_start(&self.capture), "Cannot start the microphone");
        check(ma_device_start(&self.playback), "Cannot start the output device");
    } catch (...) {
        self.close();
        throw;
    }
}

void AudioEngine::stop() noexcept { impl_->close(); }

bool AudioEngine::isRunning() const noexcept { return impl_->bridge != nullptr; }

EngineStatus AudioEngine::status() noexcept {
    EngineStatus result;
    Impl& self = *impl_;
    if (!self.bridge) return result;
    const AudioBridge::Stats bridge = self.bridge->stats();
    result.dropouts =
        bridge.underruns + bridge.overruns + bridge.resyncs + self.processor->dropouts();
    result.lateCallbacks = self.lateCallbacks;
    result.framesPlayed = self.framesPlayed;
    result.inputPeriodMs = self.inputPeriodMs;
    result.outputBufferMs = self.outputBufferMs;
    // The queue is measured just before playback takes a period out of it. By then a sample has
    // waited half an input period on average for its capture block to complete.
    const double queueMs = framesToMs(bridge.averageFill, kSampleRate) - self.outputPeriodMs;
    result.estimatedLatencyMs = self.inputPeriodMs / 2 + std::max(0.0, queueMs) +
                                self.outputBufferMs + self.processor->latencyMs() +
                                1000.0 * PeakLimiter::kDelay / kSampleRate;
    result.inputPeak = self.inputPeak.exchange(0.0f);
    result.deviceLost = self.deviceLost;
    return result;
}

}  // namespace mimora
