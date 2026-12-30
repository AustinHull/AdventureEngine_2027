#include "Thumbnails.h"

#include "ImGuiLayer.h"

#include <adventure/render/Ktx2.h>
#include <adventure/render/VulkanContext.h>

namespace ae::editor {

void Thumbnails::init(VulkanContext& ctx, ImGuiLayer& imgui, AssetDatabase& assets) {
    m_ctx = &ctx;
    m_imgui = &imgui;
    m_assets = &assets;
}

void Thumbnails::destroy() {
    for (auto& [id, entry] : m_entries) {
        m_imgui->removeTexture(entry.set);
    }
    m_entries.clear();
}

void Thumbnails::release(Entry& entry) {
    // Frames in flight may still show it.
    if (entry.set != VK_NULL_HANDLE) {
        m_deletions->push([imgui = m_imgui, set = entry.set, texture = entry.texture] {
            imgui->removeTexture(set);
            texture->destroy();
        });
    }
}

void Thumbnails::beginFrame(DeletionQueue& deletions) {
    m_deletions = &deletions;
    ++m_frame;
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        const Asset* asset = m_assets->find(it->first);
        if (asset == nullptr || asset->version != it->second.version || m_frame - it->second.lastUsed > 600) {
            release(it->second);
            it = m_entries.erase(it);
        } else {
            ++it;
        }
    }
}

ImTextureID Thumbnails::get(uint64_t id) {
    const Asset* asset = m_assets->request(id);
    if (asset == nullptr) {
        return 0;
    }
    auto it = m_entries.find(id);
    if (it == m_entries.end()) {
        Entry entry;
        entry.version = asset->version;
        entry.texture = std::make_shared<Texture>();
        auto file = asset->artifact;
        file += ".thumb";
        Thumbnail pixels;
        ktx2::Image image;
        std::string error;
        bool ok = false;
        // ImGui draws colors as they are, so no sRGB conversion either way.
        if (loadThumbnail(file, pixels)) {
            ok = entry.texture->createFromPixels(*m_ctx, pixels.data(), kThumbnailSize, kThumbnailSize, false, true);
        } else if (asset->type == AssetType::Texture && ktx2::load(asset->artifact, image, error, m_ctx->supportsBC)) {
            image.format = ktx2::withSrgb(image.format, false);
            ok = entry.texture->createFromKtx2(*m_ctx, image);
        }
        if (ok) {
            entry.set = m_imgui->addTexture(entry.texture->view);
        }
        it = m_entries.emplace(id, std::move(entry)).first;
    }
    it->second.lastUsed = m_frame;
    return static_cast<ImTextureID>(reinterpret_cast<uintptr_t>(it->second.set));
}

}  // namespace ae::editor
