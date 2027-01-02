#include "ui/settings_dialog.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "ui/avatar_library.h"
#include "ui/mask_library.h"
#include "ui/persona.h"
#include "ui/sounds.h"
#include "ui/user_files.h"
#include "ui/widgets.h"

namespace mimora {
namespace {

QLabel* makeLabel(const QString& text, const char* name) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    return label;
}

QLabel* makeHint(const QString& text) {
    auto* label = makeLabel(text, "muted");
    label->setWordWrap(true);
    return label;
}

// The words of a switch turn it as well.
class SwitchRow : public QWidget {
public:
    explicit SwitchRow(Switch* box) : box_(box) {}

protected:
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (rect().contains(event->position().toPoint())) box_->click();
    }

private:
    Switch* box_;
};

// Words on the left, with what they mean below them, and what to use on the right.
void fillRow(QWidget* row, const QString& title, const QString& hint, QWidget* control) {
    auto* words = new QVBoxLayout;
    words->setSpacing(2);
    auto* caption = new QLabel(title);
    caption->setWordWrap(true);
    words->addWidget(caption);
    if (!hint.isEmpty()) words->addWidget(makeHint(hint));
    auto* layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(24);
    layout->addLayout(words, 1);
    layout->addWidget(control, 0, Qt::AlignVCenter);
}

void addRow(QVBoxLayout* page, const QString& title, const QString& hint, QWidget* control) {
    auto* row = new QWidget;
    fillRow(row, title, hint, control);
    page->addWidget(row);
}

Switch* addSwitch(QVBoxLayout* page, Text title, Text hint, bool on) {
    auto* box = new Switch(text(title));
    box->setChecked(on);
    auto* row = new SwitchRow(box);
    fillRow(row, text(title), text(hint), box);
    page->addWidget(row);
    return box;
}

// For what needs the whole width, such as the long names of devices.
void addWide(QVBoxLayout* page, Text title, QWidget* field, const QString& hint = {}) {
    auto* column = new QVBoxLayout;
    column->setSpacing(6);
    auto* caption = new QLabel(text(title));
    caption->setBuddy(field);
    column->addWidget(caption);
    column->addWidget(field);
    if (!hint.isEmpty()) column->addWidget(makeHint(hint));
    page->addLayout(column);
}

QVBoxLayout* makePage(QWidget*& scroll) {
    auto* content = new QWidget;
    content->setObjectName("scrolled");
    auto* page = new QVBoxLayout(content);
    page->setContentsMargins(0, 0, 14, 0);
    page->setSpacing(22);
    auto* area = new QScrollArea;
    area->setWidgetResizable(true);
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setWidget(content);
    area->viewport()->setAutoFillBackground(false);
    scroll = area;
    return page;
}

ComboBox* deviceBox(const std::vector<AudioDevice>& devices, int current) {
    auto* box = new ComboBox;
    for (const AudioDevice& device : devices) box->addItem(QString::fromStdString(device.name));
    box->setPlaceholderText(text(Text::NotChosen));
    box->setCurrentIndex(current);
    return box;
}

}  // namespace

SettingsDialog::SettingsDialog(QWidget* parent, AudioControl& audio, VideoControl& video)
    : QDialog(parent), audio_(audio), video_(video) {
    outer_ = new QVBoxLayout(this);
    outer_->setContentsMargins(0, 0, 0, 0);
    setMinimumSize(600, 380);
    resize(QSize(780, 580).boundedTo(screen()->availableSize() - QSize(40, 60)));
    build();
    connect(&timer_, &QTimer::timeout, this, &SettingsDialog::showFigures);
    timer_.start(300);
}

void SettingsDialog::rebuild() { QTimer::singleShot(0, this, &SettingsDialog::build); }

void SettingsDialog::build() {
    // Later, because this may run in a signal of one of the old fields.
    if (page_) {
        page_->hide();
        page_->deleteLater();
    }
    setWindowTitle(text(Text::Settings));

    auto* pages = new QStackedWidget;
    pages->addWidget(makeSound());
    pages->addWidget(makePicture());
    pages->addWidget(makeGeneral());
    pages->addWidget(makeAdvanced());
    pages->setCurrentIndex(section_);

    auto* side = new QFrame;
    side->setObjectName("panel");
    side->setFixedWidth(190);
    auto* names = new QVBoxLayout(side);
    names->setContentsMargins(14, 20, 14, 20);
    names->setSpacing(6);
    constexpr Text kSections[] = {Text::Sound, Text::Picture, Text::General, Text::Advanced};
    for (int i = 0; i < pages->count(); ++i) {
        auto* button = new ChoiceButton(text(kSections[i]));
        button->setChecked(i == section_);
        connect(button, &QAbstractButton::toggled, this, [this, pages, i](bool chosen) {
            if (!chosen) return;
            section_ = i;
            pages->setCurrentIndex(i);
        });
        names->addWidget(button);
    }
    names->addStretch();

    auto* close = new QPushButton(text(Text::Close));
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    auto* right = new QVBoxLayout;
    right->setContentsMargins(28, 24, 14, 18);
    right->setSpacing(14);
    right->addWidget(pages, 1);
    auto* foot = new QHBoxLayout;
    foot->setContentsMargins(0, 0, 14, 0);
    foot->addStretch();
    foot->addWidget(close);
    right->addLayout(foot);

    page_ = new QWidget;
    auto* layout = new QHBoxLayout(page_);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(side);
    layout->addLayout(right, 1);
    outer_->addWidget(page_);
    showFigures();
}

