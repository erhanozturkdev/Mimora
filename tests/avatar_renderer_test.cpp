#include "avatar/avatar_renderer.h"

#include <gtest/gtest.h>
#include <windows.h>
// After windows.h:
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <psapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <opencv2/imgproc.hpp>
#include <stdexcept>
#include <thread>
#include <tuple>

#include "avatar/avatar_prepare.h"
#include "face/face_mesh.h"

using Microsoft::WRL::ComPtr;
using namespace mimora;

namespace {

constexpr float kPi = 3.14159265f;

// ---- Neutral shapes. ----

AvatarMesh ball(cv::Vec3f centre, cv::Vec3f radius, int rows = 48) {
    const int columns = rows * 2;
    AvatarMesh mesh;
    for (int y = 0; y <= rows; ++y) {
        for (int x = 0; x <= columns; ++x) {
            const float u = static_cast<float>(x) / columns;
            const float v = static_cast<float>(y) / rows;
            const float around = (u - 0.5f) * 2.0f * kPi;  // the picture's middle is in front
            const float down = v * kPi;
            const float across = y == rows ? 0.0f : std::sin(down);
            const cv::Vec3f n(across * std::sin(around), std::cos(down), across * std::cos(around));
            AvatarVertex vertex{};
            vertex.position = centre + n.mul(radius);
            vertex.normal =
                cv::normalize(cv::Vec3f(n[0] / radius[0], n[1] / radius[1], n[2] / radius[2]));
            vertex.texture = {u, v};
            mesh.vertices.push_back(vertex);
        }
    }
    for (int y = 0; y < rows; ++y) {
        for (int x = 0; x < columns; ++x) {
            const std::uint32_t a = static_cast<std::uint32_t>(y * (columns + 1) + x);
            const std::uint32_t below = a + static_cast<std::uint32_t>(columns) + 1;
            for (const std::uint32_t i : {a, below, below + 1, a, below + 1, a + 1}) {
                mesh.triangles.push_back(i);
            }
        }
    }
    return mesh;
}

AvatarMesh plate(cv::Vec3f corner, cv::Vec3f right, cv::Vec3f up) {  // seen from +z
    AvatarMesh mesh;
    const cv::Vec3f normal = cv::normalize(right.cross(up));
    for (const cv::Vec2f& at : {cv::Vec2f(0, 0), {1, 0}, {1, 1}, {0, 1}}) {
        AvatarVertex vertex{};
        vertex.position = corner + right * at[0] + up * at[1];
        vertex.normal = normal;
        vertex.texture = {at[0], 1.0f - at[1]};
        mesh.vertices.push_back(vertex);
    }
    mesh.triangles = {0, 1, 2, 0, 2, 3};
    return mesh;
}

AvatarMaterial material(AvatarSurface surface, cv::Vec3f rgb, float roughness = 0.5f) {
    AvatarMaterial result;
    result.surface = surface;
    result.colour = {rgb[0], rgb[1], rgb[2], 1.0f};
    result.roughness = roughness;
    return result;
}

AvatarModel ballModel(AvatarSurface surface = AvatarSurface::Plain) {
    AvatarModel model;
    model.materials.push_back(material(surface, {0.6f, 0.6f, 0.6f}));
    model.meshes.push_back(ball({0, 0, 0}, {0.12f, 0.12f, 0.12f}));
    model.headHeight = 0.24f;
    model.neck = {0.0f, -0.12f, 0.0f};
    return model;
}

// Splits each triangle into four, morph targets included.
void refine(AvatarMesh& mesh) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::uint32_t> middles;
    const auto middle = [&](std::uint32_t a, std::uint32_t b) {
        const auto [found, isNew] = middles.try_emplace(
            {std::min(a, b), std::max(a, b)}, static_cast<std::uint32_t>(mesh.vertices.size()));
        if (isNew) {
            AvatarVertex vertex{};
            vertex.position = (mesh.vertices[a].position + mesh.vertices[b].position) * 0.5f;
            vertex.texture = (mesh.vertices[a].texture + mesh.vertices[b].texture) * 0.5f;
            mesh.vertices.push_back(vertex);
            for (AvatarMorph& morph : mesh.morphs) {
                morph.positions.push_back((morph.positions[a] + morph.positions[b]) * 0.5f);
            }
        }
        return found->second;
    };
    std::vector<std::uint32_t> triangles;
    for (std::size_t i = 0; i < mesh.triangles.size(); i += 3) {
        const std::uint32_t a = mesh.triangles[i];
        const std::uint32_t b = mesh.triangles[i + 1];
        const std::uint32_t c = mesh.triangles[i + 2];
        const std::uint32_t ab = middle(a, b);
        const std::uint32_t bc = middle(b, c);
        const std::uint32_t ca = middle(c, a);
        for (const std::uint32_t k : {a, ab, ca, ab, b, bc, ca, bc, c, ab, bc, ca}) {
            triangles.push_back(k);
        }
    }
    mesh.triangles = std::move(triangles);
}

cv::Mat eyePicture() {
    cv::Mat picture(256, 512, CV_8UC4, cv::Scalar(225, 230, 235, 255));
    cv::circle(picture, {256, 128}, 38, {70, 90, 60, 255}, cv::FILLED, cv::LINE_AA);
    cv::circle(picture, {256, 128}, 17, {8, 8, 8, 255}, cv::FILLED, cv::LINE_AA);
    return picture;
}

