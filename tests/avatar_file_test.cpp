#include "avatar/avatar_file.h"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <opencv2/imgproc.hpp>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "avatar/avatar_actor.h"
#include "drawn_head.h"

namespace mimora {
namespace {

// Writes a .glb file with a round head on a body, two arms held out, and a few expressions.
class GlbFile {
public:
    explicit GlbFile(const std::string& name, bool expressions = true, bool vrm = false) {
        path_ = std::filesystem::temp_directory_path() / name;
        ball({0.0f, 1.6f, 0.0f}, 0.12f, 0);  // the head
        ball({0.0f, 1.3f, 0.0f}, 0.10f, 1);  // the chest
        ball({0.6f, 1.4f, 0.0f}, 0.03f, 3);  // the hands
        ball({-0.6f, 1.4f, 0.0f}, 0.03f, 5);
        const std::size_t count = points_.size();

        const int position = add(points_, "VEC3", 5126);
        const int joints = add(joints_, "VEC4", 5121);
        const int weights = add(std::vector<cv::Vec4f>(count, {1, 0, 0, 0}), "VEC4", 5126);
        const int indices = add(indices_, "SCALAR", 5125);
        const int bind = add(inverses(), "MAT4", 5126);
        std::string targets, names;
        const char* shapes[] = {"jawOpen",     "eyeBlinkLeft",   "eyeBlinkRight",
                                "mouthPucker", "mouthSmileLeft", "mouthSmileRight",
                                "browInnerUp", "cheekPuff",      "noseSneerLeft"};
        for (const char* shape : shapes) {
            std::vector<cv::Vec3f> moves(count);
            for (std::size_t i = 0; i < count; ++i) {
                if (points_[i][1] < 1.56f && points_[i][1] > 1.45f) moves[i][1] = -0.03f;
            }
            const std::string comma = targets.empty() ? "" : ",";
            targets += comma + "{\"POSITION\":" + std::to_string(add(moves, "VEC3", 5126)) + "}";
            names += comma + "\"" + (expressions ? "" : "x") + shape + "\"";
        }
        const std::string json =
            std::string("{\"asset\":{\"version\":\"2.0\"},") +
            (vrm ? "\"extensions\":{\"VRM\":{}}," : "") +
            "\"nodes\":["
            "{\"name\":\"Head\",\"translation\":[0,0.1,0]},"
            "{\"name\":\"Neck\",\"translation\":[0,1.4,0],\"children\":[0]},"
            "{\"name\":\"LeftForeArm\",\"translation\":[0.25,0,0]},"
            "{\"name\":\"LeftArm\",\"translation\":[0.15,1.4,0],\"children\":[2]},"
            "{\"name\":\"RightForeArm\",\"translation\":[-0.25,0,0]},"
            "{\"name\":\"RightArm\",\"translation\":[-0.15,1.4,0],\"children\":[4]},"
            "{\"name\":\"Hips\"},{\"name\":\"Body\",\"mesh\":0,\"skin\":0}],"
            "\"skins\":[{\"joints\":[0,6,1,2,3,4,5],\"inverseBindMatrices\":" +
            std::to_string(bind) + "}],\"meshes\":[{\"extras\":{\"targetNames\":[" + names +
            "]},\"primitives\":[{\"attributes\":{\"POSITION\":" + std::to_string(position) +
            ",\"JOINTS_0\":" + std::to_string(joints) +
            ",\"WEIGHTS_0\":" + std::to_string(weights) +
            "},\"indices\":" + std::to_string(indices) + ",\"targets\":[" + targets +
            "]}]}],\"accessors\":[" + accessors_ + "],\"bufferViews\":[" + views_ +
            "],\"buffers\":[{\"byteLength\":" + std::to_string(data_.size()) + "}]}";
        write(json);
    }
    ~GlbFile() {
        std::error_code ignored;
        std::filesystem::remove(path_, ignored);
    }

