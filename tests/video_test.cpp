#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <opencv2/imgproc.hpp>
#include <stdexcept>
#include <thread>
#include <vector>

#include "core/video_filter.h"
#include "video_io/standby_sink.h"
#include "video_io/video_engine.h"

using namespace mimora;

namespace {

cv::Mat testImage() {
    cv::Mat image;
    createTestPattern(VideoEngine::kSize, 1000)->read(image);
    return image;
}

bool equal(const cv::Mat& a, const cv::Mat& b) {
    return a.size() == b.size() && a.type() == b.type() && cv::norm(a, b, cv::NORM_INF) == 0.0;
}

}  // namespace

TEST(VideoFilter, EveryEffectKeepsTheFormatAndChangesTheImage) {
    const cv::Mat original = testImage();
    for (const auto effect : {VideoEffect::Grayscale, VideoEffect::Blur, VideoEffect::Pixelate,
                              VideoEffect::Cartoon, VideoEffect::Invert}) {
        cv::Mat frame = original.clone();
        applyVideoSettings(frame, {effect, false});
        EXPECT_EQ(frame.size(), original.size());
        EXPECT_EQ(frame.type(), CV_8UC3);
        EXPECT_TRUE(frame.isContinuous());
        EXPECT_FALSE(equal(frame, original)) << static_cast<int>(effect);
    }
}

TEST(VideoFilter, PutsEffectsOnTopOfEachOther) {
    VideoEffects effects(VideoEffect::Grayscale);
    effects.toggle(VideoEffect::Invert);
    cv::Mat both = testImage(), gray = testImage();
    applyVideoSettings(both, {effects, false});
    applyVideoSettings(gray, {VideoEffect::Grayscale, false});
    cv::bitwise_not(gray, gray);
    EXPECT_TRUE(equal(both, gray));
    EXPECT_EQ(VideoEffects::fromBits(effects.bits()), effects);

    effects.toggle(VideoEffect::Grayscale);
    EXPECT_EQ(effects, VideoEffects(VideoEffect::Invert));
    effects.toggle(VideoEffect::None);
    EXPECT_TRUE(effects.empty());
}

TEST(VideoFilter, KeepsOnlyTheLastOfBlurAndPixelate) {
    VideoEffects effects(VideoEffect::Blur);
    effects.toggle(VideoEffect::Cartoon);
    effects.toggle(VideoEffect::Pixelate);
    EXPECT_FALSE(effects.has(VideoEffect::Blur));
    EXPECT_TRUE(effects.has(VideoEffect::Pixelate));
    EXPECT_TRUE(effects.has(VideoEffect::Cartoon));
}

TEST(VideoFilter, MirrorsLeftAndRight) {
    const cv::Mat original = testImage();
    cv::Mat frame = original.clone();
    applyVideoSettings(frame, {VideoEffect::None, true});
    EXPECT_EQ(frame.at<cv::Vec3b>(10, 0), original.at<cv::Vec3b>(10, original.cols - 1));
    applyVideoSettings(frame, {VideoEffect::None, true});
    EXPECT_TRUE(equal(frame, original));
}

TEST(VideoFilter, FitsOtherShapesWithBlackBars) {
    const cv::Mat source(480, 640, CV_8UC3, cv::Scalar::all(200));
    cv::Mat frame;
    fitFrame(source, frame, VideoEngine::kSize);
    EXPECT_EQ(frame.size(), VideoEngine::kSize);
    EXPECT_EQ(frame.at<cv::Vec3b>(360, 10), cv::Vec3b(0, 0, 0));
    EXPECT_EQ(frame.at<cv::Vec3b>(360, 640), cv::Vec3b(200, 200, 200));
}

TEST(VideoFilter, IsFastEnoughFor30Fps) {
    const cv::Mat original = testImage();
    for (const auto effect : {VideoEffect::Grayscale, VideoEffect::Blur, VideoEffect::Pixelate,
                              VideoEffect::Cartoon, VideoEffect::Invert}) {
        double best = 1e9;
        for (int i = 0; i < 10; ++i) {
            cv::Mat frame = original.clone();
            const auto begin = std::chrono::steady_clock::now();
            applyVideoSettings(frame, {effect, true});
            const std::chrono::duration<double, std::milli> t =
                std::chrono::steady_clock::now() - begin;
            best = std::min(best, t.count());
        }
        printf("effect %d: %.1f ms\n", static_cast<int>(effect), best);
        EXPECT_LT(best, 33.0) << static_cast<int>(effect);
    }
}

