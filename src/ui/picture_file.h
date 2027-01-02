#pragma once

#include <QImage>
#include <QString>

namespace mimora {

// Reads a PNG or JPEG file, which the small build of Qt in use here cannot. The result is ARGB32,
// or null when the file is no usable picture.
QImage readPicture(const QString& path);

}  // namespace mimora
