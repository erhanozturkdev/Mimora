#pragma once

#include <QLockFile>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <memory>
#include <vector>

#include "training/process_group.h"
#include "training/trainer_output.h"

namespace mimora {

struct TrainingJob {
    QString home;  // the training folder
    QStringList recordings;
    QString name;
    int minutes = 30;
    bool withEncoder = false;  // also provide the speech encoder
};

// Runs the trainer, a Python program outside of Mimora, one voice at a time.
class VoiceTrainer : public QObject {
    Q_OBJECT

public:
    enum class State { Idle, Running, Stopping, Finished, Failed };

    // Finished voices go to `data`/voices. `tools` is the folder with export_onnx.py.
    VoiceTrainer(const QString& data, const QString& tools);
    ~VoiceTrainer() override;  // ends a running training

    void start(const TrainingJob& job);
    void stop();   // what was learned so far is lost
    void reset();  // from Finished or Failed back to Idle

    State state() const { return state_; }
    bool isActive() const { return state_ == State::Running || state_ == State::Stopping; }
    TrainingStage stage() const { return stage_; }
    double progress() const { return progress_; }
    int secondsLeft() const { return secondsLeft_; }  // negative while unknown
    const std::vector<RecordingQuality>& recordings() const { return recordings_; }
    TrainingError error() const { return error_; }
    QString detail() const { return detail_; }
    // The last one, for another try. Empty after a success.
    const TrainingJob& job() const { return job_; }
    QString voice() const { return voice_; }  // path of the finished voice
    QString tools() const { return tools_; }
    QString voicesFolder() const { return data_ + "/voices"; }
    QString logFile() const { return data_ + "/training/log.txt"; }

signals:
    void changed();
    // Comes before the change to State::Finished. `encoder` is empty unless it was asked for.
    void finished(const QString& voice, const QString& encoder);

private:
    QString workFolder() const { return data_ + "/training/work"; }
    void read();
    void settle();  // once the process has ended
    void end(State state);
    void fail(TrainingError error, const QString& detail = {});

    const QString data_;
    const QString tools_;
    std::unique_ptr<ProcessGroup> group_;
    std::unique_ptr<QLockFile> lock_;
    QProcess process_;
    TrainingJob job_;

    State state_ = State::Idle;
    TrainingStage stage_ = TrainingStage::Check;
    double progress_ = 0.0;
    int secondsLeft_ = -1;
    std::vector<RecordingQuality> recordings_;
    TrainingError error_ = TrainingError::None;
    QString detail_;
    QString result_;
    QString encoder_;
    QString voice_;
};

}  // namespace mimora
