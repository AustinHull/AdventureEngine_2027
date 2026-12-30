#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include "adventure/assets/Importers.h"
#include "adventure/assets/Model.h"

#include <glm/geometric.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <stb_image.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <map>
#include <memory>

namespace ae {
namespace {

struct FreeGltf {
    void operator()(cgltf_data* data) const { cgltf_free(data); }
};
using Gltf = std::unique_ptr<cgltf_data, FreeGltf>;

const char* describe(cgltf_result result) {
    switch (result) {
        case cgltf_result_file_not_found: return "a file it needs (such as its .bin) is missing";
        case cgltf_result_data_too_short: return "the file is cut short";
        case cgltf_result_unknown_format:
        case cgltf_result_invalid_json:
        case cgltf_result_invalid_gltf: return "not a valid glTF file";
        case cgltf_result_out_of_memory: return "out of memory";
        case cgltf_result_legacy_gltf: return "glTF 1.0 is too old; export it as glTF 2.0";
        default: return "can't read the file";
    }
}

// Extensions a file can insist on that we handle, or can safely ignore.
bool supported(const char* extension) {
    for (const char* ok : {"KHR_mesh_quantization", "KHR_texture_transform", "KHR_materials_unlit",
                           "KHR_materials_emissive_strength", "KHR_lights_punctual"}) {
        if (std::strcmp(extension, ok) == 0) {
            return true;
        }
    }
    return false;
}

std::string decodeUri(const char* uri) {
    std::string text = uri;
    text.resize(cgltf_decode_uri(text.data()));
    return text;
}

class Builder {
public:
    Builder(const cgltf_data& gltf, const std::string& sourcePath, float scale)
        : m_gltf(gltf), m_folder(std::filesystem::path(sourcePath).parent_path()), m_scale(scale) {}

    void addNode(const cgltf_node& node) {
        if (node.mesh != nullptr) {
            glm::mat4 world(1.0f);
            cgltf_node_transform_world(&node, glm::value_ptr(world));
            for (cgltf_size i = 0; i < node.mesh->primitives_count; ++i) {
                addPrimitive(node.mesh->primitives[i], world);
            }
        }
        for (cgltf_size i = 0; i < node.children_count; ++i) {
            addNode(*node.children[i]);
        }
    }

    // Groups the triangles by material and computes the bounds.
    ModelData finish() {
        ModelData model;
        model.mesh.vertices = std::move(m_vertices);
        for (auto& [material, indices] : m_groups) {
            Submesh s;
            s.firstIndex = static_cast<uint32_t>(model.mesh.indices.size());
            s.indexCount = static_cast<uint32_t>(indices.size());
            model.mesh.indices.insert(model.mesh.indices.end(), indices.begin(), indices.end());
            if (material != nullptr && material->has_pbr_metallic_roughness) {
                const auto& pbr = material->pbr_metallic_roughness;
                s.color = glm::make_vec4(pbr.base_color_factor);
                if (const cgltf_texture* t = pbr.base_color_texture.texture; t != nullptr && t->image != nullptr) {
                    setTexture(s, *t->image);
                }
            }
            model.submeshes.push_back(std::move(s));
        }
        model.min = glm::vec3(std::numeric_limits<float>::max());
        model.max = -model.min;
        for (const Vertex& v : model.mesh.vertices) {
            model.min = glm::min(model.min, v.position);
            model.max = glm::max(model.max, v.position);
        }
        return model;
    }

    const std::vector<const cgltf_image*>& embedded() const { return m_embedded; }
    std::string error;

private:
    void setTexture(Submesh& s, const cgltf_image& image) {
        const bool data = image.uri != nullptr && std::strncmp(image.uri, "data:", 5) == 0;
        if (image.uri != nullptr && !data) {
            s.texture = (m_folder / decodeUri(image.uri)).lexically_normal().generic_string();
            return;
        }
        const auto it = std::find(m_embedded.begin(), m_embedded.end(), &image);
        s.embedded = static_cast<int>(it - m_embedded.begin());
        if (it == m_embedded.end()) {
            m_embedded.push_back(&image);
        }
    }

    void addPrimitive(const cgltf_primitive& prim, const glm::mat4& world) {
        if (prim.type != cgltf_primitive_type_triangles) {
            return;  // points, lines and strips: rare in exported models
        }
        const cgltf_accessor* position = cgltf_find_accessor(&prim, cgltf_attribute_type_position, 0);
        const cgltf_accessor* normal = cgltf_find_accessor(&prim, cgltf_attribute_type_normal, 0);
        const cgltf_accessor* uv = cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, 0);
        if (position == nullptr) {
            return;
        }
        const glm::mat3 linear(world);
        // Normals use the inverse-transpose, written as cofactors (see mesh.vert).
        const glm::mat3 cofactor(glm::cross(linear[1], linear[2]), glm::cross(linear[2], linear[0]),
                                 glm::cross(linear[0], linear[1]));
        const bool mirrored = glm::determinant(linear) < 0.0f;

