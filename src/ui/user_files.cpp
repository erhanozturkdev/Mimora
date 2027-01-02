#include "ui/user_files.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <algorithm>

namespace mimora {

QString libraryPath(const QString& name) {
    return QCoreApplication::applicationDirPath() + "/library/" + name;
}

QUrl legalFile(const QString& name) {
    return QUrl::fromLocalFile(QCoreApplication::applicationDirPath() + "/legal/" + name);
}

UserFiles::UserFiles(const QString& folder, const QStringList& suffixes) : folder_(folder) {
    for (const QString& suffix : suffixes) patterns_ << "*." + suffix;
}

QString UserFiles::folder() const {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/" + folder_;
}

QStringList UserFiles::names() const {
    QFileInfoList files = QDir(folder()).entryInfoList(patterns_, QDir::Files, QDir::Name);
    // A copy keeps the date of its original, but not its birth.
    std::stable_sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) {
        return a.birthTime() < b.birthTime();
    });
    QStringList names;
    for (const QFileInfo& file : files) names << file.completeBaseName();
    return names;
}

QString UserFiles::path(const QString& name) const {
    const QFileInfoList files = QDir(folder()).entryInfoList(patterns_, QDir::Files);
    for (const QFileInfo& file : files) {
        if (file.completeBaseName().compare(name, Qt::CaseInsensitive) == 0) return file.filePath();
    }
    return {};
}

QString UserFiles::add(const QString& file) const {
    // A colon at the front marks what comes with Mimora.
    const QFileInfo source(file);
    QString base = source.completeBaseName().remove(':').trimmed().left(40);
    if (base.isEmpty()) base = "1";
    QString name = base;
    for (int i = 2; !path(name).isEmpty(); ++i) name = QString("%1 %2").arg(base).arg(i);
    const QString copy = folder() + "/" + name + "." + source.suffix().toLower();
    if (!QDir().mkpath(folder()) || !QFile::copy(file, copy)) return {};
    return name;
}

void UserFiles::remove(const QString& name) const {
    const QString file = path(name);
    if (!file.isEmpty()) QFile::remove(file);
}

}  // namespace mimora
