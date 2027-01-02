#include "avatar/avatar_prepare.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstring>
#include <limits>
#include <opencv2/core/utility.hpp>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>

namespace mimora {
namespace {

bool isUpper(char c) { return c >= 'A' && c <= 'Z'; }
bool isLower(char c) { return c >= 'a' && c <= 'z'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
char toLower(char c) { return isUpper(c) ? static_cast<char>(c - 'A' + 'a') : c; }

// "Wolf3D_EyeLeft" -> wolf, 3, d, eye, left
std::vector<std::string> splitWords(std::string_view name) {
    std::vector<std::string> words;
    bool open = false;
    for (std::size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (!isUpper(c) && !isLower(c) && !isDigit(c)) {
            open = false;
            continue;
        }
        if (open) {
            const char before = name[i - 1];
            const bool nextIsLower = i + 1 < name.size() && isLower(name[i + 1]);
            if (isDigit(c) != isDigit(before) || (isUpper(c) && isLower(before)) ||
                (isUpper(c) && isUpper(before) && nextIsLower)) {
                open = false;
            }
        }
        if (!open) words.emplace_back();
        open = true;
        words.back() += toLower(c);
    }
    return words;
}

std::string join(const std::vector<std::string>& words, std::size_t from = 0) {
    std::string text;
    for (std::size_t i = from; i < words.size(); ++i) text += words[i];
    return text;
}

const std::unordered_map<std::string, Blendshape>& shapesByName() {
    static const auto shapes = [] {
        std::unordered_map<std::string, Blendshape> result;
        for (std::size_t i = 0; i < kBlendshapeCount; ++i) {
            result.emplace(join(splitWords(kBlendshapeNames[i])), static_cast<Blendshape>(i));
        }
        return result;
    }();
    return shapes;
}

// Tries the whole name, then leaves out one word after the other at the front.
std::optional<Blendshape> findWithoutPrefix(const std::vector<std::string>& words) {
    for (std::size_t from = 0; from < words.size(); ++from) {
        const auto found = shapesByName().find(join(words, from));
        if (found != shapesByName().end()) return found->second;
    }
    return std::nullopt;
}

bool startsWith(const std::string& word, std::string_view start) {
    return word.compare(0, start.size(), start) == 0;
}

AvatarPart guessPart(std::string_view name) {
    const std::vector<std::string> words = splitWords(name);
    const auto has = [&](std::initializer_list<std::string_view> starts) {
        return std::any_of(words.begin(), words.end(), [&](const std::string& word) {
            return std::any_of(starts.begin(), starts.end(),
                               [&](std::string_view start) { return startsWith(word, start); });
        });
    };
    const auto is = [&](std::initializer_list<std::string_view> whole) {
        return std::any_of(words.begin(), words.end(), [&](const std::string& word) {
            return std::find(whole.begin(), whole.end(), word) != whole.end();
        });
    };
    if (has({"glass", "eyeglass", "eyewear", "headphone", "headset", "headband", "headwear",
             "facemask", "hairband"})) {
        return AvatarPart::Other;
    }
    if (has({"hair", "lash", "eyelash", "brow", "eyebrow", "beard", "moustache", "mustache"})) {
        return AvatarPart::Hair;
    }
    if (has({"teeth", "tooth", "tongue", "gum"})) return AvatarPart::Teeth;
    if (has({"eyelid"})) return AvatarPart::Skin;
    if (is({"eye", "eyes"}) ||
        has({"eyeball", "eyeleft", "eyeright", "cornea", "iris", "sclera"})) {
        return AvatarPart::Eye;
    }
    if (is({"head", "face", "body", "neck"}) || has({"skin"})) return AvatarPart::Skin;
    return AvatarPart::Other;
}

using Normals = std::vector<cv::Vec3f>;

// Weighted by the size of the triangles; vertices at the same place get the same normal.
Normals computeNormals(const AvatarMesh& mesh, const std::vector<std::uint32_t>& first,
                       const AvatarMorph* morph) {
    const auto place = [&](std::uint32_t i) {
        return morph ? mesh.vertices[i].position + morph->positions[i] : mesh.vertices[i].position;
    };
    Normals normals(mesh.vertices.size());
    for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
        const std::uint32_t* corner = &mesh.triangles[i];
        const cv::Vec3f a = place(corner[0]);
        const cv::Vec3f across = (place(corner[1]) - a).cross(place(corner[2]) - a);
        for (int k = 0; k < 3; ++k) normals[first[corner[k]]] += across;
    }
    for (std::size_t i = 0; i < normals.size(); ++i) {
        if (first[i] != i) continue;
        const float length = static_cast<float>(cv::norm(normals[i]));
        normals[i] = length > 0.0f ? normals[i] * (1.0f / length) : cv::Vec3f(0.0f, 0.0f, 1.0f);
    }
    for (std::size_t i = 0; i < normals.size(); ++i) normals[i] = normals[first[i]];
    return normals;
}

struct Bounds {
    cv::Vec3f low = cv::Vec3f::all(std::numeric_limits<float>::max());
    cv::Vec3f high = cv::Vec3f::all(std::numeric_limits<float>::lowest());