QWidget* SettingsDialog::makeSound() {
    QWidget* scroll;
    QVBoxLayout* page = makePage(scroll);
    auto* inputBox = deviceBox(audio_.devices().inputs, audio_.input());
    auto* outputBox = deviceBox(audio_.devices().outputs, audio_.output());
    connect(inputBox, &QComboBox::activated, &audio_, &AudioControl::setInput);
    connect(outputBox, &QComboBox::activated, &audio_, &AudioControl::setOutput);
    addWide(page, Text::Microphone, inputBox);
    addWide(page, Text::Output, outputBox, text(Text::OutputHint));
    page->addWidget(makeRefresh(), 0, Qt::AlignLeft);

    auto* noise = addSwitch(page, Text::ReduceNoise, Text::ReduceNoiseHint, audio_.reducesNoise());
    connect(noise, &QCheckBox::toggled, &audio_, &AudioControl::setReduceNoise);

    const QStringList models = loadModels();
    const QString voicesFolder =
        QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/voices";
    if (!models.isEmpty()) page->addWidget(makeLabel(text(Text::Voices), "heading"));
    for (const QString& path : models) {
        auto* remove = new QPushButton(text(Text::Remove));
        remove->setToolTip(path);
        // A trained voice exists nowhere else, so removing it needs a question first.
        const bool trained = path.startsWith(voicesFolder + "/");
        connect(remove, &QPushButton::clicked, this, [this, path, trained] {
            if (trained &&
                !ask(this, text(Text::DeleteQuestion).arg(modelName(path)), text(Text::Delete)))
                return;
            QStringList left = loadModels();
            left.removeAll(path);
            saveModels(left);
            emit modelRemoved(path);
            if (trained) QFile::remove(path);
            rebuild();
        });
        addRow(page, modelName(path), {}, remove);
    }
    page->addStretch();
    return scroll;
}

QWidget* SettingsDialog::makePicture() {
    QWidget* scroll;
    QVBoxLayout* page = makePage(scroll);
    auto* cameraBox = new ComboBox;
    cameraBox->addItems(video_.cameras());
    cameraBox->setCurrentIndex(video_.camera());
    connect(cameraBox, &QComboBox::activated, &video_, &VideoControl::setCamera);
    addWide(page, Text::Camera, cameraBox);
    page->addWidget(makeRefresh(), 0, Qt::AlignLeft);

    auto* mirror = addSwitch(page, Text::Mirror, Text::MirrorHint, video_.isMirrored());
    connect(mirror, &QCheckBox::toggled, &video_, &VideoControl::setMirrored);

    QWidget* state;
    if (isVirtualCameraComplete()) {
        state = makeLabel(text(Text::Installed), "strong");
    } else {
        auto* install = new QPushButton(
            text(video_.isInstalled() ? Text::InstallForWhatsApp : Text::InstallCamera));
        connect(install, &QPushButton::clicked, this, [this] {
            video_.install();
            rebuild();
        });
        state = install;
    }
    addRow(page, text(Text::VirtualCamera), text(Text::CameraHint), state);

    const auto addList = [&](Text caption, const QStringList& names, auto removeOne) {
        if (!names.isEmpty()) page->addWidget(makeLabel(text(caption), "heading"));
        for (const QString& name : names) {
            auto* remove = new QPushButton(text(Text::Remove));
            connect(remove, &QPushButton::clicked, this, [this, name, removeOne] {
                removeOne(name);
                rebuild();
            });
            addRow(page, name, {}, remove);
        }
    };
    addList(Text::OwnMasks, ownMasks(), [this](const QString& mask) {
        removeMask(mask);
        emit maskRemoved(mask);
    });
    addList(Text::OwnAvatars, ownAvatars(), [this](const QString& avatar) {
        removeAvatar(avatar);
        emit avatarRemoved(avatar);
    });
    page->addStretch();
    return scroll;
}

QWidget* SettingsDialog::makeGeneral() {
    QWidget* scroll;
    QVBoxLayout* page = makePage(scroll);
    auto* sounds = addSwitch(page, Text::UiSounds, Text::UiSoundsHint, soundsOn());
    connect(sounds, &QCheckBox::toggled, this, &setSoundsOn);

    page->addWidget(makeLabel(text(Text::About), "heading"));
    page->addWidget(makeHint(text(Text::Version).arg(QCoreApplication::applicationVersion())));
    const auto addDocument = [&](Text title, const QString& hint, const QString& file) {
        auto* open = new QPushButton(text(Text::Open));
        open->setAccessibleName(text(title));
        connect(open, &QPushButton::clicked, this,
                [file] { QDesktopServices::openUrl(legalFile(file)); });
        addRow(page, text(title), hint, open);
    };
    addDocument(Text::Privacy, text(Text::PrivacyHint), "privacy.html");
    addDocument(Text::Terms, {}, "terms.html");
    addDocument(Text::Licences, {}, "third-party-notices.txt");
    page->addStretch();
    return scroll;
}

