#include "avatar/avatar_file.h"

#include <windows.h>
// After windows.h
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#include "avatar/avatar_prepare.h"
#include "third_party/cgltf.h"

namespace mimora {
namespace {

using Microsoft::WRL::ComPtr;

constexpr std::uintmax_t kLargestFile = 512u << 20;
constexpr std::size_t kMostVertices = 2'000'000;
constexpr UINT kLargestPicture = 8192;
constexpr float kArmAngle = 1.25f;   // below the horizontal, in radians
constexpr float kBustHeight = 2.3f;  // what is kept below the head, in head heights
constexpr std::size_t kFewestShapes = 8;

struct FreeData {
    void operator()(cgltf_data* data) const { cgltf_free(data); }
};
using Data = std::unique_ptr<cgltf_data, FreeData>;

std::string nameOf(const char* name) { return name ? name : ""; }

bool contains(std::string text, std::string_view part) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text.find(part) != std::string::npos;
}

// The bytes must outlive the result.
Data parse(const std::vector<char>& bytes) {
    const cgltf_options options{};
    cgltf_data* parsed = nullptr;
    if (cgltf_parse(&options, bytes.data(), bytes.size(), &parsed) != cgltf_result_success) {
        throw std::runtime_error("This is not a glTF model");
    }
    Data data(parsed);
    for (cgltf_size i = 0; i < data->extensions_required_count; ++i) {
        const std::string name = data->extensions_required[i];
        if (name == "KHR_draco_mesh_compression" || name == "EXT_meshopt_compression" ||
            name == "KHR_texture_basisu") {
            throw std::runtime_error("The model is compressed with " + name +
                                     "; export it without compression");
        }
    }
    // Only what is inside the file is read, never another file that it names.
    for (cgltf_size i = 0; i < data->buffers_count; ++i) {
        const char* uri = data->buffers[i].uri;
        if (uri && std::strncmp(uri, "data:", 5) != 0) {
            throw std::runtime_error("The model refers to other files; export it as one .glb file");
        }
    }
    if (cgltf_load_buffers(&options, data.get(), nullptr) != cgltf_result_success ||
        cgltf_validate(data.get()) != cgltf_result_success) {
        throw std::runtime_error("The model is damaged");
    }
    return data;
}

class PictureReader {
public:
    PictureReader() : com_(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&factory_)))) {
            if (SUCCEEDED(com_)) CoUninitialize();
            throw std::runtime_error("Windows cannot read pictures");
        }
    }
    ~PictureReader() {
        factory_.Reset();
        if (SUCCEEDED(com_)) CoUninitialize();
    }
    PictureReader(const PictureReader&) = delete;
    PictureReader& operator=(const PictureReader&) = delete;

    cv::Mat read(const cgltf_texture_view& view) const {
        if (!view.texture || !view.texture->image || !view.texture->image->buffer_view) return {};
        const cgltf_buffer_view* part = view.texture->image->buffer_view;
        auto* bytes = const_cast<BYTE*>(cgltf_buffer_view_data(part));
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        UINT width = 0, height = 0;
        if (!bytes || part->size > kLargestFile || FAILED(factory_->CreateStream(&stream)) ||
            FAILED(stream->InitializeFromMemory(bytes, static_cast<DWORD>(part->size))) ||
            FAILED(factory_->CreateDecoderFromStream(stream.Get(), nullptr,
                                                     WICDecodeMetadataCacheOnDemand, &decoder)) ||
            FAILED(decoder->GetFrame(0, &frame)) ||
            FAILED(factory_->CreateFormatConverter(&converter)) ||
            FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                         WICBitmapDitherTypeNone, nullptr, 0.0,
                                         WICBitmapPaletteTypeCustom)) ||
            FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0 ||
            width > kLargestPicture || height > kLargestPicture) {
            throw std::runtime_error("A picture in the model cannot be read");
        }
        cv::Mat picture(static_cast<int>(height), static_cast<int>(width), CV_8UC4);
        if (FAILED(converter->CopyPixels(nullptr, static_cast<UINT>(picture.step),
                                         static_cast<UINT>(picture.step * height), picture.data))) {
            throw std::runtime_error("A picture in the model cannot be read");
        }
        return picture;
    }

