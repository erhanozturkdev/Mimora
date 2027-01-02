#include "ui/main_window.h"

#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <iterator>

#include "ui/settings_dialog.h"
#include "ui/sounds.h"
#include "ui/style.h"
#include "ui/training_dialog.h"

namespace mimora {
namespace {

constexpr const char* kShortcut = "Ctrl+Alt+M";
constexpr const char* kCableUrl = "https://vb-audio.com/Cable/";
constexpr Text kEffectNames[] = {Text::FilterNone,     Text::FilterGrayscale, Text::FilterBlur,
                                 Text::FilterPixelate, Text::FilterCartoon,   Text::FilterInvert};

QLabel* makeLabel(const char* name) {
    auto* label = new QLabel;
    label->setObjectName(name);
    return label;
}

QScrollArea* makeScroll(QWidget* content) {
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(content);
    scroll->viewport()->setAutoFillBackground(false);
    return scroll;
}

constexpr Text kTabNames[] = {Text::TabFilter, Text::TabMask, Text::TabAvatar};
constexpr Text kVoiceTabNames[] = {Text::DeepVoices, Text::HighVoices, Text::OtherVoices};
constexpr int kTile = 136;     // two of them next to each other
constexpr int kScrollBar = 8;  // as in the style sheet
constexpr int kScrollRoom = kScrollBar + 4;
constexpr int kPictureWidth = 2 * kTile + 4 + kScrollRoom;
constexpr int kVoiceWidth = 238;
constexpr int kPersonaWidth = 156;
constexpr int kCompactHeight = 660;  // below it the personas are only names
constexpr int kToastMs = 6000;

// A row of names of which one is open.
std::vector<QPushButton*> makeTabs(QHBoxLayout* row, int count) {
    std::vector<QPushButton*> buttons;
    row->setSpacing(0);
    auto* group = new QWidget;
    auto* inside = new QHBoxLayout(group);
    inside->setContentsMargins(0, 0, 0, 0);
    inside->setSpacing(0);
    for (int i = 0; i < count; ++i) {
        auto* button = new QPushButton;
        button->setObjectName("tab");
        button->setCheckable(true);
        button->setAutoExclusive(true);
        inside->addWidget(button, 1);
        buttons.push_back(button);
    }
    row->addWidget(group);
    return buttons;
}

Look lookOf(const Persona& p) { return {p.effects, p.mask, p.avatar}; }

}  // namespace

MainWindow::MainWindow(AudioEngine& engine)
    : audio_(engine),
      trainer_(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation),
               QCoreApplication::applicationDirPath() + "/tools"),
      personas_(loadPersonas()),
      microphoneOn_(QSettings().value("microphoneOn", true).toBool()) {
    setObjectName("window");
    setAttribute(Qt::WA_StyledBackground);
    setWindowTitle("Mimora");
    current_ =
        std::clamp(QSettings().value("persona").toInt(), 0, static_cast<int>(personas_.size()) - 1);

    top_ = new QHBoxLayout;
    top_->setContentsMargins(20, 16, 14, 12);
    top_->setSpacing(20);
    QWidget* voiceSide = makeVoiceSide();
    top_->addWidget(voiceSide);
    top_->addWidget(makeStageSide(), 1);
    top_->addWidget(makePictureSide());
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top_, 1);
    layout->addWidget(makeStrip());
    toast_ = new QFrame(this);
    toast_->setObjectName("toast");
    toastLabel_ = new QLabel;
    undoButton_ = new QPushButton;
    auto* toastRow = new QHBoxLayout(toast_);
    toastRow->setContentsMargins(16, 6, 8, 6);
    toastRow->addWidget(toastLabel_);
    toastRow->addWidget(undoButton_);
    toast_->hide();
    toastTimer_.setSingleShot(true);
    toastTimer_.setInterval(kToastMs);
    connect(&toastTimer_, &QTimer::timeout, toast_, &QWidget::hide);
    connect(undoButton_, &QPushButton::clicked, this, &MainWindow::restorePersona);
    // The frame of the window needs some of the screen as well.
    const QSize room = screen()->availableGeometry().size() - QSize(16, 44);
    resize(QSize(1340, 764).boundedTo(room));
    // Otherwise the first button has it, and the space bar would press that.
    setFocusPolicy(Qt::ClickFocus);
    setFocus();

    pickAction_ = trayMenu_.addAction(QString());
    openAction_ = trayMenu_.addAction(QString());
    trayMenu_.addSeparator();
    quitAction_ = trayMenu_.addAction(QString());
    tray_.setIcon(appIcon());
    tray_.setToolTip("Mimora");
    tray_.setContextMenu(&trayMenu_);
    tray_.show();
    connect(pickAction_, &QAction::triggered, &picker_, &PersonaPicker::toggle);
    connect(openAction_, &QAction::triggered, this, &MainWindow::bringToFront);
    connect(quitAction_, &QAction::triggered, this, &QWidget::close);
    connect(&tray_, &QSystemTrayIcon::activated, this, [this](auto reason) {
        if (reason == QSystemTrayIcon::Trigger) bringToFront();
    });
    connect(&shortcut_, &GlobalShortcut::pressed, &picker_, &PersonaPicker::toggle);
    connect(&picker_, &PersonaPicker::chosen, this, &MainWindow::choosePersona);
    connect(&picker_, &PersonaPicker::liveClicked, this, &MainWindow::toggleLive);
    connect(&picker_, &PersonaPicker::microphoneClicked, this,
            [this] { setMicrophone(!microphoneOn_); });
    connect(&picker_, &PersonaPicker::cameraClicked, this, [this] { setCamera(!video_.isOn()); });

    connect(&audio_, &AudioControl::changed, this, &MainWindow::settle);
    connect(&audio_, &AudioControl::level, this, [this](float peak) {
        stage_->addLevel(audio_.isSending() ? peak : 0.0f);
        waveform_->addLevel(peak);
        video_.setVoiceDelay(audio_.isSending() ? audio_.status().estimatedLatencyMs : 0.0);
        // While a recording turns into its playback nothing else changes.
        if (audio_.isListening()) showListening();
    });
    connect(&video_, &VideoControl::changed, this, &MainWindow::settle);
    connect(&video_, &VideoControl::frame, stage_, &Stage::setImage);
    connect(&video_, &VideoControl::samplesChanged, this, &MainWindow::showSamples);

    connect(&trainer_, &VoiceTrainer::changed, this, &MainWindow::showTraining);
    connect(&trainer_, &VoiceTrainer::finished, this,
            [this](const QString& voice, const QString& encoder) {
                // The user may be on air, so the voice in use stays until another is chosen.
                addModel(voice);
                if (!encoder.isEmpty()) audio_.setEncoder(encoder);
                rebuildVoices();
            });

    rebuildVoices();
    rebuildMasks();
    rebuildAvatars();
    rebuildStrip();
    setCompact(height() < kCompactHeight);
    showTexts();
    choosePersona(current_);
    // The camera only opens by itself when the user left it on.
    if (QSettings().value("cameraOn", false).toBool()) video_.setOn(true);
}

