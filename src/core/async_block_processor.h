#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include "core/audio_processor.h"
#include "core/block_transform.h"
#include "core/ring_buffer.h"

namespace mimora {

// Runs a BlockTransform on its own thread, so that the audio thread never waits for it.
// When the transform is too slow the audio thread plays silence and counts a dropout.
class AsyncBlockProcessor final : public AudioProcessor {
public:
    // `marginMs` absorbs variation in computation time and is added to the latency. When a block
    // comes later than that, the margin grows by as much, up to kMaxGrowthMs, so that the next
    // late block is not heard. It also grows, in pauses where nobody hears it, when blocks use up
    // most of it. The next prepare() starts with what was learned.
    explicit AsyncBlockProcessor(BlockTransform& transform, double marginMs = 15.0);
    ~AsyncBlockProcessor() override;

    static constexpr double kMaxGrowthMs = 60.0;

    void prepare(unsigned sampleRate) override;
    void process(float* samples, std::size_t count) noexcept override;
    // What the listener gets. It only changes when the margin grows, unlike computeMs().
    double latencyMs() const noexcept override;
    std::uint64_t dropouts() const noexcept override { return dropouts_; }

    // Time the last block took to compute. It has to stay below the block length.
    double computeMs() const noexcept { return computeMs_; }

    // True after the transform threw; it is not called again until prepare().
    bool failed() const noexcept { return failed_; }

private:
    void stop() noexcept;
    void run();
    bool shouldWait(std::size_t count) const noexcept;
    void watchSpare(std::size_t count) noexcept;
    void joinTo(float next) noexcept { bend_ = last_ - next; }

    BlockTransform& transform_;
    const double marginMs_;
    unsigned sampleRate_ = 48000;
    std::atomic<std::size_t> marginSamples_{0};
    std::size_t largestMargin_ = 0;

    std::unique_ptr<RingBuffer> input_;
    std::unique_ptr<RingBuffer> output_;

    // Audio thread only.
    bool playing_ = false;
    std::size_t silenceLeft_ = 0;
    bool late_ = false;          // silent because a block did not come in time
    std::size_t missing_ = 0;    // samples since then
    std::size_t spare_ = 0;      // the least that was left to play lately
    std::size_t spareSoon_ = 0;  // the same for the stretch being measured
    std::size_t played_ = 0;     // samples in that stretch
    float last_ = 0.0f;          // the last sample that was played
    float bend_ = 0.0f;          // fades out; makes a cut start where the audio before it ended
    float bendDecay_ = 0.0f;
    float loud_ = 0.0f;  // the highest sample lately
    float loudDecay_ = 0.0f;

    std::mutex mutex_;
    std::condition_variable wake_;
    std::thread worker_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> failed_{false};
    std::atomic<double> computeMs_{0.0};
    std::atomic<double> firstMs_{0.0};  // computeMs() when playing began; negative before that
    std::atomic<std::uint64_t> dropouts_{0};
};

}  // namespace mimora
