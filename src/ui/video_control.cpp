#include "ui/video_control.h"

#include <QPainter>
#include <QRegularExpression>
#include <QPainterPath>
#include <QSettings>
#include <QSignalBlocker>
#include <algorithm>
#include <opencv2/imgproc.hpp>
#include <chrono>
#include <cmath>
#include <stdexcept>

namespace mimora {
namespace {

// The copy is needed: the memory of `frame` is used again.
QImage toImage(const cv::Mat& frame) {
    return QImage(frame.data, frame.cols, frame.rows, static_cast<int>(frame.step),
                  QImage::Format_BGR888)
        .copy();
}

// Where the face of the drawn person is.
FacePoints drawnFace() {
    FacePoints points = FaceMesh::get().shape;
    for (cv::Point3f& p : points) {
        p = {640.0f + p.x * 16.2f, 322.0f + p.y * 17.2f, p.z * 16.2f};
    }
    return points;
}

// Only for a Mimora without its library. The face follows the points of the face models, so that
// masks fit it.
cv::Mat drawnPerson() {
    const FacePoints points = drawnFace();
    const auto at = [&points](int i) {
        const cv::Point3f& p = points[static_cast<std::size_t>(i)];
        return QPointF(p.x, p.y);
    };
    // A smooth closed or open line through the points.
    const auto line = [&at](const std::vector<int>& ids, bool closed) {
        const int count = static_cast<int>(ids.size());
        const auto point = [&](int i) {
            i = closed ? (i + count) % count : std::clamp(i, 0, count - 1);
            return at(ids[static_cast<std::size_t>(i)]);
        };
        QPainterPath path(point(0));
        for (int i = 0; i < (closed ? count : count - 1); ++i) {
            path.cubicTo(point(i) + (point(i + 1) - point(i - 1)) / 6,
                         point(i + 1) - (point(i + 2) - point(i)) / 6, point(i + 1));
        }
        return path;
    };

    QImage image(VideoEngine::kSize.width, VideoEngine::kSize.height, QImage::Format_BGR888);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);

    // The room, out of focus: a window on the left lights it.
    QLinearGradient wall(0, 0, image.width(), image.height());
    wall.setColorAt(0, QColor(0xa9, 0xb0, 0xae));
    wall.setColorAt(1, QColor(0x4b, 0x52, 0x52));
    painter.fillRect(image.rect(), wall);
    QRadialGradient window(200, 190, 420);
    window.setColorAt(0, QColor(0xf2, 0xf4, 0xf0, 235));
    window.setColorAt(0.45, QColor(0xe2, 0xe7, 0xe4, 120));
    window.setColorAt(1, QColor(0xe2, 0xe7, 0xe4, 0));
    painter.fillRect(image.rect(), window);

    const QColor skin(0xd9, 0xa4, 0x84), shade(0xa8, 0x70, 0x55), hair(0x35, 0x28, 0x22);
    const QPointF chin = at(152), left = at(234), right = at(454), top = at(10);
    const qreal middle = chin.x(), wide = right.x() - left.x(), tall = chin.y() - top.y();

