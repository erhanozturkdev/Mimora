#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

namespace mimora {

// Characters are known by a name. Those in the folder library/avatars next to Mimora have a colon
// in front, the others are copies of files the user has added. The empty name stands for none.
constexpr int kMaxOwnAvatars = 6;

QStringList allAvatars();  // those next to Mimora first
QStringList ownAvatars();
QString avatarTitle(const QString& avatar);
QString avatarFile(const QString& avatar);  // empty when it is gone

// Keeps a copy of the file and returns its name, or an empty one if it cannot be used. Takes a few
// seconds.
QString addAvatar(const QString& file);
void removeAvatar(const QString& avatar);

QImage avatarPortrait(const QString& avatar);  // null when it is gone

}  // namespace mimora