bool SettingsDialog::choosePitchModel() {
    const QString file = QFileDialog::getOpenFileName(this, text(Text::PitchModel),
                                                      audio_.pitchModel(), "ONNX (*.onnx)");
    if (!file.isEmpty()) audio_.setPitchModel(file);
    return !file.isEmpty();
}

QWidget* SettingsDialog::makeAdvanced() {
    QWidget* scroll;
    QVBoxLayout* page = makePage(scroll);
    page->addWidget(makeHint(text(Text::AdvancedHint)));

    auto* safety = new QDoubleSpinBox;
    safety->setAccessibleName(text(Text::Safety));
    safety->setRange(0.0, 50.0);
    safety->setDecimals(1);
    safety->setSuffix(" ms");
    safety->setValue(audio_.safetyMs());
    safety->setKeyboardTracking(false);
    safety->setButtonSymbols(QAbstractSpinBox::NoButtons);
    safety->setFixedWidth(96);
    connect(safety, &QDoubleSpinBox::valueChanged, &audio_, &AudioControl::setSafetyMs);
    addRow(page, text(Text::Safety), text(Text::SafetyHint), safety);

    const QString pitchModel = audio_.pitchModel();
    auto* usePitch = addSwitch(page, Text::UsePitchModel, Text::PitchModelHint,
                               audio_.usesPitchModel() && !pitchModel.isEmpty());
    connect(usePitch, &QCheckBox::toggled, this, [this](bool use) {
        // Without a file there is nothing to turn on.
        if (use && audio_.pitchModel().isEmpty() && !choosePitchModel()) use = false;
        audio_.usePitchModel(use);
        rebuild();
    });
    const auto fileName = [](const QString& path) {
        return path.isEmpty() ? text(Text::NotChosen) : modelName(path);
    };
    auto* pitchButton = new QPushButton(text(Text::Browse));
    connect(pitchButton, &QPushButton::clicked, this, [this] {
        if (choosePitchModel()) rebuild();
    });
    addRow(page, text(Text::PitchModel), fileName(pitchModel), pitchButton);
    auto* encoderButton = new QPushButton(text(Text::Browse));
    connect(encoderButton, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, text(Text::Encoder),
                                                          audio_.encoder(), "ONNX (*.onnx)");
        if (file.isEmpty()) return;
        audio_.setEncoder(file);
        rebuild();
    });
    addRow(page, text(Text::Encoder), fileName(audio_.encoder()), encoderButton);

    page->addWidget(makeLabel(text(Text::Details), "heading"));
    auto* table = new QGridLayout;
    table->setHorizontalSpacing(24);
    table->setVerticalSpacing(8);
    table->setColumnStretch(1, 1);
    figures_.clear();
    for (const Text caption : {Text::Time, Text::Latency, Text::Dropouts, Text::LateCallbacks,
                               Text::Device, Text::FrameRate, Text::Processing}) {
        const int line = table->rowCount();
        table->addWidget(makeLabel(text(caption), "muted"), line, 0);
        figures_.push_back(new QLabel("-"));
        table->addWidget(figures_.back(), line, 1, Qt::AlignRight);
    }
    page->addLayout(table);
    page->addStretch();
    return scroll;
}

QPushButton* SettingsDialog::makeRefresh() {
    auto* refresh = new QPushButton(text(Text::Refresh));
    connect(refresh, &QPushButton::clicked, this, [this] {
        audio_.refreshDevices();
        video_.refreshCameras();
        rebuild();
    });
    return refresh;
}

void SettingsDialog::showFigures() {
    const EngineStatus& sound = audio_.status();
    const qint64 seconds = audio_.seconds();
    const bool ran = sound.framesPlayed > 0;
    const VideoStatus& picture = video_.status();
    const QStringList values{
        ran ? QString("%1:%2")
                  .arg(seconds / 60, 2, 10, QChar('0'))
                  .arg(seconds % 60, 2, 10, QChar('0'))
            : "-",
        ran ? QString("%1 ms").arg(sound.estimatedLatencyMs, 0, 'f', 1) : "-",
        ran ? QString::number(sound.dropouts) : "-",
        ran ? QString::number(sound.lateCallbacks) : "-",
        audio_.modelInfo(),
        video_.isOn() ? QString("%1 fps").arg(picture.fps, 0, 'f', 0) : "-",
        video_.isOn() ? QString("%1 ms").arg(picture.processingMs, 0, 'f', 1) : "-"};
    for (std::size_t i = 0; i < figures_.size(); ++i) {
        figures_[i]->setText(values[static_cast<int>(i)]);
    }
}

}  // namespace mimora