    void add(const cv::Vec3f& p) {
        for (int i = 0; i < 3; ++i) {
            low[i] = std::min(low[i], p[i]);
            high[i] = std::max(high[i], p[i]);
        }
    }
    cv::Vec3f size() const { return high - low; }
    cv::Vec3f middle() const { return (low + high) * 0.5f; }
};

Bounds boundsOf(const AvatarMesh& mesh) {
    Bounds bounds;
    for (const AvatarVertex& vertex : mesh.vertices) bounds.add(vertex.position);
    return bounds;
}

// The lowest place that opening the jaw takes along by at least half of the way.
std::optional<float> findChin(const AvatarMesh& mesh) {
    for (const AvatarMorph& morph : mesh.morphs) {
        if (morph.shape != Blendshape::JawOpen || morph.positions.size() != mesh.vertices.size()) {
            continue;
        }
        double most = 0.0;
        for (const cv::Vec3f& delta : morph.positions) most = std::max(most, cv::norm(delta));
        if (most <= 0.0) continue;
        float chin = std::numeric_limits<float>::max();
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            if (cv::norm(morph.positions[i]) < 0.5 * most) continue;
            chin = std::min(chin, mesh.vertices[i].position[1]);
        }
        return chin;
    }
    return std::nullopt;
}

// Without a jaw to go by: a head is about 1.3 times as high as it is wide.
float guessChin(const AvatarMesh& mesh, const Bounds& bounds) {
    constexpr int kSlices = 64;
    std::vector<Bounds> slices(kSlices);
    const float step = bounds.size()[1] / kSlices;
    for (const AvatarVertex& vertex : mesh.vertices) {
        const int slice = static_cast<int>((bounds.high[1] - vertex.position[1]) / step);
        slices[static_cast<std::size_t>(std::clamp(slice, 0, kSlices - 1))].add(vertex.position);
    }
    float width = 0.0f;
    for (int i = 0; i < kSlices; ++i) {
        const Bounds& slice = slices[static_cast<std::size_t>(i)];
        const float depth = step * static_cast<float>(i);
        if (width > 0.0f && depth >= 1.3f * width) return bounds.high[1] - depth;
        width = std::max(width, slice.high[0] - slice.low[0]);
    }
    return bounds.low[1];
}

// Fits a ball by least squares: |p|^2 = 2 p.c + k. Works for the front half of an eye as well.
cv::Vec3f centreOfBall(const AvatarMesh& mesh) {
    const Bounds bounds = boundsOf(mesh);
    const cv::Vec3f middle = bounds.middle();
    cv::Matx44d sums = cv::Matx44d::zeros();
    cv::Vec4d right;
    for (const AvatarVertex& vertex : mesh.vertices) {
        const cv::Vec3d p = vertex.position - middle;
        const cv::Vec4d row(2.0 * p[0], 2.0 * p[1], 2.0 * p[2], 1.0);
        sums += row * row.t();
        right += row * p.dot(p);
    }
    cv::Vec4d solved;
    if (!cv::solve(sums, right, solved, cv::DECOMP_CHOLESKY)) return middle;
    const cv::Vec3f offset(static_cast<float>(solved[0]), static_cast<float>(solved[1]),
                           static_cast<float>(solved[2]));
    // Something that is no ball, such as a flat iris, gives a centre far away.
    const float widest = std::max({bounds.size()[0], bounds.size()[1], bounds.size()[2]});
    return cv::norm(offset) < widest ? middle + offset : middle;
}

// The triangles on one side of x, with only the vertices they use.
AvatarMesh takeSide(const AvatarMesh& mesh, float x, bool above) {
    AvatarMesh side;
    side.material = mesh.material;
    side.followsHead = mesh.followsHead;
    constexpr std::uint32_t kUnused = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> places(mesh.vertices.size(), kUnused);
    std::vector<std::uint32_t> kept;
    for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
        float middle = 0.0f;
        for (std::size_t k = 0; k < 3; ++k) {
            middle += mesh.vertices[mesh.triangles[i + k]].position[0] / 3.0f;
        }
        if ((middle > x) != above) continue;
        for (std::size_t k = 0; k < 3; ++k) {
            std::uint32_t& place = places[mesh.triangles[i + k]];
            if (place == kUnused) {
                place = static_cast<std::uint32_t>(kept.size());
                kept.push_back(mesh.triangles[i + k]);
            }
            side.triangles.push_back(place);
        }
    }
    for (const std::uint32_t i : kept) side.vertices.push_back(mesh.vertices[i]);
    for (const AvatarMorph& morph : mesh.morphs) {
        AvatarMorph& part = side.morphs.emplace_back();
        part.name = morph.name;
        part.shape = morph.shape;
        for (const std::uint32_t i : kept) {
            part.positions.push_back(morph.positions[i]);
            if (!morph.normals.empty()) part.normals.push_back(morph.normals[i]);
        }
    }
    return side;
}

}  // namespace