    // Shoulders and neck.
    QPainterPath body(QPointF(middle - 1.5 * wide, image.height()));
    body.cubicTo(middle - 1.45 * wide, chin.y() + 0.4 * tall, middle - 0.8 * wide,
                 chin.y() + 0.3 * tall, middle - 0.36 * wide, chin.y() + 0.13 * tall);
    body.lineTo(middle + 0.36 * wide, chin.y() + 0.13 * tall);
    body.cubicTo(middle + 0.8 * wide, chin.y() + 0.3 * tall, middle + 1.45 * wide,
                 chin.y() + 0.4 * tall, middle + 1.5 * wide, image.height());
    QLinearGradient cloth(middle - 1.3 * wide, 0, middle + 1.3 * wide, 0);
    cloth.setColorAt(0, QColor(0x6c, 0x86, 0x99));
    cloth.setColorAt(1, QColor(0x2c, 0x3b, 0x47));
    painter.fillPath(body, cloth);
    QPainterPath neck(QPointF(middle - 0.32 * wide, chin.y() - 0.25 * tall));
    neck.lineTo(middle - 0.34 * wide, chin.y() + 0.13 * tall);
    neck.cubicTo(middle - 0.24 * wide, chin.y() + 0.3 * tall, middle + 0.24 * wide,
                 chin.y() + 0.3 * tall, middle + 0.34 * wide, chin.y() + 0.13 * tall);
    neck.lineTo(middle + 0.32 * wide, chin.y() - 0.25 * tall);
    QLinearGradient under(0, chin.y() - 0.05 * tall, 0, chin.y() + 0.25 * tall);
    under.setColorAt(0, shade.darker(125));
    under.setColorAt(1, skin.darker(108));
    painter.fillPath(neck, under);

    // Ears and the hair behind the head.
    painter.setBrush(hair);
    painter.drawEllipse(QPointF(middle, top.y() + 0.24 * tall), 0.56 * wide, 0.47 * tall);
    painter.setBrush(shade);
    for (const QPointF& side : {left, right}) {
        painter.drawEllipse(side + QPointF(0, 0.08 * tall), 0.07 * wide, 0.13 * tall);
    }

    // The face, lit from the window.
    const QPainterPath face = line(kFaceRim, true);
    QRadialGradient light(middle - 0.2 * wide, top.y() + 0.4 * tall, 0.95 * wide);
    light.setColorAt(0, skin.lighter(112));
    light.setColorAt(0.5, skin);
    light.setColorAt(1, shade);
    painter.fillPath(face, light);
    painter.setClipPath(face);
    const auto soft = [&painter](const QPointF& centre, qreal radius, QColor color, int strength) {
        QRadialGradient spot(centre, radius);
        color.setAlpha(strength);
        spot.setColorAt(0, color);
        color.setAlpha(0);
        spot.setColorAt(1, color);
        painter.fillRect(QRectF(centre.x() - radius, centre.y() - radius, 2 * radius, 2 * radius),
                         spot);
    };
    soft(at(50), 0.17 * wide, QColor(0xd0, 0x70, 0x60), 70);  // cheeks
    soft(at(280), 0.17 * wide, QColor(0xb8, 0x5c, 0x4c), 80);
    soft(at(159), 0.13 * wide, shade, 90);  // around the eyes
    soft(at(386), 0.13 * wide, shade, 110);
    soft(at(2) + QPointF(0.02 * wide, 0), 0.12 * wide, shade.darker(125), 150);  // under the nose
    soft(at(18), 0.10 * wide, shade.darker(115), 110);                           // and the lips
    soft(at(5) + QPointF(-0.02 * wide, -0.02 * tall), 0.08 * wide, skin.lighter(135), 170);
    QPen crease(QColor(0x8a, 0x54, 0x40, 170), 0.016 * wide, Qt::SolidLine, Qt::RoundCap);
    painter.setPen(crease);
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(line({98, 97, 2, 326, 327}, false));
    painter.setClipping(false);

