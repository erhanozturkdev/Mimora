#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <opencv2/imgproc.hpp>
#include <utility>
#include <vector>

#include "face/face_mesh.h"

// A shaded head that can turn, close its eyes and open its mouth, so that no picture of a real
// person is needed.
namespace mimora::drawn {

inline const cv::Size kSize{1280, 720};
inline const cv::Scalar kWall(112, 104, 96);

struct Head {
    cv::Matx33f rotation = cv::Matx33f::eye();  // in model space, see avatar.h
    cv::Point2f middle{640.0f, 360.0f};
    float scale = 24.0f;    // pixels per centimetre
    float distance = 0.0f;  // centimetres from the camera; 0: seen from very far away
    float leftLid = 0.0f;   // 1 is closed; left is the person's
    float rightLid = 0.0f;
    float jaw = 0.0f;  // centimetres
};

// Degrees; positive turns to the person's left, down, and clockwise for the camera.
inline cv::Matx33f turned(float yaw, float pitch = 0.0f, float roll = 0.0f) {
    constexpr float kDegree = 0.01745329f;
    const float a = yaw * kDegree, b = pitch * kDegree, c = roll * -kDegree;
    const cv::Matx33f y(std::cos(a), 0, std::sin(a), 0, 1, 0, -std::sin(a), 0, std::cos(a));
    const cv::Matx33f x(1, 0, 0, 0, std::cos(b), -std::sin(b), 0, std::sin(b), std::cos(b));
    const cv::Matx33f z(std::cos(c), -std::sin(c), 0, std::sin(c), std::cos(c), 0, 0, 0, 1);
    return z * y * x;
}

inline float degreesBetween(const cv::Matx33f& a, const cv::Matx33f& b) {
    // Unlike the trace this is exact for small angles.
    const double half = std::min(1.0, cv::norm(a - b) / std::sqrt(8.0));
    return static_cast<float>(2.0 * std::asin(half) * 57.29578);
}

inline FacePoints place(const Head& head) {
    FacePoints points = FaceMesh::get().shape;
    const std::vector<int> upper[2] = {{246, 161, 160, 159, 158, 157, 173},
                                       {466, 388, 387, 386, 385, 384, 398}};
    const std::vector<int> lower[2] = {{7, 163, 144, 145, 153, 154, 155},
                                       {249, 390, 373, 374, 380, 381, 382}};
    const auto at = [&](int i) -> cv::Point3f& { return points[static_cast<std::size_t>(i)]; };
    for (std::size_t eye = 0; eye < 2; ++eye) {
        const float lid = eye == 0 ? head.rightLid : head.leftLid;
        for (std::size_t i = 0; i < upper[eye].size(); ++i) {
            at(upper[eye][i]) += (at(lower[eye][i]) - at(upper[eye][i])) * lid;
        }
    }
    const std::vector<int> lowerLip = {17,  84,  181, 91,  314, 405, 321, 14,  87, 178,
                                       88,  317, 402, 318, 15,  16,  85,  180, 90, 315,
                                       404, 320, 86,  179, 89,  316, 403, 319};
    const float below = at(17).y;
    std::vector<float> drop(points.size(), 0.0f);
    for (std::size_t i = 0; i < points.size(); ++i) {
        drop[i] = std::clamp((points[i].y - below) / 1.5f, 0.0f, 1.0f) *
                  std::clamp(1.6f - std::abs(points[i].x) / 5.0f, 0.0f, 1.0f);
    }
    for (const int i : lowerLip) drop[static_cast<std::size_t>(i)] = 1.0f;
    for (std::size_t i = 0; i < points.size(); ++i) points[i].y += drop[i] * head.jaw;

    const cv::Matx33f flip = cv::Matx33f::diag({1.0f, -1.0f, -1.0f});
    const cv::Matx33f rotation = flip * head.rotation * flip;
    for (cv::Point3f& p : points) {
        p = rotation * p;
        const float near = head.distance > 0.0f ? head.distance / (head.distance + p.z) : 1.0f;
        p = {head.middle.x + p.x * near * head.scale, head.middle.y + p.y * near * head.scale,
             p.z * head.scale};
    }
    return points;
}

inline cv::Mat draw(const Head& head) {
    const FacePoints points = place(head);
    cv::Mat frame(kSize, CV_8UC3, kWall);
    const auto length = [&](float cm) { return cvRound(cm * head.scale); };
    const auto at = [&](int i) {
        const cv::Point3f& p = points[static_cast<std::size_t>(i)];
        return cv::Point(cvRound(p.x), cvRound(p.y));
    };
    const cv::Point middle = (at(10) + at(152)) / 2;
    const float roll = std::atan2(head.rotation(1, 0), head.rotation(0, 0)) * -57.29578f;
    cv::rectangle(frame, cv::Rect(middle.x - length(3.5f), middle.y + length(5), length(7), 400),
                  {105, 125, 170}, cv::FILLED);
    cv::ellipse(frame, middle - cv::Point(0, length(1.5f)), {length(9.0f), length(11.5f)}, roll, 0,
                360, {28, 32, 45}, cv::FILLED);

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
            corners.push_back(at(i));
            p.emplace_back(points[static_cast<std::size_t>(i)]);
        }
        cv::Vec3f n = (p[1] - p[0]).cross(p[2] - p[0]);
        n *= 1.0f / std::max(1e-6f, static_cast<float>(cv::norm(n)));
        const double light = 0.5 + 0.5 * std::max(0.0f, n.dot({-0.3f, -0.45f, -0.84f}));
        cv::fillConvexPoly(frame, corners, cv::Scalar(138, 164, 214) * light);
    }
    const auto outline = [&](const std::vector<int>& indices) {
        std::vector<cv::Point> shape;
        for (const int i : indices) shape.push_back(at(i));
        return std::vector<std::vector<cv::Point>>{shape};
    };
    for (const auto& brow : kBrows) {
        cv::fillPoly(frame, outline(brow), {30, 40, 60}, cv::LINE_AA);
    }
    for (std::size_t eye = 0; eye < 2; ++eye) {
        const auto rim = outline(kEyes[eye]);
        cv::Mat ball(kSize, CV_8UC3, cv::Scalar(240, 243, 245));
        const cv::Point iris = (rim[0][0] + rim[0][8]) / 2;
        cv::circle(ball, iris, length(0.55f), {30, 45, 70}, cv::FILLED, cv::LINE_AA);
        cv::Mat open(kSize, CV_8U, cv::Scalar(0));
        const float lid = eye == 0 ? head.rightLid : head.leftLid;
        if (lid < 0.95f) cv::fillPoly(open, rim, 255);
        ball.copyTo(frame, open);
        cv::polylines(frame, rim, true, {50, 60, 90}, std::max(1, length(0.08f)), cv::LINE_AA);
    }
    cv::fillPoly(frame, outline(kLips), {80, 82, 176}, cv::LINE_AA);
    if (head.jaw > 0.0f) {
        cv::fillPoly(frame, outline({78,  191, 80,  81,  82,  13, 312, 311, 310, 415,
                                     308, 324, 318, 402, 317, 14, 87,  178, 88,  95}),
                     {25, 20, 45}, cv::LINE_AA);
    }
    cv::GaussianBlur(frame, frame, {0, 0}, 1.0);
    return frame;
}

}  // namespace mimora::drawn
