#pragma once

#include <QString>
#include <QStringList>
#include <QUrl>

namespace mimora {

// A file or folder with voices or characters that come with Mimora. There may be none.
QString libraryPath(const QString& name);

// The policy, the terms and the licences, which lie next to Mimora.
QUrl legalFile(const QString& name);

// Copies of files that the user has added, in a folder of Mimora's data. Each is known by a name.
class UserFiles {
public:
    UserFiles(const QString& folder, const QStringList& suffixes);

    QStringList names() const;                // in the order they were added
    QString path(const QString& name) const;  // empty when there is no such file
    QString add(const QString& file) const;   // the new name, or empty after an error
    void remove(const QString& name) const;

private:
    QString folder() const;

    QString folder_;
    QStringList patterns_;
};

}  // namespace mimora