MainWindow::~MainWindow() {
    // Their last signals must not reach a half destroyed window.
    audio_.disconnect(this);
    video_.disconnect(this);
    trainer_.disconnect(this);
}

QWidget* MainWindow::makeStageSide() {
    stage_ = new Stage;
    summary_ = makeLabel("strong");
    summary_->setWordWrap(true);
    hint_ = makeLabel("muted");
    hint_->setWordWrap(true);
    microphoneButton_ = new SymbolButton(SymbolButton::Symbol::Microphone);
    cameraButton_ = new SymbolButton(SymbolButton::Symbol::Camera);
    liveButton_ = new MainButton;
    liveButton_->setObjectName("air");
    soundNotice_ = makeNotice();
    pictureNotice_ = makeNotice();

    words_ = new QWidget;
    auto* words = new QVBoxLayout(words_);
    words->setContentsMargins(0, 0, 0, 0);
    words->setSpacing(0);
    words->addWidget(summary_);
    words->addWidget(hint_);
    auto* controls = new QHBoxLayout;
    controls->setContentsMargins(4, 0, 4, 0);
    controls->setSpacing(10);
    controls->addWidget(words_, 1);
    controls->addStretch();
    controls->addWidget(microphoneButton_);
    controls->addWidget(cameraButton_);
    controls->addWidget(liveButton_);

    auto* side = new QWidget;
    auto* layout = new QVBoxLayout(side);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    layout->addWidget(stage_, 1);
    layout->addLayout(controls);
    layout->addWidget(soundNotice_.row);
    layout->addWidget(pictureNotice_.row);
    layout->addWidget(makeListening());
    layout->addStretch();

    connect(microphoneButton_, &QPushButton::clicked, this, [this](bool on) {
        setMicrophone(on);
        tap();
    });
    connect(cameraButton_, &QPushButton::clicked, this, [this](bool on) {
        setCamera(on);
        tap();
    });
    connect(liveButton_, &QPushButton::clicked, this, &MainWindow::toggleLive);
    connect(soundNotice_.button, &QPushButton::clicked, this, [this] { act(soundNotice_.action); });
    connect(pictureNotice_.button, &QPushButton::clicked, this,
            [this] { act(pictureNotice_.action); });
    return side;
}

// One button records, the other ends that and plays it, so that nothing plays into the speech.
QWidget* MainWindow::makeListening() {
    listenTitle_ = makeLabel("heading");
    listenHint_ = makeLabel("muted");
    listenHint_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    sampleBox_ = new CheckBox;
    sampleBox_->setObjectName("hear");
    sampleBox_->setChecked(QSettings().value("sampleText", true).toBool());
    recordButton_ = new MainButton;
    recordButton_->setObjectName("record");
    waveform_ = new Waveform;
    recordTime_ = new QLabel;
    recordTime_->setFixedWidth(34);
    recordTime_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    playButton_ = new MainButton;
    playButton_->setObjectName("play");

    listenHead_ = new QWidget;
    auto* head = new QHBoxLayout(listenHead_);
    head->setContentsMargins(0, 0, 0, 0);
    head->setSpacing(12);
    head->addWidget(listenTitle_);
    head->addWidget(listenHint_, 1);
    head->addWidget(sampleBox_);
    auto* row = new QHBoxLayout;
    row->setSpacing(10);
    row->addWidget(recordButton_);
    row->addWidget(waveform_, 1);
    row->addWidget(recordTime_);
    row->addWidget(playButton_);

    auto* panel = new QFrame;
    panel->setObjectName("panel");
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(14, 10, 14, 12);
    layout->setSpacing(8);
    layout->addWidget(listenHead_);
    layout->addLayout(row);

    connect(sampleBox_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue("sampleText", on);
        showListening();
    });
    connect(recordButton_, &QPushButton::clicked, this, [this] {
        if (audio_.isListening() && !audio_.isPlayingBack()) {
            audio_.stop();
        } else {
            audio_.stop();
            audio_.listen();
        }
    });
    connect(playButton_, &QPushButton::clicked, this, [this] {
        if (audio_.isPlayingBack()) {
            audio_.stop();
        } else {
            audio_.playRecording();
        }
    });
    return panel;
}

MainWindow::NoticeRow MainWindow::makeNotice() {
    NoticeRow notice{new QWidget, makeLabel("notice"), new QPushButton, Notice::Action::None};
    notice.label->setWordWrap(true);
    auto* layout = new QHBoxLayout(notice.row);
    layout->setContentsMargins(4, 0, 4, 0);
    layout->addWidget(notice.label, 1);
    layout->addWidget(notice.button);
    notice.row->hide();
    return notice;
}

