#include "SpriteStressLayer.h"

#include <adventure/core/Application.h>
#include <adventure/core/Input.h>
#include <adventure/render/Screenshot.h>
#include <adventure/scene/Camera2D.h>

#include <cmath>
#include <cstdio>
#include <random>

SpriteStressLayer::SpriteStressLayer(std::filesystem::path projectDir, uint32_t count, uint64_t maxFrames,
                                     std::filesystem::path screenshotPath)
    : Layer("SpriteStress"),
      m_projectDir(std::move(projectDir)),
      m_count(count),
      m_maxFrames(maxFrames),
      m_screenshotPath(std::move(screenshotPath)) {}

bool SpriteStressLayer::onAttach() {
    if (app().headless() && m_maxFrames == 0) {
        m_maxFrames = 1;
    }
    ae::VulkanContext& ctx = app().vulkan();
    const auto assets = m_projectDir / "assets";
    if (!m_target.create(ctx, app().outputExtent()) || !m_r2d.init(ctx) ||
        !m_atlas.load(ctx, m_r2d.textures, assets / "textures" / "gem_arena.atlas", m_r2d.pixelSampler) ||
        !m_font.load(ctx, m_r2d.textures, assets / "fonts" / "NotoSans-Bold.font", m_r2d.smoothSampler)) {
        return false;
    }
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const glm::vec2 screen(static_cast<float>(m_target.extent.width), static_cast<float>(m_target.extent.height));
    for (uint32_t i = 0; i < m_count; ++i) {
        const float angle = unit(rng) * 6.2831853f;
        const float speed = 40.0f + unit(rng) * 200.0f;
        m_movers.push_back(Mover{
            .position = {unit(rng) * screen.x, unit(rng) * screen.y},
            .velocity = {std::cos(angle) * speed, std::sin(angle) * speed},
            .rotation = unit(rng) * 6.28f,
            .spin = (unit(rng) - 0.5f) * 6.0f,
            .size = 16.0f + unit(rng) * 32.0f,
            .color = {0.5f + 0.5f * unit(rng), 0.5f + 0.5f * unit(rng), 0.5f + 0.5f * unit(rng), 1.0f},
            .sprite = static_cast<int>(unit(rng) * 4.0f),
        });
    }
    return true;
}

void SpriteStressLayer::onDetach() {
    if (app().headless() && !m_screenshotPath.empty()) {
        ae::saveRenderTargetPng(app().vulkan(), m_target, m_screenshotPath);
    }
    m_font.destroy();
    m_atlas.destroy();
    m_r2d.destroy(app().vulkan());
    m_target.destroy();
}

void SpriteStressLayer::onSwapchainRecreated() {
    m_target.create(app().vulkan(), app().outputExtent());
}

void SpriteStressLayer::onFixedUpdate(float dt) {
    const glm::vec2 screen(static_cast<float>(m_target.extent.width), static_cast<float>(m_target.extent.height));
    for (Mover& m : m_movers) {
        m.position += m.velocity * dt;
        m.rotation += m.spin * dt;
        for (int axis = 0; axis < 2; ++axis) {  // bounce off the edges
            if ((m.position[axis] < 0.0f && m.velocity[axis] < 0.0f) ||
                (m.position[axis] > screen[axis] && m.velocity[axis] > 0.0f)) {
                m.velocity[axis] = -m.velocity[axis];
            }
        }
    }
}

void SpriteStressLayer::onUpdate(const ae::FrameContext& frame) {
    if (app().input().keyPressed(ae::Key::Escape)) {
        app().requestQuit();
    }
    m_frameMs = m_frameMs == 0.0f ? frame.deltaTime * 1000.0f : m_frameMs * 0.95f + frame.deltaTime * 50.0f;
}

void SpriteStressLayer::onRender(ae::FrameContext& frame) {
    static const char* kSprites[] = {"gem_0", "slime_0", "spark", "heart_full"};
    const glm::vec2 screen(static_cast<float>(m_target.extent.width), static_cast<float>(m_target.extent.height));
    ae::SpriteBatch& batch = m_r2d.batch;

    batch.begin(ae::Camera2D::screen(screen).viewProjection());
    for (const Mover& m : m_movers) {
        batch.draw(ae::Sprite{.position = m.position,
                              .size = glm::vec2(m.size),
                              .rotation = m.rotation,
                              .uv = m_atlas.region(kSprites[m.sprite]).uv,
                              .color = m.color,
                              .texture = m_atlas.texture()});
    }

    batch.begin(ae::Camera2D::screen(screen).viewProjection());
    char line[128];
    std::snprintf(line, sizeof(line), "%u sprites   %.2f ms/frame   %u draw calls", m_count, m_frameMs,
                  batch.lastDrawCalls());
    m_font.draw(batch, line, {22.0f, 22.0f}, 30.0f, {0, 0, 0, 0.8f});
    m_font.draw(batch, line, {20.0f, 20.0f}, 30.0f, {1, 1, 1, 1});

    const glm::vec4 clear{0.06f, 0.06f, 0.09f, 1.0f};
    batch.record(frame.cmd, frame.frameIndex, m_target, &clear);
    if (frame.swapchainImage != VK_NULL_HANDLE) {
        m_target.presentTo(frame.cmd, frame.swapchainImage, frame.swapchainExtent);
    }
    if (m_maxFrames != 0 && frame.frameNumber + 1 >= m_maxFrames) {
        app().requestQuit();
    }
}
