#include "core/wav_file.h"

#include <miniaudio.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>

namespace mimora {
namespace {

void check(ma_result result, const char* action, const std::filesystem::path& path) {
    if (result != MA_SUCCESS) {
        throw std::runtime_error(std::string(action) + " '" + path.u8string() +
                                 "': " + ma_result_description(result));
    }
}

// Adds the standard LIST/INFO/ICMT chunk to the end of a finished WAV file. WAV is little-endian,
// like every platform this runs on.
void appendComment(const std::filesystem::path& path, const std::string& comment) {
    std::string text = comment + '\0';
    if (text.size() % 2 != 0) text += '\0';
    const auto textSize = static_cast<std::uint32_t>(text.size());
    const std::uint32_t listSize = 4 + 8 + textSize;

    std::fstream file(path, std::ios::binary | std::ios::in | std::ios::out);
    file.seekp(0, std::ios::end);
    const auto put = [&](std::uint32_t value) {
        file.write(reinterpret_cast<const char*>(&value), sizeof(value));
    };
    file.write("LIST", 4);
    put(listSize);
    file.write("INFOICMT", 8);
    put(textSize);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    const auto riffSize = static_cast<std::uint32_t>(file.tellp()) - 8;
    file.seekp(4);
    put(riffSize);
    file.flush();
    if (!file) check(MA_IO_ERROR, "Cannot write", path);
}

}  // namespace

AudioClip readAudioFile(const std::filesystem::path& path) {
    const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 1, 0);
    ma_decoder decoder;
#ifdef _WIN32
    const ma_result opened = ma_decoder_init_file_w(path.c_str(), &config, &decoder);
#else
    const ma_result opened = ma_decoder_init_file(path.c_str(), &config, &decoder);
#endif
    check(opened, "Cannot read", path);

    AudioClip clip;
    clip.sampleRate = decoder.outputSampleRate;
    std::vector<float> block(4096);
    ma_result result = MA_SUCCESS;
    while (result == MA_SUCCESS) {
        ma_uint64 count = 0;
        result = ma_decoder_read_pcm_frames(&decoder, block.data(), block.size(), &count);
        clip.samples.insert(clip.samples.end(), block.begin(),
                            block.begin() + static_cast<std::ptrdiff_t>(count));
    }
    ma_decoder_uninit(&decoder);
    if (result != MA_AT_END) check(result, "Cannot read", path);
    return clip;
}

void writeWavFile(const std::filesystem::path& path, const AudioClip& clip,
                  const std::string& comment) {
    const ma_encoder_config config =
        ma_encoder_config_init(ma_encoding_format_wav, ma_format_f32, 1, clip.sampleRate);
    ma_encoder encoder;
#ifdef _WIN32
    const ma_result opened = ma_encoder_init_file_w(path.c_str(), &config, &encoder);
#else
    const ma_result opened = ma_encoder_init_file(path.c_str(), &config, &encoder);
#endif
    check(opened, "Cannot write", path);

    ma_uint64 written = 0;
    ma_result result = MA_SUCCESS;
    if (!clip.samples.empty()) {
        result = ma_encoder_write_pcm_frames(&encoder, clip.samples.data(), clip.samples.size(),
                                             &written);
    }
    ma_encoder_uninit(&encoder);
    if (result == MA_SUCCESS && written != clip.samples.size()) result = MA_IO_ERROR;
    check(result, "Cannot write", path);
    if (!comment.empty()) appendComment(path, comment);
}

std::string readWavComment(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(file)),
                            std::istreambuf_iterator<char>());
    const std::size_t at = bytes.rfind("INFOICMT");
    if (at == std::string::npos || at + 12 > bytes.size()) return {};
    std::uint32_t size = 0;
    std::memcpy(&size, bytes.data() + at + 8, sizeof(size));
    if (size == 0 || at + 12 + size > bytes.size()) return {};
    return bytes.c_str() + at + 12;
}

}  // namespace mimora
