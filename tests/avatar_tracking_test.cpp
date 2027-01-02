#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <random>
#include <stdexcept>
#include <vector>

#include "avatar/expression_tracker.h"
#include "avatar/liveliness.h"
#include "avatar/rotation_filter.h"
#include "drawn_head.h"
#include "face/face_tracker.h"

using namespace mimora;
using drawn::degreesBetween;
using drawn::Head;
using drawn::turned;

namespace {

const std::filesystem::path kModels = std::filesystem::path(MIMORA_ASSETS) / "face";
constexpr double kFrame = 1.0 / 30.0;

// Shows the same picture until the filters have settled.
AvatarPose hold(ExpressionTracker& tracker, const cv::Mat& frame, double& time, int frames = 20) {
    AvatarPose pose;
    for (int i = 0; i < frames; ++i, time += kFrame) {
        EXPECT_TRUE(tracker.track(frame, time, pose));
    }
    return pose;
}

Head headAt(const cv::Matx33f& rotation, float distance = 0.0f) {
    Head head;
    head.rotation = rotation;
    head.distance = distance;
    if (distance > 0.0f) head.scale = 360.0f / std::tan(kCameraView / 2.0f) / distance;
    return head;
}

float distanceBetween(const AvatarPose& a, const AvatarPose& b) {
    float most = static_cast<float>(cv::norm(a.position - b.position));
    for (std::size_t i = 0; i < kBlendshapeCount; ++i) {
        most = std::max(most, std::abs(a.weights.values()[i] - b.weights.values()[i]));
    }
    return std::max(most, degreesBetween(a.rotation, b.rotation) / 57.3f);
}

}  // namespace

TEST(PlaceHead, FindsTheTurnAndPlaceOfKnownPoints) {
    for (const float distance : {40.0f, 65.0f, 120.0f}) {
        for (const cv::Point2f middle : {cv::Point2f(640, 360), {300, 200}, {1000, 500}}) {
            for (const cv::Matx33f& r : {turned(0), turned(30, 10, -20), turned(-40, -20, 15)}) {
                Head head = headAt(r, distance);
                head.middle = middle;
                // Away from the middle of the picture the head has to be drawn along its ray.
                const float focal = head.scale * distance;
                const cv::Vec3f centre((middle.x - 640) / head.scale, (middle.y - 360) / head.scale,
                                       distance);
                const cv::Matx33f flip = cv::Matx33f::diag({1.0f, -1.0f, -1.0f});
                FacePoints points;
                for (const cv::Point3f& s : FaceMesh::get().shape) {
                    const cv::Vec3f p = flip * r * flip * cv::Vec3f(s) + centre;
                    points.emplace_back(640 + p[0] / p[2] * focal, 360 + p[1] / p[2] * focal,
                                        (p[2] - distance) * head.scale);
                }
                const HeadPlace found = placeHead(points, drawn::kSize);
                EXPECT_LT(degreesBetween(found.rotation, r), 0.2f);
                const cv::Vec3f want =
                    flip * (centre + flip * r * flip * cv::Vec3f(0, -2.6f, 1)) * (1 / 24.0f) +
                    cv::Vec3f(0, 0, kRestDistance);
                EXPECT_LT(cv::norm(found.position - want), 0.02);
            }
        }
    }
}

