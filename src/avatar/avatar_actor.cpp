#include "avatar/avatar_actor.h"

#include <chrono>
#include <exception>

#include "avatar/avatar_file.h"
#include "avatar/avatar_renderer.h"
#include "avatar/expression_tracker.h"
#include "avatar/liveliness.h"
#include "face/mask.h"

namespace mimora {
namespace {

constexpr int kErrorsToGiveUp = 30;

}  // namespace

struct AvatarActor::Parts {
    explicit Parts(const std::filesystem::path& models) : tracker(models) {}

    ExpressionTracker tracker;
    Liveliness liveliness;
    AvatarRenderer renderer;
    AvatarPose pose;
    std::chrono::steady_clock::time_point last{};
};

AvatarActor::AvatarActor(const std::filesystem::path& file, const std::filesystem::path& models) {
    loading_ = std::async(std::launch::async, [this, file, models] {
        try {
            auto parts = std::make_unique<Parts>(models);
            parts->renderer.setModel(loadAvatar(file));
            ready_ = true;
            return parts;
        } catch (const std::exception&) {
            failed_ = true;
            ready_ = true;
            return std::unique_ptr<Parts>();
        }
    });
}

AvatarActor::~AvatarActor() {
    if (loading_.valid()) loading_.wait();
}

void AvatarActor::apply(cv::Mat& bgr) {
    if (ready_ && loading_.valid()) parts_ = loading_.get();
    if (!parts_) {
        hidePicture(bgr);
        return;
    }
    Parts& p = *parts_;
    const auto now = std::chrono::steady_clock::now();
    // The camera was off for a while.
    if (now - p.last > std::chrono::seconds(1)) {
        p.tracker.reset();
        p.liveliness.reset();
    }
    p.last = now;
    const double seconds = std::chrono::duration<double>(now.time_since_epoch()).count();
    try {
        if (calibrate_.exchange(false)) p.tracker.calibrate();
        const bool face = p.tracker.track(bgr, seconds, p.pose);
        AvatarPose shown = p.pose;
        p.liveliness.apply(seconds, face, face && p.tracker.seesEyes(), shown);
        p.renderer.setSize(bgr.size());
        p.renderer.draw(shown, bgr);
        errors_ = 0;
        failed_ = false;
    } catch (const std::exception&) {
        // The graphics card can come back, after sleep for example.
        hidePicture(bgr);
        if (++errors_ >= kErrorsToGiveUp) failed_ = true;
    }
}

cv::Mat drawPortrait(const std::filesystem::path& file, cv::Size size) {
    AvatarRendererOptions options;
    options.size = size;
    options.delayed = false;
    AvatarRenderer renderer(options);
    renderer.setModel(loadAvatar(file));
    cv::Mat picture;
    renderer.draw({}, picture);
    return picture;
}

}  // namespace mimora