        std::vector<uint32_t> indices(prim.indices != nullptr ? prim.indices->count : position->count);
        for (size_t i = 0; i < indices.size(); ++i) {
            indices[i] = static_cast<uint32_t>(prim.indices != nullptr ? cgltf_accessor_read_index(prim.indices, i) : i);
            if (indices[i] >= position->count) {
                error = "a triangle uses a vertex that doesn't exist";
                return;
            }
        }
        indices.resize(indices.size() / 3 * 3);

        std::vector<Vertex> vertices(position->count);
        for (size_t i = 0; i < vertices.size(); ++i) {
            Vertex& v = vertices[i];
            glm::vec3 p(0.0f);
            glm::vec3 n(0.0f);
            glm::vec2 t(0.0f);
            cgltf_accessor_read_float(position, i, glm::value_ptr(p), 3);
            if (normal != nullptr) {
                cgltf_accessor_read_float(normal, i, glm::value_ptr(n), 3);
            }
            if (uv != nullptr) {
                cgltf_accessor_read_float(uv, i, glm::value_ptr(t), 2);
            }
            v = {glm::vec3(world * glm::vec4(p, 1.0f)) * m_scale, cofactor * n, t};
        }
        if (mirrored) {  // keep front faces counter-clockwise
            for (size_t i = 0; i < indices.size(); i += 3) {
                std::swap(indices[i + 1], indices[i + 2]);
            }
            for (Vertex& v : vertices) {
                v.normal = -v.normal;
            }
        }
        if (normal == nullptr) {
            // The format says to use flat shading: every triangle gets its own corners.
            std::vector<Vertex> flat;
            for (size_t i = 0; i < indices.size(); i += 3) {
                const glm::vec3 a = vertices[indices[i]].position;
                const glm::vec3 n = glm::cross(vertices[indices[i + 1]].position - a, vertices[indices[i + 2]].position - a);
                for (size_t k = 0; k < 3; ++k) {
                    flat.push_back(vertices[indices[i + k]]);
                    flat.back().normal = n;
                    indices[i + k] = static_cast<uint32_t>(i + k);
                }
            }
            vertices = std::move(flat);
        }
        for (Vertex& v : vertices) {
            const float length = glm::length(v.normal);
            v.normal = length > 1e-20f ? v.normal / length : glm::vec3(0, 1, 0);
        }
        append(prim.material, vertices, indices);
        if (prim.material != nullptr && prim.material->double_sided) {
            // We only draw front faces, so give it a second, reversed side.
            for (Vertex& v : vertices) {
                v.normal = -v.normal;
            }
            for (size_t i = 0; i < indices.size(); i += 3) {
                std::swap(indices[i + 1], indices[i + 2]);
            }
            append(prim.material, vertices, indices);
        }
    }

    void append(const cgltf_material* material, const std::vector<Vertex>& vertices,
                const std::vector<uint32_t>& indices) {
        if (m_vertices.size() + vertices.size() > std::numeric_limits<uint32_t>::max()) {
            error = "too many vertices";
            return;
        }
        const auto base = static_cast<uint32_t>(m_vertices.size());
        m_vertices.insert(m_vertices.end(), vertices.begin(), vertices.end());
        // In the order materials are first used, so importing is repeatable.
        auto it = std::find_if(m_groups.begin(), m_groups.end(), [&](const auto& g) { return g.first == material; });
        if (it == m_groups.end()) {
            it = m_groups.insert(it, {material, {}});
        }
        for (uint32_t index : indices) {
            it->second.push_back(base + index);
        }
    }

    const cgltf_data& m_gltf;
    std::filesystem::path m_folder;
    float m_scale;
    std::vector<Vertex> m_vertices;
    std::vector<std::pair<const cgltf_material*, std::vector<uint32_t>>> m_groups;
    std::vector<const cgltf_image*> m_embedded;
};

// The encoded (PNG, JPEG) bytes of an image stored inside the model file.
bool embeddedBytes(const cgltf_image& image, std::vector<uint8_t>& out) {
    if (image.buffer_view != nullptr) {
        const uint8_t* data = cgltf_buffer_view_data(image.buffer_view);
        if (data == nullptr) {
            return false;
        }
        out.assign(data, data + image.buffer_view->size);
        return true;
    }
    const char* comma = image.uri != nullptr ? std::strchr(image.uri, ',') : nullptr;
    if (comma == nullptr || comma - image.uri < 7 || std::strncmp(comma - 7, ";base64", 7) != 0) {
        return false;
    }
    const size_t length = std::strlen(comma + 1);
    size_t size = length / 4 * 3;
    for (size_t i = length; i > 0 && comma[i] == '='; --i) {
        --size;
    }
    cgltf_options options{};
    void* data = nullptr;
    if (size == 0 || cgltf_load_buffer_base64(&options, size, comma + 1, &data) != cgltf_result_success) {
        return false;
    }
    out.assign(static_cast<uint8_t*>(data), static_cast<uint8_t*>(data) + size);
    std::free(data);
    return true;
}

}  // namespace