std::optional<Blendshape> matchBlendshape(std::string_view name) {
    std::vector<std::string> words = splitWords(name);
    while (!words.empty() && isDigit(words.back().front())) words.pop_back();  // "jawOpen.001"
    if (words.empty()) return std::nullopt;
    for (std::string* word : {&words.front(), &words.back()}) {
        if (*word == "l") *word = "left";
        if (*word == "r") *word = "right";
    }
    if (const auto shape = findWithoutPrefix(words)) return shape;

    const auto isSide = [](const std::string& word) { return word == "left" || word == "right"; };
    if (isSide(words.front())) {
        std::rotate(words.begin(), words.begin() + 1, words.end());
        if (const auto shape = findWithoutPrefix(words)) return shape;
    }
    if (isSide(words.back())) {
        words.pop_back();
        return findWithoutPrefix(words);
    }
    return std::nullopt;
}

std::size_t matchMorphs(AvatarModel& model) {
    std::bitset<kBlendshapeCount> found;
    for (AvatarMesh& mesh : model.meshes) {
        for (AvatarMorph& morph : mesh.morphs) {
            morph.shape = matchBlendshape(morph.name);
            if (morph.shape) found.set(static_cast<std::size_t>(*morph.shape));
        }
    }
    return found.count();
}

AvatarPart guessPart(std::string_view meshName, std::string_view materialName) {
    const AvatarPart part = guessPart(materialName);
    return part != AvatarPart::Other ? part : guessPart(meshName);
}

AvatarSurface surfaceOf(AvatarPart part) noexcept {
    switch (part) {
        case AvatarPart::Skin:
            return AvatarSurface::Skin;
        case AvatarPart::Eye:
            return AvatarSurface::Eye;
        case AvatarPart::Hair:
            return AvatarSurface::Hair;
        case AvatarPart::Teeth:
        case AvatarPart::Other:
            break;
    }
    return AvatarSurface::Plain;
}

std::vector<std::uint32_t> weldVertices(const std::vector<AvatarVertex>& vertices) {
    struct Hash {
        std::size_t operator()(const std::array<std::uint32_t, 3>& key) const {
            std::uint64_t hash = 14695981039346656037ull;
            for (const std::uint32_t part : key) hash = (hash ^ part) * 1099511628211ull;
            return static_cast<std::size_t>(hash ^ (hash >> 32));
        }
    };
    std::unordered_map<std::array<std::uint32_t, 3>, std::uint32_t, Hash> places;
    places.reserve(vertices.size());
    std::vector<std::uint32_t> first(vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        std::array<std::uint32_t, 3> key{};
        for (int k = 0; k < 3; ++k) {
            const float value = vertices[i].position[k] + 0.0f;  // makes -0 a 0
            std::memcpy(&key[static_cast<std::size_t>(k)], &value, sizeof(value));
        }
        first[i] = places.emplace(key, static_cast<std::uint32_t>(i)).first->second;
    }
    return first;
}

