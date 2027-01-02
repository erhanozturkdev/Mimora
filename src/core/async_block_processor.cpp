#include "core/async_block_processor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace mimora {
namespace {

constexpr double kSpareMs = 5.0;  // more than the latest block needed
constexpr double kBendSeconds = 0.002;
constexpr double kLeastSpare = 0.7;    // of the first margin; less is a dropout waiting to happen
constexpr double kWatchSeconds = 1.0;  // several blocks
constexpr float kQuiet = 0.003f;       // -50 dB
constexpr float kQuietShare = 0.03f;   // of how loud it was lately; the noise of a room is less
constexpr double kLoudSeconds = 5.0;

// Other applications must not keep a block waiting, or it is heard as a cut.
void hurryThisThread() noexcept {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#endif
}

}  // namespace

AsyncBlockProcessor::AsyncBlockProcessor(BlockTransform& transform, double marginMs)
    : transform_(transform), marginMs_(marginMs) {}

AsyncBlockProcessor::~AsyncBlockProcessor() { stop(); }

void AsyncBlockProcessor::stop() noexcept {
    if (!worker_.joinable()) return;
    stopping_ = true;
    wake_.notify_one();
    worker_.join();
}

void AsyncBlockProcessor::prepare(unsigned sampleRate) {
    stop();
    sampleRate_ = sampleRate;
    marginSamples_ =
        std::max(marginSamples_.load(), static_cast<std::size_t>(marginMs_ * sampleRate / 1000.0));
    largestMargin_ = static_cast<std::size_t>((marginMs_ + kMaxGrowthMs) * sampleRate / 1000.0);
    const std::size_t capacity = 8 * transform_.blockSize() + 2 * largestMargin_;
    input_ = std::make_unique<RingBuffer>(capacity);
    output_ = std::make_unique<RingBuffer>(capacity);
    playing_ = false;
    spare_ = spareSoon_ = capacity;
    played_ = 0;
    silenceLeft_ = marginSamples_;
    late_ = false;
    missing_ = 0;
    last_ = bend_ = loud_ = 0.0f;
    loudDecay_ = static_cast<float>(std::exp(-1.0 / (kLoudSeconds * sampleRate)));
    bendDecay_ = static_cast<float>(std::exp(-1.0 / (kBendSeconds * sampleRate)));
    stopping_ = false;
    failed_ = false;
    computeMs_ = 0.0;
    firstMs_ = -1.0;
    dropouts_ = 0;
    transform_.reset();
    worker_ = std::thread([this] { run(); });
}

// Playing starts as soon as the first block is there. When that one was quicker than usual, part of
// the margin is gone from the start, and a single slow block is then heard as a cut.
bool AsyncBlockProcessor::shouldWait(std::size_t count) const noexcept {
    const double least = kLeastSpare * marginMs_ * sampleRate_ / 1000.0;
    if (static_cast<double>(spare_) >= least || marginSamples_ + count > largestMargin_) {
        return false;
    }
    const float quiet = std::max(kQuiet, kQuietShare * loud_);
    if (output_->size() < count || std::fabs(last_) > quiet) return false;
    for (std::size_t i = 0; i < count; ++i) {
        if (std::fabs(output_->peek(i)) > quiet) return false;
    }
    return true;
}

void AsyncBlockProcessor::watchSpare(std::size_t count) noexcept {
    spareSoon_ = std::min(spareSoon_, output_->size());
    played_ += count;
    if (static_cast<double>(played_) < kWatchSeconds * sampleRate_) return;
    spare_ = spareSoon_;
    spareSoon_ = output_->size();
    played_ = 0;
}

