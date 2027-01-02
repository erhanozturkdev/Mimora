#pragma once

#include <QCheckBox>
#include <QFrame>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSlider>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QWidget>
#include <memory>
#include <vector>

#include "training/voice_trainer.h"
#include "ui/audio_control.h"
#include "ui/global_shortcut.h"
#include "ui/persona.h"
#include "ui/persona_picker.h"
#include "ui/video_control.h"
#include "ui/widgets.h"

class QGridLayout;
class QHBoxLayout;
class QScrollArea;

namespace mimora {

// One stage that shows what others get, with the controls and a place to try the voice under it. At
// its left is the voice of the chosen persona, at its right the picture, and all personas are at
// the bottom.
class MainWindow : public QWidget {
    Q_OBJECT

public:
    explicit MainWindow(AudioEngine& engine);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct NoticeRow {
        QWidget* row;
        QLabel* label;
        QPushButton* button;
        Notice::Action action;
    };

    QWidget* makeStageSide();
    QWidget* makeListening();
    QWidget* makeVoiceSide();
    QWidget* makePictureSide();
    QWidget* makeStrip();
    NoticeRow makeNotice();

    Persona& persona() { return personas_[static_cast<std::size_t>(current_)]; }
    void choosePersona(int index);
    void copyPersona(int index);
    void deletePersona(int index);
    void restorePersona();
    void showPersonaMenu(int index);
    void placeToast();
    void edited();         // the chosen persona was changed
    void rebuildStrip();   // the list of personas was changed
    void rebuildVoices();  // the list of voices was changed
    void rebuildMasks();   // the list of masks was changed
    void showPersona();
    void showPitch();
    void showTab(int index);
    void showVoiceTab(int index);
    void chooseVoice(VoiceKind kind, const QString& path);
    void showSamples();
    void addVoice();
    void useVoice(const QString& path);
    void openTraining();
    void showTraining();  // on the button that opens it
    void removeVoice(const QString& path);
    void addOwnMask();
    void saveTemplate();
    void maskRemoved(const QString& mask);
    void rebuildAvatars();  // the list of avatars was changed
    void addOwnAvatar();
    void avatarRemoved(const QString& avatar);

    void goLive();
    void stopLive();
    void toggleLive();
    void setMicrophone(bool on);
    void setCamera(bool on);
    void settle();  // after anything changed in the sound or picture
    void showState();
    void showListening();
    void setCompact(bool compact);
    void tap() const;
    void showNotice(NoticeRow& row, const Notice& notice);
    void act(Notice::Action action);
    void openSettings();
    void showTexts();
    void bringToFront();

    AudioControl audio_;
    VideoControl video_;
    VoiceTrainer trainer_;
    std::vector<Persona> personas_;
    int current_ = 0;
    bool live_ = false;
    bool microphoneOn_;
    bool compact_ = false;
    Persona deleted_;
    int deletedFrom_ = -1;
    Notice ownNotice_;

    Stage* stage_;
    QHBoxLayout* top_;
    QWidget* words_;
    QLabel* summary_;
    QLabel* hint_;
    QWidget* listenHead_;
    QLabel* listenTitle_;
    QLabel* listenHint_;
    QCheckBox* sampleBox_;
    MainButton* recordButton_;
    Waveform* waveform_;
    QLabel* recordTime_;
    MainButton* playButton_;
    SymbolButton* microphoneButton_;
    SymbolButton* cameraButton_;
    MainButton* liveButton_;
    NoticeRow soundNotice_;
    NoticeRow pictureNotice_;

    QLineEdit* nameEdit_;
    SymbolButton* settingsButton_;
    QLabel* voiceTitle_;
    VoiceButton* ownVoiceButton_;
    std::vector<QPushButton*> voiceTabButtons_;  // deep, high and added, as voiceTabs_
    std::vector<QWidget*> voiceTabs_;
    std::vector<VoiceButton*> voiceButtons_;
    QLabel* noVoices_;
    QPushButton* addVoiceButton_;
    QMenu voiceMenu_;
    QAction* voiceFileAction_;
    QAction* trainAction_;
    FoldButton* tuneButton_;
    QWidget* tuneBody_;
    QSlider* pitchSlider_;
    QLabel* deepLabel_;
    QLabel* highLabel_;
    QPushButton* originalButton_;
    QLabel* pictureTitle_;
    std::vector<QPushButton*> tabButtons_;  // filter, mask and avatar, as tabs_
    std::vector<QWidget*> tabs_;
    std::vector<PictureButton*> effectButtons_;
    QLabel* filterHint_;
    QGridLayout* maskGrid_;
    std::vector<PictureButton*> maskButtons_;
    QPushButton* addMaskButton_;
    QPushButton* templateButton_;
    QGridLayout* avatarGrid_;
    std::vector<PictureButton*> avatarButtons_;
    QPushButton* addAvatarButton_;
    QPushButton* measureButton_;

    QScrollArea* stripScroll_;
    QHBoxLayout* strip_;
    std::vector<PictureButton*> personaButtons_;
    QPushButton* newButton_;
    QLabel* shortcutLabel_;
    QFrame* toast_;
    QLabel* toastLabel_;
    QPushButton* undoButton_;
    QTimer toastTimer_;
    QMenu personaMenu_;

    PersonaPicker picker_;
    GlobalShortcut shortcut_{'M', true};
    QMenu trayMenu_;
    QAction* pickAction_;
    QAction* openAction_;
    QAction* quitAction_;
    QSystemTrayIcon tray_;
};

}  // namespace mimora
