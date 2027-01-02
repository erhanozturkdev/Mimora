#include "video_io/video_engine.h"

#include <chrono>
#include <deque>
#include <exception>
#include <stdexcept>
#include <utility>

namespace mimora {
namespace {

constexpr std::chrono::seconds kLongestSilence{4};

}  // namespace

void VideoEngine::start(SourceFactory source, SinkFactory sink) {
    stop();
    stopping_ = false;
    status_ = {};
    previewIsNew_ = false;
    unfilteredIsNew_ = false;
    thread_ = std::thread([this, source = std::move(source), sink = std::move(sink)] {
        try {
            run(source, sink);
        } catch (const std::exception& e) {
            const std::lock_guard<std::mutex> lock(mutex_);
            status_.failed = true;
            status_.error = e.what();
        }
    });
}

void VideoEngine::stop() noexcept {
    stopping_ = true;
    if (thread_.joinable()) thread_.join();
}

void VideoEngine::setSettings(const VideoSettings& settings) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (settings.effects != settings_.effects) ++look_;
    settings_ = settings;
}

void VideoEngine::setStep(FrameStep step) {
    const std::lock_guard<std::mutex> lock(mutex_);
    ++look_;
    step_ = std::move(step);
}

VideoStatus VideoEngine::status() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return status_;
}

bool VideoEngine::takePreview(cv::Mat& frame) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!previewIsNew_) return false;
    preview_.copyTo(frame);
    previewIsNew_ = false;
    return true;
}

bool VideoEngine::takeUnfiltered(cv::Mat& frame) {
    const std::lock_guard<std::mutex> lock(mutex_);
    unfilteredWanted_ = !unfilteredIsNew_;
    if (!unfilteredIsNew_) return false;
    unfiltered_.copyTo(frame);
    unfilteredIsNew_ = false;
    return true;
}

void VideoEngine::run(const SourceFactory& makeSource, const SinkFactory& makeSink) {
    using Clock = std::chrono::steady_clock;
    using Milliseconds = std::chrono::duration<double, std::milli>;

    const std::unique_ptr<FrameSource> source = makeSource();
    std::unique_ptr<FrameSink> sink;
    struct Waiting {
        Clock::time_point taken;
        cv::Mat frame;
    };
    std::deque<Waiting> waiting;  // for the delay, oldest first
    unsigned waitingLook = look_;

    cv::Mat raw, frame;
    auto lastImage = Clock::now();
    std::uint64_t counted = 0;
    auto windowStart = Clock::now();
    while (!stopping_) {
        if (!source->read(raw)) {
            // Cameras drop single frames, above all right after opening.
            if (Clock::now() - lastImage > kLongestSilence) {
                throw std::runtime_error("The camera sends no images");
            }
            // The user may stop sending just then; others must not keep the last picture.
            if (!sending_) sink.reset();
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            continue;
        }

        const auto begin = Clock::now();
        lastImage = begin;
        VideoSettings settings;
        FrameStep step;
        unsigned look = 0;
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            settings = settings_;
            step = step_;
            look = look_;
        }
        if (look != waitingLook) waiting.clear();
        waitingLook = look;
        fitFrame(raw, frame, kSize);
        {
            const std::lock_guard<std::mutex> lock(mutex_);
            if (unfilteredWanted_) {
                frame.copyTo(unfiltered_);
                unfilteredWanted_ = false;
                unfilteredIsNew_ = true;
            }
        }
        if (step) step(frame);
        applyVideoSettings(frame, settings);
        if (!sending_) {
            sink.reset();
            waiting.clear();
        } else if (makeSink && look == look_) {
            if (!sink) sink = makeSink();
            const std::chrono::milliseconds delay(delayMs_);
            if (delay.count() <= 0) {
                waiting.clear();
                sink->send(frame);
            } else {
                waiting.push_back({begin, frame.clone()});
                cv::Mat due;
                while (!waiting.empty() && begin - waiting.front().taken >= delay) {
                    due = waiting.front().frame;
                    waiting.pop_front();
                }
                if (!due.empty()) sink->send(due);
            }
        }
        const auto end = Clock::now();

        ++counted;
        const double elapsed = Milliseconds(end - windowStart).count();
        const std::lock_guard<std::mutex> lock(mutex_);
        ++status_.frames;
        status_.processingMs = Milliseconds(end - begin).count();
        if (elapsed >= 1000.0) {
            status_.fps = 1000.0 * static_cast<double>(counted) / elapsed;
            counted = 0;
            windowStart = end;
        }
        frame.copyTo(preview_);
        previewIsNew_ = true;
    }
}

}  // namespace mimora