// PlaceHead is exact, so the error here is that of the points: the network was made for people, and
// it takes the drawing for a face that is up to half a centimetre different.
TEST(ExpressionTracker, MeasuresTheTurnOfTheHead) {
    ExpressionTracker tracker(kModels);
    double time = 0.0, total = 0.0;
    int count = 0;
    for (const cv::Vec3f angles : {cv::Vec3f(0, 0, 0),
                                   {15, 0, 0},
                                   {-15, 0, 0},
                                   {30, 0, 0},
                                   {-30, 0, 0},
                                   {45, 0, 0},
                                   {-45, 0, 0},
                                   {0, 15, 0},
                                   {0, -15, 0},
                                   {0, 25, 0},
                                   {0, -25, 0},
                                   {0, 0, 20},
                                   {0, 0, -20},
                                   {0, 0, 40},
                                   {20, 10, 15},
                                   {-25, -10, -10}}) {
        const cv::Matx33f real = turned(angles[0], angles[1], angles[2]);
        tracker.reset();
        const cv::Matx33f found = hold(tracker, drawn::draw(headAt(real, 65)), time, 8).rotation;
        const float error = degreesBetween(found, real);
        printf("yaw %3.0f pitch %3.0f roll %3.0f: off by %4.1f degrees\n", angles[0], angles[1],
               angles[2], error);
        // The sides, seen plainly.
        if (angles[0] != 0) EXPECT_GT(found(0, 2) * angles[0], 0.0f);
        if (std::abs(angles[0]) > 40) continue;  // hardly a face any more in this drawing
        EXPECT_LT(error, 16.0f);
        total += error;
        ++count;
    }
    printf("mean up to 30 degrees: %.1f degrees\n", total / count);
    EXPECT_LT(total / count, 9.0);
}

TEST(ExpressionTracker, MeasuresThePlaceOfTheHead) {
    ExpressionTracker tracker(kModels);
    double time = 0.0;
    const cv::Vec3f middle = hold(tracker, drawn::draw(headAt(turned(0), 65)), time).position;
    EXPECT_NEAR(middle[0], 0.0f, 0.05f);
    EXPECT_NEAR(middle[2], kRestDistance - 65.0f / 24.0f, 0.3f);
    Head head = headAt(turned(0), 65);
    head.middle = {900, 260};
    tracker.reset();
    const cv::Vec3f aside = hold(tracker, drawn::draw(head), time).position;
    EXPECT_NEAR(aside[0] - middle[0], 260 / head.scale / 24, 0.1f);
    EXPECT_NEAR(aside[1] - middle[1], 100 / head.scale / 24, 0.1f);
    tracker.reset();
    const cv::Vec3f far = hold(tracker, drawn::draw(headAt(turned(0), 100)), time).position;
    EXPECT_NEAR(far[2] - middle[2], -35.0f / 24.0f, 0.4f);
}

TEST(ExpressionTracker, SeesLidsAndJaw) {
    ExpressionTracker tracker(kModels);
    double time = 0.0;
    Head head;
    const AvatarPose rest = hold(tracker, drawn::draw(head), time, 40);
    for (const float weight : rest.weights.values()) EXPECT_LT(weight, 0.1f);

    const auto show = [&](const char* what, const AvatarPose& pose) {
        printf("%s: blink %.2f left %.2f right, jaw %.2f\n", what,
               pose.weights[Blendshape::EyeBlinkLeft], pose.weights[Blendshape::EyeBlinkRight],
               pose.weights[Blendshape::JawOpen]);
        return pose.weights;
    };
    head.leftLid = head.rightLid = 1.0f;
    BlendshapeWeights w = show("both eyes shut", hold(tracker, drawn::draw(head), time));
    EXPECT_GT(w[Blendshape::EyeBlinkLeft], 0.4f);
    EXPECT_GT(w[Blendshape::EyeBlinkRight], 0.4f);
    EXPECT_LT(w[Blendshape::JawOpen], 0.15f);

    head.rightLid = 0.0f;
    w = show("left eye shut", hold(tracker, drawn::draw(head), time));
    EXPECT_GT(w[Blendshape::EyeBlinkLeft], w[Blendshape::EyeBlinkRight] + 0.1f);
    head.leftLid = 0.0f;
    head.rightLid = 1.0f;
    w = show("right eye shut", hold(tracker, drawn::draw(head), time));
    EXPECT_GT(w[Blendshape::EyeBlinkRight], w[Blendshape::EyeBlinkLeft] + 0.1f);

    head.rightLid = 0.0f;
    float before = 0.0f;
    for (const float jaw : {1.0f, 2.0f, 3.0f}) {
        head.jaw = jaw;
        w = show("jaw", hold(tracker, drawn::draw(head), time));
        EXPECT_GE(w[Blendshape::JawOpen], before - 0.05f);
        before = w[Blendshape::JawOpen];
    }
    EXPECT_GT(before, 0.5f);
}

