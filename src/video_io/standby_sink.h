#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <opencv2/core.hpp>

#include "video_io/video_devices.h"

namespace mimora {

// Keeps the virtual camera open while the user is not sending, with a still picture in it. Other
// applications can only use the camera when it is open at the moment they choose it. The picture
// also replaces the last image of the user once sending ends.
class StandbySink {
public:
    using Factory = std::function<std::unique_ptr<FrameSink>()>;

    StandbySink(Factory make, cv::Mat still);

    // Does nothing when it is open already. False when the camera cannot be opened.
    bool open() noexcept;

    // Closes and opens it, for when more cameras were installed. Sending goes on.
    bool reopen() noexcept;

    // For one stretch of sending; the still picture returns when the result is destroyed. Opens the
    // camera if needed and throws when that fails.
    std::unique_ptr<FrameSink> lease();

private:
    struct State {
        std::mutex mutex;
        Factory make;
        cv::Mat still;
        std::unique_ptr<FrameSink> sink;

        void open();
    };
    class Lease;

    std::shared_ptr<State> state_;
};

}  // namespace mimora
