#pragma once

#include <QDialog>
#include <QLabel>
#include <QProgressBar>
#include <QStringList>
#include <functional>

#include "training/voice_trainer.h"

class QPushButton;
class QVBoxLayout;

namespace mimora {

// Teaches Mimora a new voice from recordings. Closing it does not end a running training.
class TrainingDialog : public QDialog {
    Q_OBJECT

public:
    // `isLive` tells whether others hear or see the user right now, `needsEncoder` whether the
    // speech encoder has to come with the voice.
    TrainingDialog(QWidget* parent, VoiceTrainer& trainer, std::function<bool()> isLive,
                   std::function<bool()> needsEncoder);

signals:
    void useVoice(const QString& path);

private:
    void build();  // again whenever the training starts or ends
    void buildForm(QVBoxLayout* page);
    void buildProgress(QVBoxLayout* page);
    void buildResult(QVBoxLayout* page);
    void showProgress();
    void chooseRecordings();
    void chooseFolder();
    void start();

    VoiceTrainer& trainer_;
    const std::function<bool()> isLive_;
    const std::function<bool()> needsEncoder_;
    VoiceTrainer::State shown_;

    // What was entered. It is still there after a failure, even if the dialog was closed.
    QStringList recordings_;
    QString name_;
    int minutes_;

    QVBoxLayout* outer_;
    QWidget* page_ = nullptr;
    QLabel* stage_ = nullptr;
    QProgressBar* bar_ = nullptr;
    QLabel* left_ = nullptr;
    QLabel* found_ = nullptr;
    QLabel* warnings_ = nullptr;
};

}  // namespace mimora
