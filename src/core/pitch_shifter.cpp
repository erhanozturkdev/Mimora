#include "core/pitch_shifter.h"

#include <algorithm>
#include <cmath>

namespace mimora {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kHalfTaps = 8;       // sinc zero crossings on each side
constexpr int kKernelSteps = 256;  // table entries between zero crossings
constexpr double kReach = 14.0;    // samples read() needs on each side at the highest speed

constexpr double kDelaySeconds = 0.024;
constexpr double kShortestPeriod = 1.0 / 500.0;
constexpr double kLongestPeriod = 1.0 / 70.0;
constexpr double kLongestResult = 1.0 / 35.0;  // a higher limit flattens the melody of deep voices
constexpr double kUnvoicedPeriod = 0.006;
constexpr double kPitchWindow = 0.025;
constexpr float kVoicedScore = 0.6f;
constexpr float kStillVoicedScore = 0.3f;  // a voice that goes on may be rougher
constexpr float kSamePitch = 0.8f;         // of the best score is enough near the last pitch
constexpr int kCoarse = 4;
constexpr double kPulseShare = 0.25;  // of a period, on each side of a stroke
constexpr double kPulseStep = 0.01;
constexpr double kPulsePull = 0.1;
constexpr double kLevelSeconds = 0.03;
constexpr double kMostLevel = 2.0;

constexpr double kTimbreShare = 0.3;  // how far the timbre follows the pitch

}  // namespace

PitchShifter::PitchShifter() {
    kernel_.resize(kHalfTaps * kKernelSteps + 2, 0.0f);
    for (int i = 0; i < kHalfTaps * kKernelSteps; ++i) {
        const double x = static_cast<double>(i) / kKernelSteps;
        const double sinc = i == 0 ? 1.0 : std::sin(kPi * x) / (kPi * x);
        kernel_[static_cast<std::size_t>(i)] =
            static_cast<float>(sinc * (0.5 + 0.5 * std::cos(kPi * x / kHalfTaps)));
    }
}

void PitchShifter::setSemitones(float semitones) noexcept {
    semitones_ = std::clamp(semitones, -kMaxSemitones, kMaxSemitones);
}

void PitchShifter::prepare(unsigned sampleRate) {
    rate_ = sampleRate;
    size_ = 1;
    while (static_cast<double>(size_) < 0.1 * rate_) size_ *= 2;
    history_.assign(static_cast<std::size_t>(2 * size_), 0.0f);
    coarseSize_ = size_ / kCoarse;
    coarse_.assign(static_cast<std::size_t>(2 * coarseSize_), 0.0f);
    scores_.assign(static_cast<std::size_t>(kLongestPeriod * rate_ / kCoarse) + 3, 0.0f);
    coarseNow_ = coarseSize_;
    coarseSum_ = 0.0f;
    coarseCount_ = 0;

    now_ = size_;  // the silence before the start can be read too
    delay_ = kDelaySeconds * rate_;
    period_ = kUnvoicedPeriod * rate_;
    voiced_ = false;
    nextCentre_ = static_cast<double>(now_);
    lastSource_ = -1.0;
    grains_ = {};
    powerIn_ = powerOut_ = 1e-9;
    powerDecay_ = std::exp(-1.0 / (kLevelSeconds * rate_));
    latencyMs_ = 1000.0 * kDelaySeconds;
}

void PitchShifter::push(float sample) noexcept {
    ++now_;
    const auto slot = static_cast<std::size_t>(now_ & (size_ - 1));
    history_[slot] = history_[slot + static_cast<std::size_t>(size_)] = sample;

    coarseSum_ += sample;
    if (++coarseCount_ < kCoarse) return;
    ++coarseNow_;
    const auto coarseSlot = static_cast<std::size_t>(coarseNow_ & (coarseSize_ - 1));
    coarse_[coarseSlot] = coarse_[coarseSlot + static_cast<std::size_t>(coarseSize_)] =
        coarseSum_ / static_cast<float>(kCoarse);
    coarseSum_ = 0.0f;
    coarseCount_ = 0;
}

float PitchShifter::at(std::int64_t position) const noexcept {
    return history_[static_cast<std::size_t>(position & (size_ - 1))];
}

// Reads between samples. At higher speeds the filter also removes what would alias.
float PitchShifter::read(double position, double speed) const noexcept {
    const double stretch = std::max(1.0, speed);
    const double reach = kHalfTaps * stretch;
    const auto first = static_cast<std::int64_t>(std::ceil(position - reach));
    const auto last = std::min(now_, static_cast<std::int64_t>(std::floor(position + reach)));
    const double scale = kKernelSteps / stretch;
    float sum = 0.0f;
    for (std::int64_t i = first; i <= last; ++i) {
        const double distance = std::fabs(static_cast<double>(i) - position) * scale;
        const auto index = static_cast<std::size_t>(distance);
        const auto part = static_cast<float>(distance - static_cast<double>(index));
        sum += at(i) * (kernel_[index] + part * (kernel_[index + 1] - kernel_[index]));
    }
    return sum / static_cast<float>(stretch);
}

