#pragma once

#include <adventure/core/Layer.h>
#include <adventure/render/Font.h>
#include <adventure/render/RenderTarget.h>
#include <adventure/render/Renderer2D.h>
#include <adventure/render/TextureAtlas.h>
#include <adventure/scene/Camera2D.h>
#include <adventure/scene/Tilemap.h>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <filesystem>
#include <vector>

namespace gem_arena {

// A tiny, deterministic random number generator (PCG32), so a given seed
// always plays out the same way: that's what lets the golden-image test
// compare frame 240 of a run with a stored picture.
class Random {
public:
    explicit Random(uint64_t seed) : m_state(seed * 6364136223846793005ull + 1442695040888963407ull) {}
    uint32_t next();
    float range(float lo, float hi) { return lo + (hi - lo) * static_cast<float>(next() >> 8) / 16777216.0f; }
    int below(int n) { return static_cast<int>(next() % static_cast<uint32_t>(n)); }

private:
    uint64_t m_state;
};

// Gem Arena: collect gems, avoid slimes. Every few gems another slime joins.
// The title screen runs an "attract mode" in which the computer plays.
//
// Game logic runs in onFixedUpdate (60 steps a second, whatever the frame
// rate); onUpdate handles menus, the camera and screenshots; onRender draws
// everything through one SpriteBatch: the world with a following camera,
// then the HUD with a screen camera.
class GemArenaLayer final : public ae::Layer {
public:
    struct Options {
        std::filesystem::path projectDir;
        uint64_t maxFrames = 0;           // 0 = until closed (headless: 1)
        std::filesystem::path screenshotPath;
    };
    explicit GemArenaLayer(Options options);

    bool onAttach() override;
    void onDetach() override;
    void onSwapchainRecreated() override;
    void onFixedUpdate(float dt) override;
    void onUpdate(const ae::FrameContext& frame) override;
    void onRender(ae::FrameContext& frame) override;

private:
    enum class Phase { Title, Playing, GameOver };
    enum class Facing { Down, Up, Left, Right };

    struct Player {
        glm::vec2 position{0.0f};
        Facing facing = Facing::Down;
        float walkTime = 0.0f;
        bool moving = false;
        float invulnerable = 0.0f;  // seconds left
        int lives = 3;
        glm::vec2 knockback{0.0f};
    };
    struct Slime {
        glm::vec2 position{0.0f};
        glm::vec2 direction{0.0f};
        float wanderTimer = 0.0f;
        float animTime = 0.0f;
        float spawnFade = 0.0f;  // grows 0 -> 1 as it appears
    };
    struct Gem {
        glm::vec2 position{0.0f};
        float phase = 0.0f;
    };
    struct Particle {
        glm::vec2 position{0.0f};
        glm::vec2 velocity{0.0f};
        float life = 0.0f;
        float maxLife = 1.0f;
        float size = 4.0f;
        glm::vec4 color{1.0f};
    };

    void resetWorld(Phase phase);
    glm::vec2 playerInput() const;  // from keyboard/gamepad, or the attract-mode AI
    glm::vec2 aiDirection() const;
    void updatePlayer(float dt);
    void updateSlimes(float dt);
    void updateGems();
    void updateParticles(float dt);
    void spawnGem();
    void spawnSlime();
    void burst(glm::vec2 at, int count, glm::vec4 a, glm::vec4 b, float speed);

    void drawWorld();
    void drawHud();
    void text(const char* s, glm::vec2 at, float size, glm::vec4 color, ae::TextAlign align);

    Options m_options;
    ae::RenderTarget m_target;
    ae::Renderer2D m_r2d;
    ae::TextureAtlas m_atlas;
    ae::Font m_font;
    ae::Tilemap m_map;
    ae::Camera2D m_camera;

    Random m_rng{2027};
    Phase m_phase = Phase::Title;
    Player m_player;
    std::vector<Slime> m_slimes;
    std::vector<Gem> m_gems;
    std::vector<Particle> m_particles;
    std::vector<glm::ivec2> m_floorTiles;
    std::vector<glm::ivec2> m_slimeSpawns;
    glm::vec2 m_playerStart{0.0f};
    int m_score = 0;
    int m_best = 0;
    float m_time = 0.0f;        // seconds of game time, for animation
    float m_phaseTime = 0.0f;   // seconds since the phase began
};

}  // namespace gem_arena
