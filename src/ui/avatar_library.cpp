#include "ui/avatar_library.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <map>
#include <stdexcept>

#include "avatar/avatar_actor.h"
#include "ui/strings.h"
#include "ui/user_files.h"

namespace mimora {
namespace {

const UserFiles& files() {
    static const UserFiles files("avatars", {"glb", "vrm"});
    return files;
}

// Drawing it takes too long to do it at every start. BMP, because this Qt writes nothing smaller.
QString portraitFile(const QString& avatar) { return avatarFile(avatar) + ".bmp"; }

const cv::Size kPortrait{1280, 720};  // as large as the video

// The samples ask for all of them every second. A file that cannot be drawn is remembered as well,
// and so is one whose portrait cannot be saved: each try would stop the window for seconds.
std::map<QString, QImage>& readyPortraits() {
    static std::map<QString, QImage> portraits;
    return portraits;
}

// Uses the memory of `picture`.
QImage toImage(const cv::Mat& picture) {
    return QImage(picture.data, picture.cols, picture.rows, static_cast<int>(picture.step),
                  QImage::Format_BGR888);
}

}  // namespace

QStringList ownAvatars() { return files().names(); }

QStringList allAvatars() {
    QStringList names;
    const QDir folder(libraryPath("avatars"));
    for (const QFileInfo& file :
         folder.entryInfoList({"*.glb", "*.vrm"}, QDir::Files, QDir::Name)) {
        names << ":" + file.fileName();
    }
    return names + ownAvatars();
}

QString avatarTitle(const QString& avatar) {
    if (avatar.isEmpty()) return text(Text::AvatarNone);
    return avatar.startsWith(':') ? QFileInfo(avatar.mid(1)).completeBaseName() : avatar;
}

QString avatarFile(const QString& avatar) {
    if (!avatar.startsWith(':')) return files().path(avatar);
    const QString file = libraryPath("avatars/" + QFileInfo(avatar.mid(1)).fileName());
    return QFile::exists(file) ? file : QString();
}

QString addAvatar(const QString& file) {
    cv::Mat portrait;
    try {
        portrait = drawPortrait(file.toStdWString(), kPortrait);
    } catch (const std::exception&) {
        return {};
    }
    const QString name = files().add(file);
    if (!name.isEmpty()) toImage(portrait).save(portraitFile(name));
    return name;
}

void removeAvatar(const QString& avatar) {
    if (avatar.startsWith(':') || avatarFile(avatar).isEmpty()) return;
    QFile::remove(portraitFile(avatar));
    files().remove(avatar);
    readyPortraits().erase(avatar);  // the name can be given to another file
}

QImage avatarPortrait(const QString& avatar) {
    if (avatarFile(avatar).isEmpty()) return {};
    if (const auto known = readyPortraits().find(avatar); known != readyPortraits().end()) {
        return known->second;
    }
    QImage& ready = readyPortraits()[avatar];
    QImage portrait(portraitFile(avatar));
    if (portrait.isNull()) {
        try {
            portrait = toImage(drawPortrait(avatarFile(avatar).toStdWString(), kPortrait)).copy();
        } catch (const std::exception&) {
            return {};
        }
        portrait.save(portraitFile(avatar));
    }
    ready = portrait.convertToFormat(QImage::Format_BGR888);
    return ready;
}

}  // namespace mimora