TEST(VideoEngine, SendsFilteredFramesToTheOutput) {
    struct Sink final : FrameSink {
        std::atomic<int>& count;
        explicit Sink(std::atomic<int>& c) : count(c) {}
        void send(const cv::Mat& frame) override {
            if (frame.size() == VideoEngine::kSize && frame.isContinuous()) ++count;
        }
    };
    std::atomic<int> sent{0};
    VideoEngine engine;
    engine.setSettings({VideoEffect::Grayscale, false});
    engine.start([] { return createTestPattern({640, 480}, 30); },
                 [&] { return std::make_unique<Sink>(sent); });
    std::this_thread::sleep_for(std::chrono::seconds(2));
    cv::Mat preview;
    EXPECT_TRUE(engine.takePreview(preview));
    const VideoStatus status = engine.status();
    engine.stop();
    EXPECT_FALSE(status.failed) << status.error;
    EXPECT_GT(sent, 30);
    const cv::Vec3b pixel = preview.at<cv::Vec3b>(100, 400);
    EXPECT_EQ(pixel[0], pixel[2]);
}

TEST(VideoEngine, SendsOnlyWhileSendingIsOn) {
    struct Sink final : FrameSink {
        std::atomic<int>& open;
        std::atomic<int>& count;
        Sink(std::atomic<int>& o, std::atomic<int>& c) : open(o), count(c) { ++open; }
        ~Sink() override { --open; }
        void send(const cv::Mat&) override { ++count; }
    };
    std::atomic<int> open{0};
    std::atomic<int> sent{0};
    const auto wait = [] { std::this_thread::sleep_for(std::chrono::milliseconds(400)); };
    VideoEngine engine;
    engine.setSending(false);
    engine.setSettings({VideoEffect::Grayscale, false});
    engine.start([] { return createTestPattern({640, 480}, 30); },
                 [&] { return std::make_unique<Sink>(open, sent); });
    wait();
    cv::Mat frame;
    EXPECT_TRUE(engine.takePreview(frame));
    EXPECT_EQ(sent, 0);
    EXPECT_EQ(open, 0);

    engine.setSending(true);
    wait();
    EXPECT_GT(sent, 0);
    EXPECT_EQ(open, 1);

    engine.setSending(false);
    wait();
    const int before = sent;
    EXPECT_EQ(open, 0);
    wait();
    EXPECT_EQ(sent, before);

    // The filter list needs the picture without the current filter.
    engine.takeUnfiltered(frame);
    wait();
    ASSERT_TRUE(engine.takeUnfiltered(frame));
    const cv::Vec3b pixel = frame.at<cv::Vec3b>(100, 400);
    EXPECT_FALSE(pixel[0] == pixel[1] && pixel[1] == pixel[2]);
}

// The picture has to wait for a voice that takes long to convert, or the lips do not match.
TEST(VideoEngine, HoldsTheOutputBackAsLongAsTheVoiceTakes) {
    using Clock = std::chrono::steady_clock;
    struct Source final : FrameSource {
        Clock::time_point start;
        explicit Source(Clock::time_point s) : start(s) {}
        bool read(cv::Mat& frame) override {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            // The brightness tells when the picture was taken, in steps of 10 ms.
            const auto age = std::chrono::duration<double, std::milli>(Clock::now() - start);
            frame = cv::Mat(VideoEngine::kSize, CV_8UC3, cv::Scalar::all(age.count() / 10.0));
            return true;
        }
    };
    struct Sink final : FrameSink {
        Clock::time_point start;
        std::vector<double>& delays;
        Sink(Clock::time_point s, std::vector<double>& d) : start(s), delays(d) {}
        void send(const cv::Mat& frame) override {
            const auto now = std::chrono::duration<double, std::milli>(Clock::now() - start);
            delays.push_back(now.count() - 10.0 * frame.at<cv::Vec3b>(0, 0)[0]);
        }
    };
    const auto start = Clock::now();
    std::vector<double> delays;
    VideoEngine engine;
    engine.setDelay(std::chrono::milliseconds(200));
    engine.start([&] { return std::make_unique<Source>(start); },
                 [&] { return std::make_unique<Sink>(start, delays); });
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    engine.stop();
    ASSERT_GT(delays.size(), 20u);
    std::nth_element(delays.begin(), delays.begin() + 10, delays.end());
    EXPECT_NEAR(delays[10], 215.0, 30.0);  // up to one picture more
}

namespace {

// Tells the bare picture (bright) from the one the step has changed (black).
struct BareCounter final : FrameSink {
    std::atomic<int>& bare;
    std::atomic<int>& hidden;
    BareCounter(std::atomic<int>& b, std::atomic<int>& h) : bare(b), hidden(h) {}
    void send(const cv::Mat& frame) override {
        ++(frame.at<cv::Vec3b>(5, 5)[0] > 0 ? bare : hidden);
    }
};

}  // namespace

