#pragma once

#include <atomic>
#include <filesystem>
#include <future>
#include <memory>
#include <opencv2/core.hpp>

namespace mimora {

// Puts a character in the place of the picture and lets it do what the person in it does. The
// person never shows: until the character is ready, and after an error, the picture is hidden.
class AvatarActor {
public:
    // Loads in the background. `models` holds the files of ExpressionTracker.
    AvatarActor(const std::filesystem::path& file, const std::filesystem::path& models);
    ~AvatarActor();  // waits for the end of the loading

    void apply(cv::Mat& bgr);  // one frame of a video, on the video thread

    // These may be called from any thread.
    void calibrate() { calibrate_ = true; }  // the next second counts as the face at rest
    bool isReady() const { return ready_; }  // loaded, or failed: destroying it takes no time
    bool hasFailed() const { return failed_; }

private:
    struct Parts;

    std::future<std::unique_ptr<Parts>> loading_;
    std::unique_ptr<Parts> parts_;
    std::atomic<bool> ready_{false};
    std::atomic<bool> failed_{false};
    std::atomic<bool> calibrate_{false};
    int errors_ = 0;  // in a row
};

// The character of a file, at rest. Throws std::runtime_error when it cannot be used.
cv::Mat drawPortrait(const std::filesystem::path& file, cv::Size size);

}  // namespace mimora
