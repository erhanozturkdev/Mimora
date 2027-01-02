#include "avatar/avatar_renderer.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>
#include <numeric>
#include <opencv2/core/utility.hpp>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

#include "avatar/avatar_bake.h"
#include "avatar/avatar_shaders.h"
#include "avatar/avatar_studio.h"

using Microsoft::WRL::ComPtr;

namespace mimora {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kSmallestWeight = 0.002f;
constexpr float kFocal = 5.145f;  // 1 / tan of half the camera's angle, 22 degrees
constexpr float kEyeSideways = 0.52f;
constexpr float kEyeUpwards = 0.42f;
// The tracker's camera is this many head heights in front of position 0.
constexpr float kTrackedDistance = 2.7f;
constexpr UINT kStrandCopies = 4;
constexpr float kStrandAlpha = 0.26f;  // of each copy; all four together hide 70%
constexpr UINT kSamples = 4;
constexpr UINT kShadowSize = 1024;
constexpr float kShadowReach = 1.7f;  // of the light's camera around the head, in head heights
constexpr float kShadowDepth = 2.5f;  // its depth over its width
constexpr std::size_t kMostVertices = 4'000'000;

double millisecondsSince(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

struct DeviceLost : std::runtime_error {
    using std::runtime_error::runtime_error;
};

void check(HRESULT result, const std::string& what) {
    if (SUCCEEDED(result)) return;
    char code[16];
    std::snprintf(code, sizeof(code), "0x%08lX", static_cast<unsigned long>(result));
    const std::string text = "Avatar: " + what + " failed (" + code + ")";
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ||
        result == DXGI_ERROR_DEVICE_HUNG || result == DXGI_ERROR_DRIVER_INTERNAL_ERROR) {
        throw DeviceLost(text);
    }
    throw std::runtime_error(text);
}

template <typename T>
void setName(T& object, const std::string& name) {
    object->SetPrivateData(WKPDID_D3DDebugObjectName, static_cast<UINT>(name.size()), name.c_str());
}

// ---- What the shaders read. The layouts are those of avatar_shaders.h. ----

struct MoveConstants {
    cv::Vec3f neck;
    UINT vertexCount;
    cv::Vec3f headAxis;
    float headAngle;
    cv::Vec3f eyeAxis;
    float eyeAngle;
    cv::Vec3f eyeCentre;
    float deltaScale;
    cv::Vec3f shift;
    UINT morphed;
    std::array<float, kBlendshapeCount> weights;
};
static_assert(sizeof(MoveConstants) == 80 + 13 * 16);

struct FrameConstants {
    cv::Matx44f viewProjection;
    cv::Matx44f lightProjection;
    cv::Vec3f camera;
    float toMm;
    cv::Vec3f keyDirection;
    float keyDiffuse;
    cv::Vec3f rimDirection;
    float rimDiffuse;
    cv::Vec4f harmonics[9];
    cv::Vec3f background;
    float transparent;
    float pictureSize[2], shadowOffset, shadowDepth;
    float maxCurvature, cubeLevels, exposure, unused;
};
static_assert(sizeof(FrameConstants) == 128 + 48 + 144 + 48);

struct MaterialConstants {
    cv::Vec4f colour;
    float metallic, roughness, alphaCutoff;
    UINT hasNormalMap;
    UINT doubleSided;
    float layer, poreTiles, spread;
};
static_assert(sizeof(MaterialConstants) == 48);

struct StillVertex {  // the parts of a vertex that never change
    cv::Vec2f texture;
    AvatarDetail detail;
};
static_assert(sizeof(StillVertex) == 20);

struct MovingVertex {
    cv::Vec3f position, normal;
    cv::Vec4f tangent;
};
struct RestingVertex {
    MovingVertex vertex;
    float head;  // how much it turns with the head
};
static_assert(sizeof(RestingVertex) == 44 && sizeof(MovingVertex) == 40 && sizeof(cv::hfloat) == 2);

// ---- The model as the graphics card wants it, kept for a new device. ----

struct ReadyMesh {
    std::vector<RestingVertex> resting;
    std::vector<StillVertex> still;
    std::vector<std::uint32_t> triangles;
    // The changes of vertex i are starts[i] to starts[i + 1].
    std::vector<std::uint32_t> starts, shapes;
    std::vector<std::array<cv::hfloat, 6>> deltas;
    std::bitset<kBlendshapeCount> usedShapes;
    std::size_t material = 0;
    cv::Vec3f middle;
    bool followsHead = true;
    std::optional<cv::Vec3f> eyeCentre;
    bool leftEye = false;
};

// What the renderer adds to a material.
struct Look {
    float layer = 0.0f;      // how much nearer than it is, for layers on the same place
    float poreTiles = 1.0f;  // how often the fine relief of skin repeats in the picture
    bool strands = false;    // hairs that are thinner than a pixel
};

struct ReadyModel {
    std::vector<ReadyMesh> meshes;
    std::vector<AvatarMaterial> materials;
    std::vector<Look> looks;  // one for each material
    cv::Vec3f neck, headCentre;
    float headHeight = 0.0f;
};

bool isFinite(const cv::Vec3f& v) {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

void checkModel(const AvatarModel& model) {
    const auto fail = [](const std::string& text) { throw std::runtime_error("Avatar: " + text); };
    if (model.meshes.empty()) fail("the model has no meshes");
    if (!(model.headHeight > 0.0f) || !std::isfinite(model.headHeight) || !isFinite(model.neck) ||
        !isFinite(model.headCentre)) {
        fail("the place of the head is not valid");
    }
    for (std::size_t m = 0; m < model.materials.size(); ++m) {
        const AvatarMaterial& material = model.materials[m];
        for (const cv::Mat* map :
             {&material.colourMap, &material.normalMap, &material.roughnessMap}) {
            if (map->empty()) continue;
            if (map->type() != CV_8UC4) {
                fail("a picture of material " + std::to_string(m) + " is not 8-bit BGRA");
            }
            if (map->cols > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
                map->rows > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
                fail("a picture of material " + std::to_string(m) + " is too large");
            }
        }
    }
    for (std::size_t m = 0; m < model.meshes.size(); ++m) {
        const AvatarMesh& mesh = model.meshes[m];
        const std::string name = "mesh " + std::to_string(m);
        if (mesh.vertices.empty() || mesh.triangles.empty()) fail(name + " is empty");
        if (mesh.vertices.size() > kMostVertices) fail(name + " has too many vertices");
        if (mesh.triangles.size() % 3 != 0) fail(name + " has an incomplete triangle");
        if (mesh.material >= model.materials.size()) fail(name + " has no material");
        for (const std::uint32_t i : mesh.triangles) {
            if (i >= mesh.vertices.size()) fail(name + " has a triangle without a vertex");
        }
        for (const AvatarVertex& vertex : mesh.vertices) {
            if (!isFinite(vertex.position) || !isFinite(vertex.normal)) {
                fail(name + " has a vertex that is not a number");
            }
        }
        for (const AvatarMorph& morph : mesh.morphs) {
            if (morph.positions.size() != mesh.vertices.size() ||
                (!morph.normals.empty() && morph.normals.size() != mesh.vertices.size())) {
                fail("morph target \"" + morph.name + "\" of " + name + " has the wrong length");
            }
            for (const cv::Vec3f& delta : morph.positions) {
                if (!isFinite(delta)) {
                    fail("morph target \"" + morph.name + "\" has a value that is not a number");
                }
            }
        }
    }
}

// Lists the changes by vertex, without those that are zero.
void addMorphs(const AvatarMesh& mesh, float headHeight, ReadyMesh& ready) {
    std::vector<const AvatarMorph*> morphs;
    for (const AvatarMorph& morph : mesh.morphs) {
        if (morph.shape) morphs.push_back(&morph);
    }
    if (morphs.empty()) return;
    const float smallest = 1e-6f * headHeight;
    const auto half = [](float value) { return cv::hfloat(value); };
    ready.starts.push_back(0);
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        for (const AvatarMorph* morph : morphs) {
            const cv::Vec3f& p = morph->positions[i];
            const cv::Vec3f n = morph->normals.empty() ? cv::Vec3f() : morph->normals[i];
            if (p.dot(p) < smallest * smallest && n.dot(n) < 1e-6f) continue;
            const std::size_t shape = static_cast<std::size_t>(*morph->shape);
            ready.usedShapes.set(shape);
            ready.shapes.push_back(static_cast<std::uint32_t>(shape));
            ready.deltas.push_back({half(p[0] / headHeight), half(p[1] / headHeight),
                                    half(p[2] / headHeight), half(n[0]), half(n[1]), half(n[2])});
        }
        ready.starts.push_back(static_cast<std::uint32_t>(ready.shapes.size()));
    }
}

// From the inside out, which is from back to front wherever the camera is: hair lies in layers.
void sortTriangles(const std::vector<AvatarVertex>& vertices, const cv::Vec3f& centre,
                   std::vector<std::uint32_t>& triangles) {
    std::vector<std::pair<float, std::array<std::uint32_t, 3>>> order;
    for (std::size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const std::array<std::uint32_t, 3> t{triangles[i], triangles[i + 1], triangles[i + 2]};
        const cv::Vec3f middle =
            (vertices[t[0]].position + vertices[t[1]].position + vertices[t[2]].position) / 3.0f;
        const cv::Vec3f away = middle - centre;
        order.emplace_back(away.dot(away), t);
    }
    std::stable_sort(order.begin(), order.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    triangles.clear();
    for (const auto& [distance, t] : order) triangles.insert(triangles.end(), t.begin(), t.end());
}

// From how large the head is in its picture.
float countPoreTiles(const AvatarModel& model, std::size_t material) {
    double area = 0.0;
    double pictureArea = 0.0;
    for (const AvatarMesh& mesh : model.meshes) {
        if (mesh.material != material) continue;
        for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
            const AvatarVertex& a = mesh.vertices[mesh.triangles[i]];
            const AvatarVertex& b = mesh.vertices[mesh.triangles[i + 1]];
            const AvatarVertex& c = mesh.vertices[mesh.triangles[i + 2]];
            if (a.head < 0.5f) continue;
            area += cv::norm((b.position - a.position).cross(c.position - a.position));
            const cv::Vec2f u = b.texture - a.texture;
            const cv::Vec2f v = c.texture - a.texture;
            pictureArea += std::abs(u[0] * v[1] - u[1] * v[0]);
        }
    }
    if (area <= 0.0 || pictureArea <= 0.0) return 1.0f;
    const double tile = AvatarStudio::kPoresWidth / 240.0 * model.headHeight;
    return static_cast<float>(
        std::clamp(std::round(std::sqrt(area / pictureArea) / tile), 1.0, 500.0));
}

// Whether most of the material's triangles are narrower than half a millimetre.
bool hasStrands(const AvatarModel& model, std::size_t material) {
    std::size_t narrow = 0;
    std::size_t all = 0;
    for (const AvatarMesh& mesh : model.meshes) {
        if (mesh.material != material) continue;
        for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
            const cv::Vec3f& a = mesh.vertices[mesh.triangles[i]].position;
            const cv::Vec3f& b = mesh.vertices[mesh.triangles[i + 1]].position;
            const cv::Vec3f& c = mesh.vertices[mesh.triangles[i + 2]].position;
            const double longest = std::max({cv::norm(b - a), cv::norm(c - b), cv::norm(a - c)});
            const double width = cv::norm((b - a).cross(c - a)) / std::max(longest, 1e-12);
            if (width < 0.002 * model.headHeight) ++narrow;
            ++all;
        }
    }
    return 2 * narrow > all;
}

