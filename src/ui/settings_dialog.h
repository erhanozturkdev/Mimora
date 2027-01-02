#pragma once

#include <QDialog>
#include <QLabel>
#include <vector>

#include "ui/audio_control.h"
#include "ui/video_control.h"

class QPushButton;
class QVBoxLayout;

namespace mimora {

// What is set once: devices, files, installation and what has to be told about Mimora.
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    SettingsDialog(QWidget* parent, AudioControl& audio, VideoControl& video);

signals:
    void modelRemoved(const QString& path);
    void maskRemoved(const QString& mask);
    void avatarRemoved(const QString& avatar);

private:
    void build();  // again after anything that changes the choices
    void showFigures();
    QWidget* makeSound();
    QWidget* makePicture();
    QWidget* makeGeneral();
    QWidget* makeAdvanced();
    QPushButton* makeRefresh();
    void rebuild();
    bool choosePitchModel();

    AudioControl& audio_;
    VideoControl& video_;
    QVBoxLayout* outer_;
    QWidget* page_ = nullptr;
    int section_ = 0;  // the one that is shown
    std::vector<QLabel*> figures_;
    QTimer timer_;
};

}  // namespace mimora