TEST(ExpressionTracker, TakesANewRestOnRequest) {
    ExpressionTracker tracker(kModels);
    double time = 0.0;
    hold(tracker, drawn::draw(Head{}), time, 40);
    Head head;
    head.jaw = 1.5f;
    const cv::Mat frame = drawn::draw(head);
    const float open = hold(tracker, frame, time).weights[Blendshape::JawOpen];
    EXPECT_GT(open, 0.2f);
    tracker.reset();  // keeps the rest
    EXPECT_NEAR(hold(tracker, frame, time).weights[Blendshape::JawOpen], open, 0.1f);
    tracker.calibrate();
    EXPECT_LT(hold(tracker, frame, time, 40).weights[Blendshape::JawOpen], 0.1f);
}

TEST(ExpressionTracker, LeavesThePoseAloneWithoutAFace) {
    ExpressionTracker tracker(kModels);
    AvatarPose pose;
    pose.position = {1, 2, 3};
    EXPECT_FALSE(tracker.track(cv::Mat(drawn::kSize, CV_8UC3, drawn::kWall), 0.0, pose));
    EXPECT_FALSE(tracker.seesEyes());
    EXPECT_EQ(pose.position, cv::Vec3f(1, 2, 3));
    EXPECT_TRUE(tracker.track(drawn::draw(Head{}), kFrame, pose));
    EXPECT_TRUE(tracker.seesEyes());
    EXPECT_THROW(ExpressionTracker(std::filesystem::path("nowhere")), std::runtime_error);
}

TEST(ExpressionTracker, HoldsAStillFaceStill) {
    ExpressionTracker tracker(kModels);
    double time = 0.0;
    const cv::Mat clean = drawn::draw(headAt(turned(10, 5), 65));
    cv::RNG noise(1);
    std::vector<AvatarPose> poses;
    for (int i = 0; i < 90; ++i, time += kFrame) {
        cv::Mat grain(clean.size(), CV_16SC3), frame;
        noise.fill(grain, cv::RNG::NORMAL, 0, 6);
        cv::add(clean, grain, frame, cv::noArray(), CV_8U);
        AvatarPose pose;
        ASSERT_TRUE(tracker.track(frame, time, pose));
        if (i >= 45) poses.push_back(pose);
    }
    float turn = 0.0f, weight = 0.0f, step = 0.0f;
    for (std::size_t i = 1; i < poses.size(); ++i) {
        turn = std::max(turn, degreesBetween(poses[i].rotation, poses[i - 1].rotation));
        step =
            std::max(step, static_cast<float>(cv::norm(poses[i].position - poses[i - 1].position)));
        for (std::size_t k = 0; k < kBlendshapeCount; ++k) {
            weight = std::max(
                weight, std::abs(poses[i].weights.values()[k] - poses[i - 1].weights.values()[k]));
        }
    }
    printf("largest step of a still face: %.2f degrees, %.3f of a weight, %.4f heads\n", turn,
           weight, step);
    EXPECT_LT(turn, 0.3f);
    EXPECT_LT(weight, 0.04f);
    EXPECT_LT(step, 0.01f);
}