std::vector<Look> chooseLooks(const AvatarModel& model) {
    std::vector<Look> looks(model.materials.size());
    int layers = 0;
    for (const AvatarMesh& mesh : model.meshes) {  // in the order of the file
        const AvatarMaterial& material = model.materials[mesh.material];
        Look& look = looks[mesh.material];
        const bool seeThrough = material.blended || material.alphaCutoff > 0.0f;
        if (look.layer != 0.0f || material.surface == AvatarSurface::Hair) continue;
        if (seeThrough) look.layer = 0.0003f * model.headHeight * static_cast<float>(++layers);
        // Closed lids of many models cut into the eye. The eye gives way by 3 mm.
        if (material.surface == AvatarSurface::Eye) look.layer -= 0.012f * model.headHeight;
    }
    for (std::size_t i = 0; i < looks.size(); ++i) {
        if (model.materials[i].surface == AvatarSurface::Skin) {
            looks[i].poreTiles = countPoreTiles(model, i);
        }
        const AvatarMaterial& material = model.materials[i];
        looks[i].strands = material.surface == AvatarSurface::Hair && !material.blended &&
                           material.alphaCutoff <= 0.0f && hasStrands(model, i);
    }
    return looks;
}

// Where the file has none. Vertices are not shared across the seams of a picture, so the
// directions on its two sides stay apart.
void completeTangents(const AvatarMesh& mesh, std::vector<RestingVertex>& vertices) {
    std::vector<cv::Vec3f> right(vertices.size()), down(vertices.size());
    for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
        const std::uint32_t* corner = &mesh.triangles[i];
        const AvatarVertex& a = mesh.vertices[corner[0]];
        const cv::Vec3f side1 = mesh.vertices[corner[1]].position - a.position;
        const cv::Vec3f side2 = mesh.vertices[corner[2]].position - a.position;
        const cv::Vec2f uv1 = mesh.vertices[corner[1]].texture - a.texture;
        const cv::Vec2f uv2 = mesh.vertices[corner[2]].texture - a.texture;
        // Not divided by the area in the picture, so that large triangles count more.
        const float side = uv1[0] * uv2[1] - uv1[1] * uv2[0] < 0.0f ? -1.0f : 1.0f;
        for (int k = 0; k < 3; ++k) {
            right[corner[k]] += (side1 * uv2[1] - side2 * uv1[1]) * side;
            down[corner[k]] += (side2 * uv1[0] - side1 * uv2[0]) * side;
        }
    }
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        MovingVertex& vertex = vertices[i].vertex;
        if (std::abs(vertex.tangent[3]) > 0.5f) continue;
        const cv::Vec3f& n = vertex.normal;
        cv::Vec3f t = right[i] - n * n.dot(right[i]);
        if (cv::norm(t) <= 1e-12)
            t = n.cross(std::abs(n[1]) < 0.9f ? cv::Vec3f(0, -1, 0) : cv::Vec3f(1, 0, 0));
        t = cv::normalize(t);
        // glTF: the third axis is up in the picture, while v grows downwards.
        const float direction = n.cross(t).dot(down[i]) > 0.0f ? -1.0f : 1.0f;
        vertex.tangent = {t[0], t[1], t[2], direction};
    }
}

