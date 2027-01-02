#pragma once

#include <QString>
#include <QStringList>
#include <memory>

#include "face/mask.h"

namespace mimora {

// Masks are known by a name: ":fox" and ":crystal" come with Mimora, the others are pictures the
// user has added. The empty name stands for no mask.
constexpr int kMaxOwnMasks = 6;

QStringList allMasks();  // Mimora's own first
QStringList ownMasks();
QString maskTitle(const QString& mask);

// Keeps a copy of the picture and returns its name, or an empty one if it cannot be used.
QString addMask(const QString& file);
void removeMask(const QString& mask);

// Null when the picture is gone or damaged.
std::shared_ptr<const Mask> openMask(const QString& mask);

QString assetPath(const QString& name);

}  // namespace mimora
