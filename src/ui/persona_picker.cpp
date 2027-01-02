#include "ui/persona_picker.h"

#include <QCursor>
#include <QGridLayout>
#include <QGuiApplication>
#include <QPainter>
#include <QScreen>
#include <QStyle>
#include <algorithm>

#include "ui/strings.h"
#include "ui/style.h"

namespace mimora {
namespace {

constexpr int kColumns = 3;
constexpr int kCloseAfterMs = 8000;

}  // namespace

PersonaPicker::PersonaPicker()
    : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setWindowTitle("Mimora");
    microphoneButton_ = new SymbolButton(SymbolButton::Symbol::Microphone);
    cameraButton_ = new SymbolButton(SymbolButton::Symbol::Camera);
    liveButton_ = new MainButton;
    liveButton_->setObjectName("air");

    grid_ = new QGridLayout;
    grid_->setSpacing(8);
    auto* controls = new QHBoxLayout;
    controls->addWidget(microphoneButton_);
    controls->addWidget(cameraButton_);
    controls->addWidget(liveButton_, 1);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(12);
    layout->setSizeConstraint(QLayout::SetFixedSize);
    layout->addLayout(grid_);
    layout->addLayout(controls);

    connect(microphoneButton_, &QPushButton::clicked, this, &PersonaPicker::microphoneClicked);
    connect(cameraButton_, &QPushButton::clicked, this, &PersonaPicker::cameraClicked);
    connect(liveButton_, &QPushButton::clicked, this, &PersonaPicker::liveClicked);
    closeTimer_.setSingleShot(true);
    closeTimer_.setInterval(kCloseAfterMs);
    connect(&closeTimer_, &QTimer::timeout, this, &QWidget::hide);
}

void PersonaPicker::setPersonas(const std::vector<Persona>& personas) {
    personas_ = personas;
    for (PictureButton* button : buttons_) {
        grid_->removeWidget(button);
        button->hide();
        button->deleteLater();  // this may be running because of its click
    }
    buttons_.clear();
    for (int i = 0; i < static_cast<int>(personas_.size()); ++i) {
        auto* button = new PictureButton(150);
        button->setText(personas_[static_cast<std::size_t>(i)].name);
        button->setNote(QString::number(i + 1));
        button->setFocusPolicy(Qt::NoFocus);
        connect(button, &QAbstractButton::clicked, this, [this, i] { choose(i); });
        grid_->addWidget(button, i / kColumns, i % kColumns);
        buttons_.push_back(button);
    }
    showSamples();
}

void PersonaPicker::setSamples(const std::vector<QImage>& samples) {
    samples_ = samples;
    if (isVisible()) showSamples();
}

void PersonaPicker::showSamples() {
    for (std::size_t i = 0; i < std::min(buttons_.size(), samples_.size()); ++i) {
        buttons_[i]->setImage(samples_[i]);
    }
}

void PersonaPicker::setState(int current, bool live, bool microphone, bool camera) {
    for (std::size_t i = 0; i < buttons_.size(); ++i) {
        buttons_[i]->setChecked(static_cast<int>(i) == current);
        buttons_[i]->setLive(live);
    }
    microphoneButton_->setChecked(microphone);
    microphoneButton_->setAccessibleName(text(Text::Microphone));
    cameraButton_->setChecked(camera);
    cameraButton_->setAccessibleName(text(Text::Camera));
    liveButton_->setText(text(live ? Text::StopLive : Text::GoLive));
    liveButton_->setSymbol(live ? SymbolButton::Symbol::Stop : SymbolButton::Symbol::Dot);
    if (liveButton_->property("live").toBool() != live) {
        liveButton_->setProperty("live", live);
        liveButton_->style()->polish(liveButton_);
    }
    if (live != live_) {
        live_ = live;
        update();
    }
}

void PersonaPicker::toggle() {
    if (isVisible()) {
        hide();
        return;
    }
    const QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen) screen = QGuiApplication::primaryScreen();
    showSamples();
    adjustSize();
    QRect area(QPoint(), sizeHint());
    area.moveCenter(screen->availableGeometry().center());
    move(area.topLeft());
    show();
}

void PersonaPicker::choose(int index) {
    hide();
    emit chosen(index);
}

void PersonaPicker::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    for (int i = 0; i < static_cast<int>(personas_.size()); ++i) {
        keys_.push_back(std::make_unique<GlobalShortcut>(static_cast<char>('1' + i), false));
        connect(keys_.back().get(), &GlobalShortcut::pressed, this, [this, i] { choose(i); });
    }
    keys_.push_back(std::make_unique<GlobalShortcut>(GlobalShortcut::kEscape, false));
    connect(keys_.back().get(), &GlobalShortcut::pressed, this, &QWidget::hide);
    closeTimer_.start();
}

void PersonaPicker::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    closeTimer_.stop();
    // Not at once: one of them may be the reason for hiding.
    for (auto& key : keys_) key.release()->deleteLater();
    keys_.clear();
}

void PersonaPicker::enterEvent(QEnterEvent* event) {
    QWidget::enterEvent(event);
    closeTimer_.stop();
}

void PersonaPicker::leaveEvent(QEvent* event) {
    QWidget::leaveEvent(event);
    if (isVisible()) closeTimer_.start();
}

void PersonaPicker::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(live_ ? kLive : kLine, live_ ? 3 : 1.5));
    painter.setBrush(kGround);
    painter.drawRect(QRectF(rect()).adjusted(2, 2, -2, -2));
}

}  // namespace mimora
