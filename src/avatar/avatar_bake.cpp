#include "avatar/avatar_bake.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <opencv2/core/utility.hpp>
#include <utility>

#include "avatar/avatar_prepare.h"

namespace mimora {
namespace {

constexpr float kHeadMm = 240.0f;
constexpr int kRays = 32;
constexpr float kFarthest = 0.15f;  // of the head's height: what is farther away shades nothing

struct Triangle {
    cv::Vec3f corner, side1, side2;
};

// A tree of boxes around triangles.
class Tree {
public:
    explicit Tree(std::vector<Triangle> triangles) : triangles_(std::move(triangles)) {
        if (!triangles_.empty()) build(0, triangles_.size());
    }

    // Distance to the nearest triangle, or `farthest`. `direction` has the length 1.
    float trace(const cv::Vec3f& from, const cv::Vec3f& direction, float nearest,
                float farthest) const {
        if (nodes_.empty()) return farthest;
        cv::Vec3f inverse;
        for (int i = 0; i < 3; ++i) {
            const float d = direction[i];
            inverse[i] = 1.0f / (std::abs(d) > 1e-9f ? d : 1e-9f);
        }
        std::size_t stack[64];
        int depth = 0;
        stack[depth++] = 0;
        while (depth > 0) {
            const Node& node = nodes_[stack[--depth]];
            float enter = nearest;
            float leave = farthest;
            for (int i = 0; i < 3; ++i) {
                const float a = (node.low[i] - from[i]) * inverse[i];
                const float b = (node.high[i] - from[i]) * inverse[i];
                enter = std::max(enter, std::min(a, b));
                leave = std::min(leave, std::max(a, b));
            }
            if (enter > leave) continue;
            if (node.count == 0) {
                stack[depth++] = node.first;
                stack[depth++] = node.second;
                continue;
            }
            for (std::size_t i = node.first; i < node.first + node.count; ++i) {
                farthest = hit(triangles_[i], from, direction, nearest, farthest);
            }
        }
        return farthest;
    }

private:
    struct Node {
        cv::Vec3f low, high;
        std::size_t first = 0;   // of the triangles, or a child
        std::size_t second = 0;  // the other child
        std::size_t count = 0;   // 0 in a node with children
    };

    static float hit(const Triangle& t, const cv::Vec3f& from, const cv::Vec3f& direction,
                     float nearest, float farthest) {
        const cv::Vec3f p = direction.cross(t.side2);
        const float det = t.side1.dot(p);
        if (std::abs(det) < 1e-20f) return farthest;
        const cv::Vec3f s = from - t.corner;
        const float u = s.dot(p) / det;
        if (u < 0.0f || u > 1.0f) return farthest;
        const cv::Vec3f q = s.cross(t.side1);
        const float v = direction.dot(q) / det;
        if (v < 0.0f || u + v > 1.0f) return farthest;
        const float distance = t.side2.dot(q) / det;
        return distance > nearest && distance < farthest ? distance : farthest;
    }

    std::size_t build(std::size_t begin, std::size_t end) {
        const std::size_t index = nodes_.size();
        nodes_.emplace_back();
        cv::Vec3f low = cv::Vec3f::all(std::numeric_limits<float>::max());
        cv::Vec3f high = -low;
        for (std::size_t i = begin; i < end; ++i) {
            const Triangle& t = triangles_[i];
            for (const cv::Vec3f& p : {t.corner, t.corner + t.side1, t.corner + t.side2}) {
                for (int k = 0; k < 3; ++k) {
                    low[k] = std::min(low[k], p[k]);
                    high[k] = std::max(high[k], p[k]);
                }
            }
        }
        nodes_[index].low = low;
        nodes_[index].high = high;
        if (end - begin <= 4) {
            nodes_[index].first = begin;
            nodes_[index].count = end - begin;
            return index;
        }
        const cv::Vec3f size = high - low;
        const int axis =
            size[0] > size[1] ? (size[0] > size[2] ? 0 : 2) : (size[1] > size[2] ? 1 : 2);
        const auto middle = [axis](const Triangle& t) {
            return t.corner[axis] + (t.side1[axis] + t.side2[axis]) / 3.0f;
        };
        const std::size_t half = begin + (end - begin) / 2;
        const auto at = [this](std::size_t i) {
            return triangles_.begin() + static_cast<std::ptrdiff_t>(i);
        };
        std::nth_element(at(begin), at(half), at(end), [&](const Triangle& a, const Triangle& b) {
            return middle(a) < middle(b);
        });
        const std::size_t first = build(begin, half);
        const std::size_t second = build(half, end);
        nodes_[index].first = first;
        nodes_[index].second = second;
        return index;
    }