TEST(ExpressionTracker, FollowsABlinkWithinAFrame) {
    ExpressionTracker tracker(kModels);
    double time = 0.0;
    Head head;
    hold(tracker, drawn::draw(head), time, 40);
    std::vector<float> seen;
    for (const float lid : {0.33f, 0.67f, 1.0f, 1.0f, 0.75f, 0.5f, 0.25f, 0.0f, 0.0f, 0.0f}) {
        head.leftLid = head.rightLid = lid;
        AvatarPose pose;
        ASSERT_TRUE(tracker.track(drawn::draw(head), time, pose));
        time += kFrame;
        seen.push_back(pose.weights[Blendshape::EyeBlinkLeft]);
        printf("%.2f ", seen.back());
    }
    head.leftLid = head.rightLid = 1.0f;
    const float shut = hold(tracker, drawn::draw(head), time).weights[Blendshape::EyeBlinkLeft];
    printf("| held shut %.2f\n", shut);
    EXPECT_GT(*std::max_element(seen.begin(), seen.end()), 0.85f * shut);
    EXPECT_LT(seen.back(), 0.25f * shut);
}

TEST(ExpressionTracker, IsFastEnough) {
    ExpressionTracker tracker(kModels);
    const cv::Mat frame = drawn::draw(headAt(turned(10), 65));
    std::vector<double> times;
    AvatarPose pose;
    for (int i = 0; i < 60; ++i) {
        const auto begin = std::chrono::steady_clock::now();
        ASSERT_TRUE(tracker.track(frame, i * kFrame, pose));
        const std::chrono::duration<double, std::milli> t =
            std::chrono::steady_clock::now() - begin;
        times.push_back(t.count());
    }
    std::sort(times.begin(), times.end());
    printf("tracking: best %.1f ms, median %.1f ms\n", times.front(), times[times.size() / 2]);
    EXPECT_LT(times.front(), 25.0);
}

TEST(FaceTracker, GivesTheIrisesWithoutChangingTheRest) {
    FaceTracker plain(kModels), extended(kModels);
    FacePoints points, same, exact;
    for (const float yaw : {0.0f, 5.0f, 5.5f}) {
        const cv::Mat frame = drawn::draw(headAt(turned(yaw)));
        ASSERT_TRUE(plain.track(frame, points));
        ASSERT_TRUE(extended.track(frame, same, &exact));
        EXPECT_EQ(points, same);
    }
    ASSERT_EQ(exact.size(), FaceTracker::kAllPoints);
    // The iris lies between the corners of its eye.
    for (const auto& [iris, outer, inner] : {std::array{468, 33, 133}, {473, 263, 362}}) {
        const auto at = [&](int i) { return exact[static_cast<std::size_t>(i)]; };
        const cv::Point3f eye = (at(outer) + at(inner)) * 0.5f;
        const double width = cv::norm(at(outer) - at(inner));
        EXPECT_LT(std::hypot(at(iris).x - eye.x, at(iris).y - eye.y), 0.35 * width);
    }
}

TEST(RotationFilter, StaysSteadyAndKeepsUp) {
    RotationFilter filter({0.7f, 6.0f, 3.0f});
    std::mt19937 generator(1);
    std::normal_distribution<float> noise(0.0f, 0.4f);
    double raw = 0.0, left = 0.0;
    for (int i = 0; i < 300; ++i) {
        const cv::Matx33f r = turned(noise(generator), noise(generator), noise(generator));
        const cv::Matx33f f = filter(r, 1.0f / 30.0f);
        if (i < 30) continue;
        raw += std::pow(degreesBetween(r, turned(0)), 2);
        left += std::pow(degreesBetween(f, turned(0)), 2);
    }
    printf("trembling left: %.0f%%\n", 100.0 * std::sqrt(left / raw));
    EXPECT_LT(left, 0.3 * raw);

    // All the way round at 90 degrees a second, through every angle where numbers wrap.
    filter.reset();
    float late = 0.0f;
    for (int i = 0; i < 240; ++i) {
        const cv::Matx33f r = turned(static_cast<float>(i) * 3.0f, 20, 10);
        const cv::Matx33f f = filter(r, 1.0f / 30.0f);
        EXPECT_NEAR(cv::determinant(f), 1.0, 1e-4);
        if (i > 15) late = std::max(late, degreesBetween(r, f));
    }
    printf("late by %.1f degrees, %.0f ms\n", late, late / 90.0f * 1000.0f);
    EXPECT_LT(late, 3.0f);
}

