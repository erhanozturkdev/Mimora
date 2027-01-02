#include "ui/persona.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <algorithm>

#include "ui/strings.h"
#include "ui/user_files.h"

namespace mimora {

std::vector<Persona> loadPersonas() {
    std::vector<Persona> personas;
    QSettings settings;
    const int count = settings.beginReadArray("personas");
    for (int i = 0; i < std::min(count, static_cast<int>(kMaxPersonas)); ++i) {
        settings.setArrayIndex(i);
        Persona p;
        p.name = settings.value("name").toString();
        p.voice = static_cast<VoiceKind>(std::clamp(settings.value("voice").toInt(), 0, 2));
        p.pitch = std::clamp(settings.value("pitch").toInt(), -12, 12);
        p.modelPath = settings.value("model").toString();
        // Up to version 0.1 there was one effect, saved as its number.
        p.effects = settings.contains("effects")
                        ? VideoEffects::fromBits(settings.value("effects").toUInt())
                        : VideoEffects(static_cast<VideoEffect>(
                              std::clamp(settings.value("effect").toInt(), 0, 5)));
        p.mask = settings.value("mask").toString();
        p.avatar = settings.value("avatar").toString();
        p.tune = std::clamp(settings.value("tune").toInt(), -12, 12);
        personas.push_back(p);
    }
    settings.endArray();
    if (personas.empty()) {
        personas = {
            {text(Text::PersonaMe), VoiceKind::Own, 0, {}, VideoEffect::None, {}, {}},
            {text(Text::PersonaNight), VoiceKind::Pitch, -4, {}, VideoEffect::Grayscale, {}, {}},
            {text(Text::PersonaComic), VoiceKind::Pitch, 4, {}, VideoEffect::Cartoon, {}, {}},
            {text(Text::PersonaBlocks), VoiceKind::Pitch, -7, {}, VideoEffect::Pixelate, {}, {}}};
    }
    return personas;
}

void savePersonas(const std::vector<Persona>& personas) {
    QSettings settings;
    settings.remove("personas");
    settings.beginWriteArray("personas");
    for (std::size_t i = 0; i < personas.size(); ++i) {
        const Persona& p = personas[i];
        settings.setArrayIndex(static_cast<int>(i));
        settings.setValue("name", p.name);
        settings.setValue("voice", static_cast<int>(p.voice));
        settings.setValue("pitch", p.pitch);
        settings.setValue("model", p.modelPath);
        settings.setValue("effects", p.effects.bits());
        settings.setValue("mask", p.mask);
        settings.setValue("avatar", p.avatar);
        settings.setValue("tune", p.tune);
    }
    settings.endArray();
}

QStringList loadModels() { return QSettings().value("models").toStringList(); }
QStringList readyModels() {
    QStringList paths;
    for (const char* name : {"voices/deep", "voices/high", "voices"}) {
        const QDir folder(libraryPath(name));
        for (const QFileInfo& file :
             folder.entryInfoList({"*.onnx"}, QDir::Files, QDir::Name | QDir::LocaleAware)) {
            paths << file.filePath();
        }
    }
    return paths;
}
VoiceGroup voiceGroup(const QString& path) {
    const QString folder = QFileInfo(path).path();
    if (folder == libraryPath("voices/deep")) return VoiceGroup::Deep;
    return folder == libraryPath("voices/high") ? VoiceGroup::High : VoiceGroup::Own;
}
void saveModels(const QStringList& paths) { QSettings().setValue("models", paths); }
void addModel(const QString& path) {
    QStringList models = loadModels();
    if (models.contains(path) || readyModels().contains(path)) return;
    models << path;
    saveModels(models);
}
QString modelName(const QString& path) { return QFileInfo(path).completeBaseName(); }

}  // namespace mimora