QWidget* MainWindow::makeVoiceSide() {
    voiceTitle_ = makeLabel("heading");
    ownVoiceButton_ = new VoiceButton({}, 3.5);
    ownVoiceButton_->setOwn();
    addVoiceButton_ = new QPushButton;
    noVoices_ = makeLabel("muted");
    noVoices_->setWordWrap(true);
    voiceFileAction_ = voiceMenu_.addAction(QString());
    trainAction_ = voiceMenu_.addAction(QString());

    auto* tabRow = new QHBoxLayout;
    voiceTabButtons_ = makeTabs(tabRow, static_cast<int>(std::size(kVoiceTabNames)));
    for (std::size_t i = 0; i < voiceTabButtons_.size(); ++i) {
        auto* page = new QWidget;
        auto* column = new QVBoxLayout(page);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(6);
        voiceTabs_.push_back(page);
        connect(voiceTabButtons_[i], &QPushButton::clicked, this, [this, i] {
            showVoiceTab(static_cast<int>(i));
            tap();
        });
    }
    voiceTabs_.back()->layout()->addWidget(noVoices_);

    // Closed at first: most people want a voice as it is.
    tuneButton_ = new FoldButton;
    tuneBody_ = new QWidget;
    tuneBody_->hide();
    originalButton_ = new QPushButton;
    pitchSlider_ = new QSlider(Qt::Horizontal);
    pitchSlider_->setRange(-12, 12);
    pitchSlider_->setPageStep(1);
    deepLabel_ = makeLabel("muted");
    highLabel_ = makeLabel("muted");
    auto* grid = new QGridLayout(tuneBody_);
    grid->setContentsMargins(14, 2, 14, 12);
    grid->setVerticalSpacing(0);
    grid->addWidget(pitchSlider_, 0, 0, 1, 2);
    grid->addWidget(deepLabel_, 1, 0);
    grid->addWidget(highLabel_, 1, 1, Qt::AlignRight);
    grid->setRowMinimumHeight(2, 8);
    grid->addWidget(originalButton_, 3, 0, 1, 2);
    auto* tune = new QFrame;
    tune->setObjectName("panel");
    auto* tuneColumn = new QVBoxLayout(tune);
    tuneColumn->setContentsMargins(0, 0, 0, 0);
    tuneColumn->setSpacing(0);
    tuneColumn->addWidget(tuneButton_);
    tuneColumn->addWidget(tuneBody_);

    auto* content = new QWidget;
    content->setObjectName("scrolled");
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, kScrollRoom - kScrollBar, 0);
    column->setSpacing(8);
    column->addWidget(ownVoiceButton_);
    column->addLayout(tabRow);
    for (QWidget* page : voiceTabs_) column->addWidget(page);
    column->addWidget(addVoiceButton_);
    column->addWidget(tune);
    column->addStretch();
    QScrollArea* scroll = makeScroll(content);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* side = new QWidget;
    side->setFixedWidth(kVoiceWidth + kScrollRoom);
    auto* layout = new QVBoxLayout(side);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);
    voiceTitle_->setFixedHeight(40);
    layout->addWidget(voiceTitle_);
    layout->addWidget(scroll, 1);

    connect(ownVoiceButton_, &QAbstractButton::clicked, this,
            [this] { chooseVoice(persona().pitch == 0 ? VoiceKind::Own : VoiceKind::Pitch, {}); });
    connect(voiceFileAction_, &QAction::triggered, this, &MainWindow::addVoice);
    connect(trainAction_, &QAction::triggered, this, &MainWindow::openTraining);
    connect(addVoiceButton_, &QPushButton::clicked, this, [this] {
        // While one is being trained, the button tells how far it is.
        if (trainer_.state() != VoiceTrainer::State::Idle) {
            openTraining();
            return;
        }
        voiceMenu_.popup(addVoiceButton_->mapToGlobal(QPoint(0, addVoiceButton_->height() + 4)));
    });
    connect(pitchSlider_, &QSlider::valueChanged, this, [this](int value) {
        if (persona().voice == VoiceKind::Model) {
            persona().tune = value;
        } else {
            // It stays with this kind when it comes back to 0, because a change would interrupt
            // the sound.
            persona().voice = VoiceKind::Pitch;
            persona().pitch = value;
        }
        edited();
    });
    connect(tuneButton_, &QPushButton::toggled, this, [this, scroll](bool open) {
        tuneBody_->setVisible(open);
        if (!open) return;
        // In a low window it would open out of sight.
        QTimer::singleShot(0, this, [this, scroll] { scroll->ensureWidgetVisible(tuneBody_); });
    });
    connect(originalButton_, &QPushButton::clicked, this, [this] { pitchSlider_->setValue(0); });
    return side;
}

QWidget* MainWindow::makePictureSide() {
    nameEdit_ = new QLineEdit;
    nameEdit_->setObjectName("title");
    nameEdit_->setMaxLength(24);
    settingsButton_ = new SymbolButton(SymbolButton::Symbol::Settings);
    pictureTitle_ = makeLabel("heading");
    addMaskButton_ = new QPushButton;
    addMaskButton_->setObjectName("quiet");
    templateButton_ = new QPushButton;
    templateButton_->setObjectName("quiet");
    addAvatarButton_ = new QPushButton;
    addAvatarButton_->setObjectName("quiet");
    measureButton_ = new QPushButton;
    measureButton_->setObjectName("quiet");

    // One kind at a time, so that nobody has to scroll past the others.
    auto* tabRow = new QHBoxLayout;
    tabButtons_ = makeTabs(tabRow, static_cast<int>(std::size(kTabNames)));
    std::vector<QVBoxLayout*> tabColumns;
    for (std::size_t i = 0; i < tabButtons_.size(); ++i) {
        connect(tabButtons_[i], &QPushButton::clicked, this, [this, i] {
            showTab(static_cast<int>(i));
            tap();
        });
        auto* page = new QWidget;
        auto* pageColumn = new QVBoxLayout(page);
        pageColumn->setContentsMargins(0, 6, 0, 0);
        pageColumn->setSpacing(4);
        tabs_.push_back(page);
        tabColumns.push_back(pageColumn);
    }

    auto* pictures = new QGridLayout;
    pictures->setSpacing(4);
    for (int i = 0; i < static_cast<int>(std::size(kEffectNames)); ++i) {
        auto* button = new PictureButton(kTile);
        connect(button, &QAbstractButton::clicked, this, [this, i] {
            persona().effects.toggle(static_cast<VideoEffect>(i));
            edited();
            stage_->reveal();
            tap();
        });
        pictures->addWidget(button, i / 2, i % 2);
        effectButtons_.push_back(button);
    }

    maskGrid_ = new QGridLayout;
    maskGrid_->setSpacing(4);
    maskGrid_->setColumnStretch(2, 1);
    avatarGrid_ = new QGridLayout;
    avatarGrid_->setSpacing(4);
    avatarGrid_->setColumnStretch(2, 1);

    auto* content = new QWidget;
    content->setObjectName("scrolled");
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(0, 0, kScrollRoom - kScrollBar, 0);
    column->setSpacing(4);
    tabColumns[0]->addLayout(pictures);
    filterHint_ = makeLabel("muted");
    tabColumns[0]->addWidget(filterHint_);
    tabColumns[1]->addLayout(maskGrid_);
    auto* maskTools = new QHBoxLayout;
    maskTools->setSpacing(0);
    maskTools->addWidget(addMaskButton_);
    maskTools->addWidget(templateButton_);
    maskTools->addStretch();
    tabColumns[1]->addLayout(maskTools);
    tabColumns[2]->addLayout(avatarGrid_);
    auto* avatarTools = new QHBoxLayout;
    avatarTools->setSpacing(0);
    avatarTools->addWidget(addAvatarButton_);
    avatarTools->addWidget(measureButton_);
    avatarTools->addStretch();
    tabColumns[2]->addLayout(avatarTools);
    for (QWidget* page : tabs_) column->addWidget(page);
    column->addStretch();
    QScrollArea* scroll = makeScroll(content);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* side = new QWidget;
    side->setFixedWidth(kPictureWidth);
    auto* head = new QHBoxLayout;
    head->setContentsMargins(0, 0, kScrollRoom, 0);
    head->addWidget(nameEdit_, 1);
    head->addWidget(settingsButton_);
    tabRow->setContentsMargins(0, 0, kScrollRoom, 0);
    auto* layout = new QVBoxLayout(side);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addLayout(head);
    layout->addWidget(pictureTitle_);
    layout->addLayout(tabRow);
    layout->addWidget(scroll, 1);

    connect(nameEdit_, &QLineEdit::editingFinished, this, [this] {
        const QString name = nameEdit_->text().trimmed();
        if (name.isEmpty()) {
            nameEdit_->setText(persona().name);
        } else if (name != persona().name) {
            persona().name = name;
            savePersonas(personas_);
            rebuildStrip();
        }
    });
    connect(nameEdit_, &QLineEdit::returnPressed, nameEdit_, &QWidget::clearFocus);
    connect(settingsButton_, &QPushButton::clicked, this, &MainWindow::openSettings);
    connect(addMaskButton_, &QPushButton::clicked, this, &MainWindow::addOwnMask);
    connect(templateButton_, &QPushButton::clicked, this, &MainWindow::saveTemplate);
    connect(addAvatarButton_, &QPushButton::clicked, this, &MainWindow::addOwnAvatar);
    connect(measureButton_, &QPushButton::clicked, &video_, &VideoControl::calibrateAvatar);
    return side;
}