    const std::vector<int> lids[2] = {{33, 160, 159, 158, 133, 153, 145, 144},
                                      {263, 387, 386, 385, 362, 380, 374, 373}};
    const std::vector<int> brows[2] = {{70, 63, 105, 66, 107}, {300, 293, 334, 296, 336}};
    for (int side = 0; side < 2; ++side) {
        const std::vector<int>& lid = lids[side];
        const QPainterPath eye = line(lid, true);
        painter.save();
        painter.fillPath(eye, QColor(0xf0, 0xec, 0xe6));
        painter.setClipPath(eye);
        const QPointF pupil = (at(lid[0]) + at(lid[4])) / 2 + QPointF(0, -0.004 * tall);
        const qreal size = 0.06 * wide;
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0x5a, 0x3c, 0x28));
        painter.drawEllipse(pupil, size, size);
        painter.setBrush(QColor(0x18, 0x12, 0x10));
        painter.drawEllipse(pupil, 0.5 * size, 0.5 * size);
        painter.setBrush(Qt::white);
        painter.drawEllipse(pupil + QPointF(-0.35 * size, -0.4 * size), 0.22 * size, 0.22 * size);
        painter.restore();
        painter.setPen(QPen(hair, 0.02 * wide, Qt::SolidLine, Qt::RoundCap));
        painter.drawPath(line({lid[0], lid[1], lid[2], lid[3], lid[4]}, false));
        painter.setPen(QPen(hair, 0.034 * wide, Qt::SolidLine, Qt::RoundCap));
        painter.drawPath(line(brows[side], false));
    }
    painter.setPen(Qt::NoPen);
    painter.fillPath(line({61, 40, 37, 0, 267, 270, 291, 321, 314, 17, 84, 91}, true),
                     QColor(0xb9, 0x66, 0x59));
    painter.setPen(QPen(QColor(0x7c, 0x3a, 0x34), 0.014 * wide, Qt::SolidLine, Qt::RoundCap));
    const QPointF smile(0, -0.02 * tall);
    QPainterPath mouth(at(61) + smile);
    mouth.quadTo(at(13) - smile, at(291) + smile);
    painter.drawPath(mouth);

    // The hair in front, parted at one side.
    QPainterPath front(QPointF(left.x() - 0.03 * wide, left.y() - 0.02 * tall));
    front.cubicTo(left.x() - 0.1 * wide, top.y() - 0.1 * tall, middle - 0.3 * wide,
                  top.y() - 0.26 * tall, middle + 0.05 * wide, top.y() - 0.24 * tall);
    front.cubicTo(middle + 0.45 * wide, top.y() - 0.22 * tall, right.x() + 0.1 * wide,
                  top.y() + 0.05 * tall, right.x() + 0.03 * wide, right.y() - 0.02 * tall);
    front.cubicTo(right.x() - 0.03 * wide, top.y() + 0.28 * tall, right.x() - 0.1 * wide,
                  top.y() + 0.16 * tall, middle + 0.24 * wide, top.y() + 0.1 * tall);
    front.cubicTo(middle, top.y() + 0.13 * tall, middle - 0.2 * wide, top.y() + 0.1 * tall,
                  middle - 0.26 * wide, top.y() + 0.03 * tall);
    front.cubicTo(left.x() + 0.12 * wide, top.y() + 0.14 * tall, left.x() + 0.04 * wide,
                  top.y() + 0.26 * tall, left.x() - 0.03 * wide, left.y() - 0.02 * tall);
    QLinearGradient shine(left.x(), top.y() - 0.2 * tall, right.x(), top.y() + 0.2 * tall);
    shine.setColorAt(0, hair.lighter(150));
    shine.setColorAt(0.35, hair.lighter(190));
    shine.setColorAt(0.6, hair);
    shine.setColorAt(1, hair.darker(130));
    painter.setPen(Qt::NoPen);
    painter.fillPath(front, shine);
    painter.end();
    return cv::Mat(image.height(), image.width(), CV_8UC3, image.bits(),
                   static_cast<std::size_t>(image.bytesPerLine()))
        .clone();
}

// Stands for the user in the samples while the camera is off. The drawing is only for a copy
// without characters.
cv::Mat standIn() {
    QStringList avatars = allAvatars().filter(QRegularExpression("^:"));
    avatars.prepend(":Liam.glb");
    QImage portrait;
    for (const QString& avatar : avatars) {
        portrait = avatarPortrait(avatar).convertToFormat(QImage::Format_BGR888);
        if (!portrait.isNull()) break;
    }
    if (portrait.isNull()) return drawnPerson();
    const cv::Mat picture(portrait.height(), portrait.width(), CV_8UC3,
                          const_cast<uchar*>(portrait.constBits()),
                          static_cast<std::size_t>(portrait.bytesPerLine()));
    cv::Mat large;
    cv::resize(picture, large, VideoEngine::kSize, 0, 0, cv::INTER_CUBIC);
    return large;
}

