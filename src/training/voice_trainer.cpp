#include "training/voice_trainer.h"

#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QProcessEnvironment>
#include <QThread>
#include <QTimer>

#include "training/training_files.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace mimora {
namespace {

// A computer that falls asleep would stop the training.
void keepAwake(bool on) {
#ifdef _WIN32
    SetThreadExecutionState(on ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED : ES_CONTINUOUS);
#else
    (void)on;
#endif
}

// The folder holds parts of the recordings, so it must not stay behind. Windows may keep files of a
// process that was ended by force locked for a moment longer.
void removeFolder(const QString& path) {
    QDeadlineTimer deadline(2000);
    while (!QDir(path).removeRecursively() && !deadline.hasExpired()) QThread::msleep(20);
}

}  // namespace

VoiceTrainer::VoiceTrainer(const QString& data, const QString& tools)
    : data_(data), tools_(tools), group_(std::make_unique<ProcessGroup>()) {
    group_->prepare(process_);
    connect(&process_, &QProcess::readyReadStandardOutput, this, &VoiceTrainer::read);
    connect(&process_, &QProcess::finished, this, &VoiceTrainer::settle);
    connect(&process_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail(TrainingError::NotStarted, process_.errorString());
    });
    // Left behind if Mimora was ended by force, unless another window is training right now.
    if (QDir(workFolder()).exists()) {
        QLockFile lock(data_ + "/training/lock");
        lock.setStaleLockTime(0);
        if (lock.tryLock(0)) removeFolder(workFolder());
    }
}

VoiceTrainer::~VoiceTrainer() {
    if (!isActive()) return;
    disconnect(&process_, nullptr, this, nullptr);
    group_->kill(process_);
    process_.waitForFinished(5000);
    QDeadlineTimer deadline(5000);
    while (!group_->isEmpty() && !deadline.hasExpired()) QThread::msleep(20);
    removeFolder(workFolder());
    keepAwake(false);
}

void VoiceTrainer::start(const TrainingJob& job) {
    if (isActive()) return;
    job_ = job;
    stage_ = TrainingStage::Check;
    progress_ = 0.0;
    secondsLeft_ = -1;
    recordings_.clear();
    error_ = TrainingError::None;
    detail_.clear();
    result_.clear();
    encoder_.clear();
    voice_.clear();

    const QString work = workFolder();
    QDir().mkpath(data_ + "/training");
    lock_ = std::make_unique<QLockFile>(data_ + "/training/lock");
    lock_->setStaleLockTime(0);  // only the end of the other process frees it
    if (!lock_->tryLock(0)) {
        fail(lock_->error() == QLockFile::LockFailedError ? TrainingError::Busy
                                                          : TrainingError::NotStarted);
        return;
    }
    removeFolder(work);
    QFile list(work + "/recordings.txt");
    if (!QDir().mkpath(work) || !list.open(QIODevice::WriteOnly) ||
        list.write(job.recordings.join('\n').toUtf8()) < 0) {
        fail(TrainingError::NotStarted);
        return;
    }
    list.close();

    auto environment = QProcessEnvironment::systemEnvironment();
    environment.insert("PYTHONUTF8", "1");
    environment.insert("PYTHONUNBUFFERED", "1");
    environment.insert("PYTHONDONTWRITEBYTECODE", "1");
    environment.insert("HF_HUB_OFFLINE", "1");  // training never uses the network
    environment.remove("PYTHONPATH");
    environment.remove("PYTHONHOME");
    process_.setProcessEnvironment(environment);
    process_.setWorkingDirectory(work);
    process_.setStandardErrorFile(logFile());
    QStringList arguments{tools_ + "/training/train_voice.py",
                          "--home",
                          job.home,
                          "--recordings",
                          list.fileName(),
                          "--work",
                          work,
                          "--minutes",
                          QString::number(job.minutes)};
    if (job.withEncoder) arguments << "--encoder";
    state_ = State::Running;
    keepAwake(true);
    process_.start(trainingPython(job.home), arguments);
    emit changed();
}

void VoiceTrainer::stop() {
    if (state_ != State::Running) return;
    state_ = State::Stopping;
    group_->kill(process_);
    emit changed();
}

void VoiceTrainer::reset() {
    if (isActive()) return;
    state_ = State::Idle;
    emit changed();
}

void VoiceTrainer::read() {
    bool any = false;
    while (process_.canReadLine()) {
        const TrainerMessage message = parseTrainerLine(process_.readLine());
        any = true;
        switch (message.kind) {
            case TrainerMessage::Kind::Unknown:
                break;
            case TrainerMessage::Kind::Stage:
                stage_ = message.stage;
                break;
            case TrainerMessage::Kind::Progress:
                progress_ = message.progress;
                secondsLeft_ = message.secondsLeft;
                break;
            case TrainerMessage::Kind::Recording:
                recordings_.push_back(message.recording);
                break;
            case TrainerMessage::Kind::Error:
                error_ = message.error;
                detail_ = message.detail;
                break;
            case TrainerMessage::Kind::Finished:
                result_ = message.file;
                encoder_ = message.encoder;
                break;
        }
    }
    if (any && state_ == State::Running) emit changed();
}

void VoiceTrainer::settle() {
    // Files stay locked until the last process of the group is gone.
    if (!group_->isEmpty()) {
        group_->kill(process_);
        QTimer::singleShot(30, this, &VoiceTrainer::settle);
        return;
    }
    if (state_ == State::Stopping) {
        end(State::Idle);
        return;
    }
    read();
    const bool clean = process_.exitStatus() == QProcess::NormalExit && process_.exitCode() == 0;
    if (error_ != TrainingError::None) {
        fail(error_, detail_);
    } else if (!clean || result_.isEmpty()) {
        fail(TrainingError::Crashed);
    } else {
        voice_ = keepVoice(result_, job_.name, voicesFolder());
        if (voice_.isEmpty()) {
            fail(TrainingError::NotSaved);
            return;
        }
        QString encoder;
        if (!encoder_.isEmpty()) {
            encoder = data_ + "/encoder.onnx";
            QFile::remove(encoder);
            if (!QFile::rename(encoder_, encoder)) encoder.clear();
        }
        job_ = {};
        emit finished(voice_, encoder);
        end(State::Finished);
    }
}

void VoiceTrainer::fail(TrainingError error, const QString& detail) {
    error_ = error;
    detail_ = detail;
    end(State::Failed);
}

void VoiceTrainer::end(State state) {
    if (lock_ && lock_->isLocked()) removeFolder(workFolder());
    lock_.reset();
    keepAwake(false);
    state_ = state;
    emit changed();
}

}  // namespace mimora