QWidget* MainWindow::makeStrip() {
    newButton_ = new QPushButton;
    newButton_->setObjectName("new");
    shortcutLabel_ = makeLabel("muted");
    shortcutLabel_->setWordWrap(true);
    shortcutLabel_->setFixedWidth(170);

    auto* content = new QWidget;
    content->setObjectName("scrolled");
    strip_ = new QHBoxLayout(content);
    strip_->setContentsMargins(16, 0, 16, 0);
    strip_->setSpacing(8);
    strip_->addWidget(newButton_, 0, Qt::AlignTop);
    strip_->addStretch();
    stripScroll_ = makeScroll(content);
    stripScroll_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* side = new QWidget;
    side->setObjectName("strip");
    side->setAttribute(Qt::WA_StyledBackground);
    auto* layout = new QHBoxLayout(side);
    layout->setContentsMargins(0, 8, 16, 2);
    layout->setSpacing(8);
    layout->addWidget(stripScroll_, 1);
    layout->addWidget(shortcutLabel_, 0, Qt::AlignVCenter);
    connect(newButton_, &QPushButton::clicked, this, [this] { copyPersona(current_); });
    return side;
}

// In a low window the picture others get is worth more than small copies of it.
void MainWindow::setCompact(bool compact) {
    compact_ = compact;
    for (PictureButton* button : personaButtons_) button->setCompact(compact);
    const int height = compact ? fontMetrics().height() + 16 : (kPersonaWidth - 8) * 9 / 16 + 8;
    newButton_->setFixedSize(132, height);
    PictureButton sizes(kPersonaWidth);
    sizes.setCompact(compact);
    stripScroll_->setFixedHeight(sizes.sizeHint().height() + 12);
    listenHead_->setVisible(!compact);
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (const bool compact = height() < kCompactHeight; compact != compact_) setCompact(compact);
    // The picture tells the same with its frame and badge.
    const bool narrow = width() < 1100;
    words_->setVisible(!narrow);
    recordButton_->setShort(narrow);
    shortcutLabel_->setVisible(!narrow && !compact_);
    top_->setContentsMargins(narrow ? 12 : 20, narrow ? 10 : 16, narrow ? 6 : 14, 12);
    top_->setSpacing(narrow ? 12 : 20);
    placeToast();
}

void MainWindow::placeToast() {
    toast_->adjustSize();
    toast_->move(width() - toast_->width() - 20,
                 height() - stripScroll_->height() - toast_->height() - 26);
}

void MainWindow::choosePersona(int index) {
    const bool other = index != current_;
    current_ = index;
    // Show what this one uses; after that the user decides.
    const bool noTab = std::none_of(tabButtons_.begin(), tabButtons_.end(),
                                    [](const QPushButton* button) { return button->isChecked(); });
    if (other || noTab) {
        showTab(!persona().avatar.isEmpty() ? 2 : !persona().mask.isEmpty() ? 1 : 0);
        if (persona().voice == VoiceKind::Model) {
            showVoiceTab(static_cast<int>(voiceGroup(persona().modelPath)));
        } else if (noTab) {
            showVoiceTab(0);
        }
    }
    if (other) {
        // What was recorded belongs to the voice before.
        if (audio_.isListening()) audio_.stop();
        stage_->reveal();
    }
    QSettings().setValue("persona", index);
    showPersona();
    audio_.setVoice(persona());
    video_.setLook(lookOf(persona()));
    showState();
    // Once the layout has placed a new one.
    QTimer::singleShot(0, this, [this] {
        stripScroll_->ensureWidgetVisible(personaButtons_[static_cast<std::size_t>(current_)], 20,
                                          0);
    });
}

void MainWindow::edited() {
    savePersonas(personas_);
    choosePersona(current_);
    showSamples();
}