void completeNormals(AvatarModel& model) {
    for (AvatarMesh& mesh : model.meshes) {
        const bool restMissing =
            std::any_of(mesh.vertices.begin(), mesh.vertices.end(),
                        [](const AvatarVertex& vertex) { return cv::norm(vertex.normal) < 1e-3; });
        std::vector<AvatarMorph*> missing;
        for (AvatarMorph& morph : mesh.morphs) {
            if (morph.normals.empty() && morph.positions.size() == mesh.vertices.size()) {
                missing.push_back(&morph);
            }
        }
        if (!restMissing && missing.empty()) continue;

        const std::vector<std::uint32_t> first = weldVertices(mesh.vertices);
        const Normals rest = computeNormals(mesh, first, nullptr);
        if (restMissing) {
            for (std::size_t i = 0; i < rest.size(); ++i) mesh.vertices[i].normal = rest[i];
        }
        // The difference to the computed normals, so that the file's own ones keep their look.
        cv::parallel_for_(cv::Range(0, static_cast<int>(missing.size())), [&](cv::Range range) {
            for (int m = range.start; m < range.end; ++m) {
                AvatarMorph& morph = *missing[static_cast<std::size_t>(m)];
                Normals moved = computeNormals(mesh, first, &morph);
                for (std::size_t i = 0; i < moved.size(); ++i) moved[i] -= rest[i];
                morph.normals = std::move(moved);
            }
        });
    }
}

std::optional<std::size_t> findHeadMesh(const AvatarModel& model) {
    std::optional<std::size_t> head;
    std::ptrdiff_t most = 0;
    for (std::size_t i = 0; i < model.meshes.size(); ++i) {
        const AvatarMesh& mesh = model.meshes[i];
        const bool skin = mesh.material < model.materials.size() &&
                          model.materials[mesh.material].surface == AvatarSurface::Skin;
        // Lashes and teeth often have the same expressions as the skin.
        const std::ptrdiff_t score =
            2 * std::count_if(mesh.morphs.begin(), mesh.morphs.end(),
                              [](const AvatarMorph& morph) { return morph.shape.has_value(); }) +
            (skin ? 1 : 0);
        if (score > most) {
            most = score;
            head = i;
        }
    }
    return head;
}

void placeHead(AvatarModel& model, std::size_t headMesh) {
    const AvatarMesh& mesh = model.meshes.at(headMesh);
    if (mesh.vertices.empty()) throw std::runtime_error("The avatar's head has no vertices");
    const Bounds all = boundsOf(mesh);
    if (!(all.size()[1] > 0.0f)) throw std::runtime_error("The avatar's head is flat");

    float chin = findChin(mesh).value_or(guessChin(mesh, all));
    if (all.high[1] - chin < 0.02f * all.size()[1]) chin = all.low[1];
    Bounds head;
    for (const AvatarVertex& vertex : mesh.vertices) {
        if (vertex.position[1] >= chin) head.add(vertex.position);
    }
    model.headHeight = all.high[1] - chin;
    model.headCentre = {head.middle()[0], chin + 0.5f * model.headHeight, head.middle()[2]};
    model.neck = {head.middle()[0], chin + 0.05f * model.headHeight,
                  head.middle()[2] - 0.08f * model.headHeight};
}

void placeEyes(AvatarModel& model) {
    const auto isEye = [&](const AvatarMesh& mesh) {
        return !mesh.vertices.empty() && mesh.material < model.materials.size() &&
               model.materials[mesh.material].surface == AvatarSurface::Eye;
    };
    const std::size_t count = model.meshes.size();
    for (std::size_t i = 0; i < count; ++i) {
        const cv::Vec3f size = boundsOf(model.meshes[i]).size();
        if (!isEye(model.meshes[i]) || size[0] < 2.0f * size[1]) continue;
        const float middle = boundsOf(model.meshes[i]).middle()[0];
        AvatarMesh left = takeSide(model.meshes[i], middle, true);
        AvatarMesh right = takeSide(model.meshes[i], middle, false);
        if (left.vertices.empty() || right.vertices.empty()) continue;
        model.meshes[i] = std::move(left);
        model.meshes.push_back(std::move(right));
    }
    for (AvatarMesh& mesh : model.meshes) {
        if (!isEye(mesh)) continue;
        mesh.eyeCentre = centreOfBall(mesh);
        mesh.leftEye = (*mesh.eyeCentre)[0] > model.headCentre[0];
    }
}

}  // namespace mimora