void AsyncBlockProcessor::process(float* samples, std::size_t count) noexcept {
    input_->write(samples, count);
    // Notifying without the mutex never blocks. If the worker misses it, the next callback or its
    // own timeout wakes it.
    if (input_->size() >= transform_.blockSize()) wake_.notify_one();

    const std::size_t block = transform_.blockSize();
    std::size_t margin = marginSamples_;
    std::size_t done = 0;
    if (!playing_ && output_->size() >= block) {
        if (firstMs_ < 0.0) firstMs_ = computeMs_.load();
        if (late_ && missing_ > 0) {
            margin = std::min(largestMargin_, margin + missing_ + silenceLeft_);
            marginSamples_ = margin;
            missing_ = 0;
        }
        const std::size_t silence = std::min(silenceLeft_, count);
        std::fill_n(samples, silence, 0.0f);
        silenceLeft_ -= silence;
        done = silence;
        playing_ = silenceLeft_ == 0;
    } else if (!playing_) {
        missing_ += count;
    }
    const std::size_t begin = done;
    std::size_t joint = count;  // where the audio does not continue what came before
    float next = 0.0f;
    bool dry = false;
    if (playing_ && done == 0 && !late_ && shouldWait(count)) {
        std::fill_n(samples, count, 0.0f);
        marginSamples_ += count;
        spare_ += count;
        spareSoon_ += count;
        done = count;
        joint = 0;
    } else if (playing_ && done < count) {
        if (late_) joint = begin;
        late_ = false;
        // After one late block everything behind it is late too; drop the surplus to get back to
        // the normal delay.
        const std::size_t queued = output_->size();
        const std::size_t normal = block + margin;
        if (queued > normal + margin + count) {
            output_->consume(queued - normal);
            dropouts_.fetch_add(1, std::memory_order_relaxed);
            joint = begin;
        }
        const std::size_t ready = std::min(output_->size(), count - done);
        for (std::size_t i = 0; i < ready; ++i) samples[done + i] = output_->peek(i);
        output_->consume(ready);
        done += ready;
        if (joint < count) next = done > begin ? samples[begin] : 0.0f;
        if (done < count) {
            dropouts_.fetch_add(1, std::memory_order_relaxed);
            playing_ = false;
            late_ = dry = true;
            missing_ = count - done;
            silenceLeft_ = static_cast<std::size_t>(kSpareMs * sampleRate_ / 1000.0);
        }
        watchSpare(count);
    }
    std::fill(samples + done, samples + count, 0.0f);

    // A sudden step is heard as a click.
    for (std::size_t i = 0; i < count; ++i) {
        if (i == joint) joinTo(next);
        if (dry && i == done) joinTo(0.0f);
        samples[i] += bend_;
        last_ = samples[i];
        loud_ = std::max(loud_ * loudDecay_, std::fabs(last_));
        bend_ = std::fabs(bend_) > 1e-5f ? bend_ * bendDecay_ : 0.0f;
    }
}

void AsyncBlockProcessor::run() {
    hurryThisThread();
    using Clock = std::chrono::steady_clock;
    const std::size_t block = transform_.blockSize();
    std::vector<float> in(block), out(block);
    try {
        // What came in the meantime would only add to the delay.
        if (transform_.wakeUp()) input_->consume(input_->size());
    } catch (const std::exception&) {
        failed_ = true;
    }
    while (!stopping_) {
        const std::size_t available = input_->size();
        if (available < block || failed_) {
            if (failed_) input_->consume(available);
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait_for(lock, std::chrono::milliseconds(5));
            continue;
        }
        if (available >= 3 * block) {
            // Too slow: skip to the newest audio instead of letting the delay grow. The skipped
            // time is heard as a dropout, because the output runs dry.
            input_->consume(available - block);
        }
        for (std::size_t i = 0; i < block; ++i) in[i] = input_->peek(i);
        input_->consume(block);

        const auto begin = Clock::now();
        try {
            transform_.transform(in.data(), out.data());
        } catch (const std::exception&) {
            failed_ = true;
            continue;
        }
        const std::chrono::duration<double, std::milli> elapsed = Clock::now() - begin;
        computeMs_ = elapsed.count();
        output_->write(out.data(), block);
    }
}

double AsyncBlockProcessor::latencyMs() const noexcept {
    const auto samples = static_cast<double>(transform_.blockSize() + transform_.lookahead());
    // The playback started as late as the first block came, and has kept that distance since. A
    // later block that takes longer uses up some of the margin, and is not heard later.
    const double first = firstMs_;
    return 1000.0 * samples / sampleRate_ + (first < 0.0 ? computeMs_.load() : first) +
           1000.0 * static_cast<double>(marginSamples_) / sampleRate_;
}

}  // namespace mimora