ReadyModel makeReady(const AvatarModel& model) {
    checkModel(model);
    const std::vector<std::vector<AvatarDetail>> details = bakeAvatar(model);
    ReadyModel ready;
    ready.materials = model.materials;
    ready.looks = chooseLooks(model);
    ready.neck = model.neck;
    ready.headCentre = model.headCentre;
    ready.headHeight = model.headHeight;
    ready.meshes.resize(model.meshes.size());
    cv::parallel_for_(cv::Range(0, static_cast<int>(model.meshes.size())), [&](cv::Range range) {
        for (int m = range.start; m < range.end; ++m) {
            const AvatarMesh& mesh = model.meshes[static_cast<std::size_t>(m)];
            const std::vector<AvatarDetail>& detail = details[static_cast<std::size_t>(m)];
            ReadyMesh& to = ready.meshes[static_cast<std::size_t>(m)];
            cv::Vec3d sum;
            for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
                const AvatarVertex& vertex = mesh.vertices[i];
                const float head = std::clamp(vertex.head, 0.0f, 1.0f);
                to.resting.push_back({{vertex.position, vertex.normal, vertex.tangent},
                                      mesh.followsHead ? head : 0.0f});
                to.still.push_back({vertex.texture, detail[i]});
                sum += vertex.position;
            }
            completeTangents(mesh, to.resting);
            to.middle = sum * (1.0 / static_cast<double>(mesh.vertices.size()));
            to.triangles = mesh.triangles;
            to.material = mesh.material;
            to.followsHead = mesh.followsHead;
            to.eyeCentre = mesh.eyeCentre;
            to.leftEye = mesh.leftEye;
            const AvatarMaterial& material = model.materials[mesh.material];
            if (material.surface == AvatarSurface::Hair || material.blended) {
                sortTriangles(mesh.vertices, model.headCentre, to.triangles);
            }
            addMorphs(mesh, model.headHeight, to);
        }
    });
    return ready;
}

// ---- The pose. ----

struct Turn {
    cv::Vec3f axis{0.0f, 1.0f, 0.0f};
    float angle = 0.0f;
};

Turn turnOf(const cv::Matx33f& r) {
    const cv::Vec3f v(r(2, 1) - r(1, 2), r(0, 2) - r(2, 0), r(1, 0) - r(0, 1));
    const float sine = static_cast<float>(cv::norm(v));
    const float cosine = r(0, 0) + r(1, 1) + r(2, 2) - 1.0f;
    if (sine < 1e-6f) return {{0.0f, 1.0f, 0.0f}, cosine > 0.0f ? 0.0f : 3.14159265f};
    return {v * (1.0f / sine), std::atan2(sine, cosine)};
}

Turn eyeTurn(const BlendshapeWeights& w, bool left) {
    using B = Blendshape;
    const float out = w[left ? B::EyeLookOutLeft : B::EyeLookOutRight] -
                      w[left ? B::EyeLookInLeft : B::EyeLookInRight];
    const float up = w[left ? B::EyeLookUpLeft : B::EyeLookUpRight] -
                     w[left ? B::EyeLookDownLeft : B::EyeLookDownRight];
    // The left side of the character is at +x.
    const float yaw = (left ? out : -out) * kEyeSideways;
    const float pitch = -up * kEyeUpwards;
    const cv::Matx33f sideways(std::cos(yaw), 0, std::sin(yaw), 0, 1, 0, -std::sin(yaw), 0,
                               std::cos(yaw));
    const cv::Matx33f upwards(1, 0, 0, 0, std::cos(pitch), -std::sin(pitch), 0, std::sin(pitch),
                              std::cos(pitch));
    return turnOf(sideways * upwards);
}

bool looksAround(const std::bitset<kBlendshapeCount>& shapes) {
    for (std::size_t i = static_cast<std::size_t>(Blendshape::EyeLookDownLeft);
         i <= static_cast<std::size_t>(Blendshape::EyeLookUpRight); ++i) {
        if (shapes[i]) return true;
    }
    return false;
}

void checkPose(const AvatarPose& pose) {
    const auto finite = [](float value) { return std::isfinite(value); };
    if (!std::all_of(pose.rotation.val, pose.rotation.val + 9, finite) ||
        !std::all_of(pose.weights.values().begin(), pose.weights.values().end(), finite) ||
        !isFinite(pose.position)) {
        throw std::runtime_error("Avatar: the pose has a value that is not a number");
    }
}

// ---- Shaders. ----

// Compiled once for the whole program. d3dcompiler_47.dll is a part of Windows.
ComPtr<ID3DBlob> compile(const std::string& source, const char* entry, const char* target,
                         const std::string& name) {
    static std::mutex mutex;
    static std::map<std::string, ComPtr<ID3DBlob>> finished;
    const std::lock_guard<std::mutex> lock(mutex);
    ComPtr<ID3DBlob>& code = finished[name];
    if (code) return code;
    ComPtr<ID3DBlob> messages;
    const HRESULT result = D3DCompile(
        source.data(), source.size(), name.c_str(), nullptr, nullptr, entry, target,
        D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &messages);
    if (FAILED(result)) {
        code.Reset();
        std::string text = "Avatar: shader " + name + " cannot be compiled";
        if (messages) {
            text += ":\n";
            text += static_cast<const char*>(messages->GetBufferPointer());
        }
        throw std::runtime_error(text);
    }
    return code;
}

enum class Mode { Solid, Covered, Blended };

// ---- Everything that lives on one device. ----

struct Picture {
    ComPtr<ID3D11ShaderResourceView> view;
};

struct CardMesh {
    ComPtr<ID3D11Buffer> still, triangles;
    ComPtr<ID3D11ShaderResourceView> rest, starts, shapes, deltas, moved;
    ComPtr<ID3D11UnorderedAccessView> movedTarget;
    UINT indexCount = 0;
};

struct CardMaterial {
    Picture colour, normal, roughness;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11PixelShader> first, second;  // second: over the first, for what is see-through
    bool covered = false;                     // `first` cuts out
    bool doubleSided = false;
    bool strands = false;
    bool castsShadow = true;
};

struct CardModel {
    std::vector<CardMesh> meshes;
    std::vector<CardMaterial> materials;
};