private:
    HRESULT com_;
    ComPtr<IWICImagingFactory> factory_;
};

AvatarMaterial readMaterial(const cgltf_material& from, const PictureReader& pictures) {
    AvatarMaterial to;
    const auto& base = from.pbr_metallic_roughness;
    if (from.has_pbr_metallic_roughness) {
        for (int i = 0; i < 4; ++i) to.colour[i] = base.base_color_factor[i];
        to.metallic = base.metallic_factor;
        to.roughness = base.roughness_factor;
        to.colourMap = pictures.read(base.base_color_texture);
        to.roughnessMap = pictures.read(base.metallic_roughness_texture);
    }
    to.normalMap = pictures.read(from.normal_texture);
    to.alphaCutoff = from.alpha_mode == cgltf_alpha_mode_mask ? from.alpha_cutoff : 0.0f;
    to.blended = from.alpha_mode == cgltf_alpha_mode_blend;
    to.doubleSided = from.double_sided != 0;
    if (from.unlit) {
        to.surface = AvatarSurface::Drawn;
    } else if (contains(nameOf(from.name), "brow") || contains(nameOf(from.name), "lash")) {
        to.surface = AvatarSurface::Hair;
        // Real brows and lashes are never quite black.
        for (int i = 0; i < 3; ++i) {
            to.colour[i] = std::max(
                to.colour[i], std::array{0.030f, 0.018f, 0.012f}[static_cast<std::size_t>(i)]);
        }
    }
    return to;
}

// Where each node is once the arms hang down.
class Skeleton {
public:
    explicit Skeleton(const cgltf_data& data) {
        for (cgltf_size i = 0; i < data.nodes_count; ++i) {
            float m[16];
            cgltf_node_transform_world(&data.nodes[i], m);
            cv::Matx44f& place = places_[&data.nodes[i]];
            for (int k = 0; k < 16; ++k) place(k % 4, k / 4) = m[k];
        }
        for (cgltf_size i = 0; i < data.skins_count; ++i) {
            const cgltf_skin& skin = data.skins[i];
            joints_.insert(skin.joints, skin.joints + skin.joints_count);
        }
        for (const cgltf_node* joint : joints_) {
            const std::string name = nameOf(joint->name);
            const bool upper = contains(name, "upperarm") || contains(name, "upper_arm");
            const bool plain = contains(name, "arm") && !contains(name, "fore") &&
                               !contains(name, "lower") && !contains(name, "armature");
            if (!upper && !plain) continue;
            // The first joint of the arm carries the rest of it.
            if (joint->parent && contains(nameOf(joint->parent->name), "arm") &&
                joints_.count(joint->parent)) {
                continue;
            }
            lowerArm(joint);
        }
    }

    const cv::Matx44f& place(const cgltf_node* node) const { return places_.at(node); }

    // 1 for the head and all that hangs on it, less for the neck, 0 for the body.
    float headShare(const cgltf_node* joint) const {
        for (const cgltf_node* n = joint; n && joints_.count(n); n = n->parent) {
            const std::string name = nameOf(n->name);
            if (contains(name, "head")) return 1.0f;
            if (contains(name, "neck")) return 0.45f;
        }
        return 0.0f;
    }

    std::optional<cv::Vec3f> find(std::string_view part) const {
        for (const cgltf_node* joint : joints_) {
            if (contains(nameOf(joint->name), part)) return origin(joint);
        }
        return std::nullopt;
    }

private:
    cv::Vec3f origin(const cgltf_node* node) const {
        const cv::Matx44f& m = places_.at(node);
        return {m(0, 3), m(1, 3), m(2, 3)};
    }

