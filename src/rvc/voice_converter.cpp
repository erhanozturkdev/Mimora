#include "rvc/voice_converter.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <stdexcept>

#include "core/f0_detector.h"

namespace mimora {
namespace {

constexpr float kSilencePeak = 0.001f;  // -60 dB

// What the voice models were trained on. Below it the parts could not be joined in step either.
constexpr float kLowestHz = 50.0f;
constexpr float kHighestHz = 1100.0f;

// How far the volume of the result follows that of the speaker; 0 leaves it to the model.
constexpr double kFollow = 0.75;
constexpr double kMostGain = 1.6;
constexpr double kUsualFrames = 500.0;  // 5 s of speech decide what is usual

// The same for the pitch of the speaker. It must not follow the melody of a sentence.
constexpr float kPitchFrames = 1500.0f;
constexpr float kFirstFrames = 30.0f;  // enough for a first guess

constexpr std::chrono::milliseconds kWakeTime(2500);  // for a graphics card to speed up

}  // namespace

VoiceConverter::VoiceConverter(VoiceModel& model, VoiceConverterOptions options,
                               PitchModel* pitchModel)
    : model_(model),
      pitchModel_(pitchModel),
      block_(options.blockFrames * kFrame),
      blockFrames_(options.blockFrames),
      frames_(options.contextFrames + options.blockFrames),
      fromModel_(model.sampleRate(), 48000) {
    if (options.blockFrames == 0 || options.blockFrames % 2 != 0 ||
        options.contextFrames % 2 != 0 || options.contextFrames < kTailFrames + kLeadFrames) {
        throw std::invalid_argument("VoiceConverter: invalid options");
    }
    reset();
}

void VoiceConverter::reset() {
    window_.assign(frames_ * kFrame, 0.0f);
    clean_.assign(frames_ * kFrame, 0.0f);
    speech_.assign(frames_, 0.0f);
    delayed_.assign(kFrame, 0.0f);
    reducer_.reset();
    usualIn_ = usualOut_ = usualResult_ = framesHeard_ = 0.0;
    framesSpoken_ = speakerHz_ > 0.0f ? kPitchFrames / 3.0f : 0.0f;
    region_.assign(kSearch + block_ + kCrossfade, 0.0f);
    tail_.assign(kCrossfade, 0.0f);
    std::normal_distribution<float> normal;
    noise_.resize(frames_ * VoiceModel::kNoiseChannels);
    for (float& value : noise_) value = normal(random_);
}

double VoiceConverter::warmUp() {
    std::vector<float> in(block_), out(block_);
    std::uniform_real_distribution<float> uniform(-0.1f, 0.1f);
    double fastest = 1e30;
    for (int run = 0; run < 3; ++run) {
        for (float& sample : in) sample = uniform(random_);
        const auto begin = std::chrono::steady_clock::now();
        transform(in.data(), out.data());
        const std::chrono::duration<double, std::milli> spent =
            std::chrono::steady_clock::now() - begin;
        fastest = std::min(fastest, spent.count());
    }
    reset();
    fastestMs_ = fastest;
    return fastest;
}

bool VoiceConverter::wakeUp() {
    const std::vector<float> in(block_, 0.0f);
    std::vector<float> out(block_);
    const auto begin = std::chrono::steady_clock::now();
    auto last = begin;
    int quick = 0;
    while (quick < 3 && last - begin < kWakeTime / 2) {
        transform(in.data(), out.data());
        const auto now = std::chrono::steady_clock::now();
        const std::chrono::duration<double, std::milli> spent = now - last;
        quick = fastestMs_ <= 0.0 || spent.count() < 1.4 * fastestMs_ ? quick + 1 : 0;
        last = now;
    }
    reset();
    return true;
}

void VoiceConverter::shift(const float* input) {
    std::copy(window_.begin() + static_cast<std::ptrdiff_t>(block_), window_.end(),
              window_.begin());
    std::copy_n(input, block_, window_.end() - static_cast<std::ptrdiff_t>(block_));

    std::copy(clean_.begin() + static_cast<std::ptrdiff_t>(block_), clean_.end(), clean_.begin());
    std::copy(speech_.begin() + static_cast<std::ptrdiff_t>(blockFrames_), speech_.end(),
              speech_.begin());
    const bool reduce = reduceNoise_;
    for (std::size_t i = 0; i < blockFrames_; ++i) {
        const float* from = input + i * kFrame;
        float* to = clean_.data() + clean_.size() - block_ + i * kFrame;
        float& speech = speech_[frames_ - blockFrames_ + i];
        if (reduce) {
            speech = reducer_.process(from, to);
        } else {
            std::copy(delayed_.begin(), delayed_.end(), to);
            speech = 1.0f;
        }
        std::copy_n(from, kFrame, delayed_.begin());
    }

    std::normal_distribution<float> normal;
    for (std::size_t channel = 0; channel < VoiceModel::kNoiseChannels; ++channel) {
        float* row = noise_.data() + channel * frames_;
        std::copy(row + blockFrames_, row + frames_, row);
        for (std::size_t i = frames_ - blockFrames_; i < frames_; ++i) row[i] = normal(random_);
    }
}

void VoiceConverter::runModel() {
    const std::size_t used = blockFrames_ + kTailFrames;
    const float* audible = clean_.data() + clean_.size() - used * kFrame;
    const bool silent = std::all_of(audible, audible + used * kFrame,
                                    [](float s) { return std::fabs(s) < kSilencePeak; });
    toModel_.process(window_.data(), window_.size(), window16k_);
    toModel_.process(clean_.data(), clean_.size(), clean16k_);
    std::vector<float> f0 = pitchModel_ ? pitchModel_->detect(clean16k_) : detectF0(clean16k_);
    f0.erase(f0.begin());  // the clean audio is one frame late
    f0.push_back(f0.back());
    steadyF0(f0);
    const float ratio = pitchRatio(f0);
    for (float& hz : f0) {
        if (hz > 0.0f) hz = std::clamp(hz * ratio, kLowestHz, kHighestHz);
    }

    const std::size_t skip = frames_ - used - kLeadFrames;
    model_.synthesize(window16k_, f0, noise_, skip, modelOutput_);
    if (silent) {
        // Voice models babble on silence, so nobody hears this. It still has to be computed: a
        // graphics card without work slows down, and then needs up to 200 ms for the first words.
        std::fill(region_.begin(), region_.end(), 0.0f);
        return;
    }
    fromModel_.process(modelOutput_.data(), modelOutput_.size(), output48k_);
    if (output48k_.size() < region_.size()) {
        throw std::runtime_error("The voice model returned too little audio");
    }
    std::copy(output48k_.end() - static_cast<std::ptrdiff_t>(region_.size()), output48k_.end(),
              region_.begin());
    followVolume();
}

float VoiceConverter::pitchRatio(const std::vector<float>& f0) {
    const float chosen = std::exp2(semitones_ / 12.0f);
    const float target = model_.pitchHz();
    if (!originalPitch_ || target <= 0.0f) return chosen;

    // Steps towards each frame that are equally long in both directions lead to the median, which
    // single wrong octaves do not disturb. Before anything is known the whole window decides.
    float usual = speakerHz_;
    if (usual <= 0.0f) {
        std::vector<float> voiced;
        for (const float hz : f0) {
            if (hz > 0.0f) voiced.push_back(hz);
        }
        if (voiced.empty()) return chosen;
        const auto middle = voiced.begin() + static_cast<std::ptrdiff_t>(voiced.size() / 2);
        std::nth_element(voiced.begin(), middle, voiced.end());
        usual = *middle;
        framesSpoken_ = static_cast<float>(voiced.size());
        if (framesSpoken_ >= kFirstFrames) speakerHz_ = usual;
    } else {
        for (std::size_t i = f0.size() - blockFrames_; i < f0.size(); ++i) {
            if (f0[i] <= 0.0f || speech_[i] < 0.5f) continue;
            framesSpoken_ = std::min(framesSpoken_ + 1.0f, kPitchFrames);
            const float step = std::min(0.02f, 3.0f / framesSpoken_ / 12.0f);  // octaves
            usual *= std::exp2(f0[i] > usual ? step : -step);
        }
        speakerHz_ = usual;
    }
    return chosen * target / usual;
}

// A voice model speaks everything, a whisper or the rest of a noise, about as loudly as what it
// was trained on. This gives back the loud and quiet moments of the speaker.
void VoiceConverter::followVolume() {
    constexpr std::size_t kHalf = 960;  // of the stretch each power is measured over: 40 ms
    const auto powerAt = [](const std::vector<float>& audio, std::size_t middle) {
        const std::size_t from = middle > kHalf ? middle - kHalf : 0;
        const std::size_t to = std::min(audio.size(), middle + kHalf);
        double sum = 0.0;
        for (std::size_t i = from; i < to; ++i) sum += static_cast<double>(audio[i]) * audio[i];
        return sum / static_cast<double>(to - from);
    };
    // A point every 10 ms. The clean audio is one frame late, so its end lies past the region.
    const std::size_t points = region_.size() / kFrame + 1;
    const std::size_t start = clean_.size() - region_.size();
    std::vector<double> gains(points);
    for (std::size_t i = 0; i < points; ++i) {
        const double in = powerAt(clean_, std::min(clean_.size(), start + (i + 1) * kFrame));
        const double out = powerAt(region_, i * kFrame);
        const std::size_t frame = std::min(frames_ - 1, (start / kFrame) + i + 1);
        // Pauses say nothing about how loudly somebody speaks.
        const bool counts =
            i < blockFrames_ && speech_[frame] > 0.5f && in > 0.03 * usualIn_ && in > 1e-6;
        if (counts) {
            framesHeard_ = std::min(framesHeard_ + 1.0, kUsualFrames);
            usualIn_ += (in - usualIn_) / framesHeard_;
            usualOut_ += (out - usualOut_) / framesHeard_;
        }
        const double wanted = usualIn_ > 0.0 ? in / usualIn_ : 1.0;
        const double given = usualOut_ > 0.0 ? out / usualOut_ : 1.0;
        gains[i] = std::min(kMostGain, std::pow(wanted / std::max(given, 1e-6), kFollow / 2.0));
        if (counts) usualResult_ += (out * gains[i] * gains[i] - usualResult_) / framesHeard_;
    }
    // On the whole the result is as loud as the model made it.
    const double all = std::clamp(std::sqrt(usualOut_ / std::max(usualResult_, 1e-9)), 1.0, 1.6);
    for (double& gain : gains) gain = std::min(kMostGain, gain * all);
    for (std::size_t i = 0; i < region_.size(); ++i) {
        const std::size_t point = i / kFrame;
        const double part = static_cast<double>(i % kFrame) / kFrame;
        region_[i] *= static_cast<float>(gains[point] * (1.0 - part) + gains[point + 1] * part);
    }
}

// Finds where the new audio continues the previous audio best, so that waves line up.
std::size_t VoiceConverter::findBestOffset(const float* region) const {
    double energy = 1e-9;
    for (std::size_t i = 0; i < kCrossfade; ++i) energy += region[i] * region[i];
    std::size_t best = 0;
    double bestScore = -1e30;
    for (std::size_t offset = 0; offset <= kSearch; ++offset) {
        float dot = 0.0f;
        for (std::size_t i = 0; i < kCrossfade; ++i) dot += tail_[i] * region[offset + i];
        const double score = dot / std::sqrt(energy);
        if (score > bestScore) {
            bestScore = score;
            best = offset;
        }
        const double leaving = region[offset];
        const double entering = region[offset + kCrossfade];
        energy = std::max(1e-9, energy - leaving * leaving + entering * entering);
    }
    return best;
}

void VoiceConverter::transform(const float* input, float* output) {
    shift(input);
    runModel();

    const float* source = region_.data() + findBestOffset(region_.data());
    float dot = 0.0f, before = 1e-9f, after = 1e-9f;
    for (std::size_t i = 0; i < kCrossfade; ++i) {
        dot += tail_[i] * source[i];
        before += tail_[i] * tail_[i];
        after += source[i] * source[i];
    }
    // Sounds without pitch, such as "s", never line up. Adding them up would leave a dip in the
    // volume at every join.
    const float alike = std::clamp(dot / std::sqrt(before * after), 0.0f, 1.0f);

    std::copy_n(source, block_, output);
    for (std::size_t i = 0; i < kCrossfade; ++i) {
        const float in = (static_cast<float>(i) + 0.5f) / static_cast<float>(kCrossfade);
        const float out = 1.0f - in;
        const float level = std::sqrt(in * in + out * out + 2.0f * alike * in * out);
        output[i] = (in * source[i] + out * tail_[i]) / level;
    }
    std::copy_n(source + block_, kCrossfade, tail_.begin());
}

VoiceConverterOptions fittingOptions(VoiceModel& model, PitchModel* pitchModel) {
    constexpr double kLargestLoad = 0.75;  // the rest is for games, video and slow moments
    // Longer blocks first; less context, which costs quality, only when those do not help.
    constexpr VoiceConverterOptions kChoices[] = {{10, 120}, {16, 120}, {24, 120}, {32, 120},
                                                  {32, 60},  {40, 60},  {50, 60}};
    // A sleeping graphics card is six times slower, and the long blocks that would be chosen then
    // leave it so much rest that it never wakes up. So keep it busy until the shortest ones fit.
    {
        const auto begin = std::chrono::steady_clock::now();
        VoiceConverter trial(model, kChoices[0], pitchModel);
        const double allowed = kLargestLoad * 10.0 * static_cast<double>(kChoices[0].blockFrames);
        do {
            if (trial.warmUp() <= allowed) return kChoices[0];
        } while (std::chrono::steady_clock::now() - begin < kWakeTime);
    }
    double perFrame = 0.0;  // milliseconds, as measured last
    for (const VoiceConverterOptions& choice : kChoices) {
        const double allowed = kLargestLoad * 10.0 * static_cast<double>(choice.blockFrames);
        const auto frames = static_cast<double>(choice.blockFrames + choice.contextFrames);
        // Trying takes time, so skip what is hopeless.
        if (perFrame * frames > 1.3 * allowed) continue;
        const double spent = VoiceConverter(model, choice, pitchModel).warmUp();
        if (spent <= allowed) return choice;
        perFrame = spent / frames;
    }
    return kChoices[std::size(kChoices) - 1];
}

}  // namespace mimora
