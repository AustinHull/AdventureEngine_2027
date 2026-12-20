#pragma once

#include <adventure/core/Layer.h>
#include <adventure/render/Font.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/render/Renderer2D.h>
#include <adventure/render/TextureAtlas.h>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <filesystem>
#include <vector>

// `AdventureRuntime --game sprite-stress [--sprites N]`: N sprites bouncing
// around the screen, each moving, spinning and tinted, drawn by one
// SpriteBatch. The overlay shows the frame time, sprite count and draw calls
// (2: the sprites, then the text). Useful for seeing what the batcher costs.
class SpriteStressLayer final : public ae::Layer {
public:
    SpriteStressLayer(std::filesystem::path projectDir, uint32_t count, uint64_t maxFrames,
                      std::filesystem::path screenshotPath);

    bool onAttach() override;
    void onDetach() override;
    void onSwapchainRecreated() override;
    void onFixedUpdate(float dt) override;
    void onUpdate(const ae::FrameContext& frame) override;
    void onRender(ae::FrameContext& frame) override;

private:
    struct Mover {
        glm::vec2 position;
        glm::vec2 velocity;
        float rotation;
        float spin;
        float size;
        glm::vec4 color;
        int sprite;
    };

    std::filesystem::path m_projectDir;
    uint32_t m_count;
    uint64_t m_maxFrames;
    std::filesystem::path m_screenshotPath;
    ae::RenderTarget m_target;
    ae::Renderer2D m_r2d;
    ae::TextureAtlas m_atlas;
    ae::Font m_font;
    std::vector<Mover> m_movers;
    float m_frameMs = 0.0f;
};
