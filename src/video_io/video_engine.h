#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <opencv2/core.hpp>
#include <string>
#include <thread>

#include "core/video_filter.h"
#include "video_io/video_devices.h"

namespace mimora {

struct VideoStatus {
    std::uint64_t frames = 0;
    double fps = 0.0;           // average over the last second or so
    double processingMs = 0.0;  // filter and output, for the last frame
    bool failed = false;
    std::string error;  // set when failed
};

// Live path: FrameSource -> fit to size -> step -> filter -> FrameSink and preview, on its own
// thread. Public methods must be called from one thread.
class VideoEngine {
public:
    static inline const cv::Size kSize{1280, 720};
    static constexpr double kFps = 30.0;

    using SourceFactory = std::function<std::unique_ptr<FrameSource>()>;
    using SinkFactory = std::function<std::unique_ptr<FrameSink>()>;
    using FrameStep = std::function<void(cv::Mat&)>;

    VideoEngine() = default;
    ~VideoEngine() { stop(); }
    VideoEngine(const VideoEngine&) = delete;
    VideoEngine& operator=(const VideoEngine&) = delete;

    // The factories run on the video thread, where the devices are also used and closed. Problems
    // are reported through status(). `sink` may be empty for a preview without output.
    void start(SourceFactory source, SinkFactory sink);
    void stop() noexcept;
    bool isRunning() const noexcept { return thread_.joinable(); }

    // These two take effect at once: pictures made before a new effect or step, also those held
    // back by setDelay(), do not go out any more. The user has decided not to be seen like that.
    void setSettings(const VideoSettings& settings);
    // Changes each frame before the filter, on the video thread; may be empty. If it throws, the
    // engine stops, so a frame it should have changed never goes out.
    void setStep(FrameStep step);
    VideoStatus status() const;

    // The output only gets frames, and only exists, while this is on. The preview goes on.
    void setSending(bool sending) { sending_ = sending; }

    // Holds the output back, so that the lips match a voice that takes this long to convert. The
    // preview is not delayed.
    void setDelay(std::chrono::milliseconds delay) { delayMs_ = static_cast<int>(delay.count()); }

    // Copies a recent frame from before the step and the filter. Returns false, and asks the video
    // thread for one, when there is none yet.
    bool takeUnfiltered(cv::Mat& frame);

    // Copies the newest frame if there has been one since the last call.
    bool takePreview(cv::Mat& frame);

private:
    void run(const SourceFactory& makeSource, const SinkFactory& makeSink);

    std::thread thread_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> sending_{true};
    std::atomic<int> delayMs_{0};
    std::atomic<unsigned> look_{0};  // counts the changes of the effect and the step
    mutable std::mutex mutex_;       // guards everything below
    VideoSettings settings_;
    FrameStep step_;
    VideoStatus status_;
    cv::Mat preview_;
    bool previewIsNew_ = false;
    cv::Mat unfiltered_;
    bool unfilteredWanted_ = false;
    bool unfilteredIsNew_ = false;
};

}  // namespace mimora
