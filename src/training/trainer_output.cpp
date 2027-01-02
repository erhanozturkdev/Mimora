#include "training/trainer_output.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <map>

namespace mimora {
namespace {

const std::map<QString, TrainingStage> kStages{{"check", TrainingStage::Check},
                                               {"prepare", TrainingStage::Prepare},
                                               {"train", TrainingStage::Train},
                                               {"export", TrainingStage::Export}};

const std::map<QString, TrainingError> kErrors{
    {"no_gpu", TrainingError::NoGpu},          {"gpu_memory", TrainingError::GpuMemory},
    {"unreadable", TrainingError::Unreadable}, {"too_short", TrainingError::TooShort},
    {"no_speech", TrainingError::NoSpeech},    {"disk_full", TrainingError::DiskFull}};

}  // namespace

TrainerMessage parseTrainerLine(const QByteArray& line) {
    using Kind = TrainerMessage::Kind;
    TrainerMessage message;
    const QJsonObject values = QJsonDocument::fromJson(line).object();
    const QString event = values["event"].toString();
    if (event == "stage") {
        const auto stage = kStages.find(values["stage"].toString());
        if (stage == kStages.end()) return message;
        message.kind = Kind::Stage;
        message.stage = stage->second;
    } else if (event == "progress" && values["progress"].isDouble()) {
        message.kind = Kind::Progress;
        message.progress = std::clamp(values["progress"].toDouble(), 0.0, 1.0);
        message.secondsLeft = std::max(0, values["seconds_left"].toInt());
    } else if (event == "recording") {
        message.kind = Kind::Recording;
        const QJsonArray warnings = values["warnings"].toArray();
        message.recording = {values["file"].toString(),    values["speech_minutes"].toDouble(),
                             warnings.contains("noisy"),   warnings.contains("quiet"),
                             warnings.contains("clipped"), warnings.contains("no_speech")};
    } else if (event == "error") {
        const auto error = kErrors.find(values["code"].toString());
        message.kind = Kind::Error;
        message.error = error == kErrors.end() ? TrainingError::Failed : error->second;
        message.detail = values["detail"].toString();
    } else if (event == "finished" && !values["file"].toString().isEmpty()) {
        message.kind = Kind::Finished;
        message.file = values["file"].toString();
        message.encoder = values["encoder"].toString();
    }
    return message;
}

}  // namespace mimora
