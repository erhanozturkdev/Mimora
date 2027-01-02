#include "face/mask.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <opencv2/imgproc.hpp>
#include <type_traits>

namespace mimora {
namespace {

constexpr int kPictureSize = 1024;
constexpr int kLongestGap = 5;   // frames the mask stays without a face
constexpr int kLightCells = 40;  // the light is measured on a grid this fine across the face

// The rim of the net lies a little inside the face, so the mask goes on past it.
constexpr float kBeyondTop = 0.13f;
constexpr float kBeyondSide = 0.035f;
constexpr float kBeyondChin = 0.06f;

// In centimetres on an average face.
constexpr float kLift = 0.4f;       // from the skin to the outside of the mask, at its edge
constexpr float kLiftLow = 0.15f;   // at the nose, which would grow too broad, and the lips
constexpr float kThickness = 0.3f;  // of the material at its edges
constexpr float kInside = 0.2f;     // of the same at the openings

cv::Vec3f vec(const cv::Point3f& p) { return {p.x, p.y, p.z}; }
cv::Vec3f unit(const cv::Vec3f& v) {
    return v * (1.0f / std::max(1e-6f, static_cast<float>(cv::norm(v))));
}

cv::Point3f point(const cv::Vec3f& v) { return {v[0], v[1], v[2]}; }
cv::Point3f unit(const cv::Point3f& p) {
    return p * (1.0f / std::sqrt(std::max(1e-12f, p.dot(p))));
}
float smoothstep(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Much smaller, for what is blurred anyway. A few of the pixels speak for the rest.
cv::Mat shrink(const cv::Mat& picture, cv::Size size) {
    constexpr int kEach = 4;
    cv::Mat few, result;
    if (picture.cols > kEach * size.width && picture.rows > kEach * size.height) {
        cv::resize(picture, few, size * kEach, 0, 0, cv::INTER_NEAREST);
    } else {
        few = picture;
    }
    cv::resize(few, result, size, 0, 0, cv::INTER_AREA);
    return result;
}

struct Surface {
    FacePoints points;
    std::vector<cv::Point2f> texture;
    std::vector<cv::Vec3f> normals;
    std::vector<float> open;  // how much light reaches a point: less in a hollow, 0 to 1
    std::vector<std::array<int, 3>> triangles;
    std::size_t brim = 0;  // the first triangle past the rim of the net
    std::size_t side = 0;  // the first triangle of the outer edge
    float centimetre = 1.0f;
};

// A place in the mask picture, moved towards the middle. The picture ends at the rim and has to
// reach the ring around it, and its soft edge is left out.
cv::Point2f inwards(cv::Point2f p, float scale) {
    const cv::Point2f middle(0.5f, 0.53f);
    return middle + (p - middle) * scale;
}

void findNormals(Surface& s) {
    s.normals.assign(s.points.size(), {});
    for (const auto& t : s.triangles) {
        const auto corner = [&](std::size_t i) {
            return vec(s.points[static_cast<std::size_t>(t[i])]);
        };
        const cv::Vec3f normal = (corner(1) - corner(0)).cross(corner(2) - corner(0));
        for (const int i : t) s.normals[static_cast<std::size_t>(i)] += normal;
    }
    for (cv::Vec3f& n : s.normals) n = unit(n);
}

// The middle between each value and those of its neighbours, some times over.
template <typename T>
void smoothOver(const std::vector<std::array<int, 3>>& triangles, std::vector<T>& values,
                int times) {
    for (int turn = 0; turn < times; ++turn) {
        std::vector<T> sum(values.size(), T{});
        std::vector<float> count(values.size(), 0.0f);
        for (const auto& t : triangles) {
            const T all = values[static_cast<std::size_t>(t[0])] +
                          values[static_cast<std::size_t>(t[1])] +
                          values[static_cast<std::size_t>(t[2])];
            for (const int i : t) {
                sum[static_cast<std::size_t>(i)] += all;
                count[static_cast<std::size_t>(i)] += 3.0f;
            }
        }
        for (std::size_t i = 0; i < values.size(); ++i) {
            if (count[i] > 0.0f) values[i] = sum[i] * (1.0f / count[i]);
        }
    }
}

// A point with its neighbours in front of it lies in a hollow, such as beside the nose.
void findHollows(Surface& s) {
    std::vector<cv::Vec3f> level;
    for (const cv::Point3f& p : s.points) level.push_back(vec(p));
    smoothOver(FaceMesh::get().triangles, level, 5);
    s.open.assign(s.points.size(), 1.0f);
    for (std::size_t i = 0; i < FaceMesh::kPoints; ++i) {
        const float depth = (level[i] - vec(s.points[i])).dot(s.normals[i]) / s.centimetre;
        s.open[i] = 1.0f - std::clamp(depth * 1.2f, -0.05f, 0.4f);
    }
    for (const int i : kFaceRim) s.open[static_cast<std::size_t>(i)] = 1.0f;
    smoothOver(FaceMesh::get().triangles, s.open, 2);
}

Surface makeSurface(const FacePoints& face) {
    const FaceMesh& mesh = FaceMesh::get();
    Surface s;
    s.points = face;
    s.texture = mesh.texture;
    s.triangles = mesh.triangles;

    // One more ring of points around the rim. The forehead bends back there.
    const cv::Vec3f top = vec(face[10]), chin = vec(face[152]);
    const cv::Vec3f middle = (top + chin) * 0.5f;
    const cv::Vec3f up = unit(top - chin);
    const cv::Vec3f back = unit((vec(face[454]) - vec(face[234])).cross(chin - top));
    s.centimetre = static_cast<float>(cv::norm(top - chin) /
                                      cv::norm(vec(mesh.shape[10]) - vec(mesh.shape[152])));
    s.brim = s.triangles.size();
    const auto rim = static_cast<int>(kFaceRim.size());
    const int first = static_cast<int>(FaceMesh::kPoints);
    for (int i = 0; i < rim; ++i) {
        const auto at = static_cast<std::size_t>(kFaceRim[static_cast<std::size_t>(i)]);
        const cv::Vec3f out = vec(face[at]) - middle;
        const float height = unit(out).dot(up);
        const float beyond = height > 0.0f
                                 ? kBeyondSide + (kBeyondTop - kBeyondSide) * height * height
                                 : kBeyondSide + (kBeyondChin - kBeyondSide) * height * height;
        const float bend = std::max(0.0f, height) * 0.6f * beyond;
        s.points.push_back(point(vec(face[at]) + out * beyond +
                                 back * (bend * static_cast<float>(cv::norm(out)))));
        s.texture[at] = inwards(mesh.texture[at], 0.935f);
        s.texture.push_back(inwards(mesh.texture[at], 0.985f));
        const int next = (i + 1) % rim;
        const int a = kFaceRim[static_cast<std::size_t>(i)];
        const int b = kFaceRim[static_cast<std::size_t>(next)];
        s.triangles.push_back({a, first + next, first + i});
        s.triangles.push_back({a, b, first + next});
    }
    findNormals(s);
    findHollows(s);

    // The mask lies over the skin, not in it. Its edge reaches back towards the skin.
    s.side = s.triangles.size();
    const int edge = first + rim;
    const FacePoints skin = s.points;
    std::vector<cv::Vec3f> away = s.normals;
    smoothOver(s.triangles, away, 3);
    for (std::size_t i = 0; i < s.points.size(); ++i) {
        float apart = 1e9f;
        if (i < FaceMesh::kPoints) {
            for (const std::size_t low : {4, 13}) {
                apart =
                    std::min(apart, static_cast<float>(cv::norm(mesh.shape[i] - mesh.shape[low])));
            }
        }
        const float lift = kLiftLow + (kLift - kLiftLow) * smoothstep(2.5f, 6.0f, apart);
        s.points[i] += point(unit(away[i]) * (lift * s.centimetre));
    }
    for (int i = 0; i < rim; ++i) {
        const auto outer = static_cast<std::size_t>(first + i);
        const cv::Vec3f normal = s.normals[outer];
        const cv::Vec3f out = unit(vec(skin[outer]) - middle);
        s.points.push_back(s.points[outer] - point(normal * (kThickness * s.centimetre)));
        s.texture.push_back(inwards(s.texture[outer], 0.99f));
        s.normals.push_back(out);
        s.open.push_back(0.35f);
        s.normals[outer] = unit(normal + out * 0.8f);  // rounded
        const int next = (i + 1) % rim;
        s.triangles.push_back({first + i, edge + next, edge + i});
        s.triangles.push_back({first + i, first + next, edge + next});
    }
    return s;
}

std::vector<cv::Point> outline(const FacePoints& face, const std::vector<int>& indices,
                               cv::Point2f origin, float scale) {
    std::vector<cv::Point> result;
    for (const int i : indices) {
        const cv::Point3f& p = face[static_cast<std::size_t>(i)];
        result.emplace_back(cvRound((p.x - origin.x) * scale), cvRound((p.y - origin.y) * scale));
    }
    return result;
}

// How bright each part of the face is compared with the whole, without its features.
struct FaceLight {
    cv::Mat map;           // 32-bit, coarse
    float brightness = 0;  // of the skin, 0 to 255
};

FaceLight measureLight(const cv::Mat& part, const FacePoints& face, cv::Point origin,
                       float faceWidth) {
    const float scale = kLightCells / faceWidth;
    const cv::Mat small = shrink(
        part, {std::max(4, cvRound(part.cols * scale)), std::max(4, cvRound(part.rows * scale))});
    cv::Mat gray;
    cv::cvtColor(small, gray, cv::COLOR_BGR2GRAY);

    cv::Mat skin(gray.size(), CV_8U, cv::Scalar(0));
    const auto fill = [&](const std::vector<int>& indices, int value) {
        cv::fillPoly(skin,
                     std::vector<std::vector<cv::Point>>{outline(face, indices, origin, scale)},
                     cv::Scalar(value));
    };
    fill(kFaceRim, 1);
    for (const auto& eye : kEyes) fill(eye, 0);
    for (const auto& brow : kBrows) fill(brow, 0);
    fill(kLips, 0);

    std::vector<uchar> values;
    for (int y = 0; y < gray.rows; ++y) {
        for (int x = 0; x < gray.cols; ++x) {
            if (skin.at<uchar>(y, x)) values.push_back(gray.at<uchar>(y, x));
        }
    }
    FaceLight light;
    if (values.empty()) {
        light.map = cv::Mat(gray.size(), CV_32F, cv::Scalar(1.0f));
        light.brightness = 128.0f;
        return light;
    }
    const auto median = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
    std::nth_element(values.begin(), median, values.end());
    light.brightness = std::max(8.0f, static_cast<float>(*median));

    // Beards, glasses and hair are neither light nor shadow, so their influence is limited.
    cv::Mat weight, level;
    skin.convertTo(weight, CV_32F);
    gray.convertTo(level, CV_32F, 1.0 / light.brightness);
    level = cv::min(cv::max(level, 0.25f), 1.7f);
    level = level.mul(weight);
    cv::GaussianBlur(level, level, {0, 0}, 2.6);
    cv::GaussianBlur(weight, weight, {0, 0}, 2.6);
    light.map = (level + 0.02f) / (weight + 0.02f);
    return light;
}

// The light, as a direction and an even part, that explains the brightness of the skin best.
cv::Vec4f findLight(const FaceLight& measured, const Surface& s, cv::Point origin,
                    float faceWidth) {
    cv::Matx44f a = cv::Matx44f::diag({3.0f, 3.0f, 3.0f, 0.1f});
    cv::Vec4f b(0.0f, 0.0f, 0.0f, 0.0f);
    const float scale = kLightCells / faceWidth;
    for (std::size_t i = 0; i < FaceMesh::kPoints; ++i) {
        const cv::Vec3f& n = s.normals[i];
        if (n[2] > -0.2f) continue;
        const int x = cvFloor((s.points[i].x - static_cast<float>(origin.x)) * scale);
        const int y = cvFloor((s.points[i].y - static_cast<float>(origin.y)) * scale);
        if (x < 0 || y < 0 || x >= measured.map.cols || y >= measured.map.rows) continue;
        const cv::Vec4f row(n[0], n[1], n[2], 1.0f);
        a += row * row.t();
        b += row * measured.map.at<float>(y, x);
    }
    return a.solve(b, cv::DECOMP_CHOLESKY);
}

struct Lighting {
    cv::Vec3f direction;  // towards the light
    cv::Vec3f halfway;    // between the light and the camera
    cv::Vec3f tint;       // BGR
    float highlight = 0;
};

Lighting makeLighting(const cv::Vec4f& light, const cv::Mat& room, float skin) {
    Lighting result;
    // Some light from above and in front lets a surface show its shape in the most even light.
    result.direction = unit(cv::Vec3f(light[0], light[1], light[2]) + cv::Vec3f(0, -0.12f, -0.16f));
    result.halfway = unit(result.direction + cv::Vec3f(0, 0, -1));

    // The room colours the mask as it colours everything else.
    const cv::Scalar mean = cv::mean(room);
    const auto level = static_cast<float>((mean[0] + mean[1] + mean[2]) / 3.0);
    const float exposure = std::clamp(std::sqrt((0.5f * level + 0.5f * skin) / 125.0f), 0.4f, 1.1f);
    for (int i = 0; i < 3; ++i) {
        const float cast = static_cast<float>(mean[i] + 12.0) / (level + 12.0f);
        result.tint[i] = 0.88f * exposure * (0.75f + 0.25f * std::clamp(cast, 0.5f, 1.6f));
    }
    result.highlight = 255.0f * exposure;
    return result;
}

// Fixed grain; a camera picture is never as clean as a drawn one.
const cv::Mat& grain() {
    static const cv::Mat noise = [] {
        cv::Mat n(256, 256, CV_32F);
        cv::RNG random(7);
        random.fill(n, cv::RNG::NORMAL, 0.0, 2.2);
        return n;
    }();
    return noise;
}

// A value that changes evenly over one triangle.
template <typename T>
struct Even {
    T start, right, down;  // at the corner of the picture part, and per pixel
    T at(float x, float y) const { return start + right * x + down * y; }
};

// What stays the same over one triangle.
struct Face {
    std::array<cv::Point3f, 3> corners;
    Even<float> b, c;  // shares of the second and third corner
    Even<float> depth;
    Even<cv::Point2f> texture;
    Even<cv::Point3f> normal;
    Even<float> open;
    cv::Point3f along, down;  // directions of the picture's x and y in space
    cv::Point2f deeper;       // how the texture moves where one looks past an edge to its inside
    float ring = -1.0f;       // place along the brim, or -1
    bool outer = false;       // whether two corners of a brim triangle lie outside, or one
    bool side = false;        // part of the outer edge
};

std::vector<Face> makeFaces(const Surface& s, const MaskMaterial& material, cv::Point origin) {
    std::vector<Face> faces;
    faces.reserve(s.triangles.size());
    cv::RNG random(11);
    const cv::Point3f shift(static_cast<float>(origin.x), static_cast<float>(origin.y), 0.0f);
    // Hairs hide the edge.
    const std::size_t count = material.fur > 0.0f ? s.side : s.triangles.size();
    for (std::size_t i = 0; i < count; ++i) {
        // Drawn for every triangle, so that each keeps its own tilt.
        const cv::Vec3f tilt(random.uniform(-0.3f, 0.3f), random.uniform(-0.3f, 0.3f), 0.0f);
        const auto ia = static_cast<std::size_t>(s.triangles[i][0]);
        const auto ib = static_cast<std::size_t>(s.triangles[i][1]);
        const auto ic = static_cast<std::size_t>(s.triangles[i][2]);
        Face f;
        f.corners = {s.points[ia] - shift, s.points[ib] - shift, s.points[ic] - shift};
        const cv::Point3f& a = f.corners[0];
        const cv::Vec3f ab = vec(f.corners[1] - a), ac = vec(f.corners[2] - a);
        const float area = ab[0] * ac[1] - ac[0] * ab[1];
        if (area > -0.02f) continue;  // turned away
        f.b = {(ac[0] * a.y - a.x * ac[1]) / area, ac[1] / area, -ac[0] / area};
        f.c = {(a.x * ab[1] - ab[0] * a.y) / area, -ab[1] / area, ab[0] / area};
        const auto spread = [&](const auto& va, const auto& vb, const auto& vc) {
            const auto toB = vb - va, toC = vc - va;
            using T = std::decay_t<decltype(va)>;
            return Even<T>{va + toB * f.b.start + toC * f.c.start,
                           toB * f.b.right + toC * f.c.right, toB * f.b.down + toC * f.c.down};
        };
        f.depth = spread(a.z, f.corners[1].z, f.corners[2].z);
        const cv::Point2f ta = s.texture[ia], tb = s.texture[ib], tc = s.texture[ic];
        f.texture = spread(ta, tb, tc);
        f.open = spread(s.open[ia], s.open[ib], s.open[ic]);
        const cv::Vec3f cross = ab.cross(ac);
        if (material.faceted) {
            f.normal = {point(unit(unit(cross) + tilt)), {}, {}};
        } else {
            f.normal = spread(point(s.normals[ia]), point(s.normals[ib]), point(s.normals[ic]));
        }
        const cv::Point2f u = tb - ta, v = tc - ta;
        const float d = u.x * v.y - v.x * u.y;
        if (std::fabs(d) > 1e-9f) {
            f.along = point(unit((ab * v.y - ac * u.y) * (1.0f / d)));
            f.down = point(unit((ac * u.x - ab * v.x) * (1.0f / d)));
        }
        const float size = std::max(1e-6f, static_cast<float>(cross.dot(cross)));
        const cv::Vec3f toB = ac.cross(cross) * (1.0f / size),
                        toC = cross.cross(ab) * (1.0f / size);
        const float facing = std::max(0.5f, -cross[2] / std::sqrt(size));
        f.deeper = (u * toB[2] + v * toC[2]) * (kInside * s.centimetre / facing);
        f.side = i >= s.side;
        if (i >= s.brim && !f.side) {
            f.ring = static_cast<float>((i - s.brim) / 2);
            f.outer = (i - s.brim) % 2 == 0;
        }
        faces.push_back(f);
    }
    return faces;
}

// Which triangle is seen at each pixel, or -1. An opening hides what lies behind it as well: the
// face is there, not the far side of the mask.
void findNearest(const std::vector<Face>& faces, cv::Mat& nearest) {
    cv::Mat depth(nearest.size(), CV_32F, cv::Scalar(1e9));
    nearest.setTo(-1);
    const auto fill = [&](const cv::Range& rows) {
        for (std::size_t i = 0; i < faces.size(); ++i) {
            const Face& f = faces[i];
            const auto [low, high] = std::minmax({f.corners[0].y, f.corners[1].y, f.corners[2].y});
            const int y0 = std::max(rows.start, cvFloor(low));
            const int y1 = std::min(rows.end - 1, cvCeil(high));
            const auto [first, last] =
                std::minmax({f.corners[0].x, f.corners[1].x, f.corners[2].x});
            const int x0 = std::max(0, cvFloor(first));
            const int x1 = std::min(nearest.cols - 1, cvCeil(last));
            for (int y = y0; y <= y1; ++y) {
                const auto row = static_cast<float>(y);
                // From where to where the row lies in the triangle: all three shares are positive.
                float from = static_cast<float>(x0), to = static_cast<float>(x1);
                const auto limit = [&](float start, float step) {
                    if (std::fabs(step) < 1e-7f) {
                        if (start < -1e-4f) to = from - 1.0f;
                    } else if (step > 0.0f) {
                        from = std::max(from, (-1e-4f - start) / step);
                    } else {
                        to = std::min(to, (-1e-4f - start) / step);
                    }
                };
                const float b = f.b.at(0.0f, row), c = f.c.at(0.0f, row);
                limit(b, f.b.right);
                limit(c, f.c.right);
                limit(1.0f - b - c, -f.b.right - f.c.right);
                auto* index = nearest.ptr<short>(y);
                auto* z = depth.ptr<float>(y);
                const float start = f.depth.at(0.0f, row);
                const int end = cvFloor(to);
                for (int x = cvCeil(from); x <= end; ++x) {
                    const float here = start + f.depth.right * static_cast<float>(x);
                    if (here >= z[x]) continue;
                    z[x] = here;
                    index[x] = static_cast<short>(i);
                }
            }
        }
    };
    cv::parallel_for_({0, nearest.rows}, fill, 4);
}

template <typename T>
T between(const cv::Mat& image, int x, int y, float fx, float fy) {
    const T* top = image.ptr<T>(y) + x;
    const T* bottom = image.ptr<T>(y + 1) + x;
    return (top[0] * (1.0f - fx) + top[1] * fx) * (1.0f - fy) +
           (bottom[0] * (1.0f - fx) + bottom[1] * fx) * fy;
}

float between(const cv::Mat& map, float x, float y) {
    x = std::clamp(x - 0.5f, 0.0f, static_cast<float>(map.cols) - 1.001f);
    y = std::clamp(y - 0.5f, 0.0f, static_cast<float>(map.rows) - 1.001f);
    const int ix = static_cast<int>(x), iy = static_cast<int>(y);
    return between<float>(map, ix, iy, x - static_cast<float>(ix), y - static_cast<float>(iy));
}

// The colour between four pixels. Two channels at a time fit into one number.
cv::Vec4f blend(const std::uint32_t* upper, const std::uint32_t* lower, float fx, float fy) {
    const auto across = static_cast<std::uint32_t>(fx * 16.0f + 0.5f);
    const auto along = static_cast<std::uint32_t>(fy * 16.0f + 0.5f);
    const std::uint32_t d = across * along, c = 16 * along - d, b = 16 * across - d;
    const std::uint32_t a = 256 - b - c - d;
    constexpr std::uint32_t kEven = 0x00ff00ffu;
    const std::uint32_t even = (upper[0] & kEven) * a + (upper[1] & kEven) * b +
                               (lower[0] & kEven) * c + (lower[1] & kEven) * d;
    const std::uint32_t odd = ((upper[0] >> 8) & kEven) * a + ((upper[1] >> 8) & kEven) * b +
                              ((lower[0] >> 8) & kEven) * c + ((lower[1] >> 8) & kEven) * d;
    constexpr float kOne = 1.0f / 256.0f;
    return {static_cast<float>(even & 0xffffu) * kOne, static_cast<float>(odd & 0xffffu) * kOne,
            static_cast<float>(even >> 16) * kOne, static_cast<float>(odd >> 16) * kOne};
}

// The light that comes from one place of the mask: of its colour, of the room and of the lamp.
struct Lit {
    cv::Vec3f colour, mirrored;
    float shine = 0.0f;
};

// A small soft picture of the room, for its light and for reflections.
cv::Mat makeRoom(const cv::Mat& frame) {
    cv::Mat room = shrink(frame, {32, 18});
    room.convertTo(room, CV_32F);
    cv::GaussianBlur(room, room, {0, 0}, 1.5);
    return room;
}

// What the camera makes of a brightness. Bright parts fade out, so that a pale mask keeps its form.
const std::array<float, 1024>& exposure() {
    static const std::array<float, 1024> table = [] {
        constexpr float kKnee = 200.0f, kRest = 255.0f - kKnee;
        std::array<float, 1024> t{};
        for (std::size_t i = 0; i < t.size(); ++i) {
            const float value = static_cast<float>(i) + 0.5f;  // of all that fall on this place
            const float over = std::max(0.0f, value - kKnee) / kRest;
            t[i] = std::min(value, kKnee) + kRest * over / (1.0f + over);
        }
        return t;
    }();
    return table;
}

// Repeatable, 0 to 1.
float scatter(int i) {
    auto n = static_cast<std::uint32_t>(i) * 2654435761u;
    n ^= n >> 15;
    n *= 2246822519u;
    n ^= n >> 13;
    return static_cast<float>(n & 0xffffu) / 65535.0f;
}

// Whether a hair is there; `out` is 0 at the rim and 1 at the outer end of the brim.
float hair(float around, float out, float fur) {
    float cover = 0.0f;
    for (const float each : {17.0f, 9.0f}) {
        const float place = (around + out * 0.12f) * each;
        const int cell = cvFloor(place);
        const float across = std::fabs(place - static_cast<float>(cell) - 0.5f) * 2.0f;
        const float length = 1.0f - fur * (0.15f + 0.75f * scatter(cell + static_cast<int>(each)));
        cover = std::max(cover, smoothstep(0.0f, 0.22f, length - out + 0.2f * (1.0f - across)));
    }
    return cover;
}

// What a stiff mask is measured by, for every point of the net.
struct Stiffness {
    std::vector<float> hold;   // 1 keeps the form, 0 follows the face
    std::vector<float> reach;  // how far the mask may leave the face, in centimetres
};

const Stiffness& stiffness() {
    static const Stiffness result = [] {
        const FacePoints& shape = FaceMesh::get().shape;
        Stiffness s;
        for (const cv::Point3f& p : shape) {
            s.hold.push_back(1.0f - smoothstep(0.8f, 3.2f, p.y));
            float lids = 0.0f;
            for (const auto& eye : kEyes) {
                const cv::Point3f middle = (shape[static_cast<std::size_t>(eye[0])] +
                                            shape[static_cast<std::size_t>(eye[8])]) *
                                           0.5f;
                const float away = static_cast<float>(cv::norm(p - middle));
                lids = std::max(lids, 1.0f - smoothstep(1.5f, 2.8f, away));
            }
            s.reach.push_back(0.3f + 0.9f * lids);
        }
        return s;
    }();
    return result;
}

}  // namespace

FacePoints MaskForm::fit(const FacePoints& seen) {
    CV_Assert(seen.size() == FaceMesh::kPoints);
    const Stiffness& stiff = stiffness();
    if (form_.empty()) {
        form_ = FaceMesh::get().shape;
        measured_ = 0;
    }
    // The even change of the form that explains the points best: where the head is.
    cv::Matx44d a = cv::Matx44d::eye() * 1e-6;
    cv::Matx<double, 4, 3> b = cv::Matx<double, 4, 3>::zeros();
    for (std::size_t i = 0; i < seen.size(); ++i) {
        const cv::Vec4d from(form_[i].x, form_[i].y, form_[i].z, 1.0);
        const cv::Matx13d to(seen[i].x, seen[i].y, seen[i].z);
        a += from * from.t() * static_cast<double>(stiff.hold[i]);
        b += from * to * static_cast<double>(stiff.hold[i]);
    }
    const cv::Matx<double, 4, 3> solved = a.solve(b, cv::DECOMP_CHOLESKY);
    const cv::Matx33f turn(cv::Matx33d(solved(0, 0), solved(1, 0), solved(2, 0),  //
                                       solved(0, 1), solved(1, 1), solved(2, 1),  //
                                       solved(0, 2), solved(1, 2), solved(2, 2)));
    const cv::Point3f move(static_cast<float>(solved(3, 0)), static_cast<float>(solved(3, 1)),
                           static_cast<float>(solved(3, 2)));
    const float volume = static_cast<float>(cv::determinant(turn));
    if (!(volume > 1e-6f)) {
        form_.clear();
        return seen;
    }
    const float centimetre = std::cbrt(volume);

    // Seen from the side the far half is only guessed, so the form is measured from the front.
    const float front = turn(2, 2) / centimetre;
    if (measured_ == 0 || front > 0.8f) {
        const cv::Matx33f back = turn.inv();
        const float share = 1.0f / static_cast<float>(std::min(measured_ + 1, 60));
        for (std::size_t i = 0; i < seen.size(); ++i) {
            form_[i] += back * (seen[i] - (turn * form_[i] + move)) * share;
        }
        if (front > 0.8f) ++measured_;
    }

    FacePoints result = seen;
    for (std::size_t i = 0; i < seen.size(); ++i) {
        cv::Point3f off = (turn * form_[i] + move - seen[i]) * stiff.hold[i];
        const float most = stiff.reach[i] * centimetre;
        const float across = std::hypot(off.x, off.y);
        if (across > most) off *= most / across;
        off.z = std::clamp(off.z, -centimetre, centimetre);
        result[i] += off;
    }
    return result;
}

Mask::Mask(const cv::Mat& picture, MaskMaterial material) : material_(material) {
    CV_Assert(picture.type() == CV_8UC4 && !picture.empty());
    cv::Mat colour;
    cv::resize(picture, colour, {kPictureSize, kPictureSize}, 0, 0, cv::INTER_AREA);

    // Dark lines are carved in and the edges of openings are rounded.
    std::vector<cv::Mat> channels;
    cv::split(colour, channels);
    cv::Mat gray, height, broad, alpha, edge;
    cv::cvtColor(colour, gray, cv::COLOR_BGRA2GRAY);
    gray.convertTo(height, CV_32F, 1.0 / 255.0);
    cv::GaussianBlur(height, broad, {0, 0}, 9.0);
    cv::GaussianBlur(height, height, {0, 0}, 0.9);
    height = (height - broad) * 4.0 * material.relief;
    channels[3].convertTo(alpha, CV_32F, 1.0 / 255.0);
    cv::GaussianBlur(alpha, edge, {0, 0}, 5.0);
    height = height.mul(alpha) + edge * 7.0;
    cv::Mat dx, dy;
    cv::Sobel(height, dx, CV_32F, 1, 0, 3, 1.0 / 8.0);
    cv::Sobel(height, dy, CV_32F, 0, 1, 3, 1.0 / 8.0);
    cv::merge(std::vector<cv::Mat>{dx, dy}, slope_[0]);

    // Whatever colour a transparent pixel has must not show at the edges.
    for (std::size_t i = 0; i < 3; ++i)
        cv::multiply(channels[i], channels[3], channels[i], 1 / 255.0);
    cv::merge(channels, colour_[0]);
    for (std::size_t i = 1; i < colour_.size(); ++i) {
        cv::resize(colour_[i - 1], colour_[i], {}, 0.5, 0.5, cv::INTER_AREA);
        cv::resize(slope_[i - 1], slope_[i], {}, 0.5, 0.5, cv::INTER_AREA);
    }
}

void MaskPainter::paint(cv::Mat& frame, const FacePoints& points, const Mask& mask) {
    CV_Assert(frame.type() == CV_8UC3 && points.size() == FaceMesh::kPoints);
    const Surface surface = makeSurface(form_.fit(points));
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    for (const cv::Point3f& p : surface.points) {
        left = std::min(left, p.x);
        right = std::max(right, p.x);
        top = std::min(top, p.y);
        bottom = std::max(bottom, p.y);
    }
    const float width = std::max(right - left, (bottom - top) * 0.8f);
    if (!(width > 8.0f) || width > 1e5f) return;
    const int room = cvCeil(width * 0.08f);
    const cv::Rect box =
        cv::Rect(cvFloor(left) - room, cvFloor(top) - room, cvCeil(right - left) + 2 * room,
                 cvCeil(bottom - top) + 2 * room) &
        cv::Rect({}, frame.size());
    if (box.width < 8 || box.height < 8) return;
    cv::Mat part = frame(box);

    const FaceLight measured = measureLight(part, points, box.tl(), width);
    const cv::Vec4f found = findLight(measured, surface, box.tl(), width);
    light_ = light_ ? *light_ * 0.85f + found * 0.15f : found;
    const cv::Mat reflected = makeRoom(frame);
    const Lighting lighting = makeLighting(*light_, reflected, measured.brightness);
    const MaskMaterial& material = mask.material_;
    const std::vector<Face> faces = makeFaces(surface, material, box.tl());
    cv::Mat nearest(part.size(), CV_16S);
    findNearest(faces, nearest);

    // A picture with more detail than there are pixels would flicker.
    const float detail = kPictureSize / width;
    const auto level =
        static_cast<std::size_t>(std::clamp(cvRound(std::log2(std::max(1.0f, detail))), 0, 3));
    const cv::Mat& picture = mask.colour_[level];
    const cv::Mat& slopes = mask.slope_[level];
    const auto size = static_cast<float>(picture.cols);
    const auto sample = [&](const cv::Mat& image, cv::Point2f t, auto&& each) {
        const float u = std::clamp(t.x * size - 0.5f, 0.0f, size - 1.001f);
        const float v = std::clamp(t.y * size - 0.5f, 0.0f, size - 1.001f);
        const int iu = static_cast<int>(u), iv = static_cast<int>(v);
        return each(image, iu, iv, u - static_cast<float>(iu), v - static_cast<float>(iv));
    };
    const auto colourAt = [&](cv::Point2f t) {
        return sample(picture, t, [](const cv::Mat& image, int x, int y, float fx, float fy) {
            return blend(image.ptr<std::uint32_t>(y) + x, image.ptr<std::uint32_t>(y + 1) + x, fx,
                         fy);
        });
    };

    const float sharpness = material.faceted ? 26.0f : 14.0f;
    std::array<float, 257> shines;
    for (std::size_t i = 0; i < shines.size(); ++i) {
        shines[i] = std::pow(static_cast<float>(i) / 256.0f, sharpness);
    }
    cv::Mat layer(part.size(), CV_8UC4, cv::Scalar::all(0));  // colours already times alpha
    const float mapX = static_cast<float>(measured.map.cols) / static_cast<float>(part.cols);
    const float mapY = static_cast<float>(measured.map.rows) / static_cast<float>(part.rows);
    const float roomX = 32.0f / static_cast<float>(frame.cols);
    const float roomY = 18.0f / static_cast<float>(frame.rows);
    // One part of the light goes by the surface itself, the rest was measured on the real face.
    const float shaped = material.faceted ? 0.75f : 0.5f;
    const cv::Point3f light((*light_)[0], (*light_)[1], (*light_)[2]);
    const float even = (*light_)[3];
    const cv::Point3f direction = point(lighting.direction), halfway = point(lighting.halfway);
    const cv::Mat& specks = grain();
    const std::array<float, 1024>& tones = exposure();

    // Next to each other the light hardly differs, so on a large mask two pixels share it.
    const int shared = width > 300.0f ? 1 : 0;
    const auto lightAt = [&](const Face& f, float fx, float fy, cv::Point2f t, float open,
                             bool inside) {
        const cv::Point3f smooth = unit(f.normal.at(fx, fy));
        cv::Point3f normal = smooth;
        if (!inside) {
            const cv::Point2f slope =
                sample(slopes, t, [](const cv::Mat& image, int ix, int iy, float ax, float ay) {
                    return between<cv::Point2f>(image, ix, iy, ax, ay);
                });
            normal = unit(smooth - f.along * (slope.x * 2.2f) - f.down * (slope.y * 2.2f));
        }
        const float real = between(measured.map, (fx + 0.5f) * mapX, (fy + 0.5f) * mapY);
        const float carved = direction.dot(normal - smooth);
        const float flat = material.faceted ? 0.45f + 0.75f * std::max(0.0f, direction.dot(smooth))
                                            : light.dot(smooth) + even;
        const float bright =
            std::clamp(real * (1 - shaped) + flat * shaped + carved * 0.9f, 0.12f, 1.8f) * open;
        const float mirror = std::clamp(halfway.dot(normal), 0.0f, 1.0f);
        const float shine = material.gloss * shines[static_cast<std::size_t>(mirror * 256)] *
                            std::min(real, 1.4f) * lighting.highlight * open;
        // A surface mirrors the room behind it where one looks along it.
        const float away = std::clamp(1.0f + normal.z, 0.0f, 1.0f);
        const float grazing = away * away * away;
        const float polish = material.gloss * (0.12f + 0.9f * grazing) * open;
        Lit result;
        if (polish > 0.008f) {  // seen at all
            const float mx = std::clamp(
                (fx + static_cast<float>(box.x)) * roomX - normal.z * normal.x * 0.7f * 32.0f, 0.0f,
                30.99f);
            const float my = std::clamp(
                (fy + static_cast<float>(box.y)) * roomY - normal.z * normal.y * 0.7f * 18.0f, 0.0f,
                16.99f);
            const int ix = static_cast<int>(mx), iy = static_cast<int>(my);
            const auto behind = between<cv::Point3f>(reflected, ix, iy, mx - static_cast<float>(ix),
                                                     my - static_cast<float>(iy));
            result.mirrored = vec(behind * polish);
        }
        result.colour = lighting.tint * bright;
        result.shine = shine;
        return result;
    };

    const auto shade = [&](const cv::Range& rows) {
        for (int y = rows.start; y < rows.end; ++y) {
            auto* row = layer.ptr<cv::Vec4b>(y);
            const auto* index = nearest.ptr<short>(y);
            const auto fy = static_cast<float>(y);
            Lit lit;
            int litIndex = -1, litLeft = 0;
            for (int x = 0; x < part.cols; ++x) {
                if (index[x] < 0) continue;
                const auto fx = static_cast<float>(x);
                const Face& f = faces[static_cast<std::size_t>(index[x])];
                cv::Point2f t = f.texture.at(fx, fy);
                cv::Vec4f colour = colourAt(t);
                float open = f.open.at(fx, fy);
                bool inside = f.side;
                if (colour[3] < 128.0f) {
                    // Past the edge of an opening its inside is seen, if the mask is turned.
                    for (int i = 1; i <= 4; ++i) {
                        const cv::Point2f deeper = t + f.deeper * (static_cast<float>(i) * 0.25f);
                        const cv::Vec4f there = colourAt(deeper);
                        if (there[3] < 200.0f) continue;
                        colour = there;
                        t = deeper;
                        open = 0.62f - 0.08f * static_cast<float>(i);
                        inside = true;
                        break;
                    }
                }
                if (material.fur > 0.0f && f.ring >= 0.0f) {
                    const float b = f.b.at(fx, fy), c = f.c.at(fx, fy);
                    const float out = f.outer ? b + c : c;
                    const float around = f.ring + (f.outer ? b : b + c);
                    colour *= hair(around, out, material.fur);
                }
                if (colour[3] < 1.0f) continue;

                if (inside || index[x] != litIndex || --litLeft < 0) {
                    lit = lightAt(f, fx, fy, t, open, inside);
                    litIndex = inside ? -1 : index[x];
                    litLeft = shared;
                }
                const float noise = specks.ptr<float>((y + box.y) & 255)[(x + box.x) & 255];
                const float alpha = colour[3] * (1.0f / 255.0f);
                const float extra = (lit.shine + noise) * alpha;
                for (int i = 0; i < 3; ++i) {
                    const float value = colour[i] * lit.colour[i] + lit.mirrored[i] * alpha;
                    const float seen = tones[static_cast<std::size_t>(value)] + extra;
                    row[x][i] = static_cast<uchar>(std::max(0.0f, std::min(seen, colour[3])));
                }
                row[x][3] = static_cast<uchar>(colour[3]);
            }
        }
    };
    cv::parallel_for_({0, part.rows}, shade, 4);
    cv::GaussianBlur(layer, layer, {3, 3}, 0.75);  // smooth edges, as soft as a camera's

    // The mask stands off the skin: it throws a shadow into its openings and next to it, and
    // little light of any direction gets under its edges.
    cv::Mat cover, shadow, close;
    cv::extractChannel(layer, cover, 3);
    cv::resize(cover, shadow, {}, 0.25, 0.25, cv::INTER_AREA);
    const float reach = width * 0.028f / 4.0f;
    cv::GaussianBlur(shadow, close, {0, 0}, std::max(0.6, reach * 0.7));
    const cv::Matx23f move(1, 0, -lighting.direction[0] * reach, 0, 1,
                           -lighting.direction[1] * reach);
    cv::warpAffine(shadow, shadow, move, shadow.size(), cv::INTER_LINEAR, cv::BORDER_REPLICATE);
    cv::GaussianBlur(shadow, shadow, {0, 0}, std::max(0.6, reach * 0.8));
    cv::addWeighted(shadow, 0.55, close, 0.45, 0.0, shadow);
    cv::resize(shadow, shadow, part.size(), 0, 0, cv::INTER_LINEAR);
    cv::Mat within(part.size(), CV_8U, cv::Scalar(100));
    cv::fillPoly(within,
                 std::vector<std::vector<cv::Point>>{outline(points, kFaceRim, box.tl(), 1.0f)},
                 cv::Scalar(215));

    cv::parallel_for_(
        {0, part.rows},
        [&](const cv::Range& rows) {
            for (int y = rows.start; y < rows.end; ++y) {
                auto* target = part.ptr<cv::Vec3b>(y);
                const auto* over = layer.ptr<cv::Vec4b>(y);
                const uchar* dark = shadow.ptr<uchar>(y);
                const uchar* strength = within.ptr<uchar>(y);
                for (int x = 0; x < part.cols; ++x) {
                    const int rest = 255 - over[x][3];
                    const int lit = 255 - dark[x] * strength[x] / 255;
                    for (int i = 0; i < 3; ++i) {
                        const int under = target[x][i] * lit / 255;
                        target[x][i] = cv::saturate_cast<uchar>(over[x][i] + under * rest / 255);
                    }
                }
            }
        },
        4);
}

void FaceMasker::apply(cv::Mat& frame, const Mask& mask) {
    FacePoints found;
    if (tracker_.track(frame, found)) {
        points_ = std::move(found);
        missing_ = 0;
    } else {
        ++missing_;
    }
    if (points_.empty() || missing_ > kLongestGap) {
        points_.clear();
        painter_ = {};  // the next face may be another one
        hidePicture(frame);
        return;
    }
    painter_.paint(frame, points_, mask);
}

void hidePicture(cv::Mat& frame) {
    cv::Mat small;
    cv::resize(frame, small, {24, 14}, 0, 0, cv::INTER_AREA);
    cv::GaussianBlur(small, small, {0, 0}, 1.2);
    cv::resize(small, frame, frame.size(), 0, 0, cv::INTER_CUBIC);
}

}  // namespace mimora