void MainWindow::copyPersona(int index) {
    if (personas_.size() >= kMaxPersonas) return;
    Persona copy = personas_[static_cast<std::size_t>(index)];
    copy.name = text(Text::PersonaNumber).arg(personas_.size() + 1);
    personas_.push_back(copy);
    savePersonas(personas_);
    rebuildStrip();
    choosePersona(static_cast<int>(personas_.size()) - 1);
    nameEdit_->setFocus();
    nameEdit_->selectAll();
}

void MainWindow::deletePersona(int index) {
    if (personas_.size() < 2) return;
    // The one that takes its place must not go out by itself; it may show the bare face.
    const bool wasCurrent = index == current_;
    if (wasCurrent) stopLive();
    deleted_ = personas_[static_cast<std::size_t>(index)];
    deletedFrom_ = index;
    personas_.erase(personas_.begin() + index);
    if (index < current_) --current_;
    savePersonas(personas_);
    current_ = std::min(current_, static_cast<int>(personas_.size()) - 1);
    rebuildStrip();
    choosePersona(current_);
    if (wasCurrent) stage_->reveal();
    toastLabel_->setText(text(Text::PersonaDeleted).arg(deleted_.name));
    placeToast();
    toast_->show();
    toast_->raise();
    toastTimer_.start();
}

void MainWindow::restorePersona() {
    toastTimer_.stop();
    toast_->hide();
    if (deletedFrom_ < 0 || personas_.size() >= kMaxPersonas) return;
    const int index = std::min(deletedFrom_, static_cast<int>(personas_.size()));
    personas_.insert(personas_.begin() + index, deleted_);
    deletedFrom_ = -1;
    if (index <= current_) ++current_;
    savePersonas(personas_);
    rebuildStrip();
    // While on air, others keep getting the one that was chosen meanwhile.
    choosePersona(live_ ? current_ : index);
}

void MainWindow::showPersonaMenu(int index) {
    personaMenu_.clear();
    QAction* copy = personaMenu_.addAction(text(Text::CopyPersona));
    copy->setEnabled(personas_.size() < kMaxPersonas);
    connect(copy, &QAction::triggered, this, [this, index] { copyPersona(index); });
    QAction* remove = personaMenu_.addAction(text(Text::DeletePersona));
    remove->setEnabled(personas_.size() > 1);
    connect(remove, &QAction::triggered, this, [this, index] { deletePersona(index); });
    const PictureButton* button = personaButtons_[static_cast<std::size_t>(index)];
    const QPoint corner = button->mapToGlobal(QPoint(0, 0));
    personaMenu_.popup(corner - QPoint(0, personaMenu_.sizeHint().height() + 4));
}

void MainWindow::rebuildStrip() {
    for (PictureButton* button : personaButtons_) {
        button->hide();
        button->deleteLater();
    }
    personaButtons_.clear();
    for (int i = 0; i < static_cast<int>(personas_.size()); ++i) {
        auto* button = new PictureButton(kPersonaWidth);
        button->setText(personas_[static_cast<std::size_t>(i)].name);
        button->setNote(QString::number(i + 1));
        button->addMenuButton(
            text(Text::PersonaOptions).arg(personas_[static_cast<std::size_t>(i)].name));
        button->setCompact(compact_);
        connect(button, &QAbstractButton::clicked, this, [this, i] {
            choosePersona(i);
            tap();
        });
        connect(button, &PictureButton::menuRequested, this, [this, i] { showPersonaMenu(i); });
        strip_->insertWidget(i, button, 0, Qt::AlignTop);
        personaButtons_.push_back(button);
    }
    newButton_->setVisible(personas_.size() < kMaxPersonas);
    picker_.setPersonas(personas_);
    showSamples();
    showPersona();
    showState();
}

void MainWindow::rebuildVoices() {
    for (VoiceButton* button : voiceButtons_) {
        button->hide();
        button->deleteLater();
    }
    voiceButtons_.clear();
    // Deep voices first swing slowly, high ones fast.
    constexpr double kSwings[][4] = {{2.0, 2.5, 3.0, 1.5}, {5.0, 5.5, 6.5, 7.5}, {4, 4.5, 3.5, 5}};
    std::size_t places[std::size(kSwings)] = {};
    for (const QString& path : readyModels() + loadModels()) {
        const auto group = static_cast<std::size_t>(voiceGroup(path));
        auto* button = new VoiceButton(modelName(path), kSwings[group][places[group]++ % 4]);
        button->setToolTip(modelName(path));
        button->setProperty("model", path);
        connect(button, &QAbstractButton::clicked, this,
                [this, path] { chooseVoice(VoiceKind::Model, path); });
        voiceTabs_[group]->layout()->addWidget(button);
        voiceButtons_.push_back(button);
    }
    noVoices_->setVisible(places[static_cast<std::size_t>(VoiceGroup::Own)] == 0);
    showPersona();
}

void MainWindow::chooseVoice(VoiceKind kind, const QString& path) {
    // Going on would record again with the new voice.
    if (audio_.isListening()) audio_.stop();
    persona().voice = kind;
    persona().modelPath = path;
    edited();
    tap();
}

void MainWindow::rebuildMasks() {
    for (PictureButton* button : maskButtons_) {
        maskGrid_->removeWidget(button);
        button->hide();
        button->deleteLater();
    }
    maskButtons_.clear();
    for (const QString& mask : QStringList{QString()} + allMasks()) {
        auto* button = new PictureButton(kTile);
        button->setText(maskTitle(mask));
        button->setToolTip(maskTitle(mask));
        button->setProperty("mask", mask);
        connect(button, &QAbstractButton::clicked, this, [this, mask] {
            persona().mask = mask;
            if (!mask.isEmpty()) persona().avatar.clear();
            edited();
            stage_->reveal();
            tap();
        });
        const auto place = static_cast<int>(maskButtons_.size());
        maskGrid_->addWidget(button, place / 2, place % 2);
        maskButtons_.push_back(button);
    }
    addMaskButton_->setVisible(ownMasks().size() < kMaxOwnMasks);
    showPersona();
}

