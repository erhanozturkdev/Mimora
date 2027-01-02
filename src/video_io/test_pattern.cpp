#include <chrono>
#include <opencv2/imgproc.hpp>
#include <thread>

#include "video_io/video_devices.h"

namespace mimora {
namespace {

class TestPattern final : public FrameSource {
public:
    TestPattern(cv::Size size, double fps) : size_(size), period_(1.0 / fps) {
        background_.create(size, CV_8UC3);
        const cv::Scalar bars[] = {{255, 255, 255}, {0, 255, 255}, {255, 255, 0}, {0, 255, 0},
                                   {255, 0, 255},   {0, 0, 255},   {255, 0, 0},   {0, 0, 0}};
        for (int i = 0; i < 8; ++i) {
            const int left = size.width * i / 8;
            const int right = size.width * (i + 1) / 8;
            background_(cv::Rect(left, 0, right - left, size.height)).setTo(bars[i]);
        }
    }

    bool read(cv::Mat& frame) override {
        next_ += std::chrono::duration_cast<Clock::duration>(period_);
        std::this_thread::sleep_until(next_);
        background_.copyTo(frame);
        const int radius = size_.height / 8;
        const int x = static_cast<int>(count_++ * 8 % static_cast<unsigned>(size_.width));
        cv::circle(frame, {x, size_.height / 2}, radius, {128, 128, 128}, cv::FILLED);
        return true;
    }

private:
    using Clock = std::chrono::steady_clock;
    const cv::Size size_;
    const std::chrono::duration<double> period_;
    Clock::time_point next_ = Clock::now();
    cv::Mat background_;
    unsigned count_ = 0;
};

}  // namespace

std::unique_ptr<FrameSource> createTestPattern(cv::Size size, double fps) {
    return std::make_unique<TestPattern>(size, fps);
}

}  // namespace mimora
