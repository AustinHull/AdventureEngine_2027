#include "GemArenaLayer.h"

#include <adventure/core/Application.h>
#include <adventure/core/Input.h>
#include <adventure/core/Log.h>
#include <adventure/render/Screenshot.h>

#include <SDL3/SDL.h>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <queue>

namespace gem_arena {

namespace {

constexpr float kTile = 16.0f;             // world units per tile = pixels of art
constexpr float kPlayerSpeed = 72.0f;      // world units per second (4.5 tiles)
constexpr glm::vec2 kPlayerHalf{5.0f, 4.0f};  // collision box: the feet, not the whole sprite
constexpr glm::vec2 kSlimeHalf{5.0f, 4.0f};
constexpr float kSlimeWanderSpeed = 26.0f;
constexpr float kSlimeChaseSpeed = 44.0f;
constexpr float kChaseRange = 7.0f * kTile;
constexpr int kGemsOnField = 3;
constexpr int kGemsPerNewSlime = 4;
constexpr size_t kMaxSlimes = 10;
constexpr float kInvulnerableTime = 1.5f;

constexpr glm::vec4 kClear{0.09f, 0.08f, 0.13f, 1.0f};
constexpr glm::vec4 kWhite{1.0f};
constexpr glm::vec4 kShadowText{0.0f, 0.0f, 0.0f, 0.7f};
constexpr glm::vec4 kGemPink{1.0f, 0.42f, 0.72f, 1.0f};
constexpr glm::vec4 kGold{1.0f, 0.86f, 0.36f, 1.0f};

// Draw order within the world group: tiles under shadows under everything
// else; characters sort by the y of their feet, so whoever is lower on screen
// is in front.
constexpr float kOrderTiles = -100000.0f;
constexpr float kOrderShadows = -50000.0f;
constexpr float kOrderParticles = 100000.0f;

}  // namespace

uint32_t Random::next() {
    const uint64_t old = m_state;
    m_state = old * 6364136223846793005ull + 1442695040888963407ull;
    const auto xorShifted = static_cast<uint32_t>(((old >> 18u) ^ old) >> 27u);
    const auto rot = static_cast<uint32_t>(old >> 59u);
    return (xorShifted >> rot) | (xorShifted << ((32u - rot) & 31u));
}

GemArenaLayer::GemArenaLayer(Options options) : Layer("GemArena"), m_options(std::move(options)) {}

bool GemArenaLayer::onAttach() {
    if (app().headless() && m_options.maxFrames == 0) {
        m_options.maxFrames = 1;
    }
    ae::VulkanContext& ctx = app().vulkan();
    const std::filesystem::path assets = m_options.projectDir / "assets";
    if (!m_target.create(ctx, app().outputExtent()) || !m_r2d.init(ctx) ||
        !m_atlas.load(ctx, m_r2d.textures, assets / "textures" / "gem_arena.atlas", m_r2d.pixelSampler) ||
        !m_font.load(ctx, m_r2d.textures, assets / "fonts" / "NotoSans-Bold.font", m_r2d.smoothSampler)) {
        return false;
    }

    std::string text;
    std::string error;
    if (!ae::readTextFile(assets / "maps" / "arena.txt", text) || !m_map.parse(text, error)) {
        ae::log::error("Could not load maps/arena.txt: {}", error.empty() ? "can't open the file" : error);
        return false;
    }
    m_map.tileSize = kTile;
    m_map.setSolid("#");
    const auto starts = m_map.find('P');
    m_playerStart = starts.empty() ? m_map.worldSize() * 0.5f : m_map.tileCenter(starts[0].x, starts[0].y);
    m_slimeSpawns = m_map.find('S');
    for (int y = 0; y < m_map.height(); ++y) {
        for (int x = 0; x < m_map.width(); ++x) {
            if (!m_map.solid(x, y)) {
                m_floorTiles.emplace_back(x, y);
            }
        }
    }
    resetWorld(Phase::Title);
    ae::log::info("Gem Arena: WASD / arrows / left stick to move; Enter, Space or (A) to start");
    return true;
}

void GemArenaLayer::onDetach() {
    if (app().headless() && !m_options.screenshotPath.empty()) {
        ae::saveRenderTargetPng(app().vulkan(), m_target, m_options.screenshotPath);
    }
    m_font.destroy();
    m_atlas.destroy();
    m_r2d.destroy(app().vulkan());
    m_target.destroy();
}

void GemArenaLayer::onSwapchainRecreated() {
    m_target.create(app().vulkan(), app().outputExtent());
}

// ---------------------------------------------------------------------------
// Simulation (fixed timestep)
// ---------------------------------------------------------------------------

void GemArenaLayer::resetWorld(Phase phase) {
    m_phase = phase;
    m_phaseTime = 0.0f;
    m_rng = Random(phase == Phase::Title ? 2027 : 2027 + static_cast<uint64_t>(m_best) * 7919u + 1);
    m_player = Player{};
    m_player.position = m_playerStart;
    m_slimes.clear();
    m_gems.clear();
    m_particles.clear();
    m_score = 0;
    spawnSlime();
    spawnSlime();
    for (int i = 0; i < kGemsOnField; ++i) {
        spawnGem();
    }
}

void GemArenaLayer::onFixedUpdate(float dt) {
    m_time += dt;
    m_phaseTime += dt;
    if (m_phase != Phase::GameOver) {
        updatePlayer(dt);
        updateSlimes(dt);
        updateGems();
    }
    updateParticles(dt);
}

glm::vec2 GemArenaLayer::playerInput() const {
    if (m_phase == Phase::Title) {
        return aiDirection();
    }
    const ae::Input& input = app().input();
    auto axis = [&](ae::Key a, ae::Key b, ae::Key c, ae::Key d) {
        return static_cast<float>(input.keyDown(a) || input.keyDown(b)) -
               static_cast<float>(input.keyDown(c) || input.keyDown(d));
    };
    glm::vec2 dir(axis(ae::Key::D, ae::Key::Right, ae::Key::A, ae::Key::Left),
                  axis(ae::Key::S, ae::Key::Down, ae::Key::W, ae::Key::Up));
    if (input.gamepadConnected()) {
        dir += input.gamepadStick(ae::GamepadAxis::LeftX, ae::GamepadAxis::LeftY);
        dir += glm::vec2(static_cast<float>(input.gamepadDown(ae::GamepadButton::DpadRight)) -
                             static_cast<float>(input.gamepadDown(ae::GamepadButton::DpadLeft)),
                         static_cast<float>(input.gamepadDown(ae::GamepadButton::DpadDown)) -
                             static_cast<float>(input.gamepadDown(ae::GamepadButton::DpadUp)));
    }
    const float len = glm::length(dir);
    return len > 1.0f ? dir / len : dir;  // diagonals aren't faster
}

// Attract mode: walk the shortest path (breadth-first search over the tile
// grid) to the nearest gem, and head for the next tile on it.
glm::vec2 GemArenaLayer::aiDirection() const {
    if (m_gems.empty()) {
        return glm::vec2(0.0f);
    }
    const int w = m_map.width();
    const int h = m_map.height();
    const glm::ivec2 start = m_map.tileAt(m_player.position);
    std::vector<int> cameFrom(static_cast<size_t>(w * h), -1);
    std::vector<bool> isGoal(static_cast<size_t>(w * h), false);
    for (const Gem& gem : m_gems) {
        const glm::ivec2 t = m_map.tileAt(gem.position);
        if (m_map.inside(t.x, t.y)) {
            isGoal[static_cast<size_t>(t.y * w + t.x)] = true;
        }
    }
    std::queue<int> open;
    const int startIndex = start.y * w + start.x;
    open.push(startIndex);
    cameFrom[static_cast<size_t>(startIndex)] = startIndex;
    int goal = -1;
    constexpr std::array<glm::ivec2, 4> kSteps{glm::ivec2(1, 0), glm::ivec2(-1, 0), glm::ivec2(0, 1), glm::ivec2(0, -1)};
    while (!open.empty() && goal < 0) {
        const int cur = open.front();
        open.pop();
        if (isGoal[static_cast<size_t>(cur)]) {
            goal = cur;
            break;
        }
        for (const glm::ivec2& step : kSteps) {
            const int nx = cur % w + step.x;
            const int ny = cur / w + step.y;
            const int next = ny * w + nx;
            if (!m_map.solid(nx, ny) && cameFrom[static_cast<size_t>(next)] < 0) {
                cameFrom[static_cast<size_t>(next)] = cur;
                open.push(next);
            }
        }
    }
    if (goal < 0) {
        return glm::vec2(0.0f);
    }
    // Walk back from the goal to the tile right after the start.
    int next = goal;
    while (cameFrom[static_cast<size_t>(next)] != startIndex && next != startIndex) {
        next = cameFrom[static_cast<size_t>(next)];
    }
    const glm::vec2 target =
        next == startIndex ? m_gems.front().position : m_map.tileCenter(next % w, next / w);
    const glm::vec2 delta = target - m_player.position;
    const float len = glm::length(delta);
    return len > 0.5f ? delta / len : glm::vec2(0.0f);
}

void GemArenaLayer::updatePlayer(float dt) {
    Player& p = m_player;
    const glm::vec2 dir = playerInput();
    p.moving = glm::length(dir) > 0.1f;
    if (p.moving) {
        p.walkTime += dt;
        if (std::abs(dir.x) > std::abs(dir.y)) {
            p.facing = dir.x > 0.0f ? Facing::Right : Facing::Left;
        } else {
            p.facing = dir.y > 0.0f ? Facing::Down : Facing::Up;
        }
    }
    // Knockback from a hit fades out quickly.
    const glm::vec2 velocity = dir * kPlayerSpeed + p.knockback;
    p.knockback *= std::pow(0.001f, dt);
    p.position = m_map.move(p.position, kPlayerHalf, velocity * dt);
    p.invulnerable = std::max(0.0f, p.invulnerable - dt);
}

void GemArenaLayer::updateSlimes(float dt) {
    for (Slime& s : m_slimes) {
        s.animTime += dt;
        s.spawnFade = std::min(1.0f, s.spawnFade + dt * 2.0f);
        const glm::vec2 toPlayer = m_player.position - s.position;
        const float dist = glm::length(toPlayer);
        glm::vec2 velocity;
        if (dist < kChaseRange && dist > 0.1f) {
            // Chase, a little faster for every few gems collected.
            const float speed = kSlimeChaseSpeed + std::min(16.0f, static_cast<float>(m_score) * 0.5f);
            velocity = toPlayer / dist * speed;
        } else {
            s.wanderTimer -= dt;
            if (s.wanderTimer <= 0.0f) {
                const float angle = m_rng.range(0.0f, 6.2831853f);
                s.direction = {std::cos(angle), std::sin(angle)};
                s.wanderTimer = m_rng.range(1.0f, 2.5f);
            }
            velocity = s.direction * kSlimeWanderSpeed;
        }
        const glm::vec2 before = s.position;
        s.position = m_map.move(s.position, kSlimeHalf, velocity * dt * s.spawnFade);
        if (glm::length(s.position - before) < 0.2f * glm::length(velocity * dt)) {
            s.wanderTimer = 0.0f;  // bumped into a wall: pick a new direction
        }

        // Touching a slime costs a life (not in attract mode).
        if (dist < 11.0f && m_player.invulnerable <= 0.0f && s.spawnFade >= 1.0f) {
            m_player.invulnerable = kInvulnerableTime;
            m_player.knockback = (dist > 0.1f ? toPlayer / dist : glm::vec2(0, 1)) * 220.0f;
            burst(m_player.position, 16, {1.0f, 0.3f, 0.3f, 1.0f}, kWhite, 70.0f);
            if (m_phase == Phase::Playing && --m_player.lives <= 0) {
                m_phase = Phase::GameOver;
                m_phaseTime = 0.0f;
                m_best = std::max(m_best, m_score);
            }
        }
    }
}

void GemArenaLayer::updateGems() {
    for (size_t i = 0; i < m_gems.size();) {
        if (glm::length(m_gems[i].position - m_player.position) < 12.0f) {
            burst(m_gems[i].position, 24, kGemPink, kWhite, 90.0f);
            m_gems.erase(m_gems.begin() + static_cast<std::ptrdiff_t>(i));
            ++m_score;
            spawnGem();
            if (m_score % kGemsPerNewSlime == 0 && m_slimes.size() < kMaxSlimes) {
                spawnSlime();
            }
        } else {
            ++i;
        }
    }
}

void GemArenaLayer::updateParticles(float dt) {
    for (Particle& p : m_particles) {
        p.life -= dt;
        p.position += p.velocity * dt;
        p.velocity *= std::pow(0.05f, dt);  // drag
    }
    std::erase_if(m_particles, [](const Particle& p) { return p.life <= 0.0f; });
}

void GemArenaLayer::spawnGem() {
    // A random floor tile at least 5 tiles from the player and not on another gem.
    for (int attempt = 0; attempt < 64; ++attempt) {
        const glm::ivec2 t = m_floorTiles[static_cast<size_t>(m_rng.below(static_cast<int>(m_floorTiles.size())))];
        const glm::vec2 at = m_map.tileCenter(t.x, t.y);
        if (glm::length(at - m_player.position) < 5.0f * kTile) {
            continue;
        }
        bool taken = false;
        for (const Gem& g : m_gems) {
            taken = taken || glm::length(g.position - at) < kTile;
        }
        if (!taken) {
            m_gems.push_back({at, m_rng.range(0.0f, 6.28f)});
            return;
        }
    }
}

void GemArenaLayer::spawnSlime() {
    if (m_slimeSpawns.empty()) {
        return;
    }
    // The spawn point farthest from the player, so new slimes don't appear on top of you.
    glm::vec2 best = m_map.tileCenter(m_slimeSpawns[0].x, m_slimeSpawns[0].y);
    for (const glm::ivec2& t : m_slimeSpawns) {
        const glm::vec2 at = m_map.tileCenter(t.x, t.y);
        if (glm::length(at - m_player.position) > glm::length(best - m_player.position)) {
            best = at;
        }
    }
    m_slimes.push_back(Slime{.position = best, .direction = {0, 0}, .wanderTimer = 0.0f, .animTime = m_rng.range(0, 1)});
    burst(best, 12, {0.5f, 0.9f, 0.4f, 1.0f}, kWhite, 50.0f);
}

void GemArenaLayer::burst(glm::vec2 at, int count, glm::vec4 a, glm::vec4 b, float speed) {
    for (int i = 0; i < count; ++i) {
        const float angle = m_rng.range(0.0f, 6.2831853f);
        const float v = m_rng.range(0.3f, 1.0f) * speed;
        const float life = m_rng.range(0.35f, 0.8f);
        const float t = m_rng.range(0.0f, 1.0f);
        m_particles.push_back(Particle{
            .position = at,
            .velocity = {std::cos(angle) * v, std::sin(angle) * v},
            .life = life,
            .maxLife = life,
            .size = m_rng.range(3.0f, 7.0f),
            .color = a + (b - a) * t,
        });
    }
}

// ---------------------------------------------------------------------------
// Per frame: menus, camera, drawing
// ---------------------------------------------------------------------------

void GemArenaLayer::onUpdate(const ae::FrameContext& frame) {
    const ae::Input& input = app().input();
    if (input.keyPressed(ae::Key::Escape)) {
        app().requestQuit();
    }
    if (input.keyPressed(ae::Key::F12)) {
        vkDeviceWaitIdle(app().vulkan().device);
        ae::saveRenderTargetPng(app().vulkan(), m_target,
                                m_options.screenshotPath.empty() ? "screenshot.png" : m_options.screenshotPath);
    }
    const bool start = input.keyPressed(ae::Key::Enter) || input.keyPressed(ae::Key::Space) ||
                       input.gamepadPressed(ae::GamepadButton::South) || input.gamepadPressed(ae::GamepadButton::Start);
    // A short pause before Game Over accepts input, so a key mashed at the
    // moment of death doesn't skip the screen.
    if (start && (m_phase == Phase::Title || (m_phase == Phase::GameOver && m_phaseTime > 0.8f))) {
        resetWorld(Phase::Playing);
    }
    m_r2d.batch.reloadShadersIfChanged(app().deferredDeletes());

    // Camera: integer zoom keeps pixel art crisp (every art pixel is exactly
    // N screen pixels). Aim for about 14 tiles of height on screen.
    const glm::vec2 viewport(static_cast<float>(m_target.extent.width), static_cast<float>(m_target.extent.height));
    m_camera.viewportSize = viewport;
    m_camera.zoom = std::max(1.0f, std::floor(viewport.y / (14.0f * kTile)));
    // Follow the player smoothly (frame-rate independent easing), then keep
    // the view inside the map, or centered on it if the map is smaller.
    const float follow = 1.0f - std::pow(0.0005f, frame.deltaTime);
    m_camera.position += (m_player.position - m_camera.position) * (app().headless() ? 1.0f : follow);
    const glm::vec2 half = m_camera.visibleSize() * 0.5f;
    const glm::vec2 world = m_map.worldSize();
    for (int axis = 0; axis < 2; ++axis) {
        m_camera.position[axis] = world[axis] <= half[axis] * 2.0f
                                      ? world[axis] * 0.5f
                                      : std::clamp(m_camera.position[axis], half[axis], world[axis] - half[axis]);
    }
    // Snap to whole screen pixels so tiles don't shimmer while scrolling.
    m_camera.position = glm::round(m_camera.position * m_camera.zoom) / m_camera.zoom;
}

void GemArenaLayer::onRender(ae::FrameContext& frame) {
    drawWorld();
    drawHud();
    m_r2d.batch.record(frame.cmd, frame.frameIndex, m_target, &kClear);
    if (frame.swapchainImage != VK_NULL_HANDLE) {
        m_target.presentTo(frame.cmd, frame.swapchainImage, frame.swapchainExtent);
    }
    if (m_options.maxFrames != 0 && frame.frameNumber + 1 >= m_options.maxFrames) {
        app().requestQuit();
    }
}

void GemArenaLayer::drawWorld() {
    ae::SpriteBatch& batch = m_r2d.batch;
    batch.begin(m_camera.viewProjection());
    const uint32_t tex = m_atlas.texture();
    auto sprite = [&](const char* name, glm::vec2 at, glm::vec2 size, glm::vec4 color, float order) {
        batch.draw(ae::Sprite{.position = at, .size = size, .uv = m_atlas.region(name).uv, .color = color, .texture = tex, .order = order});
    };

    // Only the tiles on screen (plus one around the edge).
    m_map.forEachTileIn(m_camera.topLeft() - kTile, m_camera.bottomRight() + kTile, [&](int x, int y, char tile) {
        static const char* kFloors[] = {"floor_0", "floor_0", "floor_1", "floor_0", "floor_2"};
        const char* name = tile == '#' ? "wall" : kFloors[static_cast<unsigned>(x * 7 + y * 13) % 5];
        sprite(name, m_map.tileCenter(x, y), {kTile, kTile}, kWhite, kOrderTiles);
    });

    for (const Gem& g : m_gems) {
        const int frameIndex = static_cast<int>(m_time * 8.0f + g.phase * 4.0f) % 4;
        static const char* kGemFrames[] = {"gem_0", "gem_1", "gem_2", "gem_3"};
        const float bob = std::sin(m_time * 3.0f + g.phase) * 1.5f;
        sprite("shadow", g.position + glm::vec2(0, 2), {kTile, kTile}, kWhite, kOrderShadows);
        sprite(kGemFrames[frameIndex], g.position + glm::vec2(0, -3 + bob), {kTile, kTile}, kWhite, g.position.y);
    }

    for (const Slime& s : m_slimes) {
        const bool squash = std::fmod(s.animTime, 0.6f) > 0.3f;
        const float grow = s.spawnFade;
        sprite("shadow", s.position + glm::vec2(0, 1), glm::vec2(kTile) * grow, kWhite, kOrderShadows);
        sprite(squash ? "slime_1" : "slime_0", s.position + glm::vec2(0, -4), glm::vec2(kTile) * grow,
               {1, 1, 1, grow}, s.position.y);
    }

    // The player blinks while invulnerable.
    const Player& p = m_player;
    const bool visible = p.invulnerable <= 0.0f || std::fmod(p.invulnerable, 0.16f) > 0.08f;
    if (visible) {
        const int step = p.moving ? static_cast<int>(p.walkTime * 8.0f) % 2 : 0;
        const char* name = nullptr;
        float flip = 1.0f;
        switch (p.facing) {
            case Facing::Down: name = step ? "player_down_1" : "player_down_0"; break;
            case Facing::Up: name = step ? "player_up_1" : "player_up_0"; break;
            case Facing::Right: name = step ? "player_side_1" : "player_side_0"; break;
            case Facing::Left: name = step ? "player_side_1" : "player_side_0"; flip = -1.0f; break;
        }
        sprite("shadow", p.position + glm::vec2(0, 1), {kTile, kTile}, kWhite, kOrderShadows);
        // A negative width mirrors the sprite: one set of side frames serves both directions.
        sprite(name, p.position + glm::vec2(0, -5), {kTile * flip, kTile}, kWhite, p.position.y);
    }

    for (const Particle& part : m_particles) {
        const float t = part.life / part.maxLife;
        batch.draw(ae::Sprite{.position = part.position,
                              .size = glm::vec2(part.size * (0.4f + 0.6f * t)),
                              .rotation = part.life * 6.0f,
                              .uv = m_atlas.region("spark").uv,
                              .color = {part.color.r, part.color.g, part.color.b, t},
                              .texture = tex,
                              .order = kOrderParticles});
    }
}

void GemArenaLayer::text(const char* s, glm::vec2 at, float size, glm::vec4 color, ae::TextAlign align) {
    // A soft drop shadow keeps text readable over any background.
    const float offset = std::max(1.0f, size * 0.06f);
    m_font.draw(m_r2d.batch, s, at + glm::vec2(offset), size, kShadowText, align, 1.0f);
    m_font.draw(m_r2d.batch, s, at, size, color, align, 2.0f);
}

void GemArenaLayer::drawHud() {
    ae::SpriteBatch& batch = m_r2d.batch;
    const glm::vec2 screen = m_camera.viewportSize;
    batch.begin(ae::Camera2D::screen(screen).viewProjection());
    const float scale = screen.y / 720.0f;  // HUD sizes are designed for 720p
    const uint32_t tex = m_atlas.texture();
    auto panel = [&](glm::vec2 center, glm::vec2 size, float alpha) {
        batch.draw(ae::Sprite{.position = center, .size = size, .uv = m_atlas.region("white").uv,
                              .color = {0.05f, 0.04f, 0.08f, alpha}, .texture = tex, .order = 0.0f});
    };
    char buf[64];

    if (m_phase != Phase::Title) {
        const float heart = 40.0f * scale;
        for (int i = 0; i < 3; ++i) {
            batch.draw(ae::Sprite{.position = {24.0f * scale + heart * (static_cast<float>(i) + 0.5f), 36.0f * scale},
                                  .size = {heart, heart},
                                  .uv = m_atlas.region(i < m_player.lives ? "heart_full" : "heart_empty").uv,
                                  .texture = tex,
                                  .order = 2.0f});
        }
        std::snprintf(buf, sizeof(buf), "Gems %d", m_score);
        text(buf, {24.0f * scale, 62.0f * scale}, 34.0f * scale, kGold, ae::TextAlign::Left);
        std::snprintf(buf, sizeof(buf), "Best %d", std::max(m_best, m_score));
        text(buf, {screen.x - 24.0f * scale, 20.0f * scale}, 28.0f * scale, kWhite, ae::TextAlign::Right);
    }

    const glm::vec2 mid = screen * 0.5f;
    const bool blink = std::fmod(m_time, 1.0f) < 0.65f;
    if (m_phase == Phase::Title) {
        // Title in the top third and the prompt near the bottom, so the
        // attract-mode game (centered on the player) stays visible between them.
        const float titleY = screen.y * 0.22f;
        panel({mid.x, titleY}, {760.0f * scale, 210.0f * scale}, 0.6f);
        text("GEM ARENA", {mid.x, titleY - 98.0f * scale}, 96.0f * scale, kGemPink, ae::TextAlign::Center);
        text("Collect the gems. Dodge the slimes.", {mid.x, titleY + 18.0f * scale}, 34.0f * scale, kWhite,
             ae::TextAlign::Center);
        text("Move: WASD, arrow keys or left stick", {mid.x, titleY + 60.0f * scale}, 24.0f * scale,
             {0.8f, 0.8f, 0.9f, 1.0f}, ae::TextAlign::Center);
        if (blink) {
            const float promptY = screen.y * 0.86f;
            panel({mid.x, promptY + 22.0f * scale}, {560.0f * scale, 64.0f * scale}, 0.6f);
            text("Press Enter, Space or (A) to start", {mid.x, promptY}, 30.0f * scale, kGold, ae::TextAlign::Center);
        }
    } else if (m_phase == Phase::GameOver) {
        panel(mid, {640.0f * scale, 260.0f * scale}, 0.78f);
        text("GAME OVER", {mid.x, mid.y - 110.0f * scale}, 84.0f * scale, {1.0f, 0.35f, 0.35f, 1.0f},
             ae::TextAlign::Center);
        std::snprintf(buf, sizeof(buf), "You collected %d gem%s", m_score, m_score == 1 ? "" : "s");
        text(buf, {mid.x, mid.y + 0.0f * scale}, 36.0f * scale, kWhite, ae::TextAlign::Center);
        if (m_phaseTime > 0.8f && blink) {
            text("Press Enter to play again", {mid.x, mid.y + 60.0f * scale}, 30.0f * scale, kGold,
                 ae::TextAlign::Center);
        }
    }
}

}  // namespace gem_arena