class Graphics {
public:
    explicit Graphics(AvatarGraphics wanted) {
        createDevice(wanted);
        createShaders();
        createStates();
        createStudio();
        createShadowMap();
        for (Timer& timer : timers_) {
            D3D11_QUERY_DESC description{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
            check(device_->CreateQuery(&description, &timer.span), "creating a timer");
            description.Query = D3D11_QUERY_TIMESTAMP;
            check(device_->CreateQuery(&description, &timer.begin), "creating a timer");
            check(device_->CreateQuery(&description, &timer.end), "creating a timer");
        }
    }

    ~Graphics() {
        context_->ClearState();
        context_->Flush();
    }
    Graphics(const Graphics&) = delete;
    Graphics& operator=(const Graphics&) = delete;

    const std::string& name() const { return name_; }
    bool isSoftware() const { return software_; }
    double graphicsMs() const { return graphicsMs_; }

    void setModel(const ReadyModel& model) {
        card_ = upload(model);
        previousIsValid_ = false;
    }

    void draw(const ReadyModel& model, const AvatarPose& pose, const AvatarRendererOptions& options,
              cv::Mat& bgr, cv::Mat* alpha, AvatarDrawTimes& times) {
        const Clock::time_point start = Clock::now();
        if (size_ != options.size || transparent_ != (alpha != nullptr)) {
            createTargets(options.size, alpha != nullptr);
        }
        Timer* timer = startTimer();
        giveOrders(model, pose, options);
        const std::size_t written = frame_++ % returns_.size();
        context_->CopyResource(returns_[written].Get(), packed_.Get());
        if (timer) {
            context_->End(timer->end.Get());
            context_->End(timer->span.Get());
            timer->running = true;
        }
        context_->Flush();
        times.processorMs = millisecondsSince(start);

        const Clock::time_point waiting = Clock::now();
        const bool usePrevious = options.delayed && previousIsValid_;
        const std::size_t wanted = usePrevious ? frame_ % returns_.size() : written;
        previousIsValid_ = false;  // unless everything below works
        fetch(returns_[wanted].Get(), bgr, alpha);
        previousIsValid_ = true;
        times.readbackMs = millisecondsSince(waiting);
        readTimers();
        times.graphicsMs = graphicsMs_;
    }

private:
    struct Timer {
        ComPtr<ID3D11Query> span, begin, end;
        bool running = false;
    };

    void createDevice(AvatarGraphics wanted) {
        constexpr D3D_FEATURE_LEVEL kLevels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
        const auto create = [&](IDXGIAdapter* adapter, D3D_DRIVER_TYPE type) {
            return SUCCEEDED(D3D11CreateDevice(adapter, type, nullptr, 0, kLevels, 2,
                                               D3D11_SDK_VERSION, &device_, nullptr, &context_));
        };
        if (wanted != AvatarGraphics::Software) {
            ComPtr<IDXGIFactory6> factory;
            check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "looking for graphics cards");
            const DXGI_GPU_PREFERENCE preference = wanted == AvatarGraphics::Integrated
                                                       ? DXGI_GPU_PREFERENCE_MINIMUM_POWER
                                                       : DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE;
            ComPtr<IDXGIAdapter1> adapter;
            for (UINT i = 0; SUCCEEDED(
                     factory->EnumAdapterByGpuPreference(i, preference, IID_PPV_ARGS(&adapter)));
                 ++i) {
                DXGI_ADAPTER_DESC1 description{};
                check(adapter->GetDesc1(&description), "reading the name of a graphics card");
                if (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
                if (create(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN)) {
                    for (const wchar_t* c = description.Description; *c; ++c) {
                        name_ += *c < 128 ? static_cast<char>(*c) : '?';
                    }
                    return;
                }
            }
        }
        if (!create(nullptr, D3D_DRIVER_TYPE_WARP)) {
            throw std::runtime_error("Avatar: this computer cannot draw with Direct3D 11");
        }
        name_ = "WARP (software)";
        software_ = true;
    }

    void createShaders() {
        const std::string geometry = std::string(kCommonShader) + kGeometryShader;
        const std::string screen = std::string(kCommonShader) + kScreenShader;
        const auto vertex = [&](const char* entry, ComPtr<ID3D11VertexShader>& shader) {
            const ComPtr<ID3DBlob> code = compile(geometry, entry, "vs_5_0", entry);
            check(device_->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(),
                                              nullptr, &shader),
                  std::string("creating shader ") + entry);
            setName(shader, entry);
            return code;
        };
        const ComPtr<ID3DBlob> drawCode = vertex("drawVertex", drawVertex_);
        vertex("shadowVertex", shadowVertex_);
        vertex("screenVertex", screenVertex_);
        shadowCutout_ = pixelShader(geometry, "shadowCutout", "shadowCutout");
        backdrop_ = pixelShader(screen, "backdrop", "backdrop");
        pack_ = pixelShader(screen, "pack", "pack");
        const ComPtr<ID3DBlob> move = compile(kMoveShader, "main", "cs_5_0", "move");
        check(device_->CreateComputeShader(move->GetBufferPointer(), move->GetBufferSize(), nullptr,
                                           &move_),
              "creating shader move");
        setName(move_, "move");

        const D3D11_INPUT_ELEMENT_DESC elements[] = {
            {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
            {"DETAIL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0}};
        check(device_->CreateInputLayout(elements, 2, drawCode->GetBufferPointer(),
                                         drawCode->GetBufferSize(), &layout_),
              "describing the vertices");
    }

    ComPtr<ID3D11PixelShader> pixelShader(const std::string& source, const char* entry,
                                          const std::string& name) {
        const ComPtr<ID3DBlob> code = compile(source, entry, "ps_5_0", name);
        ComPtr<ID3D11PixelShader> shader;
        check(device_->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                         &shader),
              "creating shader " + name);
        setName(shader, name);
        return shader;
    }

    ComPtr<ID3D11PixelShader> surfaceShader(AvatarSurface surface, Mode mode) {
        static constexpr const char* kSurfaces[] = {"plain", "skin", "eye", "hair", "drawn"};
        static constexpr const char* kModes[] = {"solid", "covered", "blended"};
        const int s = static_cast<int>(surface);
        const int m = static_cast<int>(mode);
        const std::string source = "#define SURFACE " + std::to_string(s) + "\n#define MODE " +
                                   std::to_string(m) + "\n" + kCommonShader + kSurfaceShader;
        return pixelShader(source, "drawSurface",
                           std::string(kSurfaces[s]) + " surface, " + kModes[m]);
    }

    void createStates() {
        const auto raster = [&](D3D11_CULL_MODE cull, bool shadow,
                                ComPtr<ID3D11RasterizerState>& state) {
            D3D11_RASTERIZER_DESC description{};
            description.FillMode = D3D11_FILL_SOLID;
            description.CullMode = cull;
            description.FrontCounterClockwise = TRUE;
            description.DepthClipEnable = !shadow;
            description.SlopeScaledDepthBias = shadow ? 1.5f : 0.0f;
            description.MultisampleEnable = !shadow;
            check(device_->CreateRasterizerState(&description, &state), "creating a state");
        };
        raster(D3D11_CULL_BACK, false, cullBack_);
        raster(D3D11_CULL_FRONT, false, cullFront_);
        raster(D3D11_CULL_NONE, false, cullNone_);
        raster(D3D11_CULL_NONE, true, shadowRaster_);

        const auto depth = [&](bool write, D3D11_COMPARISON_FUNC compare,
                               ComPtr<ID3D11DepthStencilState>& state) {
            D3D11_DEPTH_STENCIL_DESC description{};
            description.DepthEnable = TRUE;
            description.DepthWriteMask =
                write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
            description.DepthFunc = compare;
            check(device_->CreateDepthStencilState(&description, &state), "creating a state");
        };
        depth(true, D3D11_COMPARISON_LESS, depthWrite_);
        depth(false, D3D11_COMPARISON_LESS, depthRead_);
        depth(false, D3D11_COMPARISON_LESS_EQUAL, depthBehind_);

        D3D11_BLEND_DESC blend{};
        D3D11_RENDER_TARGET_BLEND_DESC& target = blend.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = target.SrcBlendAlpha = D3D11_BLEND_ONE;
        target.DestBlend = target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        check(device_->CreateBlendState(&blend, &blendOver_), "creating a state");

        const auto sampler = [&](D3D11_FILTER filter, D3D11_TEXTURE_ADDRESS_MODE address,
                                 ComPtr<ID3D11SamplerState>& state) {
            D3D11_SAMPLER_DESC description{};
            description.Filter = filter;
            description.AddressU = description.AddressV = description.AddressW = address;
            description.MaxAnisotropy = 8;
            description.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
            description.MaxLOD = D3D11_FLOAT32_MAX;
            check(device_->CreateSamplerState(&description, &state), "creating a state");
        };
        sampler(D3D11_FILTER_ANISOTROPIC, D3D11_TEXTURE_ADDRESS_WRAP, pictureSampler_);
        sampler(D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, clampSampler_);
        sampler(D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT, D3D11_TEXTURE_ADDRESS_CLAMP,
                shadowSampler_);

        frameConstants_ = buffer(nullptr, sizeof(FrameConstants), D3D11_BIND_CONSTANT_BUFFER);
        moveConstants_ = buffer(nullptr, sizeof(MoveConstants), D3D11_BIND_CONSTANT_BUFFER);
    }

    // Without data it can be written to later.
    ComPtr<ID3D11Buffer> buffer(const void* data, std::size_t bytes, UINT bind, UINT stride = 0) {
        if (bytes > std::numeric_limits<UINT>::max()) {
            throw std::runtime_error("Avatar: a mesh is too large for the graphics card");
        }
        D3D11_BUFFER_DESC description{};
        description.ByteWidth = static_cast<UINT>(bytes);
        description.Usage = data ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT;
        description.BindFlags = bind;
        if (stride > 0) {
            description.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
            description.StructureByteStride = stride;
        }
        const D3D11_SUBRESOURCE_DATA content{data, 0, 0};
        ComPtr<ID3D11Buffer> result;
        check(device_->CreateBuffer(&description, data ? &content : nullptr, &result),
              "reserving " + std::to_string(bytes / 1024) + " KB on the graphics card");
        return result;
    }

    template <typename T>
    ComPtr<ID3D11ShaderResourceView> list(const std::vector<T>& values) {
        if (values.empty()) return nullptr;
        const ComPtr<ID3D11Buffer> data =
            buffer(values.data(), values.size() * sizeof(T), D3D11_BIND_SHADER_RESOURCE, sizeof(T));
        return view(data.Get());
    }

    ComPtr<ID3D11ShaderResourceView> view(ID3D11Resource* resource,
                                          const D3D11_SHADER_RESOURCE_VIEW_DESC* as = nullptr) {
        ComPtr<ID3D11ShaderResourceView> result;
        check(device_->CreateShaderResourceView(resource, as, &result), "opening a resource");
        return result;
    }

    ComPtr<ID3D11Texture2D> texture(cv::Size size, DXGI_FORMAT format, UINT bind, UINT samples = 1,
                                    const char* name = "target") {
        D3D11_TEXTURE2D_DESC description{};
        description.Width = static_cast<UINT>(size.width);
        description.Height = static_cast<UINT>(size.height);
        description.MipLevels = description.ArraySize = 1;
        description.Format = format;
        description.SampleDesc.Count = samples;
        description.BindFlags = bind;
        if (bind == 0) {
            description.Usage = D3D11_USAGE_STAGING;
            description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        }
        ComPtr<ID3D11Texture2D> result;
        check(device_->CreateTexture2D(&description, nullptr, &result),
              std::string("creating the texture ") + name);
        setName(result, name);
        return result;
    }

    ComPtr<ID3D11ShaderResourceView> table(const cv::Mat& values, DXGI_FORMAT format) {
        D3D11_TEXTURE2D_DESC description{};
        description.Width = static_cast<UINT>(values.cols);
        description.Height = static_cast<UINT>(values.rows);
        description.MipLevels = description.ArraySize = 1;
        description.Format = format;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_IMMUTABLE;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA content{values.data, static_cast<UINT>(values.step), 0};
        ComPtr<ID3D11Texture2D> result;
        check(device_->CreateTexture2D(&description, &content, &result), "creating a table");
        return view(result.Get());
    }

    void createStudio() {
        const AvatarStudio& studio = AvatarStudio::get();
        D3D11_TEXTURE2D_DESC description{};
        description.Width = description.Height = AvatarStudio::kCubeSize;
        description.MipLevels = AvatarStudio::kCubeLevels;
        description.ArraySize = 6;
        description.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_IMMUTABLE;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        description.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
        std::vector<D3D11_SUBRESOURCE_DATA> content;
        for (std::size_t face = 0; face < 6; ++face) {
            for (std::size_t level = 0; level < AvatarStudio::kCubeLevels; ++level) {
                const cv::Mat& image = studio.cube[level * 6 + face];
                content.push_back({image.data, static_cast<UINT>(image.step), 0});
            }
        }
        ComPtr<ID3D11Texture2D> cube;
        check(device_->CreateTexture2D(&description, content.data(), &cube), "creating the studio");
        environment_ = view(cube.Get());
        reflection_ = table(studio.reflection, DXGI_FORMAT_R16G16_FLOAT);
        skinLight_ = table(studio.skin, DXGI_FORMAT_R16G16B16A16_FLOAT);
        pores_ = picture(studio.pores, false).view;
        const cv::Mat white(1, 1, CV_8UC4, cv::Scalar::all(255));
        white_ = table(white, DXGI_FORMAT_B8G8R8A8_UNORM);
    }

    void createShadowMap() {
        const ComPtr<ID3D11Texture2D> map =
            texture({kShadowSize, kShadowSize}, DXGI_FORMAT_R32_TYPELESS,
                    D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE, 1, "shadow map");
        D3D11_DEPTH_STENCIL_VIEW_DESC target{};
        target.Format = DXGI_FORMAT_D32_FLOAT;
        target.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        check(device_->CreateDepthStencilView(map.Get(), &target, &shadowTarget_),
              "opening the shadow map");
        D3D11_SHADER_RESOURCE_VIEW_DESC read{};
        read.Format = DXGI_FORMAT_R32_FLOAT;
        read.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        read.Texture2D.MipLevels = 1;
        shadowMap_ = view(map.Get(), &read);
    }

    void createTargets(cv::Size size, bool transparent) {
        size_ = {};
        previousIsValid_ = false;
        const ComPtr<ID3D11Texture2D> colour =
            texture(size, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3D11_BIND_RENDER_TARGET, kSamples);
        const ComPtr<ID3D11Texture2D> depth =
            texture(size, DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, kSamples, "depth");
        const ComPtr<ID3D11Texture2D> resolved =
            texture(size, DXGI_FORMAT_R8G8B8A8_TYPELESS, D3D11_BIND_SHADER_RESOURCE, 1, "resolved");
        const cv::Size packedSize(
            (size.width * 3 + 3) / 4 + (transparent ? (size.width + 3) / 4 : 0), size.height);
        packed_ = texture(packedSize, DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET, 1,
                          "packed picture");
        colour_ = colour;
        resolved_ = resolved;
        check(device_->CreateRenderTargetView(colour.Get(), nullptr, &colourTarget_),
              "opening a target");
        check(device_->CreateDepthStencilView(depth.Get(), nullptr, &depthTarget_),
              "opening a target");
        check(device_->CreateRenderTargetView(packed_.Get(), nullptr, &packedTarget_),
              "opening a target");
        D3D11_SHADER_RESOURCE_VIEW_DESC read{};
        read.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        read.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        read.Texture2D.MipLevels = 1;
        stored_ = view(resolved.Get(), &read);
        read.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        linear_ = view(resolved.Get(), &read);
        for (ComPtr<ID3D11Texture2D>& back : returns_) {
            back = texture(packedSize, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 1, "way back");
        }
        size_ = size;
        packedSize_ = packedSize;
        transparent_ = transparent;
    }

    Picture picture(const cv::Mat& bgra, bool isColour) {
        if (bgra.empty()) return {};
        D3D11_TEXTURE2D_DESC description{};
        description.Width = static_cast<UINT>(bgra.cols);
        description.Height = static_cast<UINT>(bgra.rows);
        description.ArraySize = 1;  // and all mip levels
        description.Format =
            isColour ? DXGI_FORMAT_B8G8R8A8_UNORM_SRGB : DXGI_FORMAT_B8G8R8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        description.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> image;
        check(device_->CreateTexture2D(&description, nullptr, &image), "loading a picture");
        context_->UpdateSubresource(image.Get(), 0, nullptr, bgra.data,
                                    static_cast<UINT>(bgra.step), 0);
        Picture result{view(image.Get())};
        context_->GenerateMips(result.view.Get());
        return result;
    }

    CardModel upload(const ReadyModel& model) {
        CardModel card;
        for (const AvatarMaterial& material : model.materials) {
            CardMaterial& to = card.materials.emplace_back();
            to.colour = picture(material.colourMap, true);
            to.normal = picture(material.normalMap, false);
            to.roughness = picture(material.roughnessMap, false);
            to.doubleSided = material.doubleSided;
            MaterialConstants constants{};
            constants.colour = material.colour;
            const bool strands = model.looks[card.materials.size() - 1].strands;
            to.strands = strands;
            if (strands) {
                constants.colour[3] = kStrandAlpha;
                constants.spread = 1.0f;
            }
            constants.metallic = material.metallic;
            constants.roughness = material.roughness;
            constants.alphaCutoff = material.alphaCutoff;
            constants.hasNormalMap = to.normal.view ? 1 : 0;
            constants.doubleSided = material.doubleSided ? 1 : 0;
            constants.layer = model.looks[card.materials.size() - 1].layer;
            constants.poreTiles = model.looks[card.materials.size() - 1].poreTiles;
            to.constants = buffer(&constants, sizeof(constants), D3D11_BIND_CONSTANT_BUFFER);

            // See-through hair is drawn twice: the dense part as solid, so that it hides what is
            // behind it without any sorting, then the soft ends over it.
            const bool hair = material.surface == AvatarSurface::Hair;
            to.covered = material.alphaCutoff > 0.0f || (hair && material.blended);
            to.castsShadow =
                (hair || !material.blended) && !model.looks[card.materials.size() - 1].strands;
            if (to.covered) {
                to.first = surfaceShader(material.surface, Mode::Covered);
                if (hair) to.second = surfaceShader(material.surface, Mode::Blended);
            } else if (material.blended || strands) {
                to.second = surfaceShader(material.surface, Mode::Blended);
            } else {
                to.first = surfaceShader(material.surface, Mode::Solid);
            }
        }
        for (const ReadyMesh& mesh : model.meshes) {
            CardMesh& to = card.meshes.emplace_back();
            to.indexCount = static_cast<UINT>(mesh.triangles.size());
            to.triangles = buffer(mesh.triangles.data(), mesh.triangles.size() * sizeof(UINT),
                                  D3D11_BIND_INDEX_BUFFER);
            to.still = buffer(mesh.still.data(), mesh.still.size() * sizeof(StillVertex),
                              D3D11_BIND_VERTEX_BUFFER);
            to.rest = list(mesh.resting);
            if (!mesh.shapes.empty()) {
                to.starts = list(mesh.starts);
                to.shapes = list(mesh.shapes);
                to.deltas = list(mesh.deltas);
            }
            const ComPtr<ID3D11Buffer> moved = buffer(
                nullptr, mesh.resting.size() * sizeof(MovingVertex),
                D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, sizeof(MovingVertex));
            to.moved = view(moved.Get());
            check(device_->CreateUnorderedAccessView(moved.Get(), nullptr, &to.movedTarget),
                  "opening a resource");
        }
        return card;
    }

    void giveOrders(const ReadyModel& model, const AvatarPose& pose,
                    const AvatarRendererOptions& options) {
        const float height = model.headHeight;
        const float distance = height * kFocal / (2.0f * options.headSize);
        // This camera sees a smaller angle from farther away than the tracker's, so the way towards
        // it is longer by as much; then the head grows and moves in the picture as it did there.
        cv::Vec3f shift = pose.position * height;
        shift[2] *= distance / (kTrackedDistance * height);
        shift[2] = std::clamp(shift[2], -10.0f * distance, 0.7f * distance);
        // Turning about the neck moves the middle of the head too, but the position includes that.
        const cv::Vec3f arm = model.headCentre - model.neck;
        shift -= pose.rotation * arm - arm;

        moveVertices(model, pose, shift);

        const FrameConstants frame = frameConstants(model, options, distance, shift);
        context_->UpdateSubresource(frameConstants_.Get(), 0, nullptr, &frame, 0, 0);
        ID3D11Buffer* const constants = frameConstants_.Get();
        context_->VSSetConstantBuffers(0, 1, &constants);
        context_->PSSetConstantBuffers(0, 1, &constants);
        ID3D11SamplerState* const samplers[] = {pictureSampler_.Get(), clampSampler_.Get(),
                                                shadowSampler_.Get()};
        context_->PSSetSamplers(0, 3, samplers);
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->IASetInputLayout(layout_.Get());

        drawShadows(model);
        drawPicture(model, shift);

        context_->ResolveSubresource(resolved_.Get(), 0, colour_.Get(), 0,
                                     DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        setTarget(packedTarget_.Get(), nullptr, packedSize_);
        ID3D11ShaderResourceView* const pictures[] = {stored_.Get(), linear_.Get()};
        context_->PSSetShaderResources(0, 2, pictures);
        drawScreen(pack_.Get());
        ID3D11ShaderResourceView* const none[8] = {};
        context_->PSSetShaderResources(0, 8, none);
        context_->OMSetRenderTargets(0, nullptr, nullptr);
    }

    void moveVertices(const ReadyModel& model, const AvatarPose& pose, const cv::Vec3f& shift) {
        BlendshapeWeights weights = pose.weights;
        for (float& weight : weights.values()) {
            weight = weight < kSmallestWeight ? 0.0f : std::min(weight, 1.0f);
        }
        const Turn head = turnOf(pose.rotation);
        context_->CSSetShader(move_.Get(), nullptr, 0);
        ID3D11Buffer* const buffers = moveConstants_.Get();
        context_->CSSetConstantBuffers(0, 1, &buffers);
        for (std::size_t i = 0; i < model.meshes.size(); ++i) {
            const ReadyMesh& mesh = model.meshes[i];
            const CardMesh& card = card_.meshes[i];
            MoveConstants constants{};
            constants.neck = model.neck;
            constants.vertexCount = static_cast<UINT>(mesh.resting.size());
            constants.headAxis = head.axis;
            constants.headAngle = head.angle;
            if (mesh.eyeCentre && !looksAround(mesh.usedShapes)) {
                const Turn eye = eyeTurn(weights, mesh.leftEye);
                constants.eyeCentre = *mesh.eyeCentre;
                constants.eyeAxis = eye.axis;
                constants.eyeAngle = eye.angle;
            }
            constants.shift = shift;
            constants.deltaScale = model.headHeight;
            for (std::size_t s = 0; s < kBlendshapeCount; ++s) {
                constants.weights[s] = weights.values()[s];
                if (mesh.usedShapes[s] && weights.values()[s] > 0.0f) constants.morphed = 1;
            }
            context_->UpdateSubresource(moveConstants_.Get(), 0, nullptr, &constants, 0, 0);
            ID3D11ShaderResourceView* const lists[] = {card.rest.Get(), card.starts.Get(),
                                                       card.shapes.Get(), card.deltas.Get()};
            context_->CSSetShaderResources(0, 4, lists);
            context_->CSSetUnorderedAccessViews(0, 1, card.movedTarget.GetAddressOf(), nullptr);
            context_->Dispatch((constants.vertexCount + 63) / 64, 1, 1);
        }
        ID3D11UnorderedAccessView* const none = nullptr;
        context_->CSSetUnorderedAccessViews(0, 1, &none, nullptr);
    }

    FrameConstants frameConstants(const ReadyModel& model, const AvatarRendererOptions& options,
                                  float distance, const cv::Vec3f& shift) const {
        const AvatarStudio& studio = AvatarStudio::get();
        FrameConstants frame{};
        const cv::Vec3f camera = model.headCentre + cv::Vec3f(0.0f, 0.0f, distance);
        const float nearest = 0.05f * distance;
        const float farthest = 20.0f * distance;
        const float slope = -farthest / (farthest - nearest);
        const float across = kFocal * static_cast<float>(size_.height) / size_.width;
        const cv::Matx44f view(1, 0, 0, -camera[0], 0, 1, 0, -camera[1], 0, 0, 1, -camera[2], 0, 0,
                               0, 1);
        const cv::Matx44f lens(across, 0, 0, 0, 0, kFocal, 0, 0, 0, 0, slope, nearest * slope, 0, 0,
                               -1, 0);
        frame.viewProjection = lens * view;
        frame.camera = camera;

        // The light looks at the head from straight ahead of the soft box, without perspective.
        const cv::Vec3f& back = studio.keyDirection;
        const cv::Vec3f side = cv::normalize(cv::Vec3f(0, 1, 0).cross(back));
        const cv::Vec3f up = back.cross(side);
        const cv::Vec3f middle = model.headCentre + shift;
        const float width = 2.0f * kShadowReach * model.headHeight;
        const cv::Vec3f x = side * (1.0f / width);
        const cv::Vec3f y = up * (-1.0f / width);
        const cv::Vec3f z = back * (-1.0f / (width * kShadowDepth));
        frame.lightProjection =
            cv::Matx44f(x[0], x[1], x[2], 0.5f - x.dot(middle), y[0], y[1], y[2],
                        0.5f - y.dot(middle), z[0], z[1], z[2], 0.5f - z.dot(middle), 0, 0, 0, 1);

        frame.toMm = 240.0f / model.headHeight;
        frame.keyDirection = studio.keyDirection;
        frame.keyDiffuse = studio.keyDiffuse;
        frame.rimDirection = studio.rimDirection;
        frame.rimDiffuse = studio.rimDiffuse;
        for (std::size_t i = 0; i < 9; ++i) {
            const cv::Vec3f& band = studio.diffuse[i];
            frame.harmonics[i] = {band[0], band[1], band[2], 0.0f};
        }
        const cv::Vec3b& bgr = options.background;
        frame.background = {bgr[2] / 255.0f, bgr[1] / 255.0f, bgr[0] / 255.0f};
        frame.transparent = transparent_ ? 1.0f : 0.0f;
        frame.pictureSize[0] = static_cast<float>(size_.width);
        frame.pictureSize[1] = static_cast<float>(size_.height);
        frame.shadowOffset = 0.008f * model.headHeight;
        frame.shadowDepth = kShadowDepth;
        frame.maxCurvature = AvatarStudio::kMaxCurvature;
        frame.cubeLevels = static_cast<float>(AvatarStudio::kCubeLevels);
        frame.exposure = 0.56f;
        return frame;
    }

    void setTarget(ID3D11RenderTargetView* colour, ID3D11DepthStencilView* depth, cv::Size size) {
        ID3D11ShaderResourceView* const none[8] = {};
        context_->PSSetShaderResources(0, 8, none);
        context_->OMSetRenderTargets(colour ? 1 : 0, colour ? &colour : nullptr, depth);
        const D3D11_VIEWPORT viewport{
            0.0f, 0.0f, static_cast<float>(size.width), static_cast<float>(size.height),
            0.0f, 1.0f};
        context_->RSSetViewports(1, &viewport);
    }

    void setMesh(const CardMesh& mesh, const CardMaterial& material) {
        context_->VSSetShaderResources(0, 1, mesh.moved.GetAddressOf());
        const UINT stride = sizeof(StillVertex);
        const UINT offset = 0;
        context_->IASetVertexBuffers(0, 1, mesh.still.GetAddressOf(), &stride, &offset);
        context_->IASetIndexBuffer(mesh.triangles.Get(), DXGI_FORMAT_R32_UINT, 0);
        context_->VSSetConstantBuffers(1, 1, material.constants.GetAddressOf());
        context_->PSSetConstantBuffers(1, 1, material.constants.GetAddressOf());
        const auto orWhite = [this](const Picture& picture) {
            return picture.view ? picture.view.Get() : white_.Get();
        };
        ID3D11ShaderResourceView* const maps[] = {
            orWhite(material.colour), orWhite(material.normal), orWhite(material.roughness)};
        context_->PSSetShaderResources(0, 3, maps);
    }

    void drawShadows(const ReadyModel& model) {
        setTarget(nullptr, shadowTarget_.Get(), {kShadowSize, kShadowSize});
        context_->ClearDepthStencilView(shadowTarget_.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        context_->OMSetDepthStencilState(depthWrite_.Get(), 0);
        context_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        context_->RSSetState(shadowRaster_.Get());
        context_->VSSetShader(shadowVertex_.Get(), nullptr, 0);
        for (std::size_t i = 0; i < card_.meshes.size(); ++i) {
            const CardMaterial& material = card_.materials[model.meshes[i].material];
            if (!material.castsShadow) continue;
            setMesh(card_.meshes[i], material);
            context_->PSSetShader(material.covered ? shadowCutout_.Get() : nullptr, nullptr, 0);
            context_->DrawIndexed(card_.meshes[i].indexCount, 0, 0);
        }
    }

    void drawPicture(const ReadyModel& model, const cv::Vec3f& shift) {
        setTarget(colourTarget_.Get(), depthTarget_.Get(), size_);
        const float nothing[4] = {};
        context_->ClearRenderTargetView(colourTarget_.Get(), nothing);
        context_->ClearDepthStencilView(depthTarget_.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        ID3D11ShaderResourceView* const studio[] = {environment_.Get(), reflection_.Get(),
                                                    skinLight_.Get(), shadowMap_.Get(),
                                                    pores_.Get()};
        context_->PSSetShaderResources(3, 5, studio);
        context_->VSSetShader(drawVertex_.Get(), nullptr, 0);

        // What is solid first: it hides more than cut-out hair, and costs less.
        for (const bool covered : {false, true}) {
            for (std::size_t i = 0; i < card_.meshes.size(); ++i) {
                const CardMaterial& material = card_.materials[model.meshes[i].material];
                if (!material.first || material.covered != covered) continue;
                setMesh(card_.meshes[i], material);
                context_->PSSetShader(material.first.Get(), nullptr, 0);
                context_->RSSetState(material.doubleSided ? cullNone_.Get() : cullBack_.Get());
                context_->DrawIndexed(card_.meshes[i].indexCount, 0, 0);
            }
        }

        if (!transparent_) {
            context_->OMSetDepthStencilState(depthBehind_.Get(), 0);
            drawScreen(backdrop_.Get());
            context_->IASetInputLayout(layout_.Get());
            context_->VSSetShader(drawVertex_.Get(), nullptr, 0);
        }

        std::vector<std::pair<float, std::size_t>> order;
        for (std::size_t i = 0; i < card_.meshes.size(); ++i) {
            if (!card_.materials[model.meshes[i].material].second) continue;
            order.emplace_back(model.meshes[i].middle[2] + shift[2], i);
        }
        std::sort(order.begin(), order.end());
        // At nearly the same depth, the order of the file counts.
        const float close = 0.05f * model.headHeight;
        for (auto first = order.begin(); first != order.end();) {
            auto last = first + 1;
            while (last != order.end() && last->first - (last - 1)->first < close) ++last;
            std::sort(first, last,
                      [](const auto& a, const auto& b) { return a.second < b.second; });
            first = last;
        }
        context_->OMSetDepthStencilState(depthRead_.Get(), 0);
        context_->OMSetBlendState(blendOver_.Get(), nullptr, 0xffffffff);
        for (const auto& [depth, i] : order) {
            const CardMaterial& material = card_.materials[model.meshes[i].material];
            setMesh(card_.meshes[i], material);
            context_->PSSetShader(material.second.Get(), nullptr, 0);
            if (material.strands) {
                context_->RSSetState(cullBack_.Get());
                context_->DrawIndexedInstanced(card_.meshes[i].indexCount, kStrandCopies, 0, 0, 0);
                continue;
            }
            if (material.doubleSided) {
                context_->RSSetState(cullFront_.Get());
                context_->DrawIndexed(card_.meshes[i].indexCount, 0, 0);
            }
            context_->RSSetState(cullBack_.Get());
            context_->DrawIndexed(card_.meshes[i].indexCount, 0, 0);
        }
        context_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
    }

    void drawScreen(ID3D11PixelShader* shader) {
        context_->IASetInputLayout(nullptr);
        context_->VSSetShader(screenVertex_.Get(), nullptr, 0);
        context_->PSSetShader(shader, nullptr, 0);
        context_->RSSetState(cullNone_.Get());
        context_->Draw(3, 0);
    }

    void fetch(ID3D11Texture2D* from, cv::Mat& bgr, cv::Mat* alpha) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(context_->Map(from, 0, D3D11_MAP_READ, 0, &mapped), "reading the picture");
        const std::size_t colourBytes = static_cast<std::size_t>(size_.width) * 3;
        const std::size_t alphaStart = static_cast<std::size_t>((size_.width * 3 + 3) / 4) * 4;
        try {
            bgr.create(size_, CV_8UC3);
            if (alpha) alpha->create(size_, CV_8UC1);
        } catch (...) {
            context_->Unmap(from, 0);
            throw;
        }
        for (int y = 0; y < size_.height; ++y) {
            const auto* row = static_cast<const std::uint8_t*>(mapped.pData) +
                              static_cast<std::size_t>(y) * mapped.RowPitch;
            std::memcpy(bgr.ptr(y), row, colourBytes);
            if (alpha) {
                std::memcpy(alpha->ptr(y), row + alphaStart, static_cast<std::size_t>(size_.width));
            }
        }
        context_->Unmap(from, 0);
    }

    Timer* startTimer() {
        readTimers();
        for (Timer& timer : timers_) {
            if (timer.running) continue;
            context_->Begin(timer.span.Get());
            context_->End(timer.begin.Get());
            return &timer;
        }
        return nullptr;
    }

    void readTimers() {
        for (Timer& timer : timers_) {
            if (!timer.running) continue;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT span{};
            UINT64 begin = 0;
            UINT64 end = 0;
            const auto read = [this](ID3D11Query* query, auto& value) {
                return context_->GetData(query, &value, sizeof(value),
                                         D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
            };
            if (!read(timer.span.Get(), span) || !read(timer.begin.Get(), begin) ||
                !read(timer.end.Get(), end)) {
                continue;
            }
            timer.running = false;
            if (!span.Disjoint && span.Frequency > 0 && end >= begin) {
                graphicsMs_ =
                    1000.0 * static_cast<double>(end - begin) / static_cast<double>(span.Frequency);
            }
        }
    }

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> context_;
    std::string name_;
    bool software_ = false;

    ComPtr<ID3D11VertexShader> drawVertex_, shadowVertex_, screenVertex_;
    ComPtr<ID3D11PixelShader> shadowCutout_, backdrop_, pack_;
    ComPtr<ID3D11ComputeShader> move_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11RasterizerState> cullBack_, cullFront_, cullNone_, shadowRaster_;
    ComPtr<ID3D11DepthStencilState> depthWrite_, depthRead_, depthBehind_;
    ComPtr<ID3D11BlendState> blendOver_;
    ComPtr<ID3D11SamplerState> pictureSampler_, clampSampler_, shadowSampler_;
    ComPtr<ID3D11Buffer> frameConstants_, moveConstants_;
    ComPtr<ID3D11ShaderResourceView> environment_, reflection_, skinLight_, white_, shadowMap_,
        pores_;
    ComPtr<ID3D11DepthStencilView> shadowTarget_;

    cv::Size size_, packedSize_;
    bool transparent_ = false;
    ComPtr<ID3D11Texture2D> colour_, resolved_, packed_;
    ComPtr<ID3D11RenderTargetView> colourTarget_, packedTarget_;
    ComPtr<ID3D11DepthStencilView> depthTarget_;
    ComPtr<ID3D11ShaderResourceView> stored_, linear_;

    // The pictures on their way back. The newest is written while the one before is read.
    std::array<ComPtr<ID3D11Texture2D>, 2> returns_;
    std::size_t frame_ = 0;
    bool previousIsValid_ = false;

    std::array<Timer, 4> timers_;
    double graphicsMs_ = 0.0;

    CardModel card_;
};

void checkOptions(const AvatarRendererOptions& options) {
    if (options.size.width < 1 || options.size.height < 1 ||
        options.size.width > AvatarRenderer::kMaxWidth ||
        options.size.height > AvatarRenderer::kMaxHeight) {
        throw std::runtime_error("Avatar: the picture must be between 1x1 and 1920x1080");
    }
    if (!(options.headSize > 0.01f && options.headSize < 10.0f)) {
        throw std::runtime_error("Avatar: the size of the head in the picture is not valid");
    }
}

}  // namespace

class AvatarRenderer::Impl {
public:
    explicit Impl(const AvatarRendererOptions& options) : options(options) {
        checkOptions(options);
        recreate();
    }

    void recreate() {
        graphics.reset();
        auto made = std::make_unique<Graphics>(options.graphics);
        if (model) made->setModel(*model);
        graphics = std::move(made);
    }

    AvatarRendererOptions options;
    std::optional<ReadyModel> model;
    std::unique_ptr<Graphics> graphics;  // empty after a lost device could not be replaced
    AvatarDrawTimes times;
};

AvatarRenderer::AvatarRenderer(const AvatarRendererOptions& options)
    : impl_(std::make_unique<Impl>(options)) {}

AvatarRenderer::~AvatarRenderer() = default;

void AvatarRenderer::setModel(const AvatarModel& model) {
    ReadyModel ready = makeReady(model);
    if (!impl_->graphics) impl_->recreate();
    try {
        impl_->graphics->setModel(ready);
    } catch (const DeviceLost&) {
        impl_->recreate();
        impl_->graphics->setModel(ready);
    }
    impl_->model = std::move(ready);
}

void AvatarRenderer::setSize(cv::Size size) {
    AvatarRendererOptions changed = impl_->options;
    changed.size = size;
    checkOptions(changed);
    impl_->options = changed;
}

void AvatarRenderer::setBackground(cv::Vec3b bgr) { impl_->options.background = bgr; }

void AvatarRenderer::draw(const AvatarPose& pose, cv::Mat& bgr, cv::Mat* alpha) {
    if (!impl_->model) throw std::runtime_error("Avatar: there is no model to draw");
    checkPose(pose);
    const auto drawOnce = [&] {
        impl_->graphics->draw(*impl_->model, pose, impl_->options, bgr, alpha, impl_->times);
    };
    if (!impl_->graphics) impl_->recreate();
    try {
        drawOnce();
    } catch (const DeviceLost&) {
        impl_->recreate();
        drawOnce();
    }
}

AvatarDrawTimes AvatarRenderer::times() const { return impl_->times; }

const std::string& AvatarRenderer::adapterName() const {
    if (!impl_->graphics) throw std::runtime_error("Avatar: there is no graphics device");
    return impl_->graphics->name();
}

bool AvatarRenderer::isSoftware() const { return impl_->graphics && impl_->graphics->isSoftware(); }

void AvatarRenderer::recreateDevice() { impl_->recreate(); }

}  // namespace mimora