    void lowerArm(const cgltf_node* arm) {
        const cgltf_node* elbow = nullptr;
        for (cgltf_size i = 0; i < arm->children_count; ++i) {
            const std::string name = nameOf(arm->children[i]->name);
            if (contains(name, "fore") || contains(name, "lower")) elbow = arm->children[i];
        }
        if (!elbow) return;
        const cv::Vec3f from = origin(arm), way = origin(elbow) - from;
        const float now = std::atan2(-way[1], std::abs(way[0]));
        if (now >= kArmAngle) return;
        const float turn = (way[0] > 0.0f ? -1.0f : 1.0f) * (kArmAngle - now);
        const float c = std::cos(turn), s = std::sin(turn);
        const cv::Matx44f move(c, -s, 0, from[0] - c * from[0] + s * from[1],  //
                               s, c, 0, from[1] - s * from[0] - c * from[1],   //
                               0, 0, 1, 0,                                     //
                               0, 0, 0, 1);
        std::vector<const cgltf_node*> rest{arm};
        while (!rest.empty()) {
            const cgltf_node* node = rest.back();
            rest.pop_back();
            places_[node] = move * places_[node];
            rest.insert(rest.end(), node->children, node->children + node->children_count);
        }
    }

    std::unordered_map<const cgltf_node*, cv::Matx44f> places_;
    std::unordered_set<const cgltf_node*> joints_;
};

cv::Vec3f movePoint(const cv::Matx44f& m, const cv::Vec3f& p) {
    const cv::Vec4f q = m * cv::Vec4f(p[0], p[1], p[2], 1.0f);
    return {q[0], q[1], q[2]};
}

cv::Vec3f moveArrow(const cv::Matx44f& m, const cv::Vec3f& p) {
    const cv::Vec4f q = m * cv::Vec4f(p[0], p[1], p[2], 0.0f);
    return {q[0], q[1], q[2]};
}

cv::Vec3f unit(const cv::Vec3f& v) {
    const auto length = static_cast<float>(cv::norm(v));
    return length > 1e-12f ? v * (1.0f / length) : v;
}

std::vector<cv::Vec3f> readVectors(const cgltf_accessor* accessor) {
    std::vector<cv::Vec3f> values(accessor->count);
    if (accessor->type != cgltf_type_vec3 ||
        cgltf_accessor_unpack_floats(accessor, values[0].val, values.size() * 3) == 0) {
        throw std::runtime_error("The model is damaged");
    }
    return values;
}

std::string morphName(const cgltf_mesh& mesh, std::size_t index) {
    return index < mesh.target_names_count ? nameOf(mesh.target_names[index]) : "";
}