// The average face of the mask with two balls for eyes. The movements are crude on purpose: they
// only show which way something goes.
AvatarModel faceModel() {
    const FaceMesh& face = FaceMesh::get();
    AvatarModel model;
    model.materials.push_back(material(AvatarSurface::Skin, {0.60f, 0.37f, 0.27f}, 0.5f));
    model.materials.push_back(material(AvatarSurface::Eye, {1, 1, 1}));
    model.materials[1].colourMap = eyePicture();

    AvatarMesh skin;
    for (std::size_t i = 0; i < face.shape.size(); ++i) {
        const cv::Point3f& p = face.shape[i];
        AvatarVertex vertex{};
        vertex.position = cv::Vec3f(p.x, -p.y, -p.z) * 0.01f;
        vertex.texture = {face.texture[i].x, face.texture[i].y};
        skin.vertices.push_back(vertex);
    }
    float facing = 0.0f;
    // The mask covers the eyes and the mouth.
    const std::vector<int> mouthRing{78,  191, 80,  81,  82,  13, 312, 311, 310, 415,
                                     308, 324, 318, 402, 317, 14, 87,  178, 88,  95};
    const auto covers = [&](const std::array<int, 3>& t) {
        for (const std::vector<int>& ring : {kEyes[0], kEyes[1], mouthRing}) {
            if (std::all_of(t.begin(), t.end(), [&](int i) {
                    return std::find(ring.begin(), ring.end(), i) != ring.end();
                })) {
                return true;
            }
        }
        return false;
    };
    for (const std::array<int, 3>& t : face.triangles) {
        if (covers(t)) continue;
        cv::Vec3f p[3];
        for (std::size_t k = 0; k < 3; ++k) {
            skin.triangles.push_back(static_cast<std::uint32_t>(t[k]));
            p[k] = skin.vertices[static_cast<std::size_t>(t[k])].position;
        }
        facing += (p[1] - p[0]).cross(p[2] - p[0])[2];
    }
    if (facing < 0.0f) {
        for (std::size_t i = 0; i < skin.triangles.size(); i += 3) {
            std::swap(skin.triangles[i], skin.triangles[i + 1]);
        }
    }

    const float mouth = skin.vertices[13].position[1];  // the middle of the upper lip
    AvatarMorph jaw{"jawOpen", {}, std::vector<cv::Vec3f>(skin.vertices.size()), {}};
    for (std::size_t i = 0; i < skin.vertices.size(); ++i) {
        const float below = (mouth - 0.001f - skin.vertices[i].position[1]) / 0.01f;
        jaw.positions[i] = {0.0f, -0.025f * std::clamp(below, 0.0f, 1.0f), 0.0f};
    }
    skin.morphs.push_back(jaw);
    for (const std::vector<int>& ring : kEyes) {
        cv::Vec3f centre;
        float lowest = std::numeric_limits<float>::max();
        for (const int i : ring) {
            const cv::Vec3f& p = skin.vertices[static_cast<std::size_t>(i)].position;
            centre += p * (1.0f / static_cast<float>(ring.size()));
            lowest = std::min(lowest, p[1]);
        }
        AvatarMorph blink{centre[0] > 0 ? "eyeBlink_L" : "eyeBlink_R",
                          {},
                          std::vector<cv::Vec3f>(skin.vertices.size()),
                          {}};
        for (const int i : ring) {
            const cv::Vec3f& p = skin.vertices[static_cast<std::size_t>(i)].position;
            if (p[1] > centre[1]) {
                blink.positions[static_cast<std::size_t>(i)] = {0.0f, lowest - p[1], 0.004f};
            }
        }
        skin.morphs.push_back(blink);
        AvatarMesh eye = ball(centre + cv::Vec3f(0, 0, -0.0125f), {0.012f, 0.012f, 0.012f}, 32);
        eye.material = 1;
        model.meshes.push_back(eye);
    }
    refine(skin);
    refine(skin);
    model.meshes.insert(model.meshes.begin(), skin);
    EXPECT_EQ(matchMorphs(model), 3u);
    completeNormals(model);
    placeHead(model, findHeadMesh(model).value());
    placeEyes(model);
    return model;
}

// ---- What is in a picture. ----

double brightness(const cv::Mat& bgr, cv::Rect area) {
    const cv::Scalar mean = cv::mean(bgr(area));
    return (mean[0] + mean[1] + mean[2]) / 3.0;
}

cv::Rect around(cv::Point middle, int half) {
    return {middle.x - half, middle.y - half, 2 * half, 2 * half};
}

cv::Point2d centreOf(const cv::Mat& mask) {
    const cv::Moments moments = cv::moments(mask, true);
    EXPECT_GT(moments.m00, 0.0);
    return {moments.m10 / moments.m00, moments.m01 / moments.m00};
}

// The part of all pixels that is not the same. NVIDIA's cards draw a few pixels at the edges of
// triangles a little differently each time.
double changedPart(const cv::Mat& a, const cv::Mat& b) {
    cv::Mat change;
    cv::absdiff(a, b, change);
    return static_cast<double>(cv::countNonZero(change.reshape(1) > 1)) /
           static_cast<double>(change.total() * 3);
}

cv::Point2d centreOfChange(const cv::Mat& a, const cv::Mat& b) {
    cv::Mat change;
    cv::absdiff(a, b, change);
    cv::cvtColor(change, change, cv::COLOR_BGR2GRAY);
    return centreOf(change > 12);
}

int lowestRow(const cv::Mat& alpha) {
    for (int y = alpha.rows - 1; y >= 0; --y) {
        if (cv::countNonZero(alpha.row(y) > 128) > 0) return y;
    }
    return -1;
}

cv::Matx33f turned(float yaw, float pitch) {
    const cv::Matx33f y(std::cos(yaw), 0, std::sin(yaw), 0, 1, 0, -std::sin(yaw), 0, std::cos(yaw));
    const cv::Matx33f x(1, 0, 0, 0, std::cos(pitch), -std::sin(pitch), 0, std::sin(pitch),
                        std::cos(pitch));
    return y * x;
}

std::string environment(const char* name) {
    char value[512];
    const DWORD length = GetEnvironmentVariableA(name, value, sizeof(value));
    return length > 0 && length < sizeof(value) ? std::string(value, length) : std::string();
}

// Only when MIMORA_PICTURES names a folder.
void save(const std::string& name, const cv::Mat& bgr) {
    const std::string folder = environment("MIMORA_PICTURES");
    if (folder.empty()) return;
    cv::Mat rgb;
    cv::cvtColor(bgr, rgb, bgr.channels() == 1 ? cv::COLOR_GRAY2RGB : cv::COLOR_BGR2RGB);
    std::ofstream file(folder + "/" + name + ".ppm", std::ios::binary);
    file << "P6 " << rgb.cols << ' ' << rgb.rows << " 255\n";
    file.write(reinterpret_cast<const char*>(rgb.data),
               static_cast<std::streamsize>(rgb.total() * 3));
}

const char* nameOf(AvatarGraphics graphics) {
    switch (graphics) {
        case AvatarGraphics::Integrated:
            return "Integrated";
        case AvatarGraphics::Fast:
            return "Fast";
        default:
            return "Software";
    }
}

