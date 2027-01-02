#include "core/record_play_processor.h"

#include <gtest/gtest.h>

#include <vector>

using namespace mimora;

namespace {

struct Doubler final : AudioProcessor {
    void prepare(unsigned) override {}
    void process(float* samples, std::size_t count) noexcept override {
        for (std::size_t i = 0; i < count; ++i) samples[i] *= 2.0f;
    }
};

}  // namespace

TEST(RecordPlayProcessor, StaysSilentThenPlaysTheEffectOnce) {
    Doubler effect;
    RecordPlayProcessor processor(0.1);
    processor.setEffect(effect);
    for (int run = 0; run < 2; ++run) {
        processor.prepare(1000);  // records 100 samples
        std::vector<float> heard;
        for (int block = 0; block < 10; ++block) {
            std::vector<float> samples(30);
            for (int i = 0; i < 30; ++i) samples[i] = static_cast<float>(block * 30 + i + 1);
            processor.process(samples.data(), samples.size());
            heard.insert(heard.end(), samples.begin(), samples.end());
        }
        // Recording ends inside the fourth block, so playing starts with the fifth.
        for (int i = 0; i < 120; ++i) EXPECT_EQ(heard[i], 0.0f) << i;
        for (int i = 0; i < 100; ++i) EXPECT_EQ(heard[120 + i], 2.0f * (i + 1)) << i;
        for (int i = 220; i < 300; ++i) EXPECT_EQ(heard[i], 0.0f) << i;
        EXPECT_EQ(processor.phase(), RecordPlayProcessor::Phase::Finished);
    }
}

TEST(RecordPlayProcessor, PlaysAsSoonAsTheRecordingIsFinished) {
    struct Late final : AudioProcessor {
        void prepare(unsigned) override {}
        void process(float*, std::size_t) noexcept override {}
        double latencyMs() const noexcept override { return 50.0; }
    } effect;
    RecordPlayProcessor processor(10.0);
    processor.setEffect(effect);
    for (int run = 0; run < 2; ++run) {
        processor.prepare(1000);
        std::vector<float> heard;
        for (int block = 0; block < 40; ++block) {
            if (block == 10) processor.finishRecording();  // after 100 samples
            std::vector<float> samples(10, static_cast<float>(block + 1));
            processor.process(samples.data(), samples.size());
            heard.insert(heard.end(), samples.begin(), samples.end());
        }
        // The 50 ms that the effect is late are recorded too.
        for (int i = 0; i < 150; ++i) EXPECT_EQ(heard[i], 0.0f) << i;
        for (int i = 0; i < 150; ++i) EXPECT_EQ(heard[150 + i], i / 10 + 1.0f) << i;
        for (int i = 300; i < 400; ++i) EXPECT_EQ(heard[i], 0.0f) << i;
        EXPECT_EQ(processor.phase(), RecordPlayProcessor::Phase::Finished);
    }
}
