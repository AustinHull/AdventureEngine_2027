#pragma once

#include <adventure/assets/AssetDatabase.h>
#include <adventure/render/DeletionQueue.h>
#include <adventure/render/Texture.h>

#include <imgui.h>

#include <memory>
#include <unordered_map>

namespace ae {
class VulkanContext;
}

namespace ae::editor {

class ImGuiLayer;

inline constexpr const char* kAssetPayload = "AE_ASSET";  // drag and drop: a uint64_t asset ID

// Asset previews as ImGui textures. They're made during import (or, for a
// .ktx2, are the texture itself), loaded when first shown, and dropped again
// when they haven't been on screen for a while.
class Thumbnails {
public:
    void init(VulkanContext& ctx, ImGuiLayer& imgui, AssetDatabase& assets);
    void destroy();
    // Call once per frame before drawing any.
    void beginFrame(DeletionQueue& deletions);

    // The preview, or 0 if there is none (yet). Starts importing the asset.
    ImTextureID get(uint64_t asset);

private:
    struct Entry {
        std::shared_ptr<Texture> texture;
        VkDescriptorSet set = VK_NULL_HANDLE;
        int version = 0;
        int lastUsed = 0;
    };
    void release(Entry& entry);

    VulkanContext* m_ctx = nullptr;
    ImGuiLayer* m_imgui = nullptr;
    AssetDatabase* m_assets = nullptr;
    DeletionQueue* m_deletions = nullptr;
    std::unordered_map<uint64_t, Entry> m_entries;
    int m_frame = 0;
};

}  // namespace ae::editor
