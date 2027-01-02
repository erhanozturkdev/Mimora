#pragma once

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/audio_processor.h"
#include "core/device_select.h"

namespace mimora {

class AudioError : public std::runtime_error {
public:
    AudioError(const std::string& message, bool denied)
        : std::runtime_error(message), accessDenied(denied) {}

    // Usually means Windows privacy settings block microphone access.
    const bool accessDenied;
};

struct EngineConfig {
    std::string inputId;
    std::string outputId;
    // Extra audio kept in the queue to absorb scheduling jitter. Lower is faster but less safe.
    double safetyMs = 3.0;
};

struct EngineStatus {
    std::uint64_t dropouts = 0;       // of the bridge and of the effect
    std::uint64_t lateCallbacks = 0;  // playback was called later than the device buffer lasts
    std::uint64_t framesPlayed = 0;
    // Computed from buffer sizes, including the effect. It excludes the driver, VB-Cable and the
    // receiving application, so it does not replace a real measurement.
    double estimatedLatencyMs = 0.0;
    double inputPeriodMs = 0.0;
    double outputBufferMs = 0.0;
    float inputPeak = 0.0f;  // since the previous status() call
    bool deviceLost = false;
};

// Live path: microphone -> AudioBridge -> AudioProcessor -> output device. Mono, 48 kHz.
// All methods must be called from one (non-audio) thread.
class AudioEngine {
public:
    enum class Backend { System, Null };  // Null: simulated devices, for tests

    static constexpr unsigned kSampleRate = 48000;

    explicit AudioEngine(Backend backend = Backend::System);
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    struct Devices {
        std::vector<AudioDevice> inputs;
        std::vector<AudioDevice> outputs;
    };
    Devices devices();

    // `processor` must outlive the run. Throws AudioError.
    void start(const EngineConfig& config, AudioProcessor& processor);
    void stop() noexcept;
    bool isRunning() const noexcept;
    EngineStatus status() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mimora