// Someone who puts on a mask on air does not want to be seen without it from then on, also not in
// the pictures that were waiting for the voice. Only one may be on its way already.
TEST(VideoEngine, SendsNoOlderPictureAfterTheStepHasChanged) {
    for (const int delay : {0, 300}) {
        std::atomic<int> bare{0};
        std::atomic<int> hidden{0};
        VideoEngine engine;
        engine.setDelay(std::chrono::milliseconds(delay));
        engine.start([] { return createTestPattern(VideoEngine::kSize, 30); },
                     [&] { return std::make_unique<BareCounter>(bare, hidden); });
        std::this_thread::sleep_for(std::chrono::milliseconds(delay + 500));
        EXPECT_GT(bare, 0);
        engine.setStep([](cv::Mat& frame) { frame.setTo(cv::Scalar::all(0)); });
        bare = 0;
        std::this_thread::sleep_for(std::chrono::milliseconds(delay + 500));
        EXPECT_LE(bare, 1) << delay;
        EXPECT_GT(hidden, 0) << delay;
    }
}

TEST(VideoEngine, SendsNoOlderPictureAfterTheEffectHasChanged) {
    std::atomic<int> bare{0};
    std::atomic<int> hidden{0};
    VideoEngine engine;
    engine.setDelay(std::chrono::milliseconds(300));
    engine.start([] { return createTestPattern(VideoEngine::kSize, 30); },
                 [&] { return std::make_unique<BareCounter>(bare, hidden); });
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    engine.setSettings({VideoEffect::Invert, false});  // makes the white corner black
    bare = 0;
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    EXPECT_LE(bare, 1);
    EXPECT_GT(hidden, 0);
}

// The last picture of the user would stay on the virtual camera until the engine gives up.
TEST(VideoEngine, ClosesTheOutputAlsoWhileTheCameraFails) {
    struct Failing final : FrameSource {
        int left = 3;
        bool read(cv::Mat& frame) override {
            if (left-- <= 0) return false;
            frame = cv::Mat(VideoEngine::kSize, CV_8UC3, cv::Scalar::all(200));
            return true;
        }
    };
    struct Sink final : FrameSink {
        std::atomic<int>& open;
        explicit Sink(std::atomic<int>& o) : open(o) { ++open; }
        ~Sink() override { --open; }
        void send(const cv::Mat&) override {}
    };
    std::atomic<int> open{0};
    VideoEngine engine;
    engine.start([] { return std::make_unique<Failing>(); },
                 [&] { return std::make_unique<Sink>(open); });
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    EXPECT_EQ(open, 1);
    engine.setSending(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    EXPECT_EQ(open, 0);
    EXPECT_FALSE(engine.status().failed);
}

TEST(VideoEngine, ReportsAFailingCamera) {
    VideoEngine engine;
    engine.start([]() -> std::unique_ptr<FrameSource> { throw std::runtime_error("no camera"); },
                 {});
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    EXPECT_TRUE(engine.status().failed);
    EXPECT_EQ(engine.status().error, "no camera");
}

TEST(VideoEngine, ReportsACameraWithoutImages) {
    struct Silent final : FrameSource {
        bool read(cv::Mat&) override { return false; }
    };
    VideoEngine engine;
    engine.start([] { return std::make_unique<Silent>(); }, {});
    std::this_thread::sleep_for(std::chrono::seconds(1));
    EXPECT_FALSE(engine.status().failed);  // it may still be starting
    for (int i = 0; i < 60 && !engine.status().failed; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    EXPECT_TRUE(engine.status().failed);
}

TEST(StandbySink, ShowsTheStillPictureUnlessSending) {
    struct Sink final : FrameSink {
        explicit Sink(std::vector<int>& values) : values_(values) {}
        void send(const cv::Mat& frame) override { values_.push_back(frame.at<uchar>(0)); }
        std::vector<int>& values_;
    };
    std::vector<int> values;
    int opened = 0;
    StandbySink standby(
        [&] {
            ++opened;
            return std::make_unique<Sink>(values);
        },
        cv::Mat(1, 1, CV_8U, cv::Scalar(7)));
    EXPECT_EQ(opened, 0);
    EXPECT_TRUE(standby.open());
    EXPECT_TRUE(standby.open());
    {
        const auto live = standby.lease();
        live->send(cv::Mat(1, 1, CV_8U, cv::Scalar(200)));
    }
    standby.lease();
    EXPECT_EQ(opened, 1);
    EXPECT_EQ(values, (std::vector<int>{7, 200, 7, 7}));
}

TEST(StandbySink, ReportsACameraThatCannotBeOpened) {
    StandbySink standby([]() -> std::unique_ptr<FrameSink> { throw std::runtime_error("busy"); },
                        cv::Mat(1, 1, CV_8U));
    EXPECT_FALSE(standby.open());
    EXPECT_THROW(standby.lease(), std::runtime_error);
}
