#pragma once

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace mimora {

// Turns speech into the same speech in another voice.
class VoiceModel {
public:
    // Random values the network needs for each 10 ms frame.
    static constexpr std::size_t kNoiseChannels = 192;

    virtual ~VoiceModel() = default;

    virtual unsigned sampleRate() const noexcept = 0;

    // The usual pitch of the person it was trained on, 0 when the file does not say.
    virtual float pitchHz() const noexcept { return 0.0f; }

    // `audio16k` holds f0.size() frames of 160 samples; f0.size() is even. `noise` holds
    // kNoiseChannels rows of f0.size() values. Writes the audio of frames [skip, f0.size()).
    virtual void synthesize(const std::vector<float>& audio16k, const std::vector<float>& f0,
                            const std::vector<float>& noise, std::size_t skip,
                            std::vector<float>& output) = 0;
};

enum class ComputeDevice {
    Auto,  // the graphics card where possible, otherwise the processor
    Cpu,
};

// An RVC v1 or v2 voice exported to ONNX (see tools/export_onnx.py), together with the shared
// ContentVec speech encoder.
class RvcModel final : public VoiceModel {
public:
    // Throws std::runtime_error when a file cannot be loaded or the two do not match.
    RvcModel(const std::filesystem::path& encoder, const std::filesystem::path& voice,
             ComputeDevice device = ComputeDevice::Auto);
    ~RvcModel() override;

    unsigned sampleRate() const noexcept override;
    float pitchHz() const noexcept override;
    const std::string& deviceName() const noexcept;

    void synthesize(const std::vector<float>& audio16k, const std::vector<float>& f0,
                    const std::vector<float>& noise, std::size_t skip,
                    std::vector<float>& output) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mimora