bool importModel(const std::filesystem::path& source, const std::string& sourcePath, const ImportSettings& settings,
                 const std::filesystem::path& output, std::string& error) {
    std::vector<uint8_t> file;
    if (!readFileBytes(source, file)) {
        error = "can't read the file";
        return false;
    }
    cgltf_options options{};
    cgltf_data* raw = nullptr;
    cgltf_result result = cgltf_parse(&options, file.data(), file.size(), &raw);
    const Gltf gltf(raw);
    if (result != cgltf_result_success) {
        error = describe(result);
        return false;
    }
    for (cgltf_size i = 0; i < gltf->extensions_required_count; ++i) {
        if (!supported(gltf->extensions_required[i])) {
            error = std::string("it needs ") + gltf->extensions_required[i] +
                    ", which isn't supported; export it without that kind of compression or feature";
            return false;
        }
    }
    result = cgltf_load_buffers(&options, gltf.get(), source.string().c_str());
    if (result == cgltf_result_success) {
        result = cgltf_validate(gltf.get());
    }
    if (result != cgltf_result_success) {
        error = describe(result);
        return false;
    }

    Builder builder(*gltf, sourcePath, settings.scale);
    const cgltf_scene* scene = gltf->scene != nullptr ? gltf->scene : gltf->scenes_count > 0 ? gltf->scenes : nullptr;
    if (scene != nullptr) {
        for (cgltf_size i = 0; i < scene->nodes_count; ++i) {
            builder.addNode(*scene->nodes[i]);
        }
    } else {
        for (cgltf_size i = 0; i < gltf->nodes_count; ++i) {
            if (gltf->nodes[i].parent == nullptr) {
                builder.addNode(gltf->nodes[i]);
            }
        }
    }
    const ModelData model = builder.finish();
    if (!builder.error.empty()) {
        error = builder.error;
        return false;
    }
    if (model.mesh.indices.empty()) {
        error = "there are no triangles in it";
        return false;
    }

    std::vector<Picture> pictures;  // small copies for the preview
    for (size_t i = 0; i < builder.embedded().size(); ++i) {
        std::vector<uint8_t> bytes;
        int w = 0;
        int h = 0;
        int channels = 0;
        stbi_uc* pixels = nullptr;
        if (embeddedBytes(*builder.embedded()[i], bytes) &&
            stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &channels) != 0 && w <= 16384 &&
            h <= 16384) {
            pixels = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &channels, 4);
        }
        if (pixels == nullptr) {
            error = "an image inside it can't be read";
            return false;
        }
        std::vector<uint8_t> rgba(pixels, pixels + static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
        stbi_image_free(pixels);
        const int shrink = std::max(1, std::max(w, h) / 128);
        const int smallW = std::max(1, w / shrink);
        const int smallH = std::max(1, h / shrink);
        pictures.push_back({shrink == 1 ? rgba : shrinkImage(rgba, w, h, smallW, smallH, true), smallW, smallH});
        ImportSettings textureSettings;
        textureSettings.compress = std::min(w, h) >= 64;
        auto path = output;
        path += "." + std::to_string(i);
        if (!encodeTexture(std::move(rgba), w, h, textureSettings, path, error)) {
            return false;
        }
    }
    auto thumb = output;
    thumb += ".thumb";
    if (!model.save(output) || !saveThumbnail(thumb, modelThumbnail(model, pictures))) {
        error = "could not write " + output.string();
        return false;
    }
    return true;
}

std::vector<std::filesystem::path> importDependencies(const std::filesystem::path& source) {
    std::vector<std::filesystem::path> out;
    std::vector<uint8_t> file;
    if (source.extension() != ".gltf" || !readFileBytes(source, file)) {
        return out;
    }
    cgltf_options options{};
    cgltf_data* raw = nullptr;
    const cgltf_result result = cgltf_parse(&options, file.data(), file.size(), &raw);
    const Gltf gltf(raw);
    if (result == cgltf_result_success) {
        for (cgltf_size i = 0; i < gltf->buffers_count; ++i) {
            const char* uri = gltf->buffers[i].uri;
            if (uri != nullptr && std::strncmp(uri, "data:", 5) != 0) {
                out.push_back(source.parent_path() / decodeUri(uri));
            }
        }
    }
    return out;
}

}  // namespace ae
