#include "core/f0_detector.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace mimora {
namespace {

// tools/training/features.py does the same; change both together.
constexpr float kRate = 16000.0f;
constexpr std::size_t kMinLag = 14;   // 1143 Hz
constexpr std::size_t kMaxLag = 320;  // 50 Hz
constexpr std::size_t kWindow = 480;  // 30 ms
constexpr std::size_t kSpan = kWindow + kMaxLag + 1;
// Compared are two windows one period apart, so the middle lies before that of the whole span. This
// is right for 160 Hz and within 5 ms for other voices.
constexpr std::size_t kBeforeCentre = (kWindow + 100) / 2;
constexpr float kSilence = 1e-6f;  // mean square, -60 dB

// The costs of a path through the frames. A dip is 0 for a perfect period and about 1 for noise.
constexpr float kWorstDip = 0.7f;
constexpr float kNoPitchCost = 0.45f;
constexpr float kOctaveCost = 0.03f;   // two periods look as much alike as one: prefer the shorter
constexpr float kMiddleOctave = 7.3f;  // log2 of the lag at 100 Hz, where that costs nothing
constexpr float kJumpCost = 1.2f;      // for every octave between neighbouring frames
constexpr float kSwitchCost = 0.4f;    // between pitch and no pitch
constexpr std::size_t kCandidates = 8;

struct Candidate {
    float octave = 0.0f;  // log2 of the lag
    float hz = 0.0f;      // 0: no pitch
    float cost = 0.0f;
    std::size_t previous = 0;
};

// The first one always is "no pitch".
struct Frame {
    std::array<Candidate, kCandidates + 1> candidates;
    std::size_t count = 1;
};

// How much the audio differs from itself `lag` samples later. Separate sums let the compiler add
// several samples at once, which is several times faster.
float difference(const float* x, std::size_t lag) {
    constexpr std::size_t kLanes = 16;
    static_assert(kWindow % kLanes == 0);
    std::array<float, kLanes> sums{};
    for (std::size_t i = 0; i < kWindow; i += kLanes) {
        for (std::size_t k = 0; k < kLanes; ++k) {
            const float d = x[i + k] - x[i + k + lag];
            sums[k] += d * d;
        }
    }
    float sum = 0.0f;
    for (const float part : sums) sum += part;
    return sum;
}

Frame analyse(const float* x) {
    Frame frame;
    frame.candidates[0].cost = kNoPitchCost;
    float energy = 0.0f;
    for (std::size_t i = 0; i < kWindow; ++i) energy += x[i] * x[i];
    if (energy < kSilence * static_cast<float>(kWindow)) return frame;

    // Cumulative-mean-normalised difference function (YIN).
    std::array<float, kMaxLag + 2> dip;
    dip[0] = 1.0f;
    float running = 0.0f;
    for (std::size_t lag = 1; lag <= kMaxLag + 1; ++lag) {
        const float sum = difference(x, lag);
        running += sum;
        dip[lag] = running > 0.0f ? sum * static_cast<float>(lag) / running : 1.0f;
    }

    for (std::size_t lag = kMinLag; lag <= kMaxLag; ++lag) {
        if (dip[lag] > kWorstDip || dip[lag] > dip[lag - 1] || dip[lag] >= dip[lag + 1]) continue;
        // Parabolic interpolation gives sub-sample precision.
        const float a = dip[lag - 1], b = dip[lag], c = dip[lag + 1];
        const float curve = a - 2.0f * b + c;
        const float offset = curve > 0.0f ? std::clamp(0.5f * (a - c) / curve, -0.5f, 0.5f) : 0.0f;
        const float period = static_cast<float>(lag) + offset;
        Candidate candidate;
        candidate.hz = kRate / period;
        candidate.octave = std::log2(period);
        candidate.cost = b + kOctaveCost * (candidate.octave - kMiddleOctave);

        const auto begin = frame.candidates.begin() + 1;
        if (frame.count <= kCandidates) {
            frame.candidates[frame.count++] = candidate;
        } else {
            const auto worst = std::max_element(
                begin, frame.candidates.end(),
                [](const Candidate& p, const Candidate& q) { return p.cost < q.cost; });
            if (candidate.cost < worst->cost) *worst = candidate;
        }
    }
    return frame;
}

float changeCost(const Candidate& from, const Candidate& to) {
    if ((from.hz > 0.0f) != (to.hz > 0.0f)) return kSwitchCost;
    return kJumpCost * std::fabs(from.octave - to.octave);  // 0 between two without pitch
}

}  // namespace

