#include "ui/widgets.h"

#include <QContextMenuEvent>
#include <QFocusEvent>
#include <QMessageBox>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QStyle>
#include <QStyleOptionButton>
#include <algorithm>
#include <cmath>

#include "ui/strings.h"
#include "ui/style.h"

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace mimora {
namespace {

constexpr int kFrame = 4;  // room around pictures for their frame
constexpr int kSoundHeight = 40;
constexpr int kBar = 5;  // from one bar of the voice to the next
constexpr std::size_t kMaxLevels = 1000;
constexpr int kMenuWidth = 30;
constexpr int kVoiceHeight = 48;
constexpr double kLevelsPerSecond = 30.0;

// What is chosen has a bar of the other colour at its left.
constexpr qreal kMark = 7;
constexpr int kBlock = 48;  // the side of the block with the symbol of a large button

void drawChosen(QPainter& painter, const QRectF& area, const QColor& fill, const QColor& mark) {
    painter.fillRect(area, fill);
    painter.fillRect(QRectF(area.topLeft(), QSizeF(kMark, area.height())), mark);
}

void drawBar(QPainter& painter, qreal x, qreal middle, qreal height) {
    painter.drawRect(QRectF(x, middle - height / 2, 3.0, height));
}

// Within 24 x 24.
QPainterPath symbolPath(SymbolButton::Symbol symbol) {
    QPainterPath path;
    switch (symbol) {
        case SymbolButton::Symbol::Microphone:
            path.addRect(9, 3, 6, 10.5);
            path.moveTo(5.5, 11);
            path.lineTo(5.5, 17.5);
            path.lineTo(18.5, 17.5);
            path.lineTo(18.5, 11);
            path.moveTo(12, 17.5);
            path.lineTo(12, 21);
            break;
        case SymbolButton::Symbol::Camera:
            path.addRect(3, 6.5, 12, 11);
            path.moveTo(15, 11);
            path.lineTo(21, 7.5);
            path.lineTo(21, 16.5);
            path.lineTo(15, 13);
            break;
        case SymbolButton::Symbol::Settings:
            path.moveTo(4, 7);
            path.lineTo(14, 7);
            path.addRect(14, 5, 4, 4);
            path.moveTo(18, 7);
            path.lineTo(20, 7);
            path.moveTo(4, 17);
            path.lineTo(6, 17);
            path.addRect(6, 15, 4, 4);
            path.moveTo(10, 17);
            path.lineTo(20, 17);
            break;
        case SymbolButton::Symbol::Play:
            path.moveTo(8, 5);
            path.lineTo(19, 12);
            path.lineTo(8, 19);
            path.closeSubpath();
            break;
        case SymbolButton::Symbol::Stop:
            path.addRect(6, 6, 12, 12);
            break;
        case SymbolButton::Symbol::Dot:
            path.addEllipse(6, 6, 12, 12);
            break;
    }
    return path;
}

}  // namespace

bool canMove() {
#ifdef Q_OS_WIN
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on != FALSE;
#else
    return true;
#endif
}

bool ask(QWidget* parent, const QString& question, const QString& yes) {
    QMessageBox box(QMessageBox::NoIcon, "Mimora", question, QMessageBox::NoButton, parent);
    QPushButton* accept = box.addButton(yes, QMessageBox::AcceptRole);
    QPushButton* cancel = box.addButton(text(Text::Cancel), QMessageBox::RejectRole);
    box.setDefaultButton(cancel);
    box.exec();
    return box.clickedButton() == accept;
}

ComboBox::ComboBox() {
    // Long device names must not widen the window.
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setMinimumContentsLength(12);
}

void ComboBox::paintEvent(QPaintEvent* event) {
    QComboBox::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(kMuted, 1.5));
    const QPointF tip(width() - 17.0, height() / 2.0 + 2.5);
    painter.drawPolyline(QPolygonF{tip + QPointF(-4.5, -4.5), tip, tip + QPointF(4.5, -4.5)});
}