void MainWindow::rebuildAvatars() {
    for (PictureButton* button : avatarButtons_) {
        avatarGrid_->removeWidget(button);
        button->hide();
        button->deleteLater();
    }
    avatarButtons_.clear();
    const QStringList avatars = allAvatars();
    // Without any there is nothing to choose from, only one to be added.
    for (const QString& avatar : avatars.isEmpty() ? avatars : QStringList{QString()} + avatars) {
        auto* button = new PictureButton(kTile);
        const QString title = avatarTitle(avatar);
        button->setText(title);
        button->setToolTip(title);
        button->setProperty("avatar", avatar);
        connect(button, &QAbstractButton::clicked, this, [this, avatar] {
            persona().avatar = avatar;
            if (!avatar.isEmpty()) persona().mask.clear();
            edited();
            stage_->reveal();
            tap();
        });
        const auto place = static_cast<int>(avatarButtons_.size());
        avatarGrid_->addWidget(button, place / 2, place % 2);
        avatarButtons_.push_back(button);
    }
    addAvatarButton_->setVisible(ownAvatars().size() < kMaxOwnAvatars);
    showPersona();
}

void MainWindow::showTab(int index) {
    for (int i = 0; i < static_cast<int>(tabs_.size()); ++i) {
        tabs_[static_cast<std::size_t>(i)]->setVisible(i == index);
        tabButtons_[static_cast<std::size_t>(i)]->setChecked(i == index);
    }
}

void MainWindow::showVoiceTab(int index) {
    for (int i = 0; i < static_cast<int>(voiceTabs_.size()); ++i) {
        voiceTabs_[static_cast<std::size_t>(i)]->setVisible(i == index);
        voiceTabButtons_[static_cast<std::size_t>(i)]->setChecked(i == index);
    }
}

// A model starts as it was recorded, the own voice as it is.
void MainWindow::showPitch() {
    const Persona& p = persona();
    const bool model = p.voice == VoiceKind::Model;
    const int value = model ? p.tune : p.voice == VoiceKind::Pitch ? p.pitch : 0;
    const QSignalBlocker blocker(pitchSlider_);
    pitchSlider_->setValue(value);
    pitchSlider_->setToolTip(model ? text(Text::TuneHint) : QString());
    tuneButton_->setText(text(model ? Text::TuneVoice : Text::TuneOwnVoice));
    tuneButton_->setNote(value == 0 ? QString()
                                    : (value > 0 ? "+" : QString(QChar(0x2212))) +
                                          QString::number(std::abs(value)));
    originalButton_->setEnabled(value != 0);
}

void MainWindow::showPersona() {
    const Persona& p = persona();
    if (!nameEdit_->hasFocus() || nameEdit_->text() != p.name) nameEdit_->setText(p.name);
    ownVoiceButton_->setChecked(p.voice != VoiceKind::Model);
    for (VoiceButton* button : voiceButtons_) {
        button->setChecked(p.voice == VoiceKind::Model &&
                           button->property("model").toString() == p.modelPath);
    }
    showPitch();
    for (std::size_t i = 0; i < effectButtons_.size(); ++i) {
        const auto effect = static_cast<VideoEffect>(i);
        effectButtons_[i]->setChecked(effect == VideoEffect::None ? p.effects.empty()
                                                                  : p.effects.has(effect));
    }
    for (PictureButton* button : maskButtons_) {
        button->setChecked(button->property("mask").toString() == p.mask);
    }
    for (PictureButton* button : avatarButtons_) {
        button->setChecked(button->property("avatar").toString() == p.avatar);
    }
    measureButton_->setVisible(!p.avatar.isEmpty());
}

void MainWindow::showSamples() {
    for (std::size_t i = 0; i < effectButtons_.size(); ++i) {
        effectButtons_[i]->setImage(
            video_.sample({static_cast<VideoEffect>(i), persona().mask, persona().avatar}));
    }
    for (PictureButton* button : maskButtons_) {
        button->setImage(
            video_.sample({VideoEffect::None, button->property("mask").toString(), {}}));
    }
    for (PictureButton* button : avatarButtons_) {
        button->setImage(
            video_.sample({VideoEffect::None, {}, button->property("avatar").toString()}));
    }
    std::vector<QImage> samples;
    for (const Persona& p : personas_) samples.push_back(video_.sample(lookOf(p)));
    for (std::size_t i = 0; i < personaButtons_.size(); ++i)
        personaButtons_[i]->setImage(samples[i]);
    picker_.setSamples(samples);
}

void MainWindow::addOwnMask() {
    const QString file = QFileDialog::getOpenFileName(this, text(Text::AddMask), {},
                                                      "PNG, JPEG (*.png *.jpg *.jpeg)");
    if (file.isEmpty() || !ask(this, text(Text::MaskConsent), text(Text::ConsentYes))) return;
    const QString mask = addMask(file);
    if (mask.isEmpty()) {
        ownNotice_ = {Text::MaskFailed, Notice::Action::None, file};
        showState();
        return;
    }
    persona().mask = mask;
    persona().avatar.clear();
    rebuildMasks();
    edited();
}

void MainWindow::saveTemplate() {
    const QString file = QFileDialog::getSaveFileName(
        this, text(Text::SaveTemplate), text(Text::TemplateFile) + ".png", "PNG (*.png)");
    if (file.isEmpty()) return;
    QFile::remove(file);  // the dialog has asked about replacing it
    QFile::copy(assetPath("masks/template.png"), file);
}

void MainWindow::maskRemoved(const QString& mask) {
    // Other personas keep its name, and so stay hidden until they get another one: they can be
    // chosen on air later, when nobody thinks of the removed mask.
    if (persona().mask == mask) {
        persona().mask.clear();
        // The bare face must not go out in place of the removed mask.
        stopLive();
    }
    rebuildMasks();
    edited();
}

void MainWindow::addOwnAvatar() {
    const QString file =
        QFileDialog::getOpenFileName(this, text(Text::AddAvatar), {}, "GLB, VRM (*.glb *.vrm)");
    if (file.isEmpty() || !ask(this, text(Text::AvatarConsent), text(Text::ConsentYes))) return;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const QString avatar = addAvatar(file);
    QApplication::restoreOverrideCursor();
    if (avatar.isEmpty()) {
        ownNotice_ = {Text::AvatarFailed, Notice::Action::None, file};
        showState();
        return;
    }
    persona().avatar = avatar;
    persona().mask.clear();
    rebuildAvatars();
    edited();
}

void MainWindow::avatarRemoved(const QString& avatar) {
    // As with masks: the user must not be seen all of a sudden.
    if (persona().avatar == avatar) {
        persona().avatar.clear();
        stopLive();
    }
    rebuildAvatars();
    edited();
}