// Compares the newest stretch of audio with the ones before it.
void PitchShifter::findPeriod() noexcept {
    const double coarseRate = rate_ / kCoarse;
    const auto length = static_cast<std::size_t>(kPitchWindow * coarseRate);
    const auto shortest = static_cast<std::size_t>(kShortestPeriod * coarseRate);
    const auto longest = static_cast<std::size_t>(kLongestPeriod * coarseRate);
    const float* newest = coarse_.data() + (coarseNow_ & (coarseSize_ - 1)) + coarseSize_ -
                          static_cast<std::ptrdiff_t>(length) + 1;

    float own = 1e-7f;
    for (std::size_t i = 0; i < length; ++i) own += newest[i] * newest[i];
    float highest = 0.0f;
    for (std::size_t lag = shortest - 1; lag <= longest + 1; ++lag) {
        const float* earlier = newest - static_cast<std::ptrdiff_t>(lag);
        float dot = 0.0f;
        float energy = 1e-7f;
        for (std::size_t i = 0; i < length; ++i) {
            dot += newest[i] * earlier[i];
            energy += earlier[i] * earlier[i];
        }
        scores_[lag] = 2.0f * dot / (own + energy);
    }
    std::size_t best = 0;
    for (std::size_t lag = shortest; lag <= longest; ++lag) {
        if (scores_[lag] >= scores_[lag - 1] && scores_[lag] >= scores_[lag + 1]) {
            highest = std::max(highest, scores_[lag]);
        }
    }
    const bool wasVoiced = voiced_;
    voiced_ = highest > (wasVoiced ? kStillVoicedScore : kVoicedScore);
    if (!voiced_) {
        period_ = kUnvoicedPeriod * rate_;
        return;
    }
    if (wasVoiced) {
        // A voice does not jump: stay near the last pitch as long as that fits.
        const double last = period_ / kCoarse;
        float closest = kSamePitch * highest;
        const auto from = std::max(shortest, static_cast<std::size_t>(last * 0.8));
        const auto to = std::min(longest, static_cast<std::size_t>(last * 1.25) + 1);
        for (std::size_t lag = from; lag <= to; ++lag) {
            if (scores_[lag] >= scores_[lag - 1] && scores_[lag] >= scores_[lag + 1] &&
                scores_[lag] > closest) {
                closest = scores_[lag];
                best = lag;
            }
        }
    }
    // Two periods look as much alike as one; take the first good match.
    for (std::size_t lag = shortest; lag <= longest && best == 0; ++lag) {
        if (scores_[lag] >= scores_[lag - 1] && scores_[lag] >= scores_[lag + 1] &&
            scores_[lag] > 0.9f * highest) {
            best = lag;
        }
    }
    const float before = scores_[best - 1];
    const float after = scores_[best + 1];
    const float bend = before - 2.0f * scores_[best] + after;
    const float offset = bend < 0.0f ? 0.5f * (before - after) / bend : 0.0f;
    period_ = (static_cast<double>(best) + std::clamp(offset, -0.5f, 0.5f)) * kCoarse;
}

// The place near `wanted` where the wave is at the same point of its period as in the last grain.
double PitchShifter::findSource(double wanted, double latest) const noexcept {
    const auto length = static_cast<std::int64_t>(period_);
    const auto reference = static_cast<std::int64_t>(std::lround(lastSource_)) - length;
    const auto last = static_cast<std::int64_t>(std::min(wanted + 0.5 * period_, latest));
    const std::int64_t first = last - length;
    if (reference < now_ - size_ + 1 || first - length < now_ - size_ + 1) return wanted;

    std::int64_t best = last;
    float bestScore = -2.0f;
    float scores[3] = {};
    float previous = -2.0f;
    bool wantsNext = false;
    for (std::int64_t place = first; place <= last; ++place) {
        const std::int64_t start = place - length;
        float dot = 0.0f;
        float energy = 1e-9f;
        for (std::int64_t i = 0; i < length; i += 2) {
            const float value = at(start + i);
            dot += at(reference + i) * value;
            energy += value * value;
        }
        const float score = dot / std::sqrt(energy);
        if (wantsNext) scores[2] = score;
        wantsNext = false;
        if (score > bestScore) {
            bestScore = score;
            best = place;
            scores[0] = previous;
            scores[1] = score;
            wantsNext = true;
        }
        previous = score;
    }
    double result = static_cast<double>(best);
    if (best > first && best < last) {
        const float bend = scores[0] - 2.0f * scores[1] + scores[2];
        if (bend < 0.0f) {
            result += std::clamp(0.5f * (scores[0] - scores[2]) / bend, -0.5f, 0.5f);
        }
    }
    // The reference was rounded; keep its fraction.
    return result + lastSource_ - static_cast<double>(std::lround(lastSource_));
}

