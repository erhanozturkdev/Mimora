#pragma once

#include <QImage>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <map>
#include <memory>
#include <opencv2/core.hpp>
#include <tuple>
#include <vector>

#include "avatar/avatar_actor.h"
#include "ui/avatar_library.h"
#include "ui/mask_library.h"
#include "ui/notice.h"
#include "video_io/standby_sink.h"
#include "video_io/video_engine.h"

namespace mimora {

struct Look {
    VideoEffects effects;
    QString mask;
    QString avatar;
};

// Runs the picture for the window. The preview and the output to others are separate: the user can
// look at themselves before anyone else does.
class VideoControl : public QObject {
    Q_OBJECT

public:
    VideoControl();

    void setOn(bool on);
    bool isOn() const { return engine_.isRunning(); }
    void setSending(bool sending);
    bool isSending() const { return isOn() && sending_ && installed_; }

    // How long the voice takes; the picture for others waits for it.
    void setVoiceDelay(double ms);

    void setLook(const Look& look);
    // The face counts as being at rest during the next second.
    void calibrateAvatar();
    bool isMirrored() const { return mirror_; }
    void setMirrored(bool mirror);

    // The last one is a moving test image.
    QStringList cameras() const;
    int camera() const { return camera_; }
    void setCamera(int index);
    void refreshCameras();

    bool isInstalled() const { return installed_; }  // the virtual camera
    void install();

    // How the user looks like this; without a camera, how a character does. The large one is the
    // whole picture, the small one is taken from nearer.
    QImage sample(const Look& look, bool large = false);

    const Notice& notice() const { return notice_; }
    void clearNotice() { notice_ = {}; }
    const VideoStatus& status() const { return status_; }

signals:
    void changed();
    void frame(const QImage& image);
    void samplesChanged();

private:
    void restart();
    void applySettings();
    void renewSamples(const cv::Mat& picture, bool drawn = false);
    void findSampleFace(const cv::Mat& picture);  // fills samplePoints_
    void startLook();
    void startMask();
    void startAvatar();
    void retireActor();
    void tick();

    StandbySink output_;  // the virtual camera
    VideoEngine engine_;
    std::vector<CameraDevice> devices_;
    int camera_ = 0;
    Look look_;
    // Stays when a persona without it is chosen, so that it is there at once afterwards.
    std::shared_ptr<AvatarActor> actor_;
    QString actorName_;
    std::vector<std::shared_ptr<AvatarActor>> retired_;  // still loading, for nothing
    bool mirror_;
    bool sending_ = false;
    bool installed_ = false;
    double voiceDelay_ = 0.0;
    cv::Mat samplePicture_;
    bool samplesDrawn_ = false;
    bool maskDrawn_ = false;
    cv::Mat maskPicture_;      // the same, or the drawn person when nobody is in it
    FacePoints samplePoints_;  // empty until a mask is asked for
    std::unique_ptr<FaceTracker> sampleTracker_;
    std::map<std::tuple<unsigned, QString, QString, bool>, QImage> samples_;
    Notice notice_;
    VideoStatus status_;
    QTimer timer_;
    QTimer sampleTimer_;
    cv::Mat frame_;
};

}  // namespace mimora