// The least that draws something: a device, and one triangle with each of a few shaders.
void drawWithoutRenderer(AvatarGraphics graphics, int shaders) {
    const auto check = [](HRESULT result) {
        if (FAILED(result)) throw std::runtime_error("Direct3D failed without the renderer");
    };
    const auto compile = [&](const std::string& source, const char* target) {
        ComPtr<ID3DBlob> code;
        check(D3DCompile(source.data(), source.size(), nullptr, nullptr, nullptr, "main", target, 0,
                         0, &code, nullptr));
        return code;
    };
    ComPtr<IDXGIAdapter1> adapter;
    if (graphics != AvatarGraphics::Software) {
        ComPtr<IDXGIFactory6> factory;
        check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        check(factory->EnumAdapterByGpuPreference(0,
                                                  graphics == AvatarGraphics::Integrated
                                                      ? DXGI_GPU_PREFERENCE_MINIMUM_POWER
                                                      : DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                  IID_PPV_ARGS(&adapter)));
    }
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    check(D3D11CreateDevice(adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_WARP,
                            nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &device, nullptr, &context));
    const CD3D11_TEXTURE2D_DESC description(DXGI_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 1,
                                            D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> target;
    check(device->CreateTexture2D(&description, nullptr, &texture));
    check(device->CreateRenderTargetView(texture.Get(), nullptr, &target));
    const ComPtr<ID3DBlob> code = compile(
        "float4 main(uint i : SV_VertexID) : SV_Position {"
        " return float4(i == 1 ? 3 : -1, i == 2 ? -3 : 1, 0.5, 1); }",
        "vs_5_0");
    ComPtr<ID3D11VertexShader> vertex;
    check(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr,
                                     &vertex));
    const CD3D11_VIEWPORT viewport(0.0f, 0.0f, 64.0f, 64.0f);
    context->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
    context->RSSetViewports(1, &viewport);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertex.Get(), nullptr, 0);
    for (int i = 0; i < shaders; ++i) {
        const ComPtr<ID3DBlob> pixelCode = compile(
            "float4 main() : SV_Target { return 0.1 * " + std::to_string(i + 1) + "; }", "ps_5_0");
        ComPtr<ID3D11PixelShader> pixel;
        check(device->CreatePixelShader(pixelCode->GetBufferPointer(), pixelCode->GetBufferSize(),
                                        nullptr, &pixel));
        context->PSSetShader(pixel.Get(), nullptr, 0);
        context->Draw(3, 0);
    }
    context->ClearState();
    context->Flush();
}

class AvatarRendererTest : public testing::TestWithParam<AvatarGraphics> {
protected:
    AvatarRendererOptions options() const {
        AvatarRendererOptions result;
        result.graphics = GetParam();
        result.size = {640, 360};
        result.delayed = false;
        result.headSize = 0.5f;
        return result;
    }
    void keep(const std::string& name, const cv::Mat& picture) const {
        save(name + "-" + nameOf(GetParam()), picture);
    }
};

INSTANTIATE_TEST_SUITE_P(Adapters, AvatarRendererTest,
                         testing::Values(AvatarGraphics::Software, AvatarGraphics::Integrated,
                                         AvatarGraphics::Fast),
                         [](const auto& test) { return nameOf(test.param); });

}  // namespace

TEST_P(AvatarRendererTest, LightsABallFromTheSoftBox) {
    AvatarRenderer renderer(options());
    EXPECT_EQ(renderer.isSoftware(),
              GetParam() == AvatarGraphics::Software || renderer.adapterName().find("WARP") == 0);
    renderer.setModel(ballModel());
    cv::Mat picture;
    renderer.draw({}, picture);
    ASSERT_EQ(picture.size(), cv::Size(640, 360));
    ASSERT_EQ(picture.type(), CV_8UC3);
    keep("ball", picture);
    // The ball fills the middle half of the height. The soft box is at the left and above.
    const double lit = brightness(picture, around({320 - 45, 180 - 40}, 8));
    const double dark = brightness(picture, around({320 + 45, 180 + 45}, 8));
    EXPECT_GT(lit, dark + 30.0);
    EXPECT_GT(dark, 15.0);
    EXPECT_LT(lit, 250.0);
    // The backdrop is the grey that was asked for, a little darker at the corners.
    EXPECT_NEAR(brightness(picture, around({200, 160}, 8)), 176.0, 14.0);
    EXPECT_LT(brightness(picture, {0, 340, 16, 16}), brightness(picture, around({200, 160}, 8)));
}

TEST_P(AvatarRendererTest, OpensTheJawAndClosesTheRightEye) {
    AvatarRenderer renderer(options());
    renderer.setModel(faceModel());
    AvatarPose pose;
    cv::Mat rest, moved, restAlpha, movedAlpha;
    renderer.draw(pose, rest, &restAlpha);
    keep("face", rest);
    pose.weights[Blendshape::JawOpen] = 1.0f;
    renderer.draw(pose, moved, &movedAlpha);
    keep("jaw", moved);
    EXPECT_GT(lowestRow(movedAlpha), lowestRow(restAlpha) + 8);

    renderer.draw({}, rest);
    pose = {};
    pose.weights[Blendshape::EyeBlinkRight] = 1.0f;
    renderer.draw(pose, moved);
    keep("blink", moved);
    const cv::Point2d change = centreOfChange(rest, moved);
    EXPECT_LT(change.x, 310.0);  // the character's right is at the left of the picture
    EXPECT_GT(change.x, 240.0);
    EXPECT_LT(change.y, 180.0);

    // A weight too small to be seen changes nothing.
    pose = {};
    pose.weights[Blendshape::JawOpen] = 0.001f;
    renderer.draw(pose, moved);
    EXPECT_LT(changedPart(rest, moved), 0.003);
}

TEST_P(AvatarRendererTest, TurnsTheHeadButNotTheShoulders) {
    AvatarModel model = ballModel();
    model.materials.push_back(material(AvatarSurface::Plain, {0.9f, 0.0f, 0.0f}, 1.0f));
    AvatarMesh nose = ball({0.0f, 0.0f, 0.12f}, {0.015f, 0.015f, 0.015f}, 16);
    nose.material = 1;
    model.meshes.push_back(nose);
    AvatarMesh shoulders = ball({0.0f, -0.22f, 0.0f}, {0.17f, 0.08f, 0.08f}, 32);
    for (AvatarVertex& vertex : shoulders.vertices) vertex.head = 0.0f;
    model.meshes.push_back(shoulders);
    AvatarRenderer renderer(options());
    renderer.setModel(model);

    const auto noseAt = [&](const AvatarPose& pose, const std::string& name) {
        cv::Mat picture;
        renderer.draw(pose, picture);
        keep(name, picture);
        std::vector<cv::Mat> bgr;
        cv::split(picture, bgr);
        cv::Mat red;
        cv::subtract(bgr[2], bgr[1], red);
        return centreOf(red > 50);
    };
    AvatarPose pose;
    const cv::Point2d middle = noseAt(pose, "head");
    EXPECT_NEAR(middle.x, 320.0, 2.0);
    pose.rotation = turned(0.5f, 0.0f);  // towards the character's left
    EXPECT_GT(noseAt(pose, "head-left").x, middle.x + 25.0);
    pose.rotation = turned(0.0f, 0.4f);  // the face goes down
    EXPECT_GT(noseAt(pose, "head-down").y, middle.y + 15.0);
    pose = {};
    pose.rotation = cv::Matx33f::eye();
    pose.position = {0.5f, 0.25f, 0.0f};
    const cv::Point2d aside = noseAt(pose, "head-aside");
    EXPECT_NEAR(aside.x, 320.0 + 0.5 * 180.0, 12.0);
    EXPECT_NEAR(aside.y, middle.y - 0.25 * 180.0, 8.0);

    cv::Mat still, turnedPicture;
    renderer.draw({}, still);
    pose = {};
    pose.rotation = turned(0.5f, 0.0f);
    renderer.draw(pose, turnedPicture);
    const cv::Rect chest(260, 330, 120, 28);
    EXPECT_LT(cv::norm(still(chest), turnedPicture(chest), cv::NORM_INF), 12.0);
}