// The loudest place within half a period. A grain around it holds one whole stroke of the vocal
// cords; cut between two strokes, neighbouring grains cancel each other out.
double PitchShifter::findPulse(double near, double latest) const noexcept {
    const auto half = static_cast<std::int64_t>(0.5 * period_);
    const auto reach = static_cast<std::int64_t>(kPulseShare * period_);
    const auto middle = static_cast<std::int64_t>(std::lround(near));
    const std::int64_t last = std::min(middle + half, static_cast<std::int64_t>(latest) - reach);
    const std::int64_t first = middle - half;
    if (first - reach < now_ - size_ + 1) return near;
    std::int64_t best = middle;
    float highest = 0.0f;
    for (std::int64_t place = first; place <= last; place += 2) {
        float energy = 0.0f;
        for (std::int64_t i = -reach; i <= reach; i += 2) {
            const float value = at(place + i);
            const float away = static_cast<float>(i) / static_cast<float>(reach + 1);
            energy += value * value * (1.0f - away * away);
        }
        if (energy > highest) {
            highest = energy;
            best = place;
        }
    }
    return static_cast<double>(best);
}

// How loud a vowel gets depends on where its new overtones fall. This gives every sound the
// loudness it had.
float PitchShifter::keepLevel(float in, float out) noexcept {
    const double share = 1.0 - powerDecay_;
    powerIn_ += share * (static_cast<double>(in) * in - powerIn_);
    powerOut_ += share * (static_cast<double>(out) * out - powerOut_);
    const double gain = std::sqrt((powerIn_ + 1e-9) / (powerOut_ + 1e-9));
    return out * static_cast<float>(std::clamp(gain, 1.0 / kMostLevel, kMostLevel));
}

void PitchShifter::startGrain() noexcept {
    const double ratio = std::exp2(semitones_ / 12.0);
    // Unvoiced sounds such as "s" have no pitch to move. Grains at another speed would not fit
    // together, which is heard as a buzz at the rate of the grains.
    const double speed = voiced_ ? std::pow(ratio, kTimbreShare) : 1.0;
    const double half = period_ / speed;
    const double centre = std::max(nextCentre_, static_cast<double>(now_) + half);

    const double wanted = centre - delay_;
    double source = wanted;
    if (voiced_) {
        const double latest = static_cast<double>(now_) - kReach;
        if (lastSource_ >= 0.0) source = findSource(wanted, latest);
        const double away = findPulse(source, latest) - source;
        // Only slowly while the voice goes on, or its pitch would tremble.
        const double most = kPulseStep * period_;
        source += lastSource_ >= 0.0 ? std::clamp(kPulsePull * away, -most, most) : away;
    }
    lastSource_ = voiced_ ? source : -1.0;

    const double deepest = std::max(period_, kLongestResult * rate_);
    const double spacing = voiced_ ? std::min(period_ / ratio, deepest) : period_;
    for (Grain& grain : grains_) {
        if (grain.gain > 0.0f) continue;
        grain.source = source;
        grain.age = static_cast<double>(now_) - centre;
        grain.half = half;
        grain.speed = speed;
        // As loud with fewer grains as with more.
        grain.gain = static_cast<float>(std::clamp(std::sqrt(spacing / half), 0.5, 1.3));
        break;
    }
    findPeriod();
    nextCentre_ = centre + spacing;
}

void PitchShifter::process(float* samples, std::size_t count) noexcept {
    const double timbre = std::exp2(kTimbreShare * semitones_ / 12.0);  // at the most
    for (std::size_t n = 0; n < count; ++n) {
        push(samples[n]);
        // One sample early, so that rounding never moves the centre.
        if (static_cast<double>(now_ + 1) >= nextCentre_ - period_ / (voiced_ ? timbre : 1.0))
            startGrain();

        float value = 0.0f;
        for (Grain& grain : grains_) {
            if (grain.gain <= 0.0f) continue;
            if (grain.age >= grain.half) {
                grain.gain = 0.0f;
                continue;
            }
            const double window = 0.5 + 0.5 * std::cos(kPi * grain.age / grain.half);
            value += grain.gain * static_cast<float>(window) *
                     read(grain.source + grain.age * grain.speed, grain.speed);
            grain.age += 1.0;
        }
        samples[n] = keepLevel(at(now_ - static_cast<std::int64_t>(delay_)), value);
    }
}

}  // namespace mimora