std::vector<float> detectF0(const std::vector<float>& audio16k) {
    std::vector<float> result(audio16k.size() / kF0Hop, 0.0f);
    if (audio16k.size() < kSpan || result.empty()) return result;

    // Looking at each frame alone picks a wrong octave now and then, which is heard as a cracking
    // voice. So choose the cheapest path through all frames instead (Viterbi).
    std::vector<Frame> frames(result.size());
    for (std::size_t n = 0; n < frames.size(); ++n) {
        // Centre the analysis on the frame, but stay inside the audio at both ends.
        const std::size_t centre = n * kF0Hop + kF0Hop / 2;
        const std::size_t begin = centre > kBeforeCentre ? centre - kBeforeCentre : 0;
        frames[n] = analyse(audio16k.data() + std::min(begin, audio16k.size() - kSpan));
        if (n == 0) continue;
        for (std::size_t i = 0; i < frames[n].count; ++i) {
            Candidate& candidate = frames[n].candidates[i];
            float cheapest = 1e30f;
            for (std::size_t k = 0; k < frames[n - 1].count; ++k) {
                const Candidate& before = frames[n - 1].candidates[k];
                const float cost = before.cost + changeCost(before, candidate);
                if (cost < cheapest) {
                    cheapest = cost;
                    candidate.previous = k;
                }
            }
            candidate.cost += cheapest;
        }
    }

    std::size_t chosen = 0;
    for (std::size_t i = 1; i < frames.back().count; ++i) {
        if (frames.back().candidates[i].cost < frames.back().candidates[chosen].cost) chosen = i;
    }
    for (std::size_t n = frames.size(); n-- > 0;) {
        result[n] = frames[n].candidates[chosen].hz;
        chosen = frames[n].candidates[chosen].previous;
    }
    return result;
}

void steadyF0(std::vector<float>& f0) {
    constexpr std::size_t kReach = 2;  // frames on each side
    constexpr std::size_t kLongestGap = 2;
    constexpr float kSamePitch = 0.3f;  // octaves between both sides of a gap

    const std::size_t size = f0.size();
    for (std::size_t i = 1; i < size; ++i) {
        if (f0[i] > 0.0f || f0[i - 1] <= 0.0f) continue;
        std::size_t end = i;
        while (end < size && f0[end] <= 0.0f) ++end;
        if (end == size || end - i > kLongestGap) continue;
        const float before = f0[i - 1];
        const float octaves = std::log2(f0[end] / before);
        if (std::fabs(octaves) >= kSamePitch) continue;
        const auto steps = static_cast<float>(end - i + 1);
        for (std::size_t k = i; k < end; ++k) {
            f0[k] = before * std::exp2(octaves * static_cast<float>(k - i + 1) / steps);
        }
    }

    // Never across a pause: the pitches on both sides have nothing to do with each other.
    const auto reachAt = [size](const std::vector<float>& curve, std::size_t i) {
        std::size_t left = 0, right = 0;
        while (left < kReach && i > left && curve[i - left - 1] > 0.0f) ++left;
        while (right < kReach && i + right + 1 < size && curve[i + right + 1] > 0.0f) ++right;
        return std::pair(left, right);
    };
    std::vector<float> middle = f0;
    for (std::size_t i = 0; i < size; ++i) {
        if (f0[i] <= 0.0f) continue;
        const auto [left, right] = reachAt(f0, i);
        const std::size_t reach = std::min(left, right);  // or a slope would move
        std::array<float, 2 * kReach + 1> near{};
        std::copy_n(f0.begin() + static_cast<std::ptrdiff_t>(i - reach), 2 * reach + 1,
                    near.begin());
        std::nth_element(near.begin(), near.begin() + static_cast<std::ptrdiff_t>(reach),
                         near.begin() + static_cast<std::ptrdiff_t>(2 * reach + 1));
        middle[i] = near[reach];
    }
    for (std::size_t i = 0; i < size; ++i) {
        if (middle[i] <= 0.0f) continue;
        const auto [left, right] = reachAt(middle, i);
        float sum = 0.0f, weights = 0.0f;
        for (std::size_t k = i - left; k <= i + right; ++k) {
            const auto away = static_cast<float>(k > i ? k - i : i - k);
            const float weight = static_cast<float>(kReach + 1) - away;
            sum += weight * std::log2(middle[k]);
            weights += weight;
        }
        f0[i] = std::exp2(sum / weights);
    }
}

}  // namespace mimora
