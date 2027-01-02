#include "ui/audio_control.h"

#include <QFile>
#include <QSettings>
#include <algorithm>
#include <chrono>
#include <filesystem>

#include "ui/user_files.h"

namespace mimora {
namespace {

constexpr double kListenSeconds = 120.0;  // at the most

// A block takes 40 to 70 ms on a laptop's graphics card, and the playback starts after a quick one.
constexpr double kModelMarginMs = 50.0;

std::filesystem::path toPath(const QString& text) {
    return std::filesystem::path(text.toStdWString());
}

std::string savedId(const char* key) { return QSettings().value(key).toByteArray().toStdString(); }

void saveId(const char* key, const std::string& id) {
    QSettings().setValue(key, QByteArray::fromStdString(id));
}

// The chosen one, or the one next to Mimora.
QString findNetwork(const char* key, const QString& name) {
    const QString chosen = QSettings().value(key).toString();
    const QString ready = libraryPath(name);
    return !QFile::exists(chosen) && QFile::exists(ready) ? ready : chosen;
}

// Where the user hears themselves: never VB-Cable, others would hear it too.
std::string speakers(const std::vector<AudioDevice>& outputs) {
    const AudioDevice* first = nullptr;
    for (const AudioDevice& device : outputs) {
        if (isVirtualCable(device)) continue;
        if (device.isDefault) return device.id;
        if (!first) first = &device;
    }
    return first ? first->id : std::string();
}

}  // namespace

AudioControl::AudioControl(AudioEngine& engine)
    : engine_(engine),
      inputId_(savedId("microphone")),
      outputId_(savedId("output")),
      encoder_(findNetwork("encoder", "encoder.onnx")),
      pitchModel_(findNetwork("pitchModel", "pitch.onnx")),
      usePitchModel_(QSettings().value("usePitchModel", true).toBool()),
      reduceNoise_(QSettings().value("reduceNoise", true).toBool()),
      safetyMs_(QSettings().value("safetyMs", EngineConfig{}.safetyMs).toDouble()),
      recorder_(kListenSeconds) {
    connect(&timer_, &QTimer::timeout, this, &AudioControl::tick);
    timer_.setInterval(33);
    refreshDevices();
}

AudioControl::~AudioControl() {
    if (loading_.valid()) loading_.wait();
    engine_.stop();
    rememberSpeaker();
}

int AudioControl::find(const std::vector<AudioDevice>& devices, const std::string& id) {
    for (std::size_t i = 0; i < devices.size(); ++i) {
        if (devices[i].id == id) return static_cast<int>(i);
    }
    return -1;
}

void AudioControl::refreshDevices() {
    try {
        devices_ = engine_.devices();
    } catch (const AudioError& e) {
        fail({Text::AudioFailed, Notice::Action::None, QString::fromUtf8(e.what())});
        return;
    }
    if (input() < 0) {
        const int index = preferredInput(devices_.inputs);
        inputId_ = index < 0 ? "" : devices_.inputs[static_cast<std::size_t>(index)].id;
    }
    if (output() < 0) {
        const int index = preferredOutput(devices_.outputs);
        outputId_ = index < 0 ? "" : devices_.outputs[static_cast<std::size_t>(index)].id;
    }
    if (wanted_ == Mode::Off) notice_ = {};
    emit changed();
}

void AudioControl::setInput(int index) {
    if (index < 0 || index == input()) return;
    inputId_ = devices_.inputs[static_cast<std::size_t>(index)].id;
    saveId("microphone", inputId_);
    run(wanted_);
}

void AudioControl::setOutput(int index) {
    if (index < 0 || index == output()) return;
    outputId_ = devices_.outputs[static_cast<std::size_t>(index)].id;
    saveId("output", outputId_);
    run(wanted_);
}

void AudioControl::setEncoder(const QString& path) {
    encoder_ = path;
    QSettings().setValue("encoder", path);
    if (persona_.voice == VoiceKind::Model) run(wanted_);
}

void AudioControl::setPitchModel(const QString& path) {
    pitchModel_ = path;
    QSettings().setValue("pitchModel", path);
    if (persona_.voice == VoiceKind::Model) run(wanted_);
}

void AudioControl::usePitchModel(bool use) {
    usePitchModel_ = use;
    QSettings().setValue("usePitchModel", use);
    if (persona_.voice == VoiceKind::Model) run(wanted_);
}

QString AudioControl::chosenPitchModel() const { return usePitchModel_ ? pitchModel_ : QString(); }

void AudioControl::setReduceNoise(bool on) {
    reduceNoise_ = on;
    QSettings().setValue("reduceNoise", on);
    run(wanted_);
}

void AudioControl::setSafetyMs(double ms) {
    safetyMs_ = ms;
    QSettings().setValue("safetyMs", ms);
    run(wanted_);
}

void AudioControl::setVoice(const Persona& persona) {
    const bool sameSound =
        persona.voice == persona_.voice &&
        (persona.voice != VoiceKind::Model || persona.modelPath == persona_.modelPath);
    persona_ = persona;
    applyPitch();  // works while running
    if (sameSound) return;
    notice_ = {};  // it was about the previous voice
    run(wanted_);
}

void AudioControl::applyPitch() {
    shifter_.setSemitones(static_cast<float>(persona_.pitch));
    if (voice_) voice_->converter->setSemitones(static_cast<float>(persona_.tune));
}

// So that the next start needs no time to learn it.
void AudioControl::rememberSpeaker() {
    if (!voice_) return;
    const float hz = voice_->converter->speakerHz();
    if (hz > 0.0f) QSettings().setValue("speakerHz", hz);
}

void AudioControl::send() { run(Mode::Send); }
void AudioControl::listen() { run(Mode::Listen); }
void AudioControl::playRecording() { recorder_.finishRecording(); }
void AudioControl::stop() { run(Mode::Off); }

bool AudioControl::isPlayingBack() const {
    return isListening() && engine_.isRunning() &&
           recorder_.phase() != RecordPlayProcessor::Phase::Recording;
}

void AudioControl::run(Mode mode) {
    engine_.stop();
    rememberSpeaker();
    wanted_ = mode;
    if (mode == Mode::Off) {
        if (!loading_.valid()) timer_.stop();
        emit level(0.0f);
    } else {
        notice_ = {};
        begin();
    }
    emit changed();
}

void AudioControl::fail(const Notice& notice) {
    engine_.stop();
    wanted_ = Mode::Off;
    if (!loading_.valid()) timer_.stop();
    notice_ = notice;
    emit level(0.0f);
    emit changed();
}

void AudioControl::begin() {
    if (wanted_ == Mode::Send) {
        const int in = input();
        const int out = output();
        if (out < 0) {
            // Without a choice the voice would come out of the speakers.
            const bool cable = preferredOutput(devices_.outputs) >= 0;
            fail(cable ? Notice{Text::ChooseOutput, Notice::Action::OpenSettings, {}}
                       : Notice{Text::NoCable, Notice::Action::GetCable, {}});
            return;
        }
        if (in >= 0 && isVirtualCable(devices_.inputs[static_cast<std::size_t>(in)]) &&
            isVirtualCable(devices_.outputs[static_cast<std::size_t>(out)])) {
            fail({Text::Loop, Notice::Action::OpenSettings, {}});
            return;
        }
    } else if (speakers(devices_.outputs).empty()) {
        fail({Text::NoSpeakers, Notice::Action::None, {}});
        return;
    }

    switch (persona_.voice) {
        case VoiceKind::Own:
            startEngine(reduced(passthrough_));
            return;
        case VoiceKind::Pitch:
            startEngine(reduced(shifter_));
            return;
        case VoiceKind::Model:
            break;
    }
    if (encoder_.isEmpty()) {
        fail({Text::EncoderNeeded, Notice::Action::OpenSettings, {}});
    } else if (voice_ && voice_->encoderPath == encoder_ &&
               voice_->modelPath == persona_.modelPath && voice_->pitchPath == chosenPitchModel()) {
        voice_->converter->setNoiseReduction(reduceNoise_);  // it has its own way
        startEngine(*voice_->processor);
        if (voice_->tooSlow && engine_.isRunning()) {
            notice_ = {Text::ModelTooSlow, Notice::Action::None, {}};
        } else if (voice_->pitchFailed && engine_.isRunning()) {
            notice_ = {Text::PitchModelFailed, Notice::Action::OpenSettings, {}};
        }
    } else if (!loading_.valid()) {
        load();
    }  // else tick() comes back here when the model being loaded is ready
}

// Takes seconds, so it runs in the background; tick() picks up the result.
void AudioControl::load() {
    voice_.reset();
    loadingFiles_ = {encoder_, persona_.modelPath};
    loading_ = std::async(std::launch::async, [encoder = encoder_, path = persona_.modelPath,
                                               pitch = chosenPitchModel(),
                                               speaker = QSettings().value("speakerHz").toFloat()] {
        auto loaded = std::make_shared<Voice>();
        loaded->encoderPath = encoder;
        loaded->modelPath = path;
        loaded->pitchPath = pitch;
        loaded->model = std::make_unique<RvcModel>(toPath(encoder), toPath(path));
        if (!pitch.isEmpty()) {
            // The voice works without it.
            try {
                loaded->pitchModel = std::make_unique<PitchModel>(toPath(pitch));
            } catch (const std::exception&) {
                loaded->pitchFailed = true;
            }
        }
        PitchModel* const pitchModel = loaded->pitchModel.get();
        loaded->converter = std::make_unique<VoiceConverter>(
            *loaded->model, fittingOptions(*loaded->model, pitchModel), pitchModel);
        const double spentMs = loaded->converter->warmUp();
        loaded->converter->setOriginalPitch(true);
        loaded->converter->setSpeakerHz(speaker);
        const double blockMs = static_cast<double>(loaded->converter->blockSize()) / 48.0;
        loaded->tooSlow = spentMs > 0.8 * blockMs;
        loaded->processor =
            std::make_unique<AsyncBlockProcessor>(*loaded->converter, kModelMarginMs);
        return loaded;
    });
    timer_.start();
}

AudioProcessor& AudioControl::reduced(AudioProcessor& effect) {
    if (!reduceNoise_) return effect;
    reducer_.setEffect(effect);
    return reducer_;
}

void AudioControl::startEngine(AudioProcessor& effect) {
    EngineConfig config;
    config.inputId = inputId_;
    config.outputId = outputId_;
    config.safetyMs = safetyMs_;
    AudioProcessor* processor = &effect;
    if (wanted_ == Mode::Listen) {
        config.outputId = speakers(devices_.outputs);
        recorder_.setEffect(effect);
        processor = &recorder_;
    }
    try {
        engine_.start(config, *processor);
    } catch (const AudioError& e) {
        fail(e.accessDenied
                 ? Notice{Text::MicDenied, Notice::Action::None, {}}
                 : Notice{Text::AudioFailed, Notice::Action::None, QString::fromUtf8(e.what())});
        return;
    }
    elapsed_.start();
    seconds_ = 0;
    timer_.start();
}

void AudioControl::tick() {
    if (loading_.valid() &&
        loading_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const bool waiting = isLoading();
        try {
            voice_ = loading_.get();
            applyPitch();
            if (waiting) begin();
        } catch (const std::exception& e) {
            if (waiting && loadingFiles_ != QStringList{encoder_, persona_.modelPath}) {
                begin();  // another voice was chosen in the meantime
            } else if (waiting) {
                fail({Text::ModelFailed, Notice::Action::None, QString::fromUtf8(e.what())});
            }
        }
        emit changed();
    }
    if (!engine_.isRunning()) {
        if (!loading_.valid()) timer_.stop();
        return;
    }

    status_ = engine_.status();
    seconds_ = elapsed_.elapsed() / 1000;
    if (status_.deviceLost) {
        fail({Text::DeviceLost, Notice::Action::OpenSettings, {}});
        return;
    }
    if (persona_.voice == VoiceKind::Model && voice_->processor->failed()) {
        fail({Text::ModelFailed, Notice::Action::None, {}});
        return;
    }
    if (isListening() && recorder_.phase() == RecordPlayProcessor::Phase::Finished) {
        stop();
        return;
    }
    emit level(std::min(1.0f, status_.inputPeak));
}

QString AudioControl::modelInfo() const {
    if (!voice_) return "-";
    return QString("%1, %2 / %3 ms")
        .arg(QString::fromStdString(voice_->model->deviceName()))
        .arg(voice_->processor->computeMs(), 0, 'f', 0)
        .arg(voice_->converter->blockSize() / 48);
}

}  // namespace mimora