TEST_P(AvatarRendererTest, PutsTheHeadWhereTheTrackerSawIt) {
    AvatarRendererOptions chosen = options();
    chosen.headSize = AvatarRendererOptions{}.headSize;
    AvatarRenderer renderer(chosen);
    renderer.setModel(ballModel());  // turns about its lowest point
    for (const cv::Vec3f& place :
         {cv::Vec3f(0, 0, 0), cv::Vec3f(0.4f, 0.2f, 0.6f), cv::Vec3f(-0.7f, -0.1f, -1.0f)}) {
        for (const float pitch : {0.0f, 0.5f}) {
            AvatarPose pose;
            pose.position = place;
            pose.rotation = turned(0.3f, pitch);
            cv::Mat picture, alpha;
            renderer.draw(pose, picture, &alpha);
            // A camera with a view of 45 degrees, 2.7 head heights away.
            const double scale = 180.0 / std::tan(kPi / 8.0f) / (2.7 - place[2]);
            const cv::Rect head = cv::boundingRect(alpha > 128);
            EXPECT_NEAR(head.height, scale, 0.05 * scale) << place << pitch;
            const cv::Point2d middle = centreOf(alpha > 128);
            EXPECT_NEAR(middle.x, 320.0 + place[0] * scale, 3.0) << place << pitch;
            EXPECT_NEAR(middle.y, 180.0 - place[1] * scale, 3.0) << place << pitch;
        }
    }
}

TEST_P(AvatarRendererTest, KeepsTheColoursOfADrawing) {
    AvatarModel model = ballModel(AvatarSurface::Drawn);
    model.materials[0].colour = {1, 1, 1, 1};
    model.materials[0].colourMap = cv::Mat(8, 8, CV_8UC4, cv::Scalar(60, 120, 200, 255));
    // Two see-through layers on the same place: the later one is on top.
    for (const cv::Scalar& bgra : {cv::Scalar(255, 0, 0, 255), cv::Scalar(0, 255, 0, 255)}) {
        AvatarMaterial layer = model.materials[0];
        layer.blended = true;
        layer.colourMap = cv::Mat(8, 8, CV_8UC4, bgra);
        AvatarMesh mesh = plate({-0.02f, -0.02f, 0.121f}, {0.04f, 0, 0}, {0, 0.04f, 0});
        mesh.material = model.materials.size();
        model.materials.push_back(layer);
        model.meshes.push_back(mesh);
    }
    AvatarRenderer renderer(options());
    renderer.setModel(model);
    cv::Mat picture;
    renderer.draw({}, picture);
    keep("drawn", picture);
    const cv::Vec3b lit = picture.at<cv::Vec3b>(140, 280);
    EXPECT_NEAR(lit[0], 60, 3);
    EXPECT_NEAR(lit[1], 120, 3);
    EXPECT_NEAR(lit[2], 200, 3);
    const cv::Vec3b dark = picture.at<cv::Vec3b>(230, 360);
    EXPECT_LT(dark[2], 197);
    EXPECT_GT(dark[2], 165);
    const cv::Vec3b top = picture.at<cv::Vec3b>(180, 320);
    EXPECT_GT(top[1], 220);
    EXPECT_LT(top[0], 30);
}

TEST_P(AvatarRendererTest, TurnsTheEyes) {
    AvatarModel model;
    model.materials.push_back(material(AvatarSurface::Eye, {1, 1, 1}));
    model.materials[0].colourMap = eyePicture();
    // One mesh with both eyes, which placeEyes() has to split.
    AvatarMesh eyes = ball({0.07f, 0, 0}, {0.05f, 0.05f, 0.05f});
    const AvatarMesh other = ball({-0.07f, 0, 0}, {0.05f, 0.05f, 0.05f});
    const std::uint32_t offset = static_cast<std::uint32_t>(eyes.vertices.size());
    eyes.vertices.insert(eyes.vertices.end(), other.vertices.begin(), other.vertices.end());
    for (const std::uint32_t i : other.triangles) eyes.triangles.push_back(i + offset);
    model.meshes.push_back(eyes);
    placeEyes(model);
    ASSERT_EQ(model.meshes.size(), 2u);
    AvatarRenderer renderer(options());
    renderer.setModel(model);

    // Of the eye in one half of the picture.
    const auto irisAt = [&](const AvatarPose& pose, bool left, const std::string& name) {
        cv::Mat picture, grey;
        renderer.draw(pose, picture);
        keep(name, picture);
        cv::cvtColor(picture, grey, cv::COLOR_BGR2GRAY);
        const cv::Rect area(left ? 372 - 24 : 268 - 24, 180 - 24, 48, 48);
        const cv::Mat dark = grey(area) < 45;
        return centreOf(dark) + cv::Point2d(area.tl());
    };
    const cv::Point2d left = irisAt({}, true, "eyes");
    const cv::Point2d right = irisAt({}, false, "eyes");
    AvatarPose pose;
    pose.weights[Blendshape::EyeLookOutLeft] = 0.5f;
    pose.weights[Blendshape::EyeLookInRight] = 0.5f;
    EXPECT_GT(irisAt(pose, true, "eyes-left").x, left.x + 4.0);
    EXPECT_GT(irisAt(pose, false, "eyes-left").x, right.x + 4.0);
    pose = {};
    pose.weights[Blendshape::EyeLookUpLeft] = 0.5f;
    EXPECT_LT(irisAt(pose, true, "eyes-up").y, left.y - 4.0);
    EXPECT_NEAR(irisAt(pose, false, "eyes-up").y, right.y, 0.5);
}

