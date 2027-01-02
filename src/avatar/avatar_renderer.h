#pragma once

#include <memory>
#include <opencv2/core.hpp>
#include <string>

#include "avatar/avatar.h"

namespace mimora {

enum class AvatarGraphics {
    Integrated,  // the chip that saves power; leaves the fast card to the voice model
    Fast,
    Software,  // Windows' own renderer on the processor; works everywhere, but slowly
};

struct AvatarRendererOptions {
    // Another one is used when there is no such adapter, the software at last.
    AvatarGraphics graphics = AvatarGraphics::Integrated;
    cv::Size size{1280, 720};
    // draw() returns the picture of the call before, so that it need not wait for the graphics
    // card. The first picture after a change of model, size or transparency is always the new one.
    bool delayed = true;
    cv::Vec3b background{176, 176, 174};  // BGR
    // Part of the picture's height that the head fills at position 0. This is what the tracker's
    // camera sees there.
    float headSize = 0.447f;
};

struct AvatarDrawTimes {
    double processorMs = 0.0;  // preparing the frame and giving the orders
    double graphicsMs = 0.0;   // on the graphics card, for the newest frame that is known
    double readbackMs = 0.0;   // waiting for the picture and copying it
};

// Draws the character as a camera in front of it would see it: its left side is on the right of
// the picture. For a mirror, flip the picture. Use it from one thread at a time.
//
// All methods throw std::runtime_error. After an error in draw() the next call may work again.
class AvatarRenderer {
public:
    static constexpr int kMaxWidth = 1920;
    static constexpr int kMaxHeight = 1080;

    explicit AvatarRenderer(const AvatarRendererOptions& options = {});
    ~AvatarRenderer();
    AvatarRenderer(const AvatarRenderer&) = delete;
    AvatarRenderer& operator=(const AvatarRenderer&) = delete;

    // Copies the model. Takes up to a second for a detailed one. The old model stays after an
    // error in the new one.
    void setModel(const AvatarModel& model);
    void setSize(cv::Size size);
    void setBackground(cv::Vec3b bgr);

    // `bgr` becomes 8-bit BGR. With `alpha` (8-bit, 255 on the character) there is no backdrop and
    // the colours are not multiplied by alpha: result = bgr * alpha + room * (1 - alpha).
    void draw(const AvatarPose& pose, cv::Mat& bgr, cv::Mat* alpha = nullptr);

    AvatarDrawTimes times() const;
    const std::string& adapterName() const;
    bool isSoftware() const;

    // Starts again on a new device, as draw() does by itself when Windows takes the old one away
    // (new driver, sleep, crash of the card).
    void recreateDevice();

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace mimora
