#include "ui/training_dialog.h"

#include <QDesktopServices>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QLocale>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

#include "training/training_files.h"
#include "ui/persona.h"
#include "ui/strings.h"
#include "ui/widgets.h"

namespace mimora {
namespace {

using State = VoiceTrainer::State;

constexpr int kWidth = 580;
constexpr int kMargin = 26;
constexpr double kFewMinutes = 10.0;  // of speech; the user is told when there is less
constexpr const char* kFolderKey = "trainingFolder";

QLabel* makeLabel(const QString& text, const char* name) {
    auto* label = new QLabel(text);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    // Otherwise the dialog does not grow with the lines of the text.
    label->setFixedWidth(kWidth - 2 * kMargin);
    return label;
}

QString number(double value) {
    const QLocale locale(QLocale::English);
    return locale.toString(value, 'f', value < 10 ? 1 : 0);
}

QString shortList(const QStringList& paths) {
    const QString first = QFileInfo(paths.first()).fileName();
    return paths.size() == 1 ? first : text(Text::MoreFiles).arg(first).arg(paths.size() - 1);
}

Text partName(TrainingPart part) {
    switch (part) {
        case TrainingPart::Python:
            return Text::PartPython;
        case TrainingPart::BaseModels:
            return Text::PartBaseModels;
        case TrainingPart::SpeechModel:
            return Text::PartSpeechModel;
        case TrainingPart::NetworkCode:
            return Text::PartNetworkCode;
        case TrainingPart::Scripts:
            return Text::PartScripts;
    }
    return Text::Nothing;
}

// Empty when training is possible.
QString missingText(const QString& home, const QString& tools) {
    if (home.isEmpty()) return text(Text::TrainFolderNeeded);
    if (!QDir(home).exists()) return text(Text::TrainFolderGone);
    const auto missing = missingParts(home, tools);
    if (missing.empty()) return {};
    QStringList lines{text(Text::TrainFolderIncomplete)};
    for (const TrainingPart part : missing)
        lines << QString::fromUtf8("•  ") + text(partName(part));
    return lines.join('\n');
}

QString errorText(TrainingError error, const QString& detail) {
    switch (error) {
        case TrainingError::None:
            return {};
        case TrainingError::NotStarted:
            return text(Text::TrainNotStarted);
        case TrainingError::Busy:
            return text(Text::TrainBusy);
        case TrainingError::NoGpu:
            return text(Text::TrainNoGpu);
        case TrainingError::GpuMemory:
            return text(Text::TrainGpuMemory);
        case TrainingError::Unreadable:
            return text(Text::TrainUnreadable).arg(detail);
        case TrainingError::TooShort:
            return text(Text::TrainTooShort).arg(number(detail.toDouble()));
        case TrainingError::NoSpeech:
            return text(Text::TrainNoSpeech);
        case TrainingError::DiskFull:
            return text(Text::TrainDiskFull);
        case TrainingError::NotSaved:
            return text(Text::TrainNotSaved);
        case TrainingError::Crashed:
        case TrainingError::Failed:
            return text(Text::TrainCrashed);
    }
    return {};
}

Text stageName(TrainingStage stage) {
    switch (stage) {
        case TrainingStage::Check:
            return Text::StageCheck;
        case TrainingStage::Prepare:
            return Text::StagePrepare;
        case TrainingStage::Train:
            return Text::StageTrain;
        case TrainingStage::Export:
            return Text::StageExport;
    }
    return Text::Nothing;
}

}  // namespace

TrainingDialog::TrainingDialog(QWidget* parent, VoiceTrainer& trainer, std::function<bool()> isLive,
                               std::function<bool()> needsEncoder)
    : QDialog(parent),
      trainer_(trainer),
      isLive_(std::move(isLive)),
      needsEncoder_(std::move(needsEncoder)),
      shown_(trainer.state()),
      recordings_(trainer.job().recordings),
      name_(trainer.job().name),
      minutes_(trainer.job().minutes) {
    setWindowTitle(text(Text::TrainVoice));
    outer_ = new QVBoxLayout(this);
    outer_->setContentsMargins(kMargin, 22, kMargin, 20);
    outer_->setSizeConstraint(QLayout::SetFixedSize);
    build();
    connect(&trainer_, &VoiceTrainer::changed, this, [this] {
        if (trainer_.state() != shown_) {
            build();
        } else if (trainer_.isActive()) {
            showProgress();
        }
    });
}

void TrainingDialog::build() {
    // Later, because this may run in a signal of one of the old buttons.
    if (page_) {
        page_->hide();
        outer_->removeWidget(page_);
        page_->deleteLater();
    }
    shown_ = trainer_.state();
    page_ = new QWidget;
    page_->setFixedWidth(kWidth - 2 * kMargin);
    auto* page = new QVBoxLayout(page_);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(10);
    if (trainer_.isActive()) {
        buildProgress(page);
    } else if (shown_ == State::Idle) {
        buildForm(page);
    } else {
        buildResult(page);
    }
    outer_->addWidget(page_);
}

void TrainingDialog::buildForm(QVBoxLayout* page) {
    const auto rebuild = [this] { QTimer::singleShot(0, this, &TrainingDialog::build); };
    page->addWidget(makeLabel(text(Text::TrainIntro), "field"));
    page->addSpacing(8);

    auto* form = new QFormLayout;
    form->setHorizontalSpacing(24);
    form->setVerticalSpacing(8);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto addRow = [form](Text caption, QWidget* field) {
        auto* label = new QLabel(text(caption));
        label->setFixedWidth(130);
        label->setMinimumHeight(36);
        label->setBuddy(field);
        form->addRow(label, field);
    };
    // A value that is too long for the line is cut; hovering shows all of it.
    const auto chooser = [](const QString& value, const QString& all, auto choose) {
        auto* label = new QLabel;
        label->setObjectName("muted");
        label->setTextFormat(Qt::PlainText);
        label->ensurePolished();
        label->setText(label->fontMetrics().elidedText(value, Qt::ElideMiddle, 270));
        label->setToolTip(all);
        auto* button = new QPushButton(text(Text::Browse));
        connect(button, &QPushButton::clicked, button, choose);
        auto* row = new QWidget;
        auto* layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->addWidget(label, 1);
        layout->addWidget(button);
        row->setFocusProxy(button);
        return row;
    };

    addRow(Text::Recordings,
           chooser(recordings_.isEmpty() ? text(Text::NotChosen) : shortList(recordings_),
                   recordings_.mid(0, 30).join('\n'), [this, rebuild] {
                       chooseRecordings();
                       rebuild();
                   }));
    auto* name = new QLineEdit(name_);
    name->setMaxLength(40);
    addRow(Text::VoiceName, name);
    auto* length = new ComboBox;
    for (const int minutes : {15, 30, 60}) {
        length->addItem(text(minutes == 30 ? Text::MinutesUsual : Text::Minutes).arg(minutes),
                        minutes);
        if (minutes == minutes_) length->setCurrentIndex(length->count() - 1);
    }
    connect(length, &QComboBox::currentIndexChanged, this,
            [this, length] { minutes_ = length->currentData().toInt(); });
    addRow(Text::TrainLength, length);
    const QString home = QSettings().value(kFolderKey).toString();
    addRow(Text::TrainFolder,
           chooser(home.isEmpty() ? text(Text::NotChosen) : QDir::toNativeSeparators(home),
                   QDir::toNativeSeparators(home), [this, rebuild] {
                       chooseFolder();
                       rebuild();
                   }));
    page->addLayout(form);

    const QString missing = missingText(home, trainer_.tools());
    if (!missing.isEmpty()) page->addWidget(makeLabel(missing, "notice"));
    page->addWidget(makeLabel(text(Text::TrainSlow), "muted"));
    page->addSpacing(8);

    auto* begin = new QPushButton(text(Text::StartTraining));
    const auto enable = [this, begin, ready = missing.isEmpty()] {
        begin->setEnabled(ready && !recordings_.isEmpty() && !name_.trimmed().isEmpty());
    };
    enable();
    connect(name, &QLineEdit::textChanged, this, [this, enable](const QString& value) {
        name_ = value;
        enable();
    });
    connect(begin, &QPushButton::clicked, this, &TrainingDialog::start);
    auto* close = new QPushButton(text(Text::Close));
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(close);
    buttons->addWidget(begin);
    page->addLayout(buttons);
}

void TrainingDialog::buildProgress(QVBoxLayout* page) {
    stage_ = makeLabel({}, "heading");
    bar_ = new QProgressBar;
    bar_->setRange(0, 1000);
    bar_->setTextVisible(false);
    left_ = makeLabel({}, "muted");
    found_ = makeLabel({}, "field");
    warnings_ = makeLabel({}, "notice");
    page->addWidget(stage_);
    page->addWidget(bar_);
    page->addWidget(left_);
    page->addSpacing(8);
    page->addWidget(found_);
    page->addWidget(warnings_);
    page->addWidget(makeLabel(text(Text::TrainSlow) + ' ' + text(Text::TrainMayClose), "muted"));
    page->addSpacing(8);

    auto* stop = new QPushButton(text(Text::StopTraining));
    stop->setEnabled(shown_ == State::Running);
    connect(stop, &QPushButton::clicked, this, [this] {
        // It may have ended while the question was open; then there is nothing to stop.
        if (ask(this, text(Text::StopTrainingQuestion), text(Text::StopTraining))) trainer_.stop();
    });
    auto* close = new QPushButton(text(Text::Close));
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    auto* buttons = new QHBoxLayout;
    buttons->addWidget(stop);
    buttons->addStretch();
    buttons->addWidget(close);
    page->addLayout(buttons);
    showProgress();
}

void TrainingDialog::showProgress() {
    const bool stopping = trainer_.state() == State::Stopping;
    stage_->setText(text(stopping ? Text::Stopping : stageName(trainer_.stage())));
    bar_->setValue(static_cast<int>(trainer_.progress() * 1000));
    const int seconds = trainer_.secondsLeft();
    left_->setText(stopping || seconds < 0 ? QString(" ")
                   : seconds <= 60         ? text(Text::MinuteLeft)
                                           : text(Text::MinutesLeft).arg((seconds + 59) / 60));

    double speech = 0.0;
    int noisy = 0, quiet = 0, clipped = 0, silent = 0;
    for (const RecordingQuality& recording : trainer_.recordings()) {
        speech += recording.speechMinutes;
        noisy += recording.noisy;
        quiet += recording.quiet;
        clipped += recording.clipped;
        silent += recording.noSpeech;
    }
    found_->setVisible(speech > 0);
    found_->setText(text(Text::SpeechFound).arg(number(speech)));
    const bool checked = trainer_.stage() != TrainingStage::Check;
    QStringList warnings;
    if (checked && speech < kFewMinutes) warnings << text(Text::WarnLittle);
    const auto warn = [&](Text id, int count) {
        if (count > 0) warnings << text(id).arg(count).arg(trainer_.recordings().size());
    };
    warn(Text::WarnNoisy, noisy);
    warn(Text::WarnQuiet, quiet);
    warn(Text::WarnClipped, clipped);
    warn(Text::WarnNoSpeech, silent);
    warnings_->setText(warnings.join('\n'));
    warnings_->setVisible(checked && !warnings.isEmpty());
}

void TrainingDialog::buildResult(QVBoxLayout* page) {
    const bool good = shown_ == State::Finished;
    auto* buttons = new QHBoxLayout;
    auto* again = new QPushButton(text(good ? Text::TrainAnother : Text::Back));
    connect(again, &QPushButton::clicked, this, [this, good] {
        if (good) {
            recordings_.clear();
            name_.clear();
        }
        trainer_.reset();
    });
    buttons->addWidget(again);
    if (good) {
        const QString voice = trainer_.voice();
        page->addWidget(makeLabel(text(Text::TrainDone).arg(modelName(voice)), "heading"));
        page->addWidget(makeLabel(text(Text::TrainDoneHint), "muted"));
        auto* use = new QPushButton(text(Text::UseVoice));
        connect(use, &QPushButton::clicked, this, [this, voice] {
            emit useVoice(voice);
            accept();
        });
        buttons->addStretch();
        buttons->addWidget(use);
    } else {
        page->addWidget(makeLabel(text(Text::TrainFailed), "heading"));
        page->addWidget(makeLabel(errorText(trainer_.error(), trainer_.detail()), "notice"));
        const bool unexpected =
            trainer_.error() == TrainingError::Crashed || trainer_.error() == TrainingError::Failed;
        if (unexpected && !trainer_.detail().isEmpty())
            page->addWidget(makeLabel(trainer_.detail(), "muted"));
        if (unexpected) {
            auto* log = new QPushButton(text(Text::OpenLog));
            connect(log, &QPushButton::clicked, this,
                    [this] { QDesktopServices::openUrl(QUrl::fromLocalFile(trainer_.logFile())); });
            buttons->addWidget(log);
        }
        buttons->addStretch();
    }
    auto* close = new QPushButton(text(Text::Close));
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(close);
    page->addSpacing(8);
    page->addLayout(buttons);
}

void TrainingDialog::chooseRecordings() {
    const QStringList files =
        QFileDialog::getOpenFileNames(this, text(Text::Recordings), {}, "WAV, FLAC (*.wav *.flac)");
    if (!files.isEmpty()) recordings_ = files;
}

void TrainingDialog::chooseFolder() {
    const QString folder = QFileDialog::getExistingDirectory(
        this, text(Text::TrainFolder), QSettings().value(kFolderKey).toString());
    if (!folder.isEmpty()) QSettings().setValue(kFolderKey, folder);
}

void TrainingDialog::start() {
    if (!ask(this, text(Text::ConsentQuestion), text(Text::ConsentYes))) return;
    if (isLive_() && !ask(this, text(Text::TrainOnAir), text(Text::StartAnyway))) return;
    TrainingJob job;
    job.home = QSettings().value(kFolderKey).toString();
    job.recordings = recordings_;
    job.name = name_.trimmed();
    job.minutes = minutes_;
    job.withEncoder = needsEncoder_();
    trainer_.start(job);
}

}  // namespace mimora