void CheckBox::paintEvent(QPaintEvent* event) {
    QCheckBox::paintEvent(event);
    if (!isChecked()) return;
    QStyleOptionButton option;
    initStyleOption(&option);
    const QRectF box = style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, this);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(kWell, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const QPointF middle = box.center();
    painter.drawPolyline(QPolygonF{middle + QPointF(-4, 0), middle + QPointF(-1, 3),
                                   middle + QPointF(4.5, -3.5)});
}

SymbolButton::SymbolButton(Symbol symbol) : symbol_(symbol) {
    setObjectName(symbol == Symbol::Settings ? "tool" : "toggle");
    setCheckable(symbol != Symbol::Settings);
    setFixedWidth(48);
}

void SymbolButton::paintEvent(QPaintEvent* event) {
    QPushButton::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool off = isCheckable() && !isChecked();
    painter.setPen(QPen(off ? kMuted : kText, 1.8, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    painter.translate(width() / 2.0 - 12, height() / 2.0 - 12);
    painter.drawPath(symbolPath(symbol_));
    if (off) painter.drawLine(4, 4, 20, 20);
}

void MainButton::setSymbol(SymbolButton::Symbol symbol) {
    symbol_ = symbol;
    update();
}

void MainButton::setShort(bool isShort) {
    if (isShort == short_) return;
    short_ = isShort;
    updateGeometry();
    update();
}

QSize MainButton::sizeHint() const {
    ensurePolished();
    return {short_ ? kBlock : kBlock + fontMetrics().horizontalAdvance(text()) + 32, kBlock};
}

void MainButton::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const bool air = objectName() == "air", play = objectName() == "play";
    const bool bright = isEnabled() && (air || play);
    QColor fill = air ? (property("live").toBool() ? kLive : kChosen) : play ? kHear : kRaised;
    if (!isEnabled()) fill = QColor(0x1d, 0x1d, 0x1f);
    else if (isDown()) fill = fill.darker(115);
    else if (underMouse()) fill = bright ? fill.lighter(106) : QColor(0x3a, 0x3a, 0x3e);
    painter.fillRect(rect(), fill);

    QRectF block(0, 0, height(), height());
    if (!short_ || bright) painter.fillRect(block.adjusted(3, 3, -3, -3), bright ? kWell : kSurface);
    const QColor off(0x77, 0x75, 0x7a);
    const QColor ink = !isEnabled() ? off : bright ? fill : kText;
    painter.save();
    painter.translate(block.center() - QPointF(12, 12));
    painter.setPen(QPen(ink, 2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    if (symbol_ != SymbolButton::Symbol::Microphone) painter.setBrush(ink);
    painter.drawPath(symbolPath(symbol_));
    painter.restore();

    if (!short_) {
        painter.setPen(!isEnabled() ? off : bright ? kWell : kText);
        painter.setFont(font());
        painter.drawText(QRectF(block.right() + 10, 0, width() - block.right() - 14, height()),
                         Qt::AlignLeft | Qt::AlignVCenter, text());
    }
    if (hasFocus()) {
        painter.setPen(QPen(bright ? kWell : kText, 2));
        painter.drawRect(QRectF(rect()).adjusted(1, 1, -1, -1));
    }
}

VoiceButton::VoiceButton(const QString& name, double swings) : swings_(swings) {
    setText(name);
    setCheckable(true);
    setAttribute(Qt::WA_Hover);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    drawing_.setStartValue(0.0);
    drawing_.setEndValue(1.0);
    drawing_.setDuration(250);
    connect(&drawing_, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

QSize VoiceButton::sizeHint() const { return {200, kVoiceHeight}; }

void VoiceButton::setHearing(bool hearing) {
    if (hearing == hearing_) return;
    hearing_ = hearing;
    update();
}

void VoiceButton::checkStateSet() { animate(); }

void VoiceButton::nextCheckState() {
    // Pressing the chosen one again does not take it away.
    setChecked(true);
}

void VoiceButton::animate() {
    if (isChecked() && !wasChecked_ && isVisible() && canMove()) drawing_.start();
    wasChecked_ = isChecked();
}

void VoiceButton::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area = QRectF(rect()).adjusted(1, 1, -1, -1);
    const bool green = own_ || hearing_;
    if (isChecked()) {
        drawChosen(painter, area, green ? kHear : kChosen, green ? kChosen : kHear);
    } else {
        painter.fillRect(area, isDown() ? kGround : underMouse() ? kRaised : kSurface);
    }
    if (hasFocus()) {
        painter.setPen(QPen(kText, 2));
        painter.drawRect(area);
    }

    const QColor ink = isChecked() ? kWell : kText;
    const QRectF line(20, area.center().y() - 13, 52, 26);
    const qreal part =
        drawing_.state() == QAbstractAnimation::Running ? drawing_.currentValue().toReal() : 1.0;
    QPolygonF wave;
    constexpr int kSteps = 80;
    for (int i = 0; i <= static_cast<int>(part * kSteps); ++i) {
        const double x = static_cast<double>(i) / kSteps;
        const double swell = std::pow(std::max(0.0, std::sin(x * 3.14159265)), 0.7);
        wave << QPointF(line.left() + x * line.width(),
                        line.center().y() + 0.46 * line.height() * swell *
                                                std::sin(x * swings_ * 6.2831853));
    }
    painter.setPen(QPen(ink, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(wave);

    QFont font = painter.font();
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    const QRectF name(line.right() + 14, area.top(), area.right() - line.right() - 24,
                      area.height());
    painter.drawText(name, Qt::AlignLeft | Qt::AlignVCenter,
                     QFontMetricsF(font).elidedText(text(), Qt::ElideRight, name.width()));
}

Switch::Switch(const QString& name) {
    setAccessibleName(name);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

QSize Switch::sizeHint() const { return {54, 30}; }

bool Switch::hitButton(const QPoint& position) const { return rect().contains(position); }

void Switch::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF slot = QRectF(rect()).adjusted(3, 3, -3, -3);
    painter.fillRect(slot, isChecked() ? kChosen : kWell);
    painter.setPen(QPen(hasFocus() ? kText : isChecked() ? kChosen : kMuted, hasFocus() ? 2 : 1));
    painter.drawRect(slot);
    const qreal side = slot.height() - 8;
    painter.fillRect(QRectF(isChecked() ? slot.right() - 4 - side : slot.left() + 4,
                            slot.top() + 4, side, side),
                     isChecked() ? kWell : kMuted);
}

ChoiceButton::ChoiceButton(const QString& name) {
    setText(name);
    setCheckable(true);
    setAutoExclusive(true);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

QSize ChoiceButton::sizeHint() const {
    QFont bold = font();
    bold.setWeight(QFont::DemiBold);
    return {QFontMetrics(bold).horizontalAdvance(text()) + 46, 42};
}

void ChoiceButton::focusInEvent(QFocusEvent* event) {
    byKey_ = event->reason() == Qt::TabFocusReason || event->reason() == Qt::BacktabFocusReason;
    QAbstractButton::focusInEvent(event);
}

void ChoiceButton::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area = QRectF(rect()).adjusted(1, 1, -1, -1);
    if (isChecked()) {
        drawChosen(painter, area, kChosen, kHear);
    } else {
        painter.fillRect(area, underMouse() ? kLine : kRaised);
    }
    if (hasFocus() && byKey_) {
        painter.setPen(QPen(isChecked() ? kWell : kText, 2));
        painter.drawRect(area.adjusted(3, 3, -3, -3));
    }
    QFont font = painter.font();
    if (isChecked()) font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    painter.setPen(isChecked() ? kWell : kText);
    painter.drawText(area.adjusted(20, 0, -16, 0), Qt::AlignLeft | Qt::AlignVCenter, text());
}

FoldButton::FoldButton() {
    setObjectName("fold");
    setCheckable(true);
}

void FoldButton::setNote(const QString& note) {
    note_ = note;
    update();
}

void FoldButton::paintEvent(QPaintEvent* event) {
    QPushButton::paintEvent(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(kChosen);
    painter.drawText(rect().adjusted(0, 0, -36, 0), Qt::AlignRight | Qt::AlignVCenter, note_);
    painter.setPen(QPen(kMuted, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const qreal up = isChecked() ? -1 : 1;
    const QPointF tip(width() - 19.0, height() / 2.0 + 2.5 * up);
    painter.drawPolyline(
        QPolygonF{tip + QPointF(-4.5, -4.5 * up), tip, tip + QPointF(4.5, -4.5 * up)});
}

Waveform::Waveform() {
    setFixedHeight(44);
    setMinimumWidth(24);
    timer_.setInterval(33);
    connect(&timer_, &QTimer::timeout, this, [this] { update(); });
}

void Waveform::clear() {
    if (state_ == State::Empty) return;
    state_ = State::Empty;
    levels_.clear();
    timer_.stop();
    update();
}

void Waveform::record() {
    state_ = State::Recording;
    levels_.clear();
    since_.start();
    timer_.stop();
    update();
}

void Waveform::addLevel(float peak) {
    if (state_ != State::Recording) return;
    levels_.push_back(peak);
    update();
}

void Waveform::play() {
    length_ = milliseconds();
    state_ = State::Playing;
    since_.start();
    timer_.start();
    update();
}

qint64 Waveform::milliseconds() const {
    if (state_ == State::Empty) return 0;
    const qint64 past = since_.elapsed();
    return state_ == State::Playing ? std::min(past, length_) : past;
}

void Waveform::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    const int bars = std::max(1, width() / kBar);
    // The line stands for 15 seconds, and for more once more was said.
    const double shown = std::max(15.0 * kLevelsPerSecond, static_cast<double>(levels_.size()));
    const double each = shown / bars;
    const double played = state_ == State::Playing && length_ > 0
                              ? static_cast<double>(milliseconds()) / static_cast<double>(length_)
                              : 0.0;
    for (int i = 0; i < bars; ++i) {
        const auto from = static_cast<std::size_t>(i * each);
        const auto to = std::min(levels_.size(), static_cast<std::size_t>((i + 1) * each) + 1);
        const bool filled = from < levels_.size();
        float loudest = 0.0f;
        for (std::size_t k = from; k < to; ++k) loudest = std::max(loudest, levels_[k]);
        const bool heard = filled && static_cast<double>(from) <
                                         played * static_cast<double>(levels_.size());
        painter.setBrush(!filled ? kLine : heard ? kHear : kMuted);
        drawBar(painter, i * kBar, height() / 2.0,
                filled ? 4.0 + std::sqrt(loudest) * (height() - 6) : 4.0);
    }
}

PictureButton::PictureButton(int width) : width_(width) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    if (width < 120) setObjectName("small");
    ensurePolished();
    setFixedSize(sizeHint());
}

QSize PictureButton::sizeHint() const {
    if (compact_) return {width_, fontMetrics().height() + 16};
    return {width_, (width_ - 2 * kFrame) * 9 / 16 + 2 * kFrame + fontMetrics().height() + 4};
}

void PictureButton::setImage(const QImage& image) {
    image_ = image;
    update();
}

void PictureButton::setNote(const QString& note) {
    note_ = note;
    update();
}

void PictureButton::setLive(bool live) {
    if (live == live_) return;
    live_ = live;
    update();
}

void PictureButton::addMenuButton(const QString& name) {
    menu_ = new QPushButton(QString(QChar(0x22EF)), this);
    menu_->setObjectName("more");
    menu_->setAccessibleName(name);
    menu_->setToolTip(name);
    menu_->setCursor(Qt::ArrowCursor);
    menu_->setFixedWidth(kMenuWidth);
    menu_->move(width() - kMenuWidth - kFrame, height() - 24 - (compact_ ? 5 : 0));
    menu_->setVisible(isChecked());
    connect(menu_, &QPushButton::clicked, this, &PictureButton::menuRequested);
}

void PictureButton::setCompact(bool compact) {
    if (compact == compact_) return;
    compact_ = compact;
    setFixedSize(sizeHint());
    if (menu_) menu_->move(width() - kMenuWidth - kFrame, height() - 24 - (compact_ ? 5 : 0));
    update();
}

void PictureButton::checkStateSet() {
    if (menu_) menu_->setVisible(isChecked());
}

void PictureButton::contextMenuEvent(QContextMenuEvent* event) {
    if (!menu_) {
        event->ignore();
        return;
    }
    emit menuRequested();
}

void PictureButton::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    const qreal w = width_ - 2.0 * kFrame;
    const QRectF picture = compact_ ? QRectF(rect()).adjusted(2, 2, -2, -2)
                                    : QRectF(kFrame, kFrame, w, w * 9 / 16);
    painter.fillRect(picture, compact_ ? kRaised : kWell);
    if (!compact_) painter.drawImage(picture, image_);
    if (isChecked()) {
        painter.fillRect(QRectF(picture.topLeft(), QSizeF(kMark + 1, picture.height())), kHear);
    }
    if (isChecked() || hasFocus() || underMouse()) {
        const QColor color = isChecked() ? (live_ ? kLive : kChosen) : hasFocus() ? kText : kLine;
        painter.setPen(QPen(color, 3, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
        painter.drawRect(picture);
        if (isChecked() && hasFocus()) {
            painter.setPen(QPen(kText, 2));
            painter.drawRect(picture.adjusted(3, 3, -3, -3));
        }
    }

    const int side = compact_ ? kFrame + 13 : kFrame;
    const QRect line(side, height() - fontMetrics().height() - (compact_ ? 8 : 1),
                     width_ - 2 * side - (menu_ ? kMenuWidth + 4 : 0), fontMetrics().height());
    int space = line.width();
    if (!note_.isEmpty()) {
        painter.setPen(kMuted);
        painter.drawText(line, Qt::AlignRight | Qt::AlignVCenter, note_);
        space -= fontMetrics().horizontalAdvance(note_) + 6;
    }
    painter.setPen(kText);
    painter.drawText(line, Qt::AlignLeft | Qt::AlignVCenter,
                     fontMetrics().elidedText(text(), Qt::ElideRight, space));
}

Stage::Stage() {
    setMinimumSize(320, 180);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    curtain_.setStartValue(0.0);
    curtain_.setEndValue(1.0);
    curtain_.setDuration(250);
    curtain_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&curtain_, &QVariantAnimation::valueChanged, this, [this] { update(); });
}

void Stage::setImage(const QImage& image) {
    image_ = image;
    update();
}

void Stage::addLevel(float peak) {
    levels_.push_front(peak);
    if (levels_.size() > kMaxLevels) levels_.pop_back();
    if (peak == 0.0f) levels_.clear();
    update();
}

void Stage::setLive(bool live, const QString& badge) {
    if (live == live_ && badge == badge_) return;
    live_ = live;
    badge_ = badge;
    update();
}

void Stage::setEmptyText(const QString& text) {
    if (text == emptyText_) return;
    emptyText_ = text;
    update();
}

void Stage::setWords(const QString& words) {
    if (words == words_) return;
    words_ = words;
    update();
}

void Stage::reveal() {
    if (isVisible() && canMove()) curtain_.start();
}

void Stage::setExample(const QImage& image) {
    example_ = image;
    update();
}

// No higher than its picture, so that what is below stays near it.
void Stage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    setMaximumHeight(std::max(minimumHeight(), (width() - 2 * kFrame) * 9 / 16 + 2 * kFrame));
}

void Stage::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    // Always as wide as the picture others get.
    QRectF area(QPointF(), QSizeF(16, 9).scaled(QSizeF(size()) - QSizeF(2 * kFrame, 2 * kFrame),
                                                Qt::KeepAspectRatio));
    area.moveCenter(QRectF(rect()).center());
    QPainterPath shape;
    shape.addRect(area);
    painter.fillPath(shape, kWell);
    painter.setClipPath(shape);

    const QImage& shown = image_.isNull() ? example_ : image_;
    if (shown.isNull()) {
        painter.setPen(kMuted);
        painter.drawText(area, Qt::AlignCenter, emptyText_);
    } else {
        painter.save();
        if (curtain_.state() == QAbstractAnimation::Running) {
            const qreal half = curtain_.currentValue().toReal() * area.width() / 2;
            painter.setClipRect(QRectF(area.center().x() - half, area.top(), 2 * half,
                                       area.height()),
                                Qt::IntersectClip);
        }
        QRectF target(QPointF(), QSizeF(shown.size()).scaled(area.size(), Qt::KeepAspectRatio));
        target.moveCenter(area.center());
        painter.drawImage(target, shown);
        painter.restore();
    }

    // The newest sound is at the right.
    if (live_ && !levels_.empty()) {
        const qreal middle = area.bottom() - 14 - kSoundHeight / 2.0;
        const int bars = static_cast<int>(area.width() - 32) / kBar;
        QLinearGradient shade(0, area.bottom() - 2 * kSoundHeight, 0, area.bottom());
        shade.setColorAt(0, QColor(0, 0, 0, 0));
        shade.setColorAt(1, QColor(0, 0, 0, 170));
        painter.fillRect(QRectF(area.left(), area.bottom() - 2 * kSoundHeight, area.width(),
                                2 * kSoundHeight),
                         shade);
        painter.setPen(Qt::NoPen);
        painter.setBrush(kLive);
        for (int i = 0; i < bars; ++i) {
            const auto index = static_cast<std::size_t>(i);
            // The root makes quiet speech visible too.
            const qreal level = index < levels_.size() ? std::sqrt(levels_[index]) : 0.0;
            drawBar(painter, area.right() - 16 - (i + 1) * kBar, middle,
                    3.0 + level * (kSoundHeight - 6));
        }
    }

    QFont font = painter.font();
    font.setWeight(QFont::DemiBold);
    if (!words_.isEmpty()) {
        QFont large = font;
        large.setPixelSize(area.width() < 480 ? 15 : 18);
        painter.setFont(large);
        constexpr int kFlags = Qt::AlignLeft | Qt::AlignVCenter | Qt::TextWordWrap;
        const qreal wide = area.width() - 36;
        const qreal tall =
            painter.boundingRect(QRectF(0, 0, wide, 1000), kFlags, words_).height() + 24;
        const QRectF board(area.left(), area.bottom() - tall, area.width(), tall);
        painter.fillRect(board, QColor(kWell.red(), kWell.green(), kWell.blue(), 230));
        painter.setPen(kText);
        painter.drawText(board.adjusted(18, 0, -18, 0), kFlags, words_);
    }

    if (!badge_.isEmpty()) {
        painter.setFont(font);
        const QSizeF size = QFontMetricsF(font).size(Qt::TextSingleLine, badge_) + QSizeF(26, 13);
        const QRectF badge(area.topLeft() + QPointF(13, 13), size);
        painter.fillRect(badge, live_ ? kLive : kWell);
        painter.setPen(live_ ? kWell : kText);
        painter.drawText(badge, Qt::AlignCenter, badge_);
    }
    painter.setClipping(false);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(live_ ? kLive : kLine, live_ ? 3.0 : 1.0));
    painter.drawPath(shape);
}

}  // namespace mimora