TEST_P(AvatarRendererTest, ReadsNormalMapsTheWayGltfMeansThem) {
    // A plate whose map leans the surface to one side, with computed tangents and with those of
    // the file.
    AvatarRenderer renderer(options());
    const auto lean = [&](cv::Scalar bgra, bool tangents) {
        AvatarModel model = ballModel();
        model.meshes[0] = plate({-0.1f, -0.1f, 0.0f}, {0.2f, 0, 0}, {0, 0.2f, 0});
        for (AvatarVertex& vertex : model.meshes[0].vertices) {
            if (tangents) vertex.tangent = {1.0f, 0.0f, 0.0f, 1.0f};
        }
        model.materials[0].normalMap = cv::Mat(8, 8, CV_8UC4, bgra);
        renderer.setModel(model);
        cv::Mat picture;
        renderer.draw({}, picture);
        return brightness(picture, around({320, 180}, 30));
    };
    const cv::Scalar right(218, 128, 218, 255), left(218, 128, 38, 255);
    const cv::Scalar up(218, 218, 128, 255), down(218, 38, 128, 255);
    for (const bool tangents : {false, true}) {
        EXPECT_GT(lean(left, tangents), lean(right, tangents) + 20.0) << tangents;
        EXPECT_GT(lean(up, tangents), lean(down, tangents) + 20.0) << tangents;
    }
    for (const cv::Scalar& way : {right, left, up, down}) {
        EXPECT_NEAR(lean(way, false), lean(way, true), 1.0);
    }
}

TEST_P(AvatarRendererTest, LeavesTheRoomFree) {
    AvatarModel model = ballModel();
    model.materials.push_back(material(AvatarSurface::Plain, {0.2f, 0.3f, 0.8f}));
    model.materials[1].blended = true;
    model.materials[1].colour[3] = 0.5f;
    model.meshes.push_back(plate({0.14f, -0.1f, 0}, {0.1f, 0, 0}, {0, 0.2f, 0}));
    model.meshes[1].material = 1;
    AvatarRenderer renderer(options());
    renderer.setModel(model);
    cv::Mat colour, alpha;
    renderer.draw({}, colour, &alpha);
    keep("free", colour);
    keep("free-alpha", alpha);
    ASSERT_EQ(alpha.size(), colour.size());
    ASSERT_EQ(alpha.type(), CV_8UC1);
    EXPECT_EQ(alpha.at<uchar>(180, 320), 255);
    EXPECT_EQ(alpha.at<uchar>(180, 100), 0);
    EXPECT_NEAR(alpha.at<uchar>(180, 320 + 135), 134, 7);  // half, and its shine
    // The colour is not darkened by the emptiness behind it, not even at the edge.
    cv::Mat opaque;
    renderer.draw({}, opaque);
    EXPECT_LE(
        cv::norm(opaque(around({320, 180}, 40)), colour(around({320, 180}, 40)), cv::NORM_INF),
        1.0);
    const cv::Mat edge = (alpha > 40) & (alpha < 200);
    const cv::Scalar edgeMean = cv::mean(colour, edge(cv::Rect(0, 0, 640, 360)));
    EXPECT_GT(edgeMean[2], 40.0);
}

TEST_P(AvatarRendererTest, CutsAndBlendsHair) {
    AvatarModel model = ballModel(AvatarSurface::Skin);
    AvatarMaterial hair = material(AvatarSurface::Hair, {0.10f, 0.06f, 0.04f}, 0.45f);
    hair.blended = hair.doubleSided = true;
    hair.colourMap = cv::Mat(256, 256, CV_8UC4, cv::Scalar(255, 255, 255, 0));
    for (int x = 8; x < 256; x += 16) {
        cv::line(hair.colourMap, {x, 0}, {x, 250}, {255, 255, 255, 255}, 7, cv::LINE_AA);
    }
    model.materials.push_back(hair);
    AvatarMesh strands = plate({-0.06f, 0.0f, 0.13f}, {0.12f, 0, 0}, {0, 0.15f, 0});
    strands.material = 1;
    model.meshes.push_back(strands);
    AvatarRenderer renderer(options());
    renderer.setModel(model);
    cv::Mat colour, alpha;
    renderer.draw({}, colour, &alpha);
    keep("hair", colour);
    // Strands and gaps, both over the ball and over the empty part above it.
    double low = 0.0, high = 0.0;
    cv::minMaxLoc(alpha(cv::Rect(285, 72, 70, 10)), &low, &high);
    EXPECT_LT(low, 60.0);
    EXPECT_GT(high, 190.0);
    cv::Mat grey;
    cv::cvtColor(colour, grey, cv::COLOR_BGR2GRAY);
    cv::minMaxLoc(grey(cv::Rect(285, 140, 70, 10)), &low, &high);
    EXPECT_GT(high, low + 40.0);
}

TEST_P(AvatarRendererTest, ChangesSizeAndModel) {
    AvatarRenderer renderer(options());
    renderer.setModel(ballModel());
    cv::Mat picture, first;
    for (const cv::Size size :
         {cv::Size(1920, 1080), {1280, 720}, {333, 217}, {1, 1}, {640, 360}}) {
        renderer.setSize(size);
        renderer.draw({}, picture);
        ASSERT_EQ(picture.size(), size);
        if (size.width > 1) {
            EXPECT_GT(brightness(picture, {size.width / 2 - 8, size.height / 2 - 8, 16, 16}), 30.0);
        }
        cv::Mat alpha;
        renderer.draw({}, picture, &alpha);
        ASSERT_EQ(alpha.size(), size);
        // The last columns survive the packing.
        AvatarPose close;
        close.position[2] = 0.8f;
        renderer.draw(close, picture, &alpha);
        if (size.width > 1) {
            EXPECT_EQ(alpha.at<uchar>(size.height / 2, size.width / 2), 255);
        }
        close.position = {1.5f, 0.0f, 0.8f};
        renderer.draw(close, picture, &alpha);
        if (size.width > 1) {
            EXPECT_EQ(alpha.at<uchar>(size.height / 2, size.width - 1), 255);
            EXPECT_GT(picture.at<cv::Vec3b>(size.height / 2, size.width - 1)[0], 5);
        }
    }
    renderer.draw({}, first);
    renderer.setModel(faceModel());
    renderer.draw({}, picture);
    EXPECT_GT(cv::norm(first, picture, cv::NORM_INF), 30.0);
    renderer.setModel(ballModel());
    renderer.draw({}, picture);
    EXPECT_LT(changedPart(first, picture), 0.003);

    renderer.setBackground({40, 80, 160});
    renderer.draw({}, picture);
    const cv::Vec3b wall = picture.at<cv::Vec3b>(160, 200);
    EXPECT_NEAR(wall[0], 40, 5);
    EXPECT_NEAR(wall[2], 160, 14);
}