// The samples are small, so they show the head from nearer. `middle` is its height in the picture.
QImage closeUp(const QImage& image, double middle) {
    constexpr double kPart = 0.74;
    const double y = std::clamp(middle - kPart / 2, 0.0, 1.0 - kPart);
    return image.copy(static_cast<int>(image.width() * (1.0 - kPart) / 2),
                      static_cast<int>(image.height() * y), static_cast<int>(image.width() * kPart),
                      static_cast<int>(image.height() * kPart));
}

// What others get from the virtual camera while the user is not sending.
cv::Mat closedPicture() {
    QImage image(VideoEngine::kSize.width, VideoEngine::kSize.height, QImage::Format_BGR888);
    image.fill(QColor(0x1f, 0x20, 0x22));
    QPainter painter(&image);
    QFont font = painter.font();
    font.setPixelSize(44);
    painter.setFont(font);
    painter.setPen(QColor(0xb4, 0xb6, 0xba));
    painter.drawText(image.rect(), Qt::AlignCenter, text(Text::CameraOff));
    painter.end();
    return cv::Mat(image.height(), image.width(), CV_8UC3, image.bits(),
                   static_cast<std::size_t>(image.bytesPerLine()))
        .clone();
}

}  // namespace

VideoControl::VideoControl()
    : output_([] { return createVirtualCamera(VideoEngine::kSize); }, closedPicture()),
      mirror_(QSettings().value("mirror", false).toBool()) {
    connect(&timer_, &QTimer::timeout, this, &VideoControl::tick);
    timer_.setInterval(33);
    connect(&sampleTimer_, &QTimer::timeout, this, [this] {
        cv::Mat picture;
        if (engine_.takeUnfiltered(picture)) renewSamples(picture);
    });
    sampleTimer_.setInterval(500);
    engine_.setSending(false);
    renewSamples(standIn(), true);
    refreshCameras();
}

void VideoControl::renewSamples(const cv::Mat& picture, bool drawn) {
    samplePicture_ = picture;
    samplesDrawn_ = drawn;
    maskPicture_ = picture;
    maskDrawn_ = false;
    samplePoints_.clear();
    samples_.clear();
    emit samplesChanged();
}

void VideoControl::findSampleFace(const cv::Mat& picture) {
    try {
        if (!sampleTracker_) {
            sampleTracker_ = std::make_unique<FaceTracker>(assetPath("face").toStdWString());
        }
        sampleTracker_->reset();
        sampleTracker_->track(picture, samplePoints_);
    } catch (const std::exception&) {
        samplePoints_.clear();
    }
}

QImage VideoControl::sample(const Look& look, bool large) {
    QImage& ready = samples_[{look.effects.bits(), look.mask, look.avatar, large}];
    if (!ready.isNull()) return ready;
    cv::Mat picture = samplePicture_.clone();
    bool drawn = samplesDrawn_;
    if (!look.avatar.isEmpty()) {
        QImage portrait = avatarPortrait(look.avatar);
        if (portrait.isNull()) {
            hidePicture(picture);  // as in the video
        } else {
            picture = cv::Mat(portrait.height(), portrait.width(), CV_8UC3, portrait.bits(),
                              static_cast<std::size_t>(portrait.bytesPerLine()))
                          .clone();
        }
    } else if (const auto paint = look.mask.isEmpty() ? nullptr : openMask(look.mask);
               !paint && !look.mask.isEmpty()) {
        hidePicture(picture);
    } else if (paint) {
        if (samplePoints_.empty()) findSampleFace(picture);
        if (samplePoints_.empty()) {
            // Nobody is in the picture, so the mask is shown on somebody else.
            maskPicture_ = standIn();
            maskDrawn_ = true;
            findSampleFace(maskPicture_);
        }
        if (samplePoints_.empty()) {
            maskPicture_ = drawnPerson();
            samplePoints_ = drawnFace();
        }
        picture = maskPicture_.clone();
        drawn = drawn || maskDrawn_;
        MaskPainter().paint(picture, samplePoints_, *paint);
    }
    applyVideoSettings(picture, {look.effects, mirror_});
    ready = toImage(picture);
    if (large) return ready;
    if (!look.avatar.isEmpty()) {
        ready = closeUp(ready, 0.50);
    } else if (drawn) {
        ready = closeUp(ready, 0.5);
    }
    ready = ready.scaledToWidth(320, Qt::SmoothTransformation);
    return ready;
}

