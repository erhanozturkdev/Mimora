#pragma once

#include <QByteArray>
#include <QString>

namespace mimora {

enum class TrainingStage { Check, Prepare, Train, Export };

enum class TrainingError {
    None,
    NotStarted,  // Python did not start, or the working folder cannot be written
    Busy,        // another Mimora window is training
    NoGpu,
    GpuMemory,
    Unreadable,  // detail is the file
    TooShort,
    NoSpeech,
    DiskFull,
    NotSaved,
    Crashed,  // the trainer ended without a result
    Failed,   // detail is the reason, in English
};

struct RecordingQuality {
    QString file;
    double speechMinutes = 0.0;
    bool noisy = false;
    bool quiet = false;
    bool clipped = false;
    bool noSpeech = false;
};

// One line of tools/training/train_voice.py. Only the fields of its kind are set.
struct TrainerMessage {
    enum class Kind { Unknown, Stage, Progress, Recording, Error, Finished };

    Kind kind = Kind::Unknown;
    TrainingStage stage = TrainingStage::Check;
    double progress = 0.0;  // of everything, 0 to 1
    int secondsLeft = 0;
    RecordingQuality recording;
    TrainingError error = TrainingError::None;
    QString detail;
    QString file;     // the finished voice
    QString encoder;  // empty unless it was asked for
};

// Anything that is not understood is Unknown, so that a newer trainer does not break Mimora.
TrainerMessage parseTrainerLine(const QByteArray& line);

}  // namespace mimora