TEST_P(AvatarRendererTest, IsOneFrameLateAtMost) {
    AvatarRendererOptions late = options();
    late.delayed = true;
    AvatarRenderer direct(options());
    AvatarRenderer delayed(late);
    direct.setModel(ballModel());
    delayed.setModel(ballModel());
    cv::Mat before, now, seen;
    for (int i = 0; i < 6; ++i) {
        AvatarPose pose;
        pose.position[0] = 0.1f * static_cast<float>(i);
        now.copyTo(before);
        direct.draw(pose, now);
        delayed.draw(pose, seen);
        EXPECT_LT(changedPart(seen, i == 0 ? now : before), 0.003) << i;
    }
    delayed.setSize({320, 180});  // no picture of the old size comes back
    delayed.draw({}, seen);
    EXPECT_EQ(seen.size(), cv::Size(320, 180));
}

TEST_P(AvatarRendererTest, StartsAgainOnANewDevice) {
    AvatarRenderer renderer(options());
    renderer.setModel(faceModel());
    cv::Mat before, after;
    renderer.draw({}, before);
    renderer.recreateDevice();
    renderer.draw({}, after);
    EXPECT_LT(changedPart(before, after), 0.003);
}

TEST_P(AvatarRendererTest, LeaksNothing) {
    AvatarRendererOptions tiny = options();
    tiny.size = {128, 72};
    AvatarModel model = ballModel();
    model.meshes[0] = ball({0, 0, 0}, {0.12f, 0.12f, 0.12f}, 12);
    // What the process has more after `rounds` rounds than after as many before them.
    struct Growth {
        double memory;  // MB
        int handles;
    };
    const auto measure = [](int rounds, const std::function<void()>& round) {
        const auto now = [] {
            PROCESS_MEMORY_COUNTERS_EX counters{};
            GetProcessMemoryInfo(GetCurrentProcess(),
                                 reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                 sizeof(counters));
            DWORD handles = 0;
            GetProcessHandleCount(GetCurrentProcess(), &handles);
            return Growth{static_cast<double>(counters.PrivateUsage) / (1024.0 * 1024.0),
                          static_cast<int>(handles)};
        };
        for (int i = 0; i < rounds; ++i) round();
        const Growth before = now();
        for (int i = 0; i < rounds; ++i) round();
        const Growth after = now();
        return Growth{after.memory - before.memory, after.handles - before.handles};
    };

    // Making a device takes 200 ms on some cards. The software does the hundred rounds.
    const int rounds = GetParam() == AvatarGraphics::Software ? 50 : 10;
    const Growth whole = measure(rounds, [&] {
        AvatarRenderer renderer(tiny);
        renderer.setModel(model);
        cv::Mat picture;
        renderer.draw({}, picture);
    });
    // Intel's driver loses one handle for each pixel shader that has drawn on a device, also in a
    // program that does nothing else. So the same is done without the renderer to compare.
    constexpr int kShaders = 4;
    double lostByDriver = 0.0;
    if (whole.handles >= 8) {
        const Growth driver = measure(rounds, [&] { drawWithoutRenderer(GetParam(), kShaders); });
        lostByDriver = std::max(0.0, static_cast<double>(driver.handles) / (rounds * kShaders));
    }
    std::printf(
        "in %d rounds: memory %+.1f MB, handles %+d; the driver alone loses %.2f handles "
        "for each shader\n",
        rounds, whole.memory, whole.handles, lostByDriver);
    EXPECT_LT(whole.memory, 20.0);
    EXPECT_LT(whole.handles, 8 + lostByDriver * 8 * rounds);

    // While the application runs there is one renderer. That one must lose nothing at all.
    AvatarRenderer renderer(tiny);
    bool wide = false;
    const Growth running = measure(25, [&] {
        wide = !wide;
        renderer.setSize({wide ? 160 : 128, 72});
        renderer.setModel(model);
        cv::Mat picture, alpha;
        renderer.draw({}, picture);
        renderer.draw({}, picture, &alpha);
    });
    std::printf("one renderer, 25 changes: memory %+.1f MB, handles %+d\n", running.memory,
                running.handles);
    EXPECT_LT(running.memory, 20.0);
    EXPECT_LT(running.handles, 25);
}

TEST(AvatarRendererInput, IsChecked) {
    AvatarRendererOptions options;
    options.graphics = AvatarGraphics::Software;
    options.size = {64, 36};
    options.delayed = false;
    AvatarRenderer renderer(options);
    cv::Mat picture;
    EXPECT_THROW(renderer.draw({}, picture), std::runtime_error);  // no model
    EXPECT_THROW(renderer.setModel({}), std::runtime_error);
    renderer.setModel(ballModel());
    renderer.draw({}, picture);
    const cv::Mat good = picture.clone();

    const auto rejected = [&](const std::function<void(AvatarModel&)>& spoil) {
        AvatarModel model = ballModel();
        spoil(model);
        EXPECT_THROW(renderer.setModel(model), std::runtime_error);
    };
    rejected([](AvatarModel& m) { m.meshes[0].triangles[5] = 1'000'000; });
    rejected([](AvatarModel& m) { m.meshes[0].triangles.pop_back(); });
    rejected([](AvatarModel& m) { m.meshes[0].material = 7; });
    rejected([](AvatarModel& m) { m.meshes[0].vertices.clear(); });
    rejected([](AvatarModel& m) { m.meshes[0].vertices[3].position[1] = std::nanf(""); });
    rejected([](AvatarModel& m) { m.meshes[0].morphs.push_back({"short", {}, {{1, 1, 1}}, {}}); });
    rejected([](AvatarModel& m) { m.materials[0].colourMap = cv::Mat(4, 4, CV_8UC3); });
    rejected([](AvatarModel& m) { m.headHeight = 0.0f; });

    AvatarPose pose;
    pose.weights[Blendshape::JawOpen] = std::nanf("");
    EXPECT_THROW(renderer.draw(pose, picture), std::runtime_error);
    EXPECT_THROW(renderer.setSize({0, 10}), std::runtime_error);
    EXPECT_THROW(renderer.setSize({4000, 2000}), std::runtime_error);

    renderer.draw({}, picture);  // the old model is still there
    EXPECT_LT(changedPart(good, picture), 0.003);
}