QStringList VideoControl::cameras() const {
    QStringList names;
    for (const CameraDevice& device : devices_) names << QString::fromStdString(device.name);
    return names << text(Text::TestImage);
}

void VideoControl::refreshCameras() {
    const bool first = devices_.empty() && !isOn();
    const QString previous =
        first ? QSettings().value("camera").toString() : cameras().value(camera_);
    if (!isOn()) {
        devices_ = listCameras();
        camera_ = std::max(0, static_cast<int>(cameras().indexOf(previous)));
    }
    installed_ = isVirtualCameraInstalled();
    if (installed_) output_.open();
    emit changed();
}

void VideoControl::setCamera(int index) {
    if (index < 0 || index == camera_) return;
    camera_ = index;
    QSettings().setValue("camera", cameras().value(index));
    restart();
}

void VideoControl::setMirrored(bool mirror) {
    mirror_ = mirror;
    QSettings().setValue("mirror", mirror);
    applySettings();
}

void VideoControl::setLook(const Look& look) {
    const bool same = look.mask == look_.mask && look.avatar == look_.avatar;
    look_ = look;
    // Opening a mask takes a moment, in which the new effect alone would show the bare face.
    if (!same && !(look.mask.isEmpty() && look.avatar.isEmpty())) engine_.setStep(hidePicture);
    applySettings();
    if (!same) startLook();
}

void VideoControl::startLook() {
    if (notice_.id == Text::MaskFailed || notice_.id == Text::AvatarFailed) notice_ = {};
    if (!look_.avatar.isEmpty()) {
        startAvatar();
    } else if (!look_.mask.isEmpty()) {
        startMask();
    } else {
        engine_.setStep({});
    }
}

void VideoControl::startAvatar() {
    const QString file = avatarFile(look_.avatar);
    if (file.isEmpty()) {
        engine_.setStep(hidePicture);
        notice_ = {Text::AvatarFailed, Notice::Action::None, {}};
        return;
    }
    if (!isOn()) {
        // It is loaded with the camera.
        engine_.setStep(hidePicture);
        return;
    }
    if (!actor_ || actorName_ != look_.avatar || actor_->hasFailed()) {
        retireActor();
        actor_ =
            std::make_shared<AvatarActor>(file.toStdWString(), assetPath("face").toStdWString());
        actorName_ = look_.avatar;
    }
    engine_.setStep([actor = actor_](cv::Mat& frame) { actor->apply(frame); });
}

void VideoControl::retireActor() {
    if (actor_ && !actor_->isReady()) retired_.push_back(std::move(actor_));
    actor_.reset();
}

void VideoControl::calibrateAvatar() {
    if (actor_) actor_->calibrate();
}

void VideoControl::startMask() {
    const auto mask = openMask(look_.mask);
    if (!mask) {
        // Whoever chose a mask does not want to be seen without it.
        engine_.setStep(hidePicture);
        notice_ = {Text::MaskFailed, Notice::Action::None, {}};
        return;
    }
    // Made on the video thread, and anew each time: it remembers where the face was.
    auto masker = std::make_shared<std::unique_ptr<FaceMasker>>();
    engine_.setStep([masker, mask, models = assetPath("face").toStdWString()](cv::Mat& frame) {
        if (!*masker) *masker = std::make_unique<FaceMasker>(models);
        (*masker)->apply(frame, *mask);
    });
}

