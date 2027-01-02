#include "training/training_files.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>

namespace mimora {

QString trainingPython(const QString& home) {
#ifdef _WIN32
    return home + "/venv/Scripts/python.exe";
#else
    return home + "/venv/bin/python";
#endif
}

std::vector<TrainingPart> missingParts(const QString& home, const QString& tools) {
    const auto complete = [](const QStringList& files) {
        return std::all_of(files.begin(), files.end(),
                           [](const QString& file) { return QFileInfo(file).isFile(); });
    };
    const QString models = home + "/models/";
    const QString code = home + "/code/rvc/";
    std::vector<TrainingPart> missing;
    if (!complete({trainingPython(home)})) missing.push_back(TrainingPart::Python);
    if (!complete({models + "f0G48k.pth", models + "f0D48k.pth"}))
        missing.push_back(TrainingPart::BaseModels);
    if (!complete({models + "hubert_base/config.json", models + "hubert_base/pytorch_model.bin"}))
        missing.push_back(TrainingPart::SpeechModel);
    if (!complete({code + "infer/module/models.py", code + "configs/v2/48k.json"}))
        missing.push_back(TrainingPart::NetworkCode);
    if (!complete({tools + "/training/train_voice.py", tools + "/export_onnx.py",
                   tools + "/export_encoder.py"}))
        missing.push_back(TrainingPart::Scripts);
    return missing;
}

QString keepVoice(const QString& file, const QString& name, const QString& folder) {
    if (!QDir().mkpath(folder)) return {};
    static const QRegularExpression forbidden(R"([<>:"/\\|?*\x00-\x1f])");
    QString wanted = name;
    wanted = wanted.remove(forbidden).trimmed().left(40);
    while (wanted.endsWith('.') || wanted.endsWith(' ')) wanted.chop(1);
    // Windows refuses a few more names. A finished voice must not be lost over that.
    for (const QString& base : {wanted, QString("Mimora")}) {
        if (base.isEmpty()) continue;
        QString path = folder + "/" + base + ".onnx";
        for (int i = 2; QFile::exists(path) && i < 1000; ++i)
            path = QString("%1/%2 %3.onnx").arg(folder, base).arg(i);
        if (QFile::rename(file, path)) return path;
    }
    return {};
}

}  // namespace mimora