TEST(Liveliness, IsTheSameForTheSameSeed) {
    Liveliness a(7), b(7), c(8);
    float same = 0.0f, other = 0.0f;
    for (int i = 0; i < 600; ++i) {
        AvatarPose x, y, z;
        a.apply(5.0 + i * kFrame, false, false, x);
        b.apply(5.0 + i * kFrame, false, false, y);
        c.apply(5.0 + i * kFrame, false, false, z);
        same = std::max(same, distanceBetween(x, y));
        other = std::max(other, distanceBetween(x, z));
    }
    EXPECT_EQ(same, 0.0f);
    EXPECT_GT(other, 0.5f);
}

TEST(Liveliness, BlinksOnlyWhenTheEyesAreNotSeen) {
    Liveliness lively;
    const auto blinks = [&](double from, bool face, bool eyes) {
        int count = 0;
        bool shut = true;  // one that has begun may end
        for (int i = 0; i < 1800; ++i) {
            AvatarPose pose;
            lively.apply(from + i * kFrame, face, eyes, pose);
            const bool now = pose.weights[Blendshape::EyeBlinkLeft] > 0.5f;
            count += now && !shut;
            shut = now;
            for (const float w : pose.weights.values()) EXPECT_TRUE(w >= 0.0f && w <= 1.0f);
        }
        return count;
    };
    EXPECT_EQ(blinks(0, true, true), 0);
    const int hidden = blinks(60, true, false), gone = blinks(120, false, false);
    printf("blinks a minute: %d with hidden eyes, %d without a face\n", hidden, gone);
    EXPECT_GE(hidden, 8);
    EXPECT_LE(hidden, 30);
    EXPECT_GE(gone, 8);
    EXPECT_LE(gone, 30);
    EXPECT_EQ(blinks(180, true, true), 0);
}

TEST(Liveliness, LeavesATrackedFaceNearlyAsItIs) {
    Liveliness lively;
    AvatarPose tracked;
    tracked.rotation = turned(20, 5);
    tracked.position = {0.2f, 0.1f, 0.0f};
    tracked.weights[Blendshape::JawOpen] = 0.6f;
    for (int i = 0; i < 300; ++i) {
        AvatarPose pose = tracked;
        lively.apply(i * kFrame, true, true, pose);
        EXPECT_EQ(pose.weights[Blendshape::JawOpen], 0.6f);
        EXPECT_LT(distanceBetween(pose, tracked), 0.05f);
    }
}

TEST(Liveliness, EasesToRestAndBack) {
    Liveliness lively;
    AvatarPose tracked, before;
    tracked.rotation = turned(35, 10);
    tracked.position = {0.5f, 0.2f, 0.3f};
    tracked.weights[Blendshape::JawOpen] = 0.8f;
    float step = 0.0f;
    for (int i = 0; i < 180; ++i) {
        const bool face = i < 30 || i >= 120;
        AvatarPose pose;
        if (face) pose = tracked;
        lively.apply(i * kFrame, face, true, pose);
        if (i > 0)
            step = std::max(step, std::abs(pose.weights[Blendshape::JawOpen] -
                                           before.weights[Blendshape::JawOpen]));
        if (i > 0) step = std::max(step, degreesBetween(pose.rotation, before.rotation) / 57.3f);
        if (i == 119) {
            EXPECT_LT(pose.weights[Blendshape::JawOpen], 0.01f);
            EXPECT_LT(degreesBetween(pose.rotation, turned(0)), 2.0f);
            EXPECT_LT(cv::norm(pose.position), 0.02);
        }
        if (i == 150) EXPECT_LT(degreesBetween(pose.rotation, tracked.rotation), 1.0f);
        before = pose;
    }
    printf("largest step when the face goes or comes: %.2f\n", step);
    EXPECT_LT(step, 0.25f);
}