TEST(AvatarPrepare, MatchesTheNamesOfMorphTargets) {
    using B = Blendshape;
    const std::pair<const char*, std::optional<B>> cases[] = {
        {"jawOpen", B::JawOpen},
        {"blendShape1.jawOpen", B::JawOpen},
        {"Head_blendShape2.eyeBlink_L", B::EyeBlinkLeft},
        {"EyeBlinkRight", B::EyeBlinkRight},
        {"eye_blink_right", B::EyeBlinkRight},
        {"eyeblinkleft", B::EyeBlinkLeft},
        {"EYEBLINK_R", B::EyeBlinkRight},
        {"L_mouthSmile", B::MouthSmileLeft},
        {"right eye look in", B::EyeLookInRight},
        {"mouthUpperUp.L", B::MouthUpperUpLeft},
        {"mouthUpperUpL", B::MouthUpperUpLeft},
        {"mouth_L", B::MouthLeft},
        {"mouthLeft", B::MouthLeft},
        {"jawRight", B::JawRight},
        {"browInnerUp_L", B::BrowInnerUp},
        {"cheekPuffRight", B::CheekPuff},
        {"jawOpen.001", B::JawOpen},
        {"ARKit:tongueOut", B::TongueOut},
        {"mouthSmile", std::nullopt},
        {"eyesClosed", std::nullopt},
        {"viseme_aa", std::nullopt},
        {"left", std::nullopt},
        {"", std::nullopt},
        {"123", std::nullopt}};
    for (const auto& [name, shape] : cases) EXPECT_EQ(matchBlendshape(name), shape) << name;
    for (std::size_t i = 0; i < kBlendshapeCount; ++i) {
        const std::string name(kBlendshapeNames[i]);
        EXPECT_EQ(matchBlendshape(name), static_cast<B>(i)) << name;
        EXPECT_EQ(matchBlendshape("shapes." + name), static_cast<B>(i)) << name;
        for (const auto& [side, letter] : {std::pair("Left", "_L"), std::pair("Right", "_R")}) {
            const std::size_t at = name.rfind(side);
            if (at == std::string::npos) continue;
            EXPECT_EQ(matchBlendshape(name.substr(0, at) + letter), static_cast<B>(i)) << name;
        }
    }
}

TEST(AvatarPrepare, GuessesTheSurface) {
    const std::tuple<const char*, const char*, AvatarPart> cases[] = {
        {"Wolf3D_Head", "Wolf3D_Skin", AvatarPart::Skin},
        {"EyeLeft", "Wolf3D_Eye", AvatarPart::Eye},
        {"Wolf3D_Teeth", "Wolf3D_Teeth", AvatarPart::Teeth},
        {"Wolf3D_Head", "Hair_Mat", AvatarPart::Hair},
        {"head_lod0", "M_Eyelashes", AvatarPart::Hair},
        {"mesh_12", "Cornea.L", AvatarPart::Eye},
        {"eyeglasses", "Material.001", AvatarPart::Other},
        {"Eyelids", "", AvatarPart::Skin},
        {"tongue", "Material", AvatarPart::Teeth},
        {"Shirt", "Cotton", AvatarPart::Other},
        {"", "", AvatarPart::Other}};
    for (const auto& [mesh, name, part] : cases) {
        EXPECT_EQ(guessPart(mesh, name), part) << mesh << " / " << name;
    }
    EXPECT_EQ(surfaceOf(AvatarPart::Hair), AvatarSurface::Hair);
    EXPECT_EQ(surfaceOf(AvatarPart::Teeth), AvatarSurface::Plain);
}

TEST(AvatarPrepare, FindsTheHeadOnABody) {
    AvatarModel model;
    model.materials.push_back(material(AvatarSurface::Skin, {1, 1, 1}));
    // A head of 24 cm on a neck and a body, all in one mesh.
    AvatarMesh body = ball({0.0f, 1.60f, 0.02f}, {0.085f, 0.12f, 0.10f});
    for (const AvatarMesh& part :
         {ball({0, 1.45f, 0}, {0.055f, 0.1f, 0.055f}), ball({0, 1.1f, 0}, {0.22f, 0.32f, 0.12f})}) {
        const std::uint32_t offset = static_cast<std::uint32_t>(body.vertices.size());
        body.vertices.insert(body.vertices.end(), part.vertices.begin(), part.vertices.end());
        for (const std::uint32_t i : part.triangles) body.triangles.push_back(i + offset);
    }
    model.meshes.push_back(body);
    ASSERT_EQ(findHeadMesh(model), 0u);
    placeHead(model, 0);
    EXPECT_NEAR(model.headHeight, 0.24f, 0.03f);  // from the width alone
    AvatarMorph jaw{
        "jawOpen", Blendshape::JawOpen, std::vector<cv::Vec3f>(body.vertices.size()), {}};
    for (std::size_t i = 0; i < body.vertices.size(); ++i) {
        const cv::Vec3f& p = body.vertices[i].position;
        if (p[1] >= 1.48f && p[1] < 1.53f && p[2] > 0.04f) jaw.positions[i] = {0, -0.03f, 0};
    }
    model.meshes[0].morphs.push_back(jaw);
    placeHead(model, 0);
    EXPECT_NEAR(model.headHeight, 0.24f, 0.01f);
    EXPECT_NEAR(model.headCentre[1], 1.60f, 0.01f);
    EXPECT_NEAR(model.neck[1], 1.49f, 0.02f);
    EXPECT_THROW(placeHead(model, 5), std::exception);
}

TEST(AvatarPrepare, ComputesMissingNormals) {
    AvatarModel model = ballModel();
    AvatarMesh& mesh = model.meshes[0];
    std::vector<cv::Vec3f> expected;
    for (AvatarVertex& vertex : mesh.vertices) {
        expected.push_back(vertex.normal);
        vertex.normal = {};
    }
    // Twice as wide: the normals lean towards y and z.
    AvatarMorph wide{"wide", {}, {}, {}};
    for (const AvatarVertex& vertex : mesh.vertices) {
        wide.positions.push_back({vertex.position[0], 0.0f, 0.0f});
    }
    mesh.morphs.push_back(wide);
    completeNormals(model);
    double worst = 1.0;
    double worstMoved = 1.0;
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        worst = std::min<double>(worst, mesh.vertices[i].normal.dot(expected[i]));
        const cv::Vec3f moved = cv::normalize(mesh.vertices[i].normal + mesh.morphs[0].normals[i]);
        const cv::Vec3f right =
            cv::normalize(cv::Vec3f(expected[i][0] / 2.0f, expected[i][1], expected[i][2]));
        worstMoved = std::min<double>(worstMoved, moved.dot(right));
    }
    EXPECT_GT(worst, 0.995);  // also along the seam of the picture and at the poles
    EXPECT_GT(worstMoved, 0.99);
}