    std::vector<Triangle> triangles_;
    std::vector<Node> nodes_;
};

void addTriangle(const AvatarMesh& mesh, std::size_t i, std::vector<Triangle>& triangles) {
    const cv::Vec3f& a = mesh.vertices[mesh.triangles[i]].position;
    triangles.push_back({a, mesh.vertices[mesh.triangles[i + 1]].position - a,
                         mesh.vertices[mesh.triangles[i + 2]].position - a});
}

// How much of a triangle of hair is there, from a few places of its picture.
float coverOf(const AvatarMesh& mesh, const AvatarMaterial& material, std::size_t triangle) {
    const cv::Mat& map = material.colourMap;
    if (map.empty()) return material.colour[3];
    const cv::Vec2f a = mesh.vertices[mesh.triangles[triangle]].texture;
    const cv::Vec2f b = mesh.vertices[mesh.triangles[triangle + 1]].texture;
    const cv::Vec2f c = mesh.vertices[mesh.triangles[triangle + 2]].texture;
    float sum = 0.0f;
    constexpr int kSteps = 6;
    int count = 0;
    for (int i = 0; i < kSteps; ++i) {
        for (int k = 0; i + k < kSteps; ++k) {
            const float u = (static_cast<float>(i) + 0.33f) / kSteps;
            const float v = (static_cast<float>(k) + 0.33f) / kSteps;
            const cv::Vec2f at = a + (b - a) * u + (c - a) * v;
            const auto pixel = [](float x, int size) {
                return std::min(size - 1,
                                static_cast<int>((x - std::floor(x)) * static_cast<float>(size)));
            };
            sum += map.at<cv::Vec4b>(pixel(at[1], map.rows), pixel(at[0], map.cols))[3] / 255.0f;
            ++count;
        }
    }
    return material.colour[3] * sum / static_cast<float>(count);
}

void addTriangles(const AvatarMesh& mesh, std::vector<Triangle>& triangles) {
    for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) addTriangle(mesh, i, triangles);
}

// Directions of a hemisphere about +z, more of them where the light counts more.
std::vector<cv::Vec3f> hemisphere() {
    std::vector<cv::Vec3f> directions;
    for (int i = 0; i < kRays; ++i) {
        const float part = (static_cast<float>(i) + 0.5f) / kRays;
        const float angle = 2.39996323f * static_cast<float>(i);
        const float across = std::sqrt(part);
        directions.emplace_back(across * std::cos(angle), across * std::sin(angle),
                                std::sqrt(1.0f - part));
    }
    return directions;
}

cv::Vec3f turnTo(const cv::Vec3f& normal, const cv::Vec3f& direction) {
    const cv::Vec3f other = std::abs(normal[0]) < 0.7f ? cv::Vec3f(1, 0, 0) : cv::Vec3f(0, 1, 0);
    const cv::Vec3f side = cv::normalize(normal.cross(other));
    return side * direction[0] + normal.cross(side) * direction[1] + normal * direction[2];
}

// Each vertex becomes the mean of itself and its neighbours.
void smooth(const AvatarMesh& mesh, const std::vector<std::uint32_t>& first, int rounds,
            std::vector<AvatarDetail>& details) {
    for (int round = 0; round < rounds; ++round) {
        std::vector<cv::Vec4f> sums(details.size());
        const auto add = [&](std::uint32_t to, std::uint32_t from) {
            const AvatarDetail& d = details[from];
            sums[to] += cv::Vec4f(d.curvature, d.thickness, d.occlusion, 1.0f);
        };
        for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t a = first[mesh.triangles[i + k]];
                const std::uint32_t b = first[mesh.triangles[i + (k + 1) % 3]];
                add(a, b);
                add(a, a);
            }
        }
        for (std::size_t i = 0; i < details.size(); ++i) {
            const cv::Vec4f& sum = sums[first[i]];
            if (sum[3] <= 0.0f) continue;
            details[i] = {sum[0] / sum[3], sum[1] / sum[3], sum[2] / sum[3]};
        }
    }
}

