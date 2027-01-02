#include "ui/mask_library.h"

#include <QCoreApplication>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <map>

#include "ui/picture_file.h"
#include "ui/strings.h"
#include "ui/user_files.h"

namespace mimora {
namespace {

constexpr int kSize = 1024;

const UserFiles& files() {
    static const UserFiles files("masks", {"png", "jpg", "jpeg"});
    return files;
}

// Empty when there is no such mask.
QString pathOf(const QString& mask) {
    if (mask.startsWith(':')) return assetPath("masks/" + mask.mid(1) + ".png");
    return files().path(mask);
}

QPainterPath outline(const std::vector<int>& points) {
    QPolygonF shape;
    for (const int i : points) {
        const cv::Point2f p = FaceMesh::get().texture[static_cast<std::size_t>(i)];
        shape << QPointF(p.x, p.y) * kSize;
    }
    QPainterPath path;
    path.addPolygon(shape);
    return path;
}

// A picture without any transparency would cover the eyes and the mouth as well.
void cutOpenings(QImage& image) {
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setCompositionMode(QPainter::CompositionMode_Clear);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    for (const auto& points : {kEyes[0], kEyes[1], kLips}) painter.drawPath(outline(points));
}

// Making a mask ready takes a moment, and the samples ask for all of them every second.
std::map<QString, std::shared_ptr<const Mask>>& readyMasks() {
    static std::map<QString, std::shared_ptr<const Mask>> masks;
    return masks;
}

bool isOpaque(const QImage& image) {
    const QImage small = image.scaled(64, 64);
    for (int y = 0; y < small.height(); ++y) {
        for (int x = 0; x < small.width(); ++x) {
            if (qAlpha(small.pixel(x, y)) < 250) return false;
        }
    }
    return true;
}

}  // namespace

QString assetPath(const QString& name) {
    return QCoreApplication::applicationDirPath() + "/assets/" + name;
}

QStringList ownMasks() { return files().names(); }
QStringList allMasks() { return QStringList{":fox", ":crystal"} + ownMasks(); }

QString maskTitle(const QString& mask) {
    if (mask.isEmpty()) return text(Text::MaskNone);
    if (mask == ":fox") return text(Text::MaskFox);
    if (mask == ":crystal") return text(Text::MaskCrystal);
    return mask;
}

QString addMask(const QString& file) {
    return readPicture(file).isNull() ? QString() : files().add(file);
}

void removeMask(const QString& mask) {
    files().remove(mask);
    readyMasks().erase(mask);  // the name can be given to another picture
}

std::shared_ptr<const Mask> openMask(const QString& mask) {
    if (const auto ready = readyMasks().find(mask); ready != readyMasks().end()) {
        return ready->second;
    }
    QImage image = readPicture(pathOf(mask));
    if (image.isNull()) return nullptr;
    if (isOpaque(image)) {
        image = image.scaled(kSize, kSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                    .convertToFormat(QImage::Format_ARGB32);
        cutOpenings(image);
    }
    MaskMaterial material;
    if (mask == ":fox") material = {0.05f, 0.7f, false, 1.0f};
    if (mask == ":crystal") material = {0.55f, 0.6f, true};
    const cv::Mat picture(image.height(), image.width(), CV_8UC4, image.bits(),
                          static_cast<std::size_t>(image.bytesPerLine()));
    auto made = std::make_shared<const Mask>(picture, material);
    readyMasks()[mask] = made;
    return made;
}

}  // namespace mimora
