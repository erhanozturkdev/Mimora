#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <future>
#include <memory>

#include "audio_io/audio_engine.h"
#include "core/async_block_processor.h"
#include "core/noise_reducer.h"
#include "core/pitch_shifter.h"
#include "core/record_play_processor.h"
#include "rvc/voice_converter.h"
#include "ui/notice.h"
#include "ui/persona.h"

namespace mimora {

// Runs the sound for the window. It is either off, sending to others, or letting the user hear
// themselves; never two of these at once.
class AudioControl : public QObject {
    Q_OBJECT

public:
    explicit AudioControl(AudioEngine& engine);
    ~AudioControl() override;

    void send();
    void listen();         // records the user until playRecording()
    void playRecording();  // what was recorded, to the user only
    void stop();

    bool wantsToSend() const { return wanted_ == Mode::Send; }  // also while a model is loading
    bool isSending() const { return wantsToSend() && engine_.isRunning(); }
    bool isListening() const { return wanted_ == Mode::Listen; }
    bool isPlayingBack() const;
    bool isLoading() const { return wanted_ != Mode::Off && !engine_.isRunning(); }

    // Takes effect at once. When a new voice cannot start, the sound stays off: going on with
    // another voice would send something the user did not choose.
    void setVoice(const Persona& persona);

    const AudioEngine::Devices& devices() const { return devices_; }
    int input() const { return find(devices_.inputs, inputId_); }
    int output() const { return find(devices_.outputs, outputId_); }
    void setInput(int index);
    void setOutput(int index);
    void refreshDevices();  // keeps the chosen devices when they still exist
    QString encoder() const { return encoder_; }
    void setEncoder(const QString& path);
    // The network that finds the pitch for voice models instead of Mimora's own way.
    QString pitchModel() const { return pitchModel_; }  // empty when there is no file
    bool usesPitchModel() const { return usePitchModel_; }
    void setPitchModel(const QString& path);
    void usePitchModel(bool use);
    bool reducesNoise() const { return reduceNoise_; }
    void setReduceNoise(bool on);
    double safetyMs() const { return safetyMs_; }
    void setSafetyMs(double ms);

    const Notice& notice() const { return notice_; }
    void clearNotice() { notice_ = {}; }
    const EngineStatus& status() const { return status_; }
    qint64 seconds() const { return seconds_; }
    QString modelInfo() const;

signals:
    void changed();
    void level(float peak);  // about 30 times a second while the microphone is open

private:
    enum class Mode { Off, Send, Listen };

    // Everything one voice model needs, in the order it depends on each other.
    struct Voice {
        std::unique_ptr<RvcModel> model;
        std::unique_ptr<PitchModel> pitchModel;  // may be null
        std::unique_ptr<VoiceConverter> converter;
        std::unique_ptr<AsyncBlockProcessor> processor;
        bool tooSlow = false;
        bool pitchFailed = false;
        QString encoderPath;
        QString modelPath;
        QString pitchPath;
    };

    static int find(const std::vector<AudioDevice>& devices, const std::string& id);
    void run(Mode mode);
    void begin();
    void load();
    QString chosenPitchModel() const;  // empty when it is off
    void startEngine(AudioProcessor& effect);
    AudioProcessor& reduced(AudioProcessor& effect);
    void fail(const Notice& notice);
    void applyPitch();
    void rememberSpeaker();
    void tick();

    AudioEngine& engine_;
    AudioEngine::Devices devices_;
    std::string inputId_;
    std::string outputId_;
    QString encoder_;
    QString pitchModel_;
    bool usePitchModel_;
    bool reduceNoise_;
    double safetyMs_;

    Persona persona_;
    Mode wanted_ = Mode::Off;
    PassthroughProcessor passthrough_;
    PitchShifter shifter_;
    NoiseReducedProcessor reducer_;
    RecordPlayProcessor recorder_;
    std::shared_ptr<Voice> voice_;
    std::future<std::shared_ptr<Voice>> loading_;
    QStringList loadingFiles_;  // the encoder and the model

    Notice notice_;
    EngineStatus status_;
    qint64 seconds_ = 0;
    QElapsedTimer elapsed_;
    QTimer timer_;
};

}  // namespace mimora
