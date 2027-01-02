// Gives recordings a pitch that is known exactly, as lessons for train_pitch.py.
//
// Needs the source of WORLD, https://github.com/mmorise/World (modified BSD licence):
//     cl /EHsc /O2 /std:c++17 /DNOMINMAX /I World\src resynthesise.cpp World\src\*.cpp
//
// resynthesise LIST: each line of LIST is "input output count seed". The input is raw float audio
// at 24 kHz. Writes output_0.raw, output_1.raw... and next to each a .f0 with one pitch in Hz for
// the middle of every 10 ms. Seed -1 keeps the voice as it is and only moves its pitch.
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "world/cheaptrick.h"
#include "world/d4c.h"
#include "world/harvest.h"
#include "world/synthesis.h"

namespace {

using Values = std::vector<double>;
using Frames = std::vector<Values>;

constexpr int kRate = 24000;
constexpr double kPeriod = 5.0;  // ms

std::vector<double*> rows(Frames& frames) {
    std::vector<double*> result;
    for (Values& frame : frames) result.push_back(frame.data());
    return result;
}

void write(const std::string& file, const std::vector<float>& values) {
    std::ofstream(file, std::ios::binary)
        .write(reinterpret_cast<const char*>(values.data()),
               static_cast<std::streamsize>(values.size() * sizeof(float)));
}

// The same spectrum for a mouth of another size.
Frames stretch(const Frames& frames, double factor) {
    Frames result = frames;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const double last = static_cast<double>(frames[i].size()) - 1.001;
        for (std::size_t k = 0; k < frames[i].size(); ++k) {
            const double at = std::min(static_cast<double>(k) / factor, last);
            const auto below = static_cast<std::size_t>(at);
            const double share = at - static_cast<double>(below);
            result[i][k] = frames[i][below] * (1 - share) + frames[i][below + 1] * share;
        }
    }
    return result;
}

void resynthesise(const std::string& input, const std::string& output, int count, int seed) {
    std::ifstream file(input, std::ios::binary | std::ios::ate);
    std::vector<float> samples(static_cast<std::size_t>(file.tellg()) / sizeof(float));
    file.seekg(0);
    file.read(reinterpret_cast<char*>(samples.data()),
              static_cast<std::streamsize>(samples.size() * sizeof(float)));
    const Values audio(samples.begin(), samples.end());
    const int length = static_cast<int>(audio.size());

    HarvestOption harvest;
    InitializeHarvestOption(&harvest);
    harvest.f0_floor = 50;
    harvest.f0_ceil = 600;
    harvest.frame_period = kPeriod;
    const int frames = GetSamplesForHarvest(kRate, length, kPeriod);
    Values times(frames), heard(frames);
    Harvest(audio.data(), length, kRate, &harvest, times.data(), heard.data());

    CheapTrickOption cheapTrick;
    InitializeCheapTrickOption(kRate, &cheapTrick);
    const int size = cheapTrick.fft_size;
    Frames spectrum(frames, Values(size / 2 + 1)), breath = spectrum;
    CheapTrick(audio.data(), length, kRate, times.data(), heard.data(), frames, &cheapTrick,
               rows(spectrum).data());
    D4COption d4c;
    InitializeD4COption(&d4c);
    D4C(audio.data(), length, kRate, times.data(), heard.data(), frames, size, &d4c,
        rows(breath).data());

    // What is nothing but breath has no pitch, whatever Harvest says.
    Values octaves;
    for (int i = 0; i < frames; ++i) {
        if (breath[i][4] > 0.99) heard[i] = 0;
        if (heard[i] > 0) octaves.push_back(std::log2(heard[i]));
    }
    if (octaves.size() < 20) return;
    std::nth_element(octaves.begin(), octaves.begin() + octaves.size() / 2, octaves.end());
    const double middle = octaves[octaves.size() / 2];

    for (int version = 0; version < count; ++version) {
        std::mt19937 random(seed * 1000 + version + 7);
        const auto between = [&](double low, double high) {
            return std::uniform_real_distribution<double>(low, high)(random);
        };
        double target = middle + (version - count / 2) * (5.0 / 12);
        double melody = 1, mouth = 1, vibrato = 0, vibratoRate = 5;
        if (seed >= 0) {
            target = std::log2(between(0, 1) < 0.1
                                   ? between(400, 750)
                                   : std::exp2(between(std::log2(65.0), std::log2(430.0))));
            melody = between(0.4, 1.7);
            mouth = std::exp2(0.25 * (target - middle) + between(-0.2, 0.2));
            mouth = std::clamp(mouth, 0.75, 1.45);
            if (between(0, 1) < 0.35) {
                vibrato = between(0, 0.5) / 12;
                vibratoRate = between(3, 7);
            }
        }
        constexpr double kTurn = 6.283185307179586;
        const double start = between(0, kTurn);
        Values pitch(frames);
        for (int i = 0; i < frames; ++i) {
            if (heard[i] <= 0) continue;
            const double octave = target + melody * (std::log2(heard[i]) - middle) +
                                  vibrato * std::sin(kTurn * vibratoRate * times[i] + start);
            pitch[i] = std::clamp(std::exp2(octave), 50.0, 1080.0);
        }
        Frames newSpectrum = stretch(spectrum, mouth), newBreath = stretch(breath, mouth);
        Values result(audio.size());
        Synthesis(pitch.data(), frames, rows(newSpectrum).data(), rows(newBreath).data(), size,
                  kPeriod, kRate, length, result.data());

        std::vector<float> middles;
        for (int i = 1; i < frames; i += 2) middles.push_back(static_cast<float>(pitch[i]));
        const std::string name = output + "_" + std::to_string(version);
        write(name + ".raw", {result.begin(), result.end()});
        write(name + ".f0", middles);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "resynthesise LIST\n";
        return 1;
    }
    std::ifstream list(argv[1]);
    std::string input, output;
    int count = 0, seed = 0;
    while (list >> input >> output >> count >> seed) resynthesise(input, output, count, seed);
}
