// Offline tool: runs the processing chain on a file, without any audio device.
#include <chrono>
#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/file_processor.h"
#include "core/noise_reducer.h"
#include "core/pitch_shifter.h"
#include "rvc/voice_converter.h"

namespace fs = std::filesystem;

namespace {

constexpr const char* kUsage =
    "Usage: mimora-cli <input> <output.wav> [options]\n"
    "  --pitch <semitones>   shift the pitch, -12 to 12\n"
    "  --encoder <file>      speech encoder (.onnx), together with --voice\n"
    "  --voice <file>        RVC voice model (.onnx)\n"
    "  --pitch-model <file>  pitch network (.onnx), optional with --voice\n"
    "  --reduce-noise        take the noise of the room out first\n"
    "  --cpu                 do not use the graphics card\n";

float semitonesFrom(const std::string& text) {
    std::size_t used = 0;
    float value = std::numeric_limits<float>::quiet_NaN();
    try {
        value = std::stof(text, &used);
    } catch (const std::exception&) {
    }
    if (used != text.size() || !(value >= -12.0f && value <= 12.0f)) {
        throw std::runtime_error("--pitch needs a number from -12 to 12, not \"" + text + "\"");
    }
    return value;
}

int run(const std::vector<fs::path>& arguments) {
    std::vector<fs::path> files;
    std::map<std::string, fs::path> options;
    bool cpu = false;
    bool reduceNoise = false;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const std::string text = arguments[i].u8string();
        if (text == "--cpu") {
            cpu = true;
        } else if (text == "--reduce-noise") {
            reduceNoise = true;
        } else if (text == "--pitch" || text == "--encoder" || text == "--voice" ||
                   text == "--pitch-model") {
            if (++i == arguments.size()) {
                std::cerr << kUsage;
                return 2;
            }
            options[text] = arguments[i];
        } else {
            files.push_back(arguments[i]);
        }
    }
    if (files.size() != 2 || options.count("--encoder") != options.count("--voice")) {
        std::cerr << kUsage;
        return 2;
    }

    try {
        const float pitch =
            options.count("--pitch") ? semitonesFrom(options["--pitch"].u8string()) : 0.0f;
        if (options.count("--voice")) {
            const auto device = cpu ? mimora::ComputeDevice::Cpu : mimora::ComputeDevice::Auto;
            mimora::RvcModel model(options["--encoder"], options["--voice"], device);
            std::optional<mimora::PitchModel> pitchModel;
            if (options.count("--pitch-model"))
                pitchModel.emplace(options["--pitch-model"], device);
            mimora::VoiceConverter converter(model, {}, pitchModel ? &*pitchModel : nullptr);
            converter.setSemitones(pitch);
            converter.setNoiseReduction(reduceNoise);
            std::cout << "Running on " << model.deviceName() << '\n';
            const auto begin = std::chrono::steady_clock::now();
            mimora::processFile(files[0], files[1], converter, mimora::kSyntheticComment);
            const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - begin;
            std::cout << "Took " << elapsed.count() << " s\n";
        } else {
            mimora::PitchShifter shifter;
            shifter.setSemitones(pitch);
            mimora::PassthroughProcessor passthrough;
            mimora::NoiseReducedProcessor reduced;
            mimora::AudioProcessor* processor = &passthrough;
            if (pitch != 0.0f) processor = &shifter;
            if (reduceNoise) {
                reduced.setEffect(*processor);
                processor = &reduced;
            }
            mimora::processFile(files[0], files[1], *processor,
                                pitch != 0.0f ? mimora::kSyntheticComment : "");
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
    return 0;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    return run({argv + (argc > 0 ? 1 : 0), argv + argc});
}