void addCurvature(const AvatarMesh& mesh, const std::vector<std::uint32_t>& first, float toMm,
                  std::vector<AvatarDetail>& details) {
    std::vector<cv::Vec2f> sums(details.size());
    for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
        for (std::size_t k = 0; k < 3; ++k) {
            const std::uint32_t a = first[mesh.triangles[i + k]];
            const std::uint32_t b = first[mesh.triangles[i + (k + 1) % 3]];
            const double length =
                cv::norm(mesh.vertices[a].position - mesh.vertices[b].position) * toMm;
            if (length <= 0.0) continue;
            const double bend = cv::norm(mesh.vertices[a].normal - mesh.vertices[b].normal);
            const cv::Vec2f value(static_cast<float>(bend / length), 1.0f);
            sums[a] += value;
            sums[b] += value;
        }
    }
    for (std::size_t i = 0; i < details.size(); ++i) {
        const cv::Vec2f& sum = sums[first[i]];
        if (sum[1] > 0.0f) details[i].curvature = sum[0] / sum[1];
    }
}

}  // namespace

std::vector<std::vector<AvatarDetail>> bakeAvatar(const AvatarModel& model) {
    std::vector<Triangle> solid;
    std::vector<Triangle> hair;
    for (const AvatarMesh& mesh : model.meshes) {
        const AvatarMaterial& material = model.materials[mesh.material];
        // Hair has holes that only its picture knows about. Brows and lashes shade nothing.
        if (material.surface == AvatarSurface::Hair &&
            (material.blended || material.alphaCutoff > 0.0f)) {
            for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
                if (coverOf(mesh, material, i) > 0.5f) addTriangle(mesh, i, hair);
            }
        }
        if (material.surface == AvatarSurface::Hair || material.blended ||
            material.alphaCutoff > 0.0f) {
            continue;
        }
        addTriangles(mesh, solid);
    }
    const Tree all(std::move(solid));
    const Tree hairs(std::move(hair));
    const std::vector<cv::Vec3f> directions = hemisphere();
    const float farthest = kFarthest * model.headHeight;
    const float nearest = 1e-3f * model.headHeight;
    const float toMm = kHeadMm / model.headHeight;

    std::vector<std::vector<AvatarDetail>> result;
    for (const AvatarMesh& mesh : model.meshes) {
        std::vector<AvatarDetail>& details = result.emplace_back(mesh.vertices.size());
        const std::vector<std::uint32_t> first = weldVertices(mesh.vertices);
        if (model.materials[mesh.material].surface == AvatarSurface::Drawn) continue;
        const bool skin = model.materials[mesh.material].surface == AvatarSurface::Skin;
        std::vector<Triangle> own;
        if (skin) addTriangles(mesh, own);
        const Tree inside(std::move(own));

        cv::parallel_for_(cv::Range(0, static_cast<int>(details.size())), [&](cv::Range range) {
            for (int i = range.start; i < range.end; ++i) {
                const std::size_t at = static_cast<std::size_t>(i);
                if (first[at] != at) continue;
                const AvatarVertex& vertex = mesh.vertices[at];
                const cv::Vec3f normal = cv::normalize(vertex.normal);
                float shade = 0.0f;
                for (const cv::Vec3f& direction : directions) {
                    const cv::Vec3f towards = turnTo(normal, direction);
                    float distance = all.trace(vertex.position, towards, nearest, farthest);
                    if (skin) distance = hairs.trace(vertex.position, towards, nearest, distance);
                    shade += 1.0f - distance / farthest;
                }
                details[at].occlusion = 1.0f - shade / kRays;
                if (skin) {
                    details[at].thickness =
                        toMm * inside.trace(vertex.position, -normal, nearest, 50.0f / toMm);
                }
            }
        });
        for (std::size_t i = 0; i < details.size(); ++i) details[i] = details[first[i]];
        addCurvature(mesh, first, toMm, details);
        smooth(mesh, first, 2, details);
    }
    return result;
}

}  // namespace mimora
