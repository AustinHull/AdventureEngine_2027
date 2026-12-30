#pragma once

#include <cstdint>
#include <string>

namespace ae {

enum class AssetType { Texture, Model, Audio };

// A component's link to an asset. The ID is what counts: it's in the asset's
// .meta file, so it survives the file being moved or renamed. The path is
// where it was last seen, relative to assets/; it keeps scene files readable
// and finds the asset if its .meta file got lost.
struct AssetRef {
    uint64_t id = 0;
    std::string path;

    AssetRef() = default;
    AssetRef(std::string assetPath) : path(std::move(assetPath)) {}
    AssetRef(const char* assetPath) : path(assetPath) {}
    AssetRef(uint64_t assetId, std::string assetPath) : id(assetId), path(std::move(assetPath)) {}

    bool empty() const { return id == 0 && path.empty(); }
    bool operator==(const AssetRef&) const = default;
};

}  // namespace ae
