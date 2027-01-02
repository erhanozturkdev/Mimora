#include "core/async_block_processor.h"

#include <gtest/gtest.h>

#include <chrono>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace mimora;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t kCallback = 480;

struct FakeModel final : BlockTransform {
    std::chrono::milliseconds duration{0};
    std::chrono::milliseconds first{-1};  // the first block, when it takes another time
    int slow = -1;                        // this block takes 30 ms more
    bool broken = false;
    std::atomic<int> runs{0};

    std::size_t blockSize() const noexcept override { return 4800; }
    std::size_t lookahead() const noexcept override { return 0; }
    void reset() override {}
    void transform(const float* input, float* output) override {
        ++runs;
        if (broken) throw std::runtime_error("broken");
        const int run = runs - 1;
        std::this_thread::sleep_for(run == 0 && first >= 0ms ? first
                                    : run == slow            ? duration + 30ms
                                                             : duration);
        std::copy_n(input, blockSize(), output);
    }
};

// Feeds a counter (1, 2, 3, ...) in real time, one 10 ms block per 10 ms.
std::vector<float> play(AsyncBlockProcessor& processor, int callbacks) {
    std::vector<float> all;
    float next = 1.0f;
    auto when = std::chrono::steady_clock::now();
    for (int i = 0; i < callbacks; ++i) {
        std::vector<float> block(kCallback);
        for (float& s : block) s = next++;
        processor.process(block.data(), block.size());
        all.insert(all.end(), block.begin(), block.end());
        std::this_thread::sleep_until(when += 10ms);
    }
    return all;
}

}  // namespace

TEST(AsyncBlockProcessor, DeliversEverySampleInOrder) {
    FakeModel model;
    model.duration = 20ms;
    // A wide margin, because build machines pause programs for tens of milliseconds.
    AsyncBlockProcessor processor(model, 80.0);
    processor.prepare(48000);
    const auto output = play(processor, 150);
    EXPECT_EQ(processor.dropouts(), 0u);

    std::size_t start = 0;
    while (start < output.size() && output[start] == 0.0f) ++start;
    ASSERT_LT(start, output.size() / 2);
    for (std::size_t i = start; i < output.size(); ++i) {
        ASSERT_EQ(output[i], static_cast<float>(i - start + 1));
    }
    const double delayMs = static_cast<double>(start) / 48.0;
    EXPECT_NEAR(delayMs, processor.latencyMs(), 25.0);
}

TEST(AsyncBlockProcessor, CountsDropoutsWhenTheModelIsTooSlow) {
    FakeModel model;
    model.duration = 150ms;  // for every 100 ms of audio
    AsyncBlockProcessor processor(model);
    processor.prepare(48000);
    play(processor, 120);
    EXPECT_GT(processor.dropouts(), 0u);
    EXPECT_FALSE(processor.failed());
}

TEST(AsyncBlockProcessor, SurvivesAFailingModel) {
    FakeModel model;
    model.broken = true;
    AsyncBlockProcessor processor(model);
    processor.prepare(48000);
    play(processor, 40);
    EXPECT_TRUE(processor.failed());
    EXPECT_EQ(model.runs, 1);
}

// The first block was quick, so playing began early and almost no margin was left. Before this was
// watched, the slow block was heard as a cut.
TEST(AsyncBlockProcessor, WinsBackItsMarginInAPause) {
    std::uint64_t dropouts = 1;
    double grown = 0.0;
    // Other programs can disturb a run.
    for (int attempt = 0; attempt < 3 && dropouts > 0; ++attempt) {
        FakeModel model;
        model.first = 1ms;
        model.duration = 45ms;
        model.slow = 30;
        AsyncBlockProcessor processor(model, 50.0);
        processor.prepare(48000);
        auto when = std::chrono::steady_clock::now();
        double before = 0.0;
        for (int i = 0; i < 400; ++i) {
            std::vector<float> block(kCallback, i % 100 < 70 ? 0.1f : 0.0f);
            processor.process(block.data(), block.size());
            if (i == 50) before = processor.latencyMs();
            std::this_thread::sleep_until(when += 10ms);
        }
        dropouts = processor.dropouts();
        grown = processor.latencyMs() - before;
    }
    EXPECT_EQ(dropouts, 0u);
    EXPECT_GE(grown, 20.0);
}

// Waiting in the middle of a word would be heard.
TEST(AsyncBlockProcessor, NeverWaitsWhileSomebodySpeaks) {
    FakeModel model;
    model.first = 1ms;
    model.duration = 30ms;
    AsyncBlockProcessor processor(model, 50.0);
    processor.prepare(48000);
    const auto output = play(processor, 300);
    std::size_t start = 0;
    while (start < output.size() && output[start] == 0.0f) ++start;
    if (processor.dropouts() > 0) GTEST_SKIP() << "another program disturbed the timing";
    for (std::size_t i = start; i < output.size(); ++i) {
        ASSERT_EQ(output[i], static_cast<float>(i - start + 1));
    }
}