TEST(AvatarPrepare, FindsTheMiddleOfHalfAnEye) {
    AvatarModel model;
    model.materials.push_back(material(AvatarSurface::Eye, {1, 1, 1}));
    AvatarMesh eye = ball({-0.03f, 0.02f, 0.08f}, {0.012f, 0.012f, 0.012f});
    std::vector<std::uint32_t> front;
    std::vector<AvatarVertex> vertices;
    for (std::size_t i = 0; i < eye.triangles.size(); i += 3) {
        if (eye.vertices[eye.triangles[i]].position[2] < 0.085f) continue;
        for (std::size_t k = 0; k < 3; ++k) {
            front.push_back(static_cast<std::uint32_t>(vertices.size()));
            vertices.push_back(eye.vertices[eye.triangles[i + k]]);
        }
    }
    eye.triangles = front;
    eye.vertices = vertices;
    model.meshes.push_back(eye);
    placeEyes(model);
    ASSERT_TRUE(model.meshes[0].eyeCentre);
    EXPECT_LT(cv::norm(*model.meshes[0].eyeCentre - cv::Vec3f(-0.03f, 0.02f, 0.08f)), 0.0005);
    EXPECT_FALSE(model.meshes[0].leftEye);
}

namespace {

// 50,000 vertices with 52 expressions, each of which moves a round part of the surface.
AvatarModel heavyModel(bool everything) {
    AvatarModel model = ballModel(AvatarSurface::Skin);
    AvatarMesh& mesh = model.meshes[0];
    mesh = ball({0, 0, 0}, {0.085f, 0.12f, 0.1f}, 158);
    for (std::size_t s = 0; s < kBlendshapeCount; ++s) {
        const float part = (static_cast<float>(s) + 0.5f) / kBlendshapeCount;
        const float angle = 2.4f * static_cast<float>(s);
        const float across = std::sqrt(1.0f - (1.0f - part) * (1.0f - part));
        const cv::Vec3f middle(0.085f * across * std::cos(angle), 0.12f * across * std::sin(angle),
                               0.1f * (1.0f - part));
        AvatarMorph morph{std::string(kBlendshapeNames[s]), static_cast<Blendshape>(s), {}, {}};
        for (const AvatarVertex& vertex : mesh.vertices) {
            const float distance = static_cast<float>(cv::norm(vertex.position - middle));
            const float strength = everything ? 1.0f : std::max(0.0f, 1.0f - distance / 0.05f);
            morph.positions.push_back(vertex.normal * (0.003f * strength));
        }
        mesh.morphs.push_back(std::move(morph));
    }
    completeNormals(model);
    cv::Mat pores(2048, 2048, CV_8UC4);
    cv::randu(pores, cv::Scalar(120, 120, 240, 255), cv::Scalar(136, 136, 256, 256));
    model.materials[0].normalMap = pores;
    model.materials[0].colourMap = cv::Mat(2048, 2048, CV_8UC4, cv::Scalar(150, 170, 220, 255));
    model.materials[0].roughnessMap = cv::Mat(2048, 2048, CV_8UC4, cv::Scalar(0, 220, 0, 255));
    return model;
}

double middleOf(std::vector<double> values, double part = 0.5) {
    const auto at =
        values.begin() + static_cast<std::ptrdiff_t>(part * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), at, values.end());
    return *at;
}

}  // namespace

// Not a test: larger pictures to look at.
TEST_P(AvatarRendererTest, DISABLED_Portrait) {
    AvatarRendererOptions chosen = options();
    chosen.size = {1280, 720};
    chosen.headSize = 0.85f;
    AvatarRenderer renderer(chosen);
    renderer.setModel(faceModel());
    AvatarPose pose;
    cv::Mat picture;
    renderer.draw(pose, picture);
    keep("portrait", picture);
    pose.weights[Blendshape::JawOpen] = 0.6f;
    pose.weights[Blendshape::EyeBlinkRight] = 1.0f;
    pose.rotation = turned(-0.5f, 0.1f);
    renderer.draw(pose, picture);
    keep("portrait-turned", picture);
}

// Not a test: prints times. Run it with --gtest_also_run_disabled_tests.
TEST_P(AvatarRendererTest, DISABLED_Speed) {
    using Clock = std::chrono::steady_clock;
    const auto since = [](Clock::time_point start) {
        return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    };
    const bool software = GetParam() == AvatarGraphics::Software;
    for (const bool everything : {false, true}) {
        const AvatarModel model = heavyModel(everything);
        for (const bool delayed : {false, true}) {
            for (const bool paced : {false, true}) {  // at 30 frames a second, or without a pause
                if ((everything || software) && paced) continue;
                AvatarRendererOptions chosen = options();
                chosen.size = {1280, 720};
                chosen.delayed = delayed;
                Clock::time_point start = Clock::now();
                AvatarRenderer renderer(chosen);
                const double createMs = since(start);
                start = Clock::now();
                renderer.setModel(model);
                const double modelMs = since(start);
                std::vector<double> all, processor, graphics, readback;
                cv::Mat picture;
                const int frames = software ? 20 : paced ? 90 : 200;
                for (int i = 0; i < frames; ++i) {
                    AvatarPose pose;
                    for (std::size_t s = 0; s < kBlendshapeCount; s += 3) {
                        pose.weights.values()[s] = 0.5f + 0.4f * std::sin(0.1f * i + s);
                    }
                    pose.rotation = turned(0.3f * std::sin(0.05f * i), 0.0f);
                    start = Clock::now();
                    renderer.draw(pose, picture);
                    const double ms = since(start);
                    if (i >= frames / 10) {
                        all.push_back(ms);
                        processor.push_back(renderer.times().processorMs);
                        graphics.push_back(renderer.times().graphicsMs);
                        readback.push_back(renderer.times().readbackMs);
                    }
                    if (paced) std::this_thread::sleep_until(start + std::chrono::milliseconds(33));
                }
                std::printf(
                    "%-32s %s deltas, %s, %s: draw %.2f ms (95%%: %.2f) = processor %.2f + "
                    "readback %.2f; graphics %.2f; create %.0f, model %.0f\n",
                    renderer.adapterName().c_str(), everything ? "dense" : "local",
                    delayed ? "delayed" : "direct ", paced ? "30 fps" : "no pause", middleOf(all),
                    middleOf(all, 0.95), middleOf(processor), middleOf(readback),
                    middleOf(graphics), createMs, modelMs);
            }
        }
    }
}
