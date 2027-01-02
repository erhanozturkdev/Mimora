#include "avatar/avatar_studio.h"

#include <algorithm>
#include <cmath>
#include <opencv2/core/utility.hpp>

namespace mimora {
namespace {

constexpr float kPi = 3.14159265f;

float smoothStep(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// A bright rectangle with soft edges, seen from the head. Sizes are tangents of half angles.
struct Panel {
    Panel(cv::Vec3f direction, float width, float height, float brightness)
        : towards(cv::normalize(direction)),
          side(cv::normalize(cv::Vec3f(0, 1, 0).cross(towards))),
          up(towards.cross(side)),
          width(width),
          height(height),
          brightness(brightness) {}

    float operator()(const cv::Vec3f& d) const {
        const float along = d.dot(towards);
        if (along <= 0.05f) return 0.0f;
        const float x = std::abs(d.dot(side) / along) / width;
        const float y = std::abs(d.dot(up) / along) / height;
        // A cloth in front of a lamp is brighter in the middle.
        const float middle = 1.0f - 0.25f * std::min(1.0f, x * x + y * y);
        return brightness * middle * (1.0f - smoothStep(0.85f, 1.05f, x)) *
               (1.0f - smoothStep(0.85f, 1.05f, y));
    }

    cv::Vec3f towards, side, up;
    float width, height, brightness;
};

// The soft box stands at the picture's left and above; the strips are behind the head.
const Panel kKey({-0.75f, 0.50f, 0.95f}, 0.48f, 0.62f, 4.5f);
const Panel kFill({0.95f, 0.05f, 0.75f}, 0.75f, 0.9f, 0.62f);
const Panel kRim({0.95f, 0.35f, -0.75f}, 0.22f, 0.9f, 4.0f);
const Panel kRimBehindKey({-0.95f, 0.25f, -0.85f}, 0.16f, 0.8f, 2.0f);

cv::Vec4f lightFrom(const cv::Vec3f& d) {
    // The room: a pale ceiling, a darker floor.
    const float room = 0.10f + 0.13f * smoothStep(-0.6f, 0.9f, d[1]);
    const float fill = kFill(d);
    const float rim = kRim(d) + kRimBehindKey(d);
    // The fill is a little warmer than the soft box, the strips a little cooler.
    return {room + 1.03f * fill + 0.97f * rim, room + fill + rim, room + 0.96f * fill + 1.03f * rim,
            kKey(d)};
}

// In the order and with the axes of Direct3D's cube maps.
cv::Vec3f cubeDirection(int face, float u, float v) {
    switch (face) {
        case 0:
            return cv::normalize(cv::Vec3f(1, -v, -u));
        case 1:
            return cv::normalize(cv::Vec3f(-1, -v, u));
        case 2:
            return cv::normalize(cv::Vec3f(u, 1, v));
        case 3:
            return cv::normalize(cv::Vec3f(u, -1, -v));
        case 4:
            return cv::normalize(cv::Vec3f(u, -v, 1));
        default:
            return cv::normalize(cv::Vec3f(-u, -v, -1));
    }
}

cv::Vec2f hammersley(unsigned i, unsigned count) {
    unsigned bits = i;
    float mirrored = 0.0f;
    for (float digit = 0.5f; bits != 0; bits >>= 1, digit *= 0.5f) {
        if (bits & 1u) mirrored += digit;
    }
    return {(static_cast<float>(i) + 0.5f) / static_cast<float>(count), mirrored};
}

// A half vector of the GGX distribution about +z.
cv::Vec3f sampleGgx(const cv::Vec2f& point, float roughness) {
    const float a = roughness * roughness;
    const float cosine = std::sqrt((1.0f - point[0]) / (1.0f + (a * a - 1.0f) * point[0]));
    const float sine = std::sqrt(std::max(0.0f, 1.0f - cosine * cosine));
    const float angle = 2.0f * kPi * point[1];
    return {sine * std::cos(angle), sine * std::sin(angle), cosine};
}

std::vector<cv::Mat> makeCube() {
    constexpr unsigned kSamples = 256;
    std::vector<cv::Mat> images;
    for (int level = 0; level < AvatarStudio::kCubeLevels; ++level) {
        const int size = AvatarStudio::kCubeSize >> level;
        const float roughness = static_cast<float>(level) / (AvatarStudio::kCubeLevels - 1);
        std::vector<cv::Vec3f> halves;
        for (unsigned i = 0; level > 0 && i < kSamples; ++i) {
            halves.push_back(sampleGgx(hammersley(i, kSamples), roughness));
        }
        for (int face = 0; face < 6; ++face) {
            cv::Mat image(size, size, CV_32FC4);
            cv::parallel_for_(cv::Range(0, size), [&](cv::Range rows) {
                for (int y = rows.start; y < rows.end; ++y) {
                    for (int x = 0; x < size; ++x) {
                        const float scale = 2.0f / static_cast<float>(size);
                        const cv::Vec3f n =
                            cubeDirection(face, (static_cast<float>(x) + 0.5f) * scale - 1.0f,
                                          (static_cast<float>(y) + 0.5f) * scale - 1.0f);
                        cv::Vec4f& texel = image.at<cv::Vec4f>(y, x);
                        if (level == 0) {
                            texel = lightFrom(n);
                            continue;
                        }
                        const cv::Vec3f other =
                            std::abs(n[1]) < 0.9f ? cv::Vec3f(0, 1, 0) : cv::Vec3f(1, 0, 0);
                        const cv::Vec3f side = cv::normalize(other.cross(n));
                        const cv::Vec3f up = n.cross(side);
                        cv::Vec4f sum;
                        float weights = 0.0f;
                        for (const cv::Vec3f& h : halves) {
                            // Viewed along the normal, the light comes from 2 (n.h) h - n.
                            const cv::Vec3f half = side * h[0] + up * h[1] + n * h[2];
                            const float weight = 2.0f * h[2] * h[2] - 1.0f;
                            if (weight <= 0.0f) continue;
                            sum += lightFrom(half * (2.0f * h[2]) - n) * weight;
                            weights += weight;
                        }
                        texel = sum * (1.0f / weights);
                    }
                }
            });
            cv::Mat half;
            image.convertTo(half, CV_16F);
            images.push_back(half);
        }
    }
    return images;
}

std::array<float, 9> harmonics(const cv::Vec3f& d) {
    const float x = d[0], y = d[1], z = d[2];
    return {0.282095f,
            0.488603f * y,
            0.488603f * z,
            0.488603f * x,
            1.092548f * x * y,
            1.092548f * y * z,
            0.315392f * (3.0f * z * z - 1.0f),
            1.092548f * x * z,
            0.546274f * (x * x - y * y)};
}

void measureLights(AvatarStudio& studio) {
    constexpr int kDirections = 16384;
    const float area = 4.0f * kPi / kDirections;
    cv::Vec3f key;
    for (int i = 0; i < kDirections; ++i) {
        const float z = 1.0f - (2.0f * static_cast<float>(i) + 1.0f) / kDirections;
        const float across = std::sqrt(1.0f - z * z);
        const float angle = 2.39996323f * static_cast<float>(i);
        const cv::Vec3f d(across * std::cos(angle), across * std::sin(angle), z);
        const cv::Vec4f light = lightFrom(d);
        const std::array<float, 9> basis = harmonics(d);
        for (std::size_t k = 0; k < 9; ++k) {
            studio.diffuse[k] += cv::Vec3f(light[0], light[1], light[2]) * (basis[k] * area);
        }
        key += d * (light[3] * area);
        studio.rimDiffuse += kRim(d) * area / kPi;
    }
    // A diffuse surface takes the light in with a cosine; as harmonics that is pi, 2/3 pi, pi/4.
    // The last band is damped so that the strips leave no dark ring on the other side.
    for (std::size_t k = 0; k < 9; ++k) {
        studio.diffuse[k] *= k == 0 ? 1.0f : k < 4 ? 2.0f / 3.0f : 0.25f * 0.8f;
    }
    studio.keyDirection = cv::normalize(key);
    studio.keyDiffuse = static_cast<float>(cv::norm(key)) / kPi;
    studio.rimDirection = kRim.towards;
}

cv::Mat makeReflection() {
    constexpr int kSize = 64;
    constexpr unsigned kSamples = 256;
    cv::Mat table(kSize, kSize, CV_32FC2);
    for (int row = 0; row < kSize; ++row) {
        const float roughness = (static_cast<float>(row) + 0.5f) / kSize;
        const float k = roughness * roughness / 2.0f;
        const auto visible = [k](float cosine) { return cosine / (cosine * (1.0f - k) + k); };
        for (int column = 0; column < kSize; ++column) {
            const float toViewer = (static_cast<float>(column) + 0.5f) / kSize;
            const cv::Vec3f viewer(std::sqrt(1.0f - toViewer * toViewer), 0.0f, toViewer);
            cv::Vec2f sum;
            for (unsigned i = 0; i < kSamples; ++i) {
                const cv::Vec3f h = sampleGgx(hammersley(i, kSamples), roughness);
                const float along = viewer.dot(h);
                const float toLight = 2.0f * along * h[2] - viewer[2];
                if (toLight <= 0.0f || along <= 0.0f) continue;
                const float seen = visible(toLight) * visible(toViewer) * along / (h[2] * toViewer);
                const float edge = std::pow(1.0f - along, 5.0f);
                sum += cv::Vec2f((1.0f - edge) * seen, edge * seen);
            }
            table.at<cv::Vec2f>(row, column) = sum * (1.0f / kSamples);
        }
    }
    cv::Mat half;
    table.convertTo(half, CV_16F);
    return half;
}

// Light that has spread along a ring of skin with the radius of the surface's curve. The spread is
// the sum of Gaussians that d'Eon and Luebke published for skin in GPU Gems 3.
cv::Mat makeSkin() {
    struct Spread {
        float variance;  // mm^2
        cv::Vec3f part;  // RGB
    };
    static const Spread kSpreads[] = {
        {0.0064f, {0.233f, 0.455f, 0.649f}}, {0.0484f, {0.100f, 0.336f, 0.344f}},
        {0.187f, {0.118f, 0.198f, 0.0f}},    {0.567f, {0.113f, 0.007f, 0.007f}},
        {1.99f, {0.358f, 0.004f, 0.0f}},     {7.41f, {0.078f, 0.0f, 0.0f}}};
    constexpr int kWidth = 256;
    constexpr int kHeight = 32;
    constexpr int kSteps = 48;
    cv::Mat table(kHeight, kWidth, CV_32FC4);
    for (int row = 0; row < kHeight; ++row) {
        const float curvature =
            (static_cast<float>(row) + 0.5f) / kHeight * AvatarStudio::kMaxCurvature;
        for (int column = 0; column < kWidth; ++column) {
            const float cosine = (static_cast<float>(column) + 0.5f) / kWidth * 2.0f - 1.0f;
            const float angle = std::acos(cosine);
            cv::Vec3f sum, total;
            for (const Spread& spread : kSpreads) {
                const float width = std::sqrt(spread.variance);
                const float reach = std::min(kPi, 3.5f * width * curvature);
                float light = 0.0f;
                float weights = 0.0f;
                for (int i = -kSteps; i <= kSteps; ++i) {
                    const float turn = reach * static_cast<float>(i) / kSteps;
                    const float distance = 2.0f / curvature * std::sin(std::abs(turn) / 2.0f);
                    const float weight = std::exp(-distance * distance / (2.0f * spread.variance));
                    light += weight * std::max(0.0f, std::cos(angle + turn));
                    weights += weight;
                }
                sum += spread.part * (light / weights);
                total += spread.part;
            }
            table.at<cv::Vec4f>(row, column) = {sum[0] / total[0], sum[1] / total[1],
                                                sum[2] / total[2], 1.0f};
        }
    }
    cv::Mat half;
    table.convertTo(half, CV_16F);
    return half;
}

int wrap(int i, int count) { return (i % count + count) % count; }

float random(int x, int y, int seed) {  // always the same, 0 to 1
    unsigned h = static_cast<unsigned>(x) * 374761393u + static_cast<unsigned>(y) * 668265263u +
                 static_cast<unsigned>(seed) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return static_cast<float>((h ^ (h >> 16)) & 0xffffffu) / 16777215.0f;
}

// Smooth noise with `cells` bumps across the picture.
float noise(float u, float v, int cells, int seed) {
    const float x = u * static_cast<float>(cells);
    const float y = v * static_cast<float>(cells);
    const int column = static_cast<int>(x);
    const int row = static_cast<int>(y);
    const float right = smoothStep(0.0f, 1.0f, x - static_cast<float>(column));
    const float down = smoothStep(0.0f, 1.0f, y - static_cast<float>(row));
    const auto at = [&](int dx, int dy) {
        return random(wrap(column + dx, cells), wrap(row + dy, cells), seed);
    };
    const float above = at(0, 0) + (at(1, 0) - at(0, 0)) * right;
    const float below = at(0, 1) + (at(1, 1) - at(0, 1)) * right;
    return above + (below - above) * down;
}

// Small flat islands with furrows between them, as skin has.
cv::Mat makePores() {
    constexpr int kSize = 512;
    constexpr int kCells = 30;
    cv::Mat height(kSize, kSize, CV_32F);
    cv::parallel_for_(cv::Range(0, kSize), [&](cv::Range rows) {
        for (int row = rows.start; row < rows.end; ++row) {
            for (int column = 0; column < kSize; ++column) {
                const float x = static_cast<float>(column) / kSize * kCells;
                const float y = static_cast<float>(row) / kSize * kCells;
                float nearest = 9.0f;
                float second = 9.0f;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int cx = static_cast<int>(x) + dx;
                        const int cy = static_cast<int>(y) + dy;
                        const int wx = wrap(cx, kCells);
                        const int wy = wrap(cy, kCells);
                        const float away =
                            std::hypot(static_cast<float>(cx) + random(wx, wy, 1) - x,
                                       static_cast<float>(cy) + random(wx, wy, 2) - y);
                        if (away < nearest) {
                            second = nearest;
                            nearest = away;
                        } else {
                            second = std::min(second, away);
                        }
                    }
                }
                const float u = static_cast<float>(column) / kSize;
                const float v = static_cast<float>(row) / kSize;
                height.at<float>(row, column) =
                    smoothStep(0.0f, 0.45f, second - nearest) + 1.5f * noise(u, v, 13, 3);
            }
        }
    });
    cv::Mat pores(kSize, kSize, CV_8UC4);
    for (int row = 0; row < kSize; ++row) {
        for (int column = 0; column < kSize; ++column) {
            const auto at = [&](int dx, int dy) {
                return height.at<float>(wrap(row + dy, kSize), wrap(column + dx, kSize));
            };
            const float u = static_cast<float>(column) / kSize;
            const float v = static_cast<float>(row) / kSize;
            const float tint = 0.6f * noise(u, v, 5, 4) + 0.4f * noise(u, v, 17, 5);
            const float rough = 0.5f * noise(u, v, 4, 6) + 0.5f * noise(u, v, 24, 7);
            const auto byte = [](float value) {
                return static_cast<uchar>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
            };
            // Up is towards smaller v.
            pores.at<cv::Vec4b>(row, column) = {
                byte(tint), byte(0.5f + 1.2f * (at(0, 1) - at(0, -1))),
                byte(0.5f - 1.2f * (at(1, 0) - at(-1, 0))), byte(rough)};
        }
    }
    return pores;
}

}  // namespace

const AvatarStudio& AvatarStudio::get() {
    static const AvatarStudio studio = [] {
        AvatarStudio made;
        made.cube = makeCube();
        measureLights(made);
        made.reflection = makeReflection();
        made.skin = makeSkin();
        made.pores = makePores();
        return made;
    }();
    return studio;
}

}  // namespace mimora