// Files may hold helper shapes beside the plain ones ("_browInnerUp_Extra"); where there is a
// plain one, only that is used.
std::vector<std::optional<Blendshape>> chooseMorphs(const cgltf_mesh& mesh, std::size_t count) {
    std::vector<std::optional<Blendshape>> shapes(count);
    std::array<bool, kBlendshapeCount> plain{};
    for (std::size_t i = 0; i < count; ++i) {
        if (const auto exact = findBlendshape(morphName(mesh, i))) {
            shapes[i] = exact;
            plain[static_cast<std::size_t>(*exact)] = true;
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (shapes[i]) continue;
        const auto similar = matchBlendshape(morphName(mesh, i));
        if (similar && !plain[static_cast<std::size_t>(*similar)]) shapes[i] = similar;
    }
    return shapes;
}

AvatarMesh readMesh(const cgltf_node& node, const cgltf_primitive& part, const Skeleton& skeleton) {
    const auto find = [&](cgltf_attribute_type type) {
        return cgltf_find_accessor(&part, type, 0);
    };
    const cgltf_accessor* positions = find(cgltf_attribute_type_position);
    if (!positions || positions->count == 0 || positions->count > kMostVertices) {
        throw std::runtime_error("The model is damaged");
    }
    const std::size_t count = positions->count;

    AvatarMesh mesh;
    const std::size_t indices = part.indices ? part.indices->count : count;
    std::vector<std::uint32_t> places(count, UINT32_MAX);
    std::vector<std::size_t> used;  // many files share one list of vertices between all parts
    for (std::size_t i = 0; i + 2 < indices; i += 3) {
        for (std::size_t k = i; k < i + 3; ++k) {
            const std::size_t at = part.indices ? cgltf_accessor_read_index(part.indices, k) : k;
            if (at >= count) throw std::runtime_error("The model is damaged");
            if (places[at] == UINT32_MAX) {
                places[at] = static_cast<std::uint32_t>(used.size());
                used.push_back(at);
            }
            mesh.triangles.push_back(places[at]);
        }
    }

    // How each vertex is moved by the skeleton.
    std::vector<cv::Matx44f> moves(used.size(), skeleton.place(&node));
    std::vector<float> head(used.size(), skeleton.headShare(node.parent));
    const cgltf_accessor* joints = find(cgltf_attribute_type_joints);
    const cgltf_accessor* weights = find(cgltf_attribute_type_weights);
    if (node.skin && joints && weights) {
        const cgltf_skin& skin = *node.skin;
        std::vector<cv::Matx44f> matrices;
        std::vector<float> shares;
        for (cgltf_size i = 0; i < skin.joints_count; ++i) {
            cv::Matx44f inverse = cv::Matx44f::eye();
            if (skin.inverse_bind_matrices) {
                float m[16];
                cgltf_accessor_read_float(skin.inverse_bind_matrices, i, m, 16);
                for (int k = 0; k < 16; ++k) inverse(k % 4, k / 4) = m[k];
            }
            matrices.push_back(skeleton.place(skin.joints[i]) * inverse);
            shares.push_back(skeleton.headShare(skin.joints[i]));
        }
        for (std::size_t i = 0; i < used.size(); ++i) {
            cgltf_uint joint[4]{};
            float weight[4]{};
            cgltf_accessor_read_uint(joints, used[i], joint, 4);
            cgltf_accessor_read_float(weights, used[i], weight, 4);
            const float sum = weight[0] + weight[1] + weight[2] + weight[3];
            if (!(sum > 0.0f)) continue;
            moves[i] = cv::Matx44f::zeros();
            head[i] = 0.0f;
            for (int k = 0; k < 4; ++k) {
                if (weight[k] <= 0.0f) continue;
                if (joint[k] >= matrices.size()) throw std::runtime_error("The model is damaged");
                moves[i] += matrices[joint[k]] * (weight[k] / sum);
                head[i] += shares[joint[k]] * weight[k] / sum;
            }
        }
    }

    const std::vector<cv::Vec3f> points = readVectors(positions);
    std::vector<cv::Vec3f> normals;
    if (const auto* accessor = find(cgltf_attribute_type_normal)) normals = readVectors(accessor);
    const cgltf_accessor* tangents = find(cgltf_attribute_type_tangent);
    const cgltf_accessor* texture = find(cgltf_attribute_type_texcoord);
    if (!normals.empty() && normals.size() != count) normals.clear();
    mesh.vertices.resize(used.size());
    for (std::size_t i = 0; i < used.size(); ++i) {
        AvatarVertex& v = mesh.vertices[i];
        const std::size_t at = used[i];
        v.position = movePoint(moves[i], points[at]);
        if (!normals.empty()) v.normal = unit(moveArrow(moves[i], normals[at]));
        if (tangents) {
            float t[4]{};
            cgltf_accessor_read_float(tangents, at, t, 4);
            const cv::Vec3f along = unit(moveArrow(moves[i], {t[0], t[1], t[2]}));
            v.tangent = {along[0], along[1], along[2], t[3]};
        }
        if (texture) cgltf_accessor_read_float(texture, at, v.texture.val, 2);
        v.head = head[i];
    }

    const auto shapes = chooseMorphs(*node.mesh, part.targets_count);
    for (std::size_t m = 0; m < part.targets_count; ++m) {
        if (!shapes[m]) continue;
        AvatarMorph morph{morphName(*node.mesh, m), shapes[m], {}, {}};
        const auto read = [&](cgltf_attribute_type type) {
            std::vector<cv::Vec3f> result;
            const cgltf_morph_target& target = part.targets[m];
            for (cgltf_size a = 0; a < target.attributes_count; ++a) {
                if (target.attributes[a].type != type) continue;
                const std::vector<cv::Vec3f> all = readVectors(target.attributes[a].data);
                if (all.size() != count) throw std::runtime_error("The model is damaged");
                result.resize(used.size());
                for (std::size_t i = 0; i < used.size(); ++i) {
                    result[i] = moveArrow(moves[i], all[used[i]]);
                }
            }
            return result;
        };
        morph.positions = read(cgltf_attribute_type_position);
        const bool moving = std::any_of(morph.positions.begin(), morph.positions.end(),
                                        [](const cv::Vec3f& d) { return d.dot(d) > 1e-12f; });
        if (!moving) continue;
        morph.normals = read(cgltf_attribute_type_normal);
        mesh.morphs.push_back(std::move(morph));
    }
    return mesh;
}

AvatarSurface guessSurface(const cgltf_node& node, const cgltf_primitive& part,
                           const AvatarMesh& mesh) {
    // Whatever the name, a part that does nothing but look around is an eye.
    const bool looks =
        !mesh.morphs.empty() &&
        std::all_of(mesh.morphs.begin(), mesh.morphs.end(), [](const AvatarMorph& m) {
            return *m.shape >= Blendshape::EyeLookDownLeft &&
                   *m.shape <= Blendshape::EyeLookUpRight;
        });
    if (looks) return AvatarSurface::Eye;
    const std::string material = part.material ? nameOf(part.material->name) : "";
    if (contains(material, "ponytail") || contains(material, "braid")) return AvatarSurface::Hair;
    return surfaceOf(guessPart(nameOf(node.name), material));
}

void append(AvatarMesh& to, const AvatarMesh& from) {
    const auto start = static_cast<std::uint32_t>(to.vertices.size());
    to.vertices.insert(to.vertices.end(), from.vertices.begin(), from.vertices.end());
    for (const std::uint32_t i : from.triangles) to.triangles.push_back(start + i);
}

// Removes the triangles that are wholly below a height, and the vertices only they used.
void cutBelow(AvatarMesh& mesh, float height) {
    std::vector<std::uint32_t> triangles, places(mesh.vertices.size(), UINT32_MAX), used;
    for (std::size_t i = 0; i + 2 < mesh.triangles.size(); i += 3) {
        const auto* t = &mesh.triangles[i];
        if (std::all_of(t, t + 3,
                        [&](std::uint32_t v) { return mesh.vertices[v].position[1] < height; })) {
            continue;
        }
        for (int k = 0; k < 3; ++k) {
            if (places[t[k]] == UINT32_MAX) {
                places[t[k]] = static_cast<std::uint32_t>(used.size());
                used.push_back(t[k]);
            }
            triangles.push_back(places[t[k]]);
        }
    }
    const auto keep = [&](auto& values) {
        if (values.empty()) return;
        std::remove_reference_t<decltype(values)> kept;
        kept.reserve(used.size());
        for (const std::uint32_t i : used) kept.push_back(values[i]);
        values = std::move(kept);
    };
    keep(mesh.vertices);
    for (AvatarMorph& morph : mesh.morphs) {
        keep(morph.positions);
        keep(morph.normals);
    }
    mesh.triangles = std::move(triangles);
}

// VRM characters of the first version look the other way.
void turnRound(AvatarModel& model) {
    const auto turn = [](auto& v) {
        v[0] = -v[0];
        v[2] = -v[2];
    };
    for (AvatarMesh& mesh : model.meshes) {
        for (AvatarVertex& v : mesh.vertices) {
            turn(v.position);
            turn(v.normal);
            turn(v.tangent);
        }
        for (AvatarMorph& morph : mesh.morphs) {
            for (cv::Vec3f& d : morph.positions) turn(d);
            for (cv::Vec3f& d : morph.normals) turn(d);
        }
    }
}

}  // namespace

