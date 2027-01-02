#pragma once

#include <cstddef>
#include <cstdint>

namespace mimora {

// One mono effect. The same processor runs on live audio and on files.
class AudioProcessor {
public:
    virtual ~AudioProcessor() = default;

    // Called before processing starts, outside the audio thread. Allocate here.
    virtual void prepare(unsigned sampleRate) = 0;

    // Called on the audio thread with any block size: no allocation, locks or file access.
    virtual void process(float* samples, std::size_t count) noexcept = 0;

    // Delay added by this effect. Safe to call from any thread.
    virtual double latencyMs() const noexcept { return 0.0; }

    // How often the effect could not deliver audio in time. Safe to call from any thread.
    virtual std::uint64_t dropouts() const noexcept { return 0; }
};

class PassthroughProcessor final : public AudioProcessor {
public:
    void prepare(unsigned) override {}
    void process(float*, std::size_t) noexcept override {}
};

}  // namespace mimora