    const std::filesystem::path& path() const { return path_; }
    std::vector<char> bytes() const {
        std::ifstream file(path_, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), {}};
    }
    void replace(const std::vector<char>& bytes) const {
        std::ofstream(path_, std::ios::binary)
            .write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

private:
    void ball(cv::Vec3f middle, float radius, unsigned char joint) {
        constexpr int kRings = 24, kSides = 32;
        const auto start = static_cast<std::uint32_t>(points_.size());
        for (int r = 0; r <= kRings; ++r) {
            for (int s = 0; s <= kSides; ++s) {
                const double a = CV_PI * r / kRings, b = 2 * CV_PI * s / kSides;
                points_.push_back(
                    middle + radius * cv::Vec3f(cv::Vec3d(std::sin(a) * std::sin(b), std::cos(a),
                                                          std::sin(a) * std::cos(b))));
                joints_.push_back({joint, 0, 0, 0});
            }
        }
        for (std::uint32_t r = 0; r < kRings; ++r) {
            for (std::uint32_t s = 0; s < kSides; ++s) {
                const std::uint32_t i = start + r * (kSides + 1) + s, j = i + kSides + 1;
                for (const std::uint32_t k : {i, j, i + 1, i + 1, j, j + 1}) indices_.push_back(k);
            }
        }
    }

    static std::vector<cv::Matx44f> inverses() {
        std::vector<cv::Matx44f> all;
        for (const cv::Vec3f& p : {cv::Vec3f(0, 1.5f, 0), cv::Vec3f(0, 0, 0), cv::Vec3f(0, 1.4f, 0),
                                   cv::Vec3f(0.4f, 1.4f, 0), cv::Vec3f(0.15f, 1.4f, 0),
                                   cv::Vec3f(-0.4f, 1.4f, 0), cv::Vec3f(-0.15f, 1.4f, 0)}) {
            // Column after column, as glTF has it.
            all.push_back({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -p[0], -p[1], -p[2], 1});
        }
        return all;
    }

    template <typename T>
    int add(const std::vector<T>& values, const char* type, int component) {
        const std::string comma = views_.empty() ? "" : ",";
        const std::size_t size = values.size() * sizeof(T);
        views_ += comma + "{\"buffer\":0,\"byteOffset\":" + std::to_string(data_.size()) +
                  ",\"byteLength\":" + std::to_string(size) + "}";
        accessors_ += comma + "{\"bufferView\":" + std::to_string(count_) +
                      ",\"componentType\":" + std::to_string(component) +
                      ",\"count\":" + std::to_string(values.size()) + ",\"type\":\"" + type + "\"}";
        const auto* bytes = reinterpret_cast<const char*>(values.data());
        data_.insert(data_.end(), bytes, bytes + size);
        return count_++;
    }

    void write(std::string json) {
        json.resize((json.size() + 3) / 4 * 4, ' ');
        std::vector<char> file;
        const auto number = [&](std::size_t value) {
            const auto v = static_cast<std::uint32_t>(value);
            const auto* bytes = reinterpret_cast<const char*>(&v);
            file.insert(file.end(), bytes, bytes + 4);
        };
        number(0x46546C67);
        number(2);
        number(28 + json.size() + data_.size());
        number(json.size());
        number(0x4E4F534A);
        file.insert(file.end(), json.begin(), json.end());
        number(data_.size());
        number(0x004E4942);
        file.insert(file.end(), data_.begin(), data_.end());
        replace(file);
    }

    std::filesystem::path path_;
    std::vector<cv::Vec3f> points_;
    std::vector<cv::Vec<unsigned char, 4>> joints_;
    std::vector<std::uint32_t> indices_;
    std::vector<char> data_;
    std::string views_, accessors_;
    int count_ = 0;
};

TEST(AvatarFile, ReadsACharacter) {
    const GlbFile file("mimora_reads.glb");
    const AvatarModel model = loadAvatar(file.path());
    ASSERT_EQ(model.meshes.size(), 1u);
    const AvatarMesh& mesh = model.meshes[0];
    EXPECT_EQ(mesh.morphs.size(), 9u);
    EXPECT_NEAR(model.neck[1], 1.4f, 1e-4f);
    float left = -1.0f, right = 1.0f;
    for (const AvatarVertex& v : mesh.vertices) {
        if (v.position[1] > 1.45f) EXPECT_FLOAT_EQ(v.head, 1.0f);
        left = std::max(left, v.position[0]);
        right = std::min(right, v.position[0]);
    }
    // The arms, held out in the file, hang down.
    EXPECT_LT(left, 0.4f);
    EXPECT_NEAR(left, -right, 1e-3f);
}

TEST(AvatarFile, TurnsAnOldVrmRound) {
    const GlbFile plain("mimora_plain.glb"), vrm("mimora_turned.glb", true, true);
    const AvatarModel a = loadAvatar(plain.path()), b = loadAvatar(vrm.path());
    const cv::Vec3f p = a.meshes[0].vertices[40].position, q = b.meshes[0].vertices[40].position;
    EXPECT_NEAR(p[0], -q[0], 1e-5f);
    EXPECT_NEAR(p[1], q[1], 1e-5f);
    EXPECT_NEAR(p[2], -q[2], 1e-5f);
}

TEST(AvatarFile, RefusesWhatItCannotUse) {
    EXPECT_THROW(loadAvatar("no such file.glb"), std::runtime_error);
    const GlbFile silent("mimora_silent.glb", false);
    EXPECT_THROW(loadAvatar(silent.path()), std::runtime_error);

    const GlbFile file("mimora_damaged.glb");
    const std::vector<char> whole = file.bytes();
    for (const std::size_t part : {0u, 1u, 3u, 7u}) {
        file.replace(
            {whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(whole.size() * part / 8)});
        EXPECT_THROW(loadAvatar(file.path()), std::runtime_error) << part;
    }
}

TEST(AvatarActor, NeverShowsThePerson) {
    const GlbFile file("mimora_actor.glb");
    const cv::Mat person = drawn::draw({});
    AvatarActor actor(file.path(), std::filesystem::path(MIMORA_ASSETS) / "face");
    cv::Mat frame;
    double nearest = 255.0;
    const auto show = [&] {
        person.copyTo(frame);
        actor.apply(frame);
        ASSERT_EQ(frame.size(), person.size());
        const cv::Rect face(560, 260, 160, 200);
        nearest = std::min(nearest,
                           cv::norm(frame(face), person(face), cv::NORM_L1) / (3.0 * face.area()));
    };
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    while (!actor.isReady() && std::chrono::steady_clock::now() < end) {
        show();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    ASSERT_TRUE(actor.isReady());
    for (int i = 0; i < 5; ++i) show();
    EXPECT_FALSE(actor.hasFailed());
    EXPECT_GT(nearest, 3.0);
}

TEST(AvatarActor, HidesThePersonWhenTheFileIsGone) {
    AvatarActor actor("no such file.glb", std::filesystem::path(MIMORA_ASSETS) / "face");
    while (!actor.isReady()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    EXPECT_TRUE(actor.hasFailed());
    const cv::Mat person = drawn::draw({});
    cv::Mat frame = person.clone();
    actor.apply(frame);
    EXPECT_GT(cv::norm(frame, person, cv::NORM_L1) / static_cast<double>(3 * person.total()), 1.0);
}

}  // namespace
}  // namespace mimora
