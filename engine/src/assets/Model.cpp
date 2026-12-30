#include "adventure/assets/Model.h"

#include "adventure/assets/Importers.h"

#include <cstring>
#include <fstream>

namespace ae {

namespace {

constexpr char kMagic[4] = {'A', 'E', 'M', 'D'};
constexpr uint32_t kVersion = 1;
static_assert(sizeof(Vertex) == 32, "Vertex is written to disk as is; bump kVersion if it changes");

}  // namespace

bool ModelData::save(const std::filesystem::path& path) const {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const auto put = [&](const void* data, size_t bytes) {
        out.write(static_cast<const char*>(data), static_cast<std::streamsize>(bytes));
    };
    const auto put32 = [&](size_t value) {
        const auto v = static_cast<uint32_t>(value);
        put(&v, 4);
    };
    put(kMagic, 4);
    put32(kVersion);
    put32(mesh.vertices.size());
    put32(mesh.indices.size());
    put32(submeshes.size());
    put(&min, 12);
    put(&max, 12);
    put(mesh.vertices.data(), mesh.vertices.size() * sizeof(Vertex));
    put(mesh.indices.data(), mesh.indices.size() * 4);
    for (const Submesh& s : submeshes) {
        put32(s.firstIndex);
        put32(s.indexCount);
        put(&s.color, 16);
        put32(static_cast<uint32_t>(s.embedded));
        put32(s.texture.size());
        put(s.texture.data(), s.texture.size());
    }
    out.close();
    return static_cast<bool>(out);
}

bool ModelData::load(const std::filesystem::path& path, std::string& error) {
    *this = {};
    std::vector<uint8_t> file;
    if (!readFileBytes(path, file)) {
        error = "can't read the file";
        return false;
    }
    size_t at = 0;
    bool ok = true;
    const auto get = [&](void* data, uint64_t bytes) {
        ok = ok && bytes <= file.size() - at;
        if (ok && bytes > 0) {
            std::memcpy(data, file.data() + at, static_cast<size_t>(bytes));
            at += static_cast<size_t>(bytes);
        }
    };
    const auto get32 = [&] {
        uint32_t v = 0;
        get(&v, 4);
        return v;
    };
    char magic[4] = {};
    get(magic, 4);
    const uint32_t version = get32();
    const uint32_t vertices = get32();
    const uint32_t indices = get32();
    const uint32_t count = get32();
    get(&min, 12);
    get(&max, 12);
    if (!ok || std::memcmp(magic, kMagic, 4) != 0 || version != kVersion ||
        uint64_t{vertices} * sizeof(Vertex) + uint64_t{indices} * 4 + uint64_t{count} * 32 > file.size() - at) {
        error = "not an imported model, or damaged";
        return false;
    }
    mesh.vertices.resize(vertices);
    mesh.indices.resize(indices);
    get(mesh.vertices.data(), uint64_t{vertices} * sizeof(Vertex));
    get(mesh.indices.data(), uint64_t{indices} * 4);
    for (uint32_t i = 0; i < count && ok; ++i) {
        Submesh s;
        s.firstIndex = get32();
        s.indexCount = get32();
        get(&s.color, 16);
        s.embedded = static_cast<int>(get32());
        const uint32_t length = get32();
        ok = ok && length <= file.size() - at && s.firstIndex <= indices && s.indexCount <= indices - s.firstIndex;
        if (ok) {
            s.texture.resize(length);
            get(s.texture.data(), length);
            submeshes.push_back(std::move(s));
        }
    }
    for (uint32_t index : mesh.indices) {
        ok = ok && index < vertices;
    }
    if (!ok) {
        error = "damaged model data";
        *this = {};
    }
    return ok;
}

}  // namespace ae