void MainWindow::addVoice() {
    const QString file =
        QFileDialog::getOpenFileName(this, text(Text::AddVoice), {}, "ONNX (*.onnx)");
    if (file.isEmpty()) return;
    if (!loadModels().contains(file) &&
        !ask(this, text(Text::ConsentQuestion), text(Text::ConsentYes)))
        return;
    addModel(file);
    useVoice(file);
}

void MainWindow::useVoice(const QString& path) {
    persona().voice = VoiceKind::Model;
    persona().modelPath = path;
    rebuildVoices();
    showVoiceTab(static_cast<int>(voiceGroup(path)));
    edited();
}

void MainWindow::openTraining() {
    auto* dialog = new TrainingDialog(
        this, trainer_, [this] { return live_; },
        [this] { return !QFile::exists(audio_.encoder()); });
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &TrainingDialog::useVoice, this, &MainWindow::useVoice);
    // The result has been seen then.
    connect(dialog, &QDialog::finished, &trainer_, &VoiceTrainer::reset);
    dialog->open();
}

void MainWindow::showTraining() {
    using State = VoiceTrainer::State;
    switch (trainer_.state()) {
        case State::Idle:
            addVoiceButton_->setText("+ " + text(Text::AddVoice));
            break;
        case State::Running:
        case State::Stopping:
            addVoiceButton_->setText(
                text(Text::TrainingPercent).arg(static_cast<int>(trainer_.progress() * 100)));
            break;
        case State::Finished:
            addVoiceButton_->setText(text(Text::NewVoiceReady));
            break;
        case State::Failed:
            addVoiceButton_->setText(text(Text::TrainFailed));
            break;
    }
}

void MainWindow::removeVoice(const QString& path) {
    for (Persona& p : personas_) {
        if (p.voice != VoiceKind::Model || p.modelPath != path) continue;
        p.modelPath.clear();
        // The own voice must not go out in place of the removed one. The others stay silent until
        // they get another voice.
        if (&p != &persona()) continue;
        p.voice = VoiceKind::Own;
        p.pitch = 0;
        stopLive();
    }
    rebuildVoices();
    edited();
}

void MainWindow::goLive() {
    ownNotice_ = {};
    if (!microphoneOn_ && !video_.isOn()) {
        ownNotice_ = {Text::NothingOn, Notice::Action::None, {}};
        showState();
        return;
    }
    video_.setSending(true);
    if (microphoneOn_) {
        audio_.send();
    } else {
        audio_.stop();  // the user may be listening to themselves
    }
    live_ = true;
    settle();
}

void MainWindow::stopLive() {
    live_ = false;
    audio_.stop();
    video_.setSending(false);
    audio_.clearNotice();
    video_.clearNotice();
    ownNotice_ = {};
    showState();
}

void MainWindow::toggleLive() {
    if (live_) {
        stopLive();
        playSound(Sound::LiveOff);
    } else {
        goLive();
        if (live_ && !audio_.wantsToSend()) playSound(Sound::LiveOn);
    }
}

// Silent while the microphone is open, because others would hear it.
void MainWindow::tap() const {
    if (!audio_.wantsToSend() && !audio_.isListening()) playSound(Sound::Tap);
}

void MainWindow::setMicrophone(bool on) {
    microphoneOn_ = on;
    QSettings().setValue("microphoneOn", on);
    if (live_) {
        if (on) {
            audio_.send();
        } else {
            audio_.stop();
        }
    }
    showState();
}

void MainWindow::setCamera(bool on) {
    QSettings().setValue("cameraOn", on);
    video_.setOn(on);
    if (!on) video_.clearNotice();
    showState();
}

// The broadcast is over when nothing goes out any more, whatever the reason. Otherwise a device
// that comes back later would be sent without the user knowing.
void MainWindow::settle() {
    if (live_ && !audio_.wantsToSend() && !video_.isSending()) {
        live_ = false;
        video_.setSending(false);
    }
    showState();
}

void MainWindow::showState() {
    const bool heard = audio_.isSending();
    const bool seen = video_.isSending();
    const bool live = heard || seen;
    const bool loading = audio_.isLoading();
    stage_->setLive(live, text(live            ? Text::OnAir
                               : video_.isOn() ? Text::OnlyYou
                                               : Text::ExamplePicture));
    // While on air, nobody may think that others get the example.
    stage_->setExample(live || video_.isOn() ? QImage() : video_.sample(lookOf(persona()), true));
    stage_->setEmptyText(text(video_.isOn() ? Text::CameraStarting : Text::CameraOff));
    summary_->setText(text(heard && seen ? Text::SeenAndHeard
                           : heard       ? Text::OnlyHeard
                           : seen        ? Text::OnlySeen
                                         : Text::NotOnAir));
    const double delay = audio_.status().estimatedLatencyMs;
    hint_->setText(loading              ? text(Text::ModelLoading)
                   : heard && delay > 0 ? text(Text::DelayHint).arg(delay, 0, 'f', 0)
                   : live               ? QString()
                                        : text(Text::ReadyHint));

    showListening();
    microphoneButton_->setChecked(microphoneOn_);
    cameraButton_->setChecked(video_.isOn());
    liveButton_->setText(text(live_ ? Text::StopLive : Text::GoLive));
    liveButton_->setSymbol(live_ ? SymbolButton::Symbol::Stop : SymbolButton::Symbol::Dot);
    if (liveButton_->property("live").toBool() != live_) {
        liveButton_->setProperty("live", live_);
        liveButton_->style()->polish(liveButton_);
    }
    for (std::size_t i = 0; i < personaButtons_.size(); ++i) {
        personaButtons_[i]->setChecked(static_cast<int>(i) == current_);
        personaButtons_[i]->setLive(live);
    }
    picker_.setState(current_, live_, microphoneOn_, video_.isOn());
    showNotice(soundNotice_, ownNotice_.id != Text::Nothing ? ownNotice_ : audio_.notice());
    showNotice(pictureNotice_, video_.notice());
}

