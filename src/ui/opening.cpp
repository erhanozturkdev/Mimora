#include "ui/opening.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <algorithm>
#include <cmath>

#include "ui/style.h"
#include "ui/widgets.h"

namespace mimora {
namespace {

// The figure, in the units of tools/make_icon.py.
constexpr double kMiddle = 8;
constexpr double kTall = 16;
const QPolygonF kHood{{{8, 0}, {14, 5}, {16, 16}, {12, 13}, {8, 16}, {4, 13}, {0, 16}, {2, 5}}};
const QPolygonF kFace{{{8, 2.6}, {12.4, 6.6}, {11.4, 11}, {8, 13.2}, {4.6, 11}, {3.6, 6.6}}};
const QPolygonF kEye{{{5, 6.6}, {7.4, 7.6}, {7.4, 10.4}, {5.4, 9.4}}};
constexpr double kEyeLine = 8.5;  // the lids meet there

// When each part begins and ends, in milliseconds.
constexpr double kFallEnd = 650;
constexpr double kWakeStart = 600, kWakeEnd = 820;
constexpr double kCloseStart = 1250, kCloseEnd = 1380;
constexpr double kEnterStart = 1330;

// A busy start of the program makes the opening wait and not jump.
constexpr double kLongestStep = 34;

double progress(double time, double start, double end) {
    return std::clamp((time - start) / (end - start), 0.0, 1.0);
}

double easeOut(double k) { return 1 - std::pow(1 - k, 3); }

double easeBoth(double k) { return k * k * (3 - 2 * k); }

QPainterPath closed(const QPolygonF& polygon) {
    QPainterPath path;
    path.addPolygon(polygon);
    path.closeSubpath();
    return path;
}

}  // namespace

void Opening::play(QWidget* window) {
    if (!canMove()) return;
    auto* opening = new Opening(window);
    connect(&opening->timer_, &QTimer::timeout, opening, &Opening::step);
    opening->timer_.start(15);
}

Opening::Opening(QWidget* window) : QWidget(window) {
    timer_.setTimerType(Qt::PreciseTimer);
    setGeometry(window->rect());
    setAttribute(Qt::WA_OpaquePaintEvent);  // nothing below is drawn until the face opens
    qApp->installEventFilter(this);
    raise();
    show();
}

void Opening::setTime(double milliseconds) {
    time_ = milliseconds;
    if (time_ >= kEnterStart) setAttribute(Qt::WA_OpaquePaintEvent, false);
    update();
}

void Opening::step() {
    if (!clock_.isValid()) return;  // not on the screen yet
    setTime(time_ + std::min<double>(static_cast<double>(clock_.restart()), kLongestStep));
    if (time_ >= kLength) finish();
}

void Opening::finish() {
    timer_.stop();
    qApp->removeEventFilter(this);
    hide();
    deleteLater();
}

void Opening::paintEvent(QPaintEvent*) {
    if (!clock_.isValid()) clock_.start();
    const double w = width(), h = height();
    const double unit = std::min(h, w) * 0.5 / kTall;
    const double enter = progress(time_, kEnterStart, kLength);
    // At the end the face is larger than the window, whose corners are the farthest from it.
    const double farthest = (w + h) / 2 / (3.4 * unit);
    const double zoom = std::pow(std::max(farthest, 2.0), easeBoth(enter));
    const double fall = (1 - easeOut(progress(time_, 0, kFallEnd))) * (h / 2 + 9 * unit);

    const auto place = [&](const QPolygonF& figure, double size, double down) {
        QPolygonF placed;
        for (const QPointF& p : figure) {
            placed << QPointF(w / 2 + (p.x() - kMiddle) * unit * size,
                              h / 2 + (p.y() - kMiddle) * unit * size + down);
        }
        return placed;
    };

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);

    // The window shows through a hole that soon fills the whole face.
    QPainterPath ground;
    ground.addRect(rect());
    const double hole = zoom * easeBoth(std::min(enter / 0.45, 1.0));
    if (hole > 0) ground.addPath(closed(place(kFace, hole, 0)));
    painter.fillPath(ground, kGround);

    QPainterPath hood = closed(place(kHood, zoom, -fall));
    hood.addPath(closed(place(kFace, zoom, -fall)));
    painter.fillPath(hood, kChosen);

    const double open = easeOut(progress(time_, kWakeStart, kWakeEnd)) *
                        (1 - easeBoth(progress(time_, kCloseStart, kCloseEnd)));
    if (open <= 0) return;
    QPolygonF eye;
    QPolygonF other;
    for (const QPointF& p : kEye) {
        const double y = kEyeLine + (p.y() - kEyeLine) * open;
        eye << QPointF(p.x(), y);
        other << QPointF(2 * kMiddle - p.x(), y);
    }
    painter.fillPath(closed(place(eye, zoom, -fall)), kHear);
    painter.fillPath(closed(place(other, zoom, -fall)), kHear);
}

void Opening::mousePressEvent(QMouseEvent*) { finish(); }

bool Opening::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) {
        setGeometry(parentWidget()->rect());
    } else if (event->type() == QEvent::KeyPress) {
        finish();
        return true;  // the key must not press a button that is not seen yet
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace mimora
