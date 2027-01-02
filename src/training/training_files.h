#pragma once

#include <QString>
#include <vector>

namespace mimora {

// What training needs. All but the last are in the training folder, see
// tools/training/train_voice.py.
enum class TrainingPart { Python, BaseModels, SpeechModel, NetworkCode, Scripts };

QString trainingPython(const QString& home);
std::vector<TrainingPart> missingParts(const QString& home, const QString& tools);

// Moves a finished voice into `folder` under a name made of `name` that is still free. Returns the
// new path, or an empty one.
QString keepVoice(const QString& file, const QString& name, const QString& folder);

}  // namespace mimora