void MainWindow::showListening() {
    using Symbol = SymbolButton::Symbol;
    const bool listening = audio_.isListening();
    const bool loading = listening && audio_.isLoading();
    const bool playing = audio_.isPlayingBack();
    const bool recording = listening && !loading && !playing;
    if (recording && !waveform_->isRecording()) {
        waveform_->record();
    } else if (playing && !waveform_->isPlaying()) {
        waveform_->play();
    } else if (!recording && !playing) {
        waveform_->clear();
    }

    listenHint_->setText(text(live_       ? Text::ListenOnAir
                              : loading   ? Text::ModelLoading
                              : recording ? Text::SpeakHint
                              : playing   ? Text::PlayingHint
                                          : Text::ListenHint));
    const qint64 seconds = waveform_->milliseconds() / 1000;
    recordTime_->setText(QString("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QChar('0')));
    // Their symbols only change with their words.
    const auto show = [](MainButton* button, Text words, Symbol symbol) {
        if (button->text() == text(words)) return;
        button->setText(text(words));
        button->setToolTip(text(words));  // in a narrow window one of them has no words
        button->setSymbol(symbol);
    };
    const bool busy = loading || recording;
    show(recordButton_,
         busy      ? Text::Cancel
         : playing ? Text::RecordAgain
                   : Text::Record,
         busy ? Symbol::Stop : Symbol::Microphone);
    show(playButton_, playing ? Text::StopPlaying : Text::FinishAndPlay,
         playing ? Symbol::Stop : Symbol::Play);
    recordButton_->setEnabled(!live_);
    playButton_->setEnabled(recording || playing);
    stage_->setWords(recording && sampleBox_->isChecked() ? text(Text::SampleWords) : QString());
    ownVoiceButton_->setHearing(playing);
    for (VoiceButton* button : voiceButtons_) button->setHearing(playing);
}

void MainWindow::showNotice(NoticeRow& row, const Notice& notice) {
    const QString message = notice.message();
    row.action = notice.action;
    row.label->setText(message);
    row.label->setToolTip(notice.detail);
    row.button->setText(text(notice.action == Notice::Action::GetCable        ? Text::GetCable
                             : notice.action == Notice::Action::InstallCamera ? Text::InstallCamera
                                                                              : Text::Settings));
    row.button->setVisible(notice.action != Notice::Action::None);
    row.row->setVisible(!message.isEmpty());
}

void MainWindow::act(Notice::Action action) {
    switch (action) {
        case Notice::Action::None:
            break;
        case Notice::Action::GetCable:
            QDesktopServices::openUrl(QUrl(kCableUrl));
            break;
        case Notice::Action::InstallCamera:
            video_.install();
            break;
        case Notice::Action::OpenSettings:
            openSettings();
            break;
    }
}

void MainWindow::openSettings() {
    auto* dialog = new SettingsDialog(this, audio_, video_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &SettingsDialog::modelRemoved, this, &MainWindow::removeVoice);
    connect(dialog, &SettingsDialog::maskRemoved, this, &MainWindow::maskRemoved);
    connect(dialog, &SettingsDialog::avatarRemoved, this, &MainWindow::avatarRemoved);
    dialog->open();
}

void MainWindow::showTexts() {
    listenTitle_->setText(text(Text::Listen));
    sampleBox_->setText(text(Text::SampleText));
    undoButton_->setText(text(Text::Undo));
    microphoneButton_->setAccessibleName(text(Text::Microphone));
    microphoneButton_->setToolTip(text(Text::Microphone));
    cameraButton_->setAccessibleName(text(Text::Camera));
    cameraButton_->setToolTip(text(Text::Camera));
    settingsButton_->setAccessibleName(text(Text::Settings));
    settingsButton_->setToolTip(text(Text::Settings));
    nameEdit_->setAccessibleName(text(Text::PersonaName));
    nameEdit_->setToolTip(text(Text::PersonaName));
    voiceTitle_->setText(text(Text::MyVoice));
    ownVoiceButton_->setText(text(Text::VoiceOwn));
    noVoices_->setText(text(Text::NoOtherVoices));
    voiceFileAction_->setText(text(Text::AddVoiceFile));
    trainAction_->setText(text(Text::TrainFromRecordings));
    for (std::size_t i = 0; i < voiceTabButtons_.size(); ++i)
        voiceTabButtons_[i]->setText(text(kVoiceTabNames[i]));
    pitchSlider_->setAccessibleName(text(Text::Pitch));
    deepLabel_->setText(text(Text::Deep));
    highLabel_->setText(text(Text::High));
    pictureTitle_->setText(text(Text::MyPicture));
    for (std::size_t i = 0; i < effectButtons_.size(); ++i) {
        effectButtons_[i]->setText(text(kEffectNames[i]));
    }
    for (std::size_t i = 0; i < tabButtons_.size(); ++i)
        tabButtons_[i]->setText(text(kTabNames[i]));
    filterHint_->setText(text(Text::FilterHint));
    originalButton_->setText(text(Text::OriginalVoice));
    addMaskButton_->setText(text(Text::AddMask));
    templateButton_->setText(text(Text::SaveTemplate));
    addAvatarButton_->setText(text(Text::AddAvatar));
    measureButton_->setText(text(Text::MeasureFace));
    measureButton_->setToolTip(text(Text::MeasureFaceHint));
    newButton_->setText("+ " + text(Text::NewPersona));
    shortcutLabel_->setText(
        text(shortcut_.isActive() ? Text::ShortcutHint : Text::ShortcutTaken).arg(kShortcut));
    stripScroll_->setToolTip(shortcutLabel_->text());  // a small window has no room for it
    pickAction_->setText(text(Text::ChoosePersona));
    openAction_->setText(text(Text::OpenWindow));
    quitAction_->setText(text(Text::Quit));
    rebuildStrip();  // for the names of its menus
    rebuildVoices();
    rebuildMasks();
    rebuildAvatars();
    showSamples();
    showTraining();
    showState();
}

void MainWindow::bringToFront() {
    setWindowState(windowState() & ~Qt::WindowMinimized);
    show();
    raise();
    activateWindow();
}

// Closing the window ends the application, so that the microphone never stays on unnoticed.
void MainWindow::closeEvent(QCloseEvent* event) {
    if (trainer_.isActive()) {
        bringToFront();
        if (!ask(this, text(Text::QuitTrainingQuestion), text(Text::Quit))) {
            event->ignore();
            return;
        }
    }
    picker_.hide();
    tray_.hide();
    event->accept();
    QCoreApplication::quit();
}

}  // namespace mimora