void VideoControl::applySettings() { engine_.setSettings({look_.effects, mirror_}); }

void VideoControl::setVoiceDelay(double ms) {
    // A voice a little behind the picture is normal, as over a distance; one ahead is not.
    constexpr double kNotNoticed = 40.0;
    // The estimate moves with every block; following it would make the picture stutter.
    constexpr double kSmallChange = 30.0;
    const double wanted = std::max(0.0, ms - kNotNoticed);
    if (wanted > 0.0 && std::fabs(wanted - voiceDelay_) < kSmallChange) return;
    voiceDelay_ = wanted;
    engine_.setDelay(std::chrono::milliseconds(std::lround(wanted)));
}

void VideoControl::setSending(bool sending) {
    sending_ = sending;
    engine_.setSending(sending_ && installed_);
    if (sending) {
        // Without a camera there is nothing to send, and nothing to warn about.
        notice_ = isOn() && !installed_
                      ? Notice{Text::CameraNotInstalled, Notice::Action::InstallCamera, {}}
                      : Notice{};
    }
    emit changed();
}

void VideoControl::install() {
    const bool done = installVirtualCamera();
    installed_ = isVirtualCameraInstalled();
    if (installed_) output_.reopen();
    engine_.setSending(sending_ && installed_);
    notice_ = done ? Notice{Text::CameraInstalled, Notice::Action::None, {}}
                   : Notice{Text::CameraInstallFailed, Notice::Action::InstallCamera, {}};
    emit changed();
}

void VideoControl::restart() {
    if (!isOn()) {
        emit changed();
        return;
    }
    {
        // Changing the camera does not end the broadcast.
        const QSignalBlocker blocker(this);
        setOn(false);
    }
    setOn(true);
}

void VideoControl::setOn(bool on) {
    if (on == isOn()) return;
    if (!on) {
        timer_.stop();
        sampleTimer_.stop();
        engine_.stop();
        if (!look_.avatar.isEmpty()) engine_.setStep(hidePicture);  // until it is loaded again
        retireActor();
        status_ = {};
        emit frame({});
        setSending(sending_);
        return;
    }
    applySettings();
    const bool real = camera_ < static_cast<int>(devices_.size());
    // Its number can have changed since the list was made: our own camera comes and goes.
    const std::string name = real ? devices_[static_cast<std::size_t>(camera_)].name : "";
    const auto sameName = [&name](const CameraDevice& device) { return device.name == name; };
    const auto before =
        real ? std::count_if(devices_.begin(), devices_.begin() + camera_, sameName) : 0;
    engine_.start(
        [real, name, before] {
            if (!real) return createTestPattern(VideoEngine::kSize, VideoEngine::kFps);
            auto skip = before;
            for (const CameraDevice& device : listCameras()) {
                if (device.name == name && skip-- == 0) {
                    return openCamera(device.index, VideoEngine::kSize, VideoEngine::kFps);
                }
            }
            throw std::runtime_error("The camera is gone");
        },
        [this] { return output_.lease(); });
    startLook();
    timer_.start();
    sampleTimer_.start();
    setSending(sending_);
}

void VideoControl::tick() {
    status_ = engine_.status();
    if (status_.failed) {
        const QString error = QString::fromStdString(status_.error);
        setOn(false);
        notice_ = {Text::CameraFailed, Notice::Action::OpenSettings, error};
        emit changed();
        return;
    }
    retired_.erase(std::remove_if(retired_.begin(), retired_.end(),
                                  [](const auto& actor) { return actor->isReady(); }),
                   retired_.end());
    if (!look_.avatar.isEmpty() && actor_ && actor_->hasFailed() &&
        notice_.id != Text::AvatarFailed) {
        notice_ = {Text::AvatarFailed, Notice::Action::None, {}};
        emit changed();
    }
    if (engine_.takePreview(frame_)) emit frame(toImage(frame_));
}

}  // namespace mimora
