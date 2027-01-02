#pragma once

#include <QString>
#include <QStringList>
#include <vector>

#include "core/video_filter.h"

namespace mimora {

enum class VoiceKind { Own, Pitch, Model };

// How someone sounds and looks to others. Both always change together.
struct Persona {
    QString name;
    VoiceKind voice = VoiceKind::Own;
    int pitch = 0;      // semitones; only for VoiceKind::Pitch
    QString modelPath;  // only for VoiceKind::Model
    VideoEffects effects;
    // At most one of these is set.
    QString mask;    // see mask_library.h
    QString avatar;  // see avatar_library.h
    int tune = 0;    // semitones away from the original pitch of a model
};

// The picker chooses with one digit.
constexpr std::size_t kMaxPersonas = 9;

// Never empty: the first time there are a few examples.
std::vector<Persona> loadPersonas();
void savePersonas(const std::vector<Persona>& personas);

// Voice models the user has added. Each was confirmed to be used with permission.
QStringList loadModels();
// Those in the folders deep and high of library/voices next to Mimora, or in the folder itself.
QStringList readyModels();
enum class VoiceGroup { Deep, High, Own };
VoiceGroup voiceGroup(const QString& path);
void saveModels(const QStringList& paths);
QString modelName(const QString& path);
void addModel(const QString& path);

}  // namespace mimora