AvatarModel loadAvatar(const std::filesystem::path& file) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error) throw std::runtime_error("The model file cannot be opened");
    if (size > kLargestFile) throw std::runtime_error("The model file is too large");
    std::vector<char> bytes(static_cast<std::size_t>(size));
    std::ifstream stream(file, std::ios::binary);
    if (!stream.read(bytes.data(), static_cast<std::streamsize>(bytes.size()))) {
        throw std::runtime_error("The model file cannot be read");
    }
    const Data data = parse(bytes);

    AvatarModel model;
    {
        const PictureReader pictures;
        for (cgltf_size i = 0; i < data->materials_count; ++i) {
            model.materials.push_back(readMaterial(data->materials[i], pictures));
        }
    }
    model.materials.emplace_back();  // for parts without one

    const Skeleton skeleton(*data);
    std::map<std::pair<const cgltf_node*, std::size_t>, std::size_t> plain;  // parts to be joined
    std::size_t vertices = 0;
    for (cgltf_size n = 0; n < data->nodes_count; ++n) {
        const cgltf_node& node = data->nodes[n];
        if (!node.mesh) continue;
        for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p) {
            const cgltf_primitive& part = node.mesh->primitives[p];
            if (part.type != cgltf_primitive_type_triangles) continue;
            AvatarMesh mesh = readMesh(node, part, skeleton);
            vertices += mesh.vertices.size();
            if (vertices > kMostVertices) throw std::runtime_error("The model is too detailed");
            mesh.material = part.material
                                ? static_cast<std::size_t>(part.material - data->materials)
                                : model.materials.size() - 1;
            AvatarMaterial& material = model.materials[mesh.material];
            if (material.surface == AvatarSurface::Plain) {
                material.surface = guessSurface(node, part, mesh);
            }
            if (mesh.morphs.empty()) {
                const auto [at, isNew] =
                    plain.try_emplace({&node, mesh.material}, model.meshes.size());
                if (!isNew) {
                    append(model.meshes[at->second], mesh);
                    continue;
                }
            }
            model.meshes.push_back(std::move(mesh));
        }
    }

    bool turned = false;
    for (cgltf_size i = 0; i < data->data_extensions_count; ++i) {
        turned |= nameOf(data->data_extensions[i].name) == "VRM";
    }
    if (turned) turnRound(model);

    std::array<bool, kBlendshapeCount> found{};
    for (const AvatarMesh& mesh : model.meshes) {
        for (const AvatarMorph& morph : mesh.morphs) {
            found[static_cast<std::size_t>(*morph.shape)] = true;
        }
    }
    if (static_cast<std::size_t>(std::count(found.begin(), found.end(), true)) < kFewestShapes ||
        !found[static_cast<std::size_t>(Blendshape::JawOpen)]) {
        throw std::runtime_error("The model has no ARKit expressions (blendshapes)");
    }

    completeNormals(model);
    placeHead(model, findHeadMesh(model).value());
    if (auto neck = skeleton.find("neck")) {
        if (turned) *neck = {-(*neck)[0], (*neck)[1], -(*neck)[2]};
        model.neck = *neck;
    }
    placeEyes(model);
    for (AvatarMesh& mesh : model.meshes) {
        cutBelow(mesh, model.headCentre[1] - kBustHeight * model.headHeight);
    }
    model.meshes.erase(std::remove_if(model.meshes.begin(), model.meshes.end(),
                                      [](const AvatarMesh& m) { return m.triangles.empty(); }),
                       model.meshes.end());
    return model;
}

}  // namespace mimora
