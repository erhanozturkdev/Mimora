#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <opencv2/imgproc.hpp>
#include <stdexcept>
#include <thread>
#include <vector>

#include "drawn_head.h"
#include "face/face_tracker.h"
#include "face/mask.h"
#include "video_io/video_engine.h"

using namespace mimora;

namespace {

const std::filesystem::path kModels = std::filesystem::path(MIMORA_ASSETS) / "face";
const cv::Scalar kWall(112, 104, 96);

FacePoints place(cv::Point2f middle, float scale, float turn) {
    FacePoints points = FaceMesh::get().shape;
    for (cv::Point3f& p : points) {
        const float x = p.x * std::cos(turn) + p.z * std::sin(turn);
        const float z = p.z * std::cos(turn) - p.x * std::sin(turn);
        p = {middle.x + x * scale, middle.y + p.y * scale, z * scale};
    }
    return points;
}

// A shaded head with eyes, brows and a mouth, so that no picture of a real person is needed.
cv::Mat drawHead(const FacePoints& points, float scale) {
    cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
    const cv::Point3f centre = (points[10] + points[152]) * 0.5f;
    const cv::Point middle(cvRound(centre.x), cvRound(centre.y));
    const auto length = [scale](float cm) { return cvRound(cm * scale); };
    cv::ellipse(frame, middle - cv::Point(0, length(1.5f)), {length(9.0f), length(11.5f)}, 0, 0,
                360, {28, 32, 45}, cv::FILLED);
    cv::rectangle(frame, cv::Rect(middle.x - length(3.5f), middle.y + length(5), length(7), 400),
                  {105, 125, 170}, cv::FILLED);

    std::vector<std::pair<float, std::array<int, 3>>> order;
    for (const auto& t : FaceMesh::get().triangles) {
        float depth = 0.0f;
        for (const int i : t) depth += points[static_cast<std::size_t>(i)].z;
        order.push_back({depth, t});
    }
    std::sort(order.begin(), order.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (const auto& [depth, t] : order) {
        std::vector<cv::Point> corners;
        std::vector<cv::Vec3f> p;
        for (const int i : t) {
            const cv::Point3f& q = points[static_cast<std::size_t>(i)];
            corners.emplace_back(cvRound(q.x), cvRound(q.y));
            p.emplace_back(q.x, q.y, q.z);
        }
        cv::Vec3f n = (p[1] - p[0]).cross(p[2] - p[0]);
        n *= 1.0f / std::max(1e-6f, static_cast<float>(cv::norm(n)));
        const double light = 0.5 + 0.5 * std::max(0.0f, n.dot({-0.3f, -0.45f, -0.84f}));
        cv::fillConvexPoly(frame, corners, cv::Scalar(138, 164, 214) * light);
    }
    const auto fill = [&](const std::vector<int>& indices, const cv::Scalar& colour) {
        std::vector<cv::Point> shape;
        for (const int i : indices) {
            const cv::Point3f& q = points[static_cast<std::size_t>(i)];
            shape.emplace_back(cvRound(q.x), cvRound(q.y));
        }
        cv::fillPoly(frame, std::vector<std::vector<cv::Point>>{shape}, colour, cv::LINE_AA);
        return cv::Point((shape[0] + shape[shape.size() / 2]) / 2);
    };
    for (const auto& brow : kBrows) fill(brow, {30, 40, 60});
    for (const auto& eye : kEyes) {
        cv::circle(frame, fill(eye, {240, 243, 245}), length(0.55f), {30, 45, 70}, cv::FILLED,
                   cv::LINE_AA);
    }
    fill(kLips, {80, 82, 176});
    cv::GaussianBlur(frame, frame, {0, 0}, 1.0);
    return frame;
}

Mask greenMask() { return Mask(cv::Mat(64, 64, CV_8UC4, cv::Scalar(40, 220, 40, 255))); }

bool isGreen(const cv::Mat& frame, const cv::Point3f& at) {
    const cv::Vec3b p = frame.at<cv::Vec3b>(cvRound(at.y), cvRound(at.x));
    return p[1] > p[0] + 40 && p[1] > p[2] + 40;
}

// 255 where the picture is green.
cv::Mat greenParts(const cv::Mat& frame) {
    cv::Mat result(frame.size(), CV_8U);
    for (int y = 0; y < frame.rows; ++y) {
        for (int x = 0; x < frame.cols; ++x) {
            const cv::Point3f at(static_cast<float>(x), static_cast<float>(y), 0.0f);
            result.at<uchar>(y, x) = isGreen(frame, at) ? 255 : 0;
        }
    }
    return result;
}

// 255 inside of the outline.
cv::Mat inside(const FacePoints& points, const std::vector<int>& indices) {
    std::vector<cv::Point> shape;
    for (const int i : indices) {
        const cv::Point3f& p = points[static_cast<std::size_t>(i)];
        shape.emplace_back(cvRound(p.x), cvRound(p.y));
    }
    cv::Mat result(VideoEngine::kSize, CV_8U, cv::Scalar(0));
    cv::fillPoly(result, std::vector<std::vector<cv::Point>>{shape}, 255);
    return result;
}

// Green, with openings for the eyes and the mouth.
Mask openMask(MaskMaterial material = {}) {
    cv::Mat picture(1024, 1024, CV_8UC4, cv::Scalar(40, 220, 40, 255));
    for (const auto& indices : {kEyes[0], kEyes[1], kLips}) {
        std::vector<cv::Point> shape;
        for (const int i : indices) {
            shape.emplace_back(FaceMesh::get().texture[static_cast<std::size_t>(i)] * 1024.0f);
        }
        cv::fillPoly(picture, std::vector<std::vector<cv::Point>>{shape}, cv::Scalar::all(0));
    }
    return Mask(picture, material);
}

}  // namespace

TEST(FaceTracker, FindsAndFollowsAFace) {
    FaceTracker tracker(kModels);
    FacePoints found;
    for (const float turn : {0.0f, 0.15f, 0.3f, 0.45f}) {
        const FacePoints real = place({640.0f + turn * 200.0f, 360.0f}, 24.0f, turn);
        const cv::Mat frame = drawHead(real, 24.0f);
        for (int i = 0; i < 4; ++i) ASSERT_TRUE(tracker.track(frame, found)) << turn;
        const double eyes = cv::norm(real[263] - real[33]);
        double error = 0.0;
        for (std::size_t i = 0; i < real.size(); ++i) {
            error += std::hypot(real[i].x - found[i].x, real[i].y - found[i].y);
        }
        EXPECT_LT(error / static_cast<double>(real.size()), 0.1 * eyes) << turn;
    }
}

TEST(FaceTracker, FindsAFaceThatJumpedAndNoneWhereThereIsNone) {
    FaceTracker tracker(kModels);
    FacePoints found;
    ASSERT_TRUE(tracker.track(drawHead(place({300, 360}, 20, 0), 20), found));
    ASSERT_TRUE(tracker.track(drawHead(place({1000, 340}, 20, 0), 20), found));
    EXPECT_NEAR(found[1].x, 1000, 40);
    EXPECT_FALSE(tracker.track(cv::Mat(VideoEngine::kSize, CV_8UC3, kWall), found));
}

TEST(FaceTracker, FindsAFaceFarFromTheCamera) {
    for (const float x : {150.0f, 640.0f, 1130.0f}) {
        FaceTracker tracker(kModels);
        FacePoints found;
        ASSERT_TRUE(tracker.track(drawHead(place({x, 300}, 7, 0), 7), found)) << x;
        EXPECT_NEAR(found[1].x, x, 12);
    }
}

TEST(FaceTracker, ReportsMissingFiles) {
    EXPECT_THROW(FaceTracker(std::filesystem::path("nowhere")), std::runtime_error);
}

TEST(Mask, CoversTheFaceAndLeavesTheRest) {
    const FacePoints points = place({640, 360}, 24, 0.2f);
    const cv::Mat original = drawHead(points, 24);
    cv::Mat frame = original.clone();
    MaskPainter().paint(frame, points, greenMask());
    for (const std::size_t i : {4, 50, 280, 151, 199}) EXPECT_TRUE(isGreen(frame, points[i])) << i;
    EXPECT_EQ(cv::norm(frame.colRange(0, 300), original.colRange(0, 300), cv::NORM_INF), 0.0);
}

TEST(Mask, ShowsTheFaceWhereItIsTransparent) {
    cv::Mat picture(1024, 1024, CV_8UC4, cv::Scalar(40, 220, 40, 255));
    const cv::Point2f nose = FaceMesh::get().texture[4];
    cv::circle(picture, cv::Point(nose * 1024.0f), 90, cv::Scalar::all(0), cv::FILLED);
    const FacePoints points = place({640, 360}, 24, 0);
    cv::Mat frame = drawHead(points, 24);
    MaskPainter().paint(frame, points, Mask(picture));
    EXPECT_FALSE(isGreen(frame, points[4]));
    EXPECT_TRUE(isGreen(frame, points[151]));
}

TEST(Mask, TakesTheLightOfTheFace) {
    const FacePoints points = place({640, 360}, 24, 0);
    cv::Mat frame = drawHead(points, 24);
    // The right half of the picture is in the shade.
    cv::Mat shade = frame.colRange(640, 1280);
    shade *= 0.45;
    MaskPainter().paint(frame, points, greenMask());
    const auto brightness = [&](std::size_t i) {
        const cv::Rect around(cvRound(points[i].x) - 8, cvRound(points[i].y) - 8, 16, 16);
        return cv::mean(frame(around))[1];
    };
    EXPECT_GT(brightness(50), 1.4 * brightness(280));
}

TEST(Mask, StandsOffTheFace) {
    // Turned away, the far cheek is where the bare face would show first.
    for (const float turn : {-0.7f, 0.7f}) {
        const FacePoints points = place({640, 360}, 24, turn);
        cv::Mat bare(VideoEngine::kSize, CV_8U, cv::Scalar(0));
        for (const auto& t : FaceMesh::get().triangles) {
            bare |= inside(points, {t[0], t[1], t[2]});
        }
        cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
        MaskPainter().paint(frame, points, greenMask());
        cv::Mat wider;
        cv::dilate(bare, wider, cv::getStructuringElement(cv::MORPH_ELLIPSE, {5, 5}));
        const cv::Mat left = wider & ~greenParts(frame);
        // Of the outline two pixels wide, almost nothing is left.
        EXPECT_LT(cv::countNonZero(left), 0.15 * cv::countNonZero(wider - bare)) << turn;
        EXPECT_EQ(cv::countNonZero(bare & ~greenParts(frame)), 0) << turn;
    }
}

TEST(Mask, HidesItsFarSideBehindTheMouth) {
    for (const float turn : {-0.75f, -0.6f, 0.6f, 0.75f}) {
        const FacePoints points = place({640, 360}, 24, turn);
        cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
        MaskPainter().paint(frame, points, openMask());
        // The green in the middle of the open mouth, without its edges.
        cv::Mat mouth = inside(points, kLips);
        cv::erode(mouth, mouth, cv::getStructuringElement(cv::MORPH_ELLIPSE, {13, 13}));
        ASSERT_GT(cv::countNonZero(mouth), 100);
        EXPECT_EQ(cv::countNonZero(mouth & greenParts(frame)), 0) << turn;
    }
}

TEST(Mask, KeepsItsEyesOpenWhenThePersonBlinks) {
    const Mask mask = openMask();
    MaskPainter painter;
    drawn::Head head;
    const cv::Mat eyes =
        inside(drawn::place(head), kEyes[0]) | inside(drawn::place(head), kEyes[1]);
    const auto opening = [&] {
        cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
        painter.paint(frame, drawn::place(head), mask);
        return cv::countNonZero(eyes & ~greenParts(frame));
    };
    int open = 0;
    for (int i = 0; i < 10; ++i) open = opening();
    ASSERT_GT(open, 200);
    head.leftLid = head.rightLid = 1.0f;
    EXPECT_GT(opening(), 0.8 * open);
}

TEST(Mask, FollowsTheMouth) {
    const Mask mask = greenMask();
    MaskPainter painter;
    drawn::Head head;
    cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
    for (int i = 0; i < 5; ++i) painter.paint(frame, drawn::place(head), mask);
    head.jaw = 2.5f;
    frame.setTo(kWall);
    painter.paint(frame, drawn::place(head), mask);
    EXPECT_TRUE(isGreen(frame, drawn::place(head)[152]));
}

TEST(Mask, HoldsStillWhenThePointsAreNoisy) {
    const FacePoints points = place({640, 360}, 24, 0);
    const Mask mask = greenMask();
    MaskPainter painter;
    cv::RNG random(3);
    constexpr int kRows = 12;
    std::array<std::vector<double>, kRows> edges;
    for (int i = 0; i < 40; ++i) {
        FacePoints noisy = points;
        for (cv::Point3f& p : noisy) {
            p += cv::Point3f(static_cast<float>(random.gaussian(0.5)),
                             static_cast<float>(random.gaussian(0.5)),
                             static_cast<float>(random.gaussian(0.5)));
        }
        cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
        painter.paint(frame, noisy, mask);
        if (i < 10) continue;
        // Where the left edge is, between the pixels: beside the forehead and the eyes.
        for (std::size_t row = 0; row < edges.size(); ++row) {
            const cv::Mat line = frame.row(240 + static_cast<int>(row) * 8);
            const auto green = [&](int x) {
                const cv::Vec3b p = line.at<cv::Vec3b>(0, x);
                return p[1] - p[2];
            };
            for (int x = 1; x < line.cols; ++x) {
                if (green(x) < 60) continue;
                edges[row].push_back(x - static_cast<double>(green(x) - 60) /
                                             (green(x) - green(x - 1)));
                break;
            }
        }
    }
    double spread = 0.0;
    for (const auto& edge : edges) {
        cv::Scalar mean, deviation;
        cv::meanStdDev(edge, mean, deviation);
        spread += deviation[0] / kRows;
    }
    printf("edge moves by %.2f px\n", spread);
    EXPECT_LT(spread, 0.25);
}

TEST(Mask, ShowsFineDetailWithoutFlicker) {
    // Stripes finer than a pixel of the video turn into an even grey.
    cv::Mat picture(1024, 1024, CV_8UC4, cv::Scalar(20, 20, 20, 255));
    for (int x = 0; x < picture.cols; x += 4) {
        picture.colRange(x, x + 2).setTo(cv::Scalar(200, 200, 200, 255));
    }
    const FacePoints points = place({640, 360}, 12, 0);
    cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
    MaskPainter().paint(frame, points, Mask(picture, {0.0f, 0.0f, false}));
    const cv::Rect cheek(cvRound(points[50].x) - 8, cvRound(points[50].y) - 8, 16, 16);
    cv::Scalar mean, deviation;
    cv::meanStdDev(frame(cheek), mean, deviation);
    EXPECT_LT(deviation[1], 6.0);
}

TEST(Mask, KeepsItsFormInBrightLight) {
    const FacePoints points = place({640, 360}, 24, 0);
    cv::Mat frame = drawHead(points, 24) * 1.2;
    const Mask pale(cv::Mat(64, 64, CV_8UC4, cv::Scalar(225, 230, 235, 255)), {0.0f, 1.0f, false});
    MaskPainter().paint(frame, points, pale);
    cv::Mat face, white;
    frame.copyTo(face, inside(points, kFaceRim));
    cv::inRange(face, cv::Scalar::all(253), cv::Scalar::all(255), white);
    EXPECT_LT(cv::countNonZero(white), 0.01 * cv::countNonZero(inside(points, kFaceRim)));
}

TEST(Mask, HasHairsOnlyPastTheFace) {
    MaskMaterial furry;
    furry.fur = 1.0f;
    const FacePoints points = place({640, 360}, 24, 0);
    const auto paint = [&](const Mask& mask) {
        cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
        MaskPainter().paint(frame, points, mask);
        return greenParts(frame);
    };
    const cv::Mat hairy =
        paint(Mask(cv::Mat(64, 64, CV_8UC4, cv::Scalar(40, 220, 40, 255)), furry));
    const cv::Mat smooth = paint(greenMask());
    EXPECT_LT(cv::countNonZero(hairy), 0.99 * cv::countNonZero(smooth));
    EXPECT_EQ(cv::countNonZero(inside(points, kFaceRim) & ~hairy), 0);
}

TEST(Mask, SurvivesFacesAtTheEdge) {
    const Mask mask = greenMask();
    MaskPainter painter;
    for (const cv::Point2f middle : {cv::Point2f(0, 0), {1280, 720}, {-900, 300}, {640, 5000}}) {
        for (const float scale : {0.01f, 3.0f, 24.0f, 400.0f}) {
            cv::Mat frame(VideoEngine::kSize, CV_8UC3, kWall);
            EXPECT_NO_THROW(painter.paint(frame, place(middle, scale, 0.4f), mask));
        }
    }
}

TEST(FaceMasker, NeverShowsAPictureWithoutTheMask) {
    FaceMasker masker(kModels);
    const Mask mask = greenMask();
    const FacePoints points = place({640, 360}, 24, 0);

    // Fine stripes are gone when the picture is hidden.
    cv::Mat stripes(VideoEngine::kSize, CV_8UC3, kWall);
    for (int x = 0; x < stripes.cols; x += 8)
        stripes.colRange(x, x + 4).setTo(cv::Scalar::all(255));
    const auto contrast = [](const cv::Mat& frame) {
        return cv::norm(frame.col(200), frame.col(204), cv::NORM_INF);
    };
    ASSERT_GT(contrast(stripes), 100.0);
    cv::Mat frame = stripes.clone();
    masker.apply(frame, mask);
    EXPECT_LT(contrast(frame), 8.0);

    frame = drawHead(points, 24);
    masker.apply(frame, mask);
    EXPECT_TRUE(isGreen(frame, points[4]));

    // For a moment the mask stays where it was, then the picture is hidden again.
    frame = stripes.clone();
    masker.apply(frame, mask);
    EXPECT_TRUE(isGreen(frame, points[4]));
    for (int i = 0; i < 10; ++i) {
        frame = stripes.clone();
        masker.apply(frame, mask);
    }
    EXPECT_FALSE(isGreen(frame, points[4]));
    EXPECT_LT(contrast(frame), 8.0);
}

TEST(FaceMasker, IsFastEnoughFor30Fps) {
    FaceMasker masker(kModels);
    const Mask mask = greenMask();
    const cv::Mat original = drawHead(place({640, 360}, 24, 0.2f), 24);
    double best = 1e9;
    for (int i = 0; i < 20; ++i) {
        cv::Mat frame = original.clone();
        const auto begin = std::chrono::steady_clock::now();
        masker.apply(frame, mask);
        const std::chrono::duration<double, std::milli> t =
            std::chrono::steady_clock::now() - begin;
        best = std::min(best, t.count());
    }
    printf("mask: %.1f ms\n", best);
    EXPECT_LT(best, 33.0);
}

TEST(Mask, IsFastEnoughCloseToTheCamera) {
    MaskPainter painter;
    const Mask mask = greenMask();
    const FacePoints points = place({640, 360}, 26, 0.2f);
    const cv::Mat original = drawHead(points, 26);
    double best = 1e9;
    for (int i = 0; i < 30; ++i) {
        cv::Mat frame = original.clone();
        const auto begin = std::chrono::steady_clock::now();
        painter.paint(frame, points, mask);
        const std::chrono::duration<double, std::milli> t =
            std::chrono::steady_clock::now() - begin;
        best = std::min(best, t.count());
    }
    printf("painting: %.1f ms\n", best);
    EXPECT_LT(best, 25.0);
}

TEST(VideoEngine, StopsWhenItsStepFails) {
    VideoEngine engine;
    engine.setStep([](cv::Mat&) { throw std::runtime_error("no mask"); });
    engine.start([] { return createTestPattern({640, 480}, 30); }, {});
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    cv::Mat frame;
    EXPECT_FALSE(engine.takePreview(frame));
    EXPECT_EQ(engine.status().error, "no mask");
}
