// The CPU side of the 2D renderer: camera, sprite list, atlas, font, tilemap.
#include <adventure/render/Font.h>
#include <adventure/render/SpriteBatch.h>
#include <adventure/render/TextureAtlas.h>
#include <adventure/scene/Camera2D.h>
#include <adventure/scene/Tilemap.h>

#include <doctest/doctest.h>
#include <glm/vec4.hpp>

#include <algorithm>
#include <string>

using namespace ae;

namespace {

glm::vec2 toClip(const glm::mat4& m, glm::vec2 world) {
    const glm::vec4 c = m * glm::vec4(world, 0.0f, 1.0f);
    return {c.x / c.w, c.y / c.w};
}

FontData loadSampleFont() {
    std::string text;
    REQUIRE(readTextFile(std::string(AE_SAMPLES_DIR) + "/GemArena/assets/fonts/NotoSans-Bold.font", text));
    FontData font;
    std::string error;
    REQUIRE_MESSAGE(font.parse(text, error), error);
    return font;
}

}  // namespace

// --- Camera2D -----------------------------------------------------------------

TEST_CASE("Camera2D maps the visible rectangle to clip space, y down") {
    Camera2D camera;
    camera.position = {100.0f, 50.0f};
    camera.zoom = 2.0f;
    camera.viewportSize = {400.0f, 200.0f};  // shows 200 x 100 world units
    const glm::mat4 vp = camera.viewProjection();
    const glm::vec2 tl = toClip(vp, {0.0f, 0.0f});
    const glm::vec2 br = toClip(vp, {200.0f, 100.0f});
    const glm::vec2 mid = toClip(vp, camera.position);
    CHECK(tl.x == doctest::Approx(-1.0f));
    CHECK(tl.y == doctest::Approx(-1.0f));  // top of the screen is -1 in Vulkan
    CHECK(br.x == doctest::Approx(1.0f));
    CHECK(br.y == doctest::Approx(1.0f));
    CHECK(mid.x == doctest::Approx(0.0f));
}

TEST_CASE("Camera2D converts between screen pixels and world units") {
    Camera2D camera;
    camera.position = {10.0f, -20.0f};
    camera.zoom = 3.0f;
    camera.viewportSize = {300.0f, 150.0f};
    const glm::vec2 world(17.5f, -3.0f);
    const glm::vec2 back = camera.screenToWorld(camera.worldToScreen(world));
    CHECK(back.x == doctest::Approx(world.x));
    CHECK(back.y == doctest::Approx(world.y));
    CHECK(camera.worldToScreen(camera.position).x == doctest::Approx(150.0f));  // center of the screen
}

TEST_CASE("Camera2D::screen uses pixels with the origin at the top-left") {
    const glm::mat4 vp = Camera2D::screen({1280.0f, 720.0f}).viewProjection();
    CHECK(toClip(vp, {0.0f, 0.0f}).x == doctest::Approx(-1.0f));
    CHECK(toClip(vp, {1280.0f, 720.0f}).y == doctest::Approx(1.0f));
}

// --- SpriteList ---------------------------------------------------------------

TEST_CASE("SpriteList keeps one group per begin()") {
    SpriteList list;
    list.begin(glm::mat4(1.0f));
    list.draw(Sprite{});
    list.draw(Sprite{});
    list.begin(glm::mat4(2.0f));
    list.draw(Sprite{});
    list.finish();
    REQUIRE(list.groups().size() == 2);
    CHECK(list.groups()[0].first == 0);
    CHECK(list.groups()[0].count == 2);
    CHECK(list.groups()[1].first == 2);
    CHECK(list.groups()[1].count == 1);
}

TEST_CASE("SpriteList sorts by order within a group, stably") {
    SpriteList list;
    list.begin(glm::mat4(1.0f));
    // texture doubles as an id to see where each sprite ends up.
    for (auto [id, order] : {std::pair{0u, 5.0f}, {1u, 1.0f}, {2u, 5.0f}, {3u, -2.0f}, {4u, 1.0f}}) {
        Sprite s;
        s.texture = id;
        s.order = order;
        list.draw(s);
    }
    list.begin(glm::mat4(1.0f));
    Sprite hud;
    hud.texture = 9;
    hud.order = -100.0f;  // low order, but in a later group: still drawn after the world
    list.draw(hud);
    list.finish();
    std::vector<uint32_t> ids;
    for (const SpriteInstance& i : list.instances()) {
        ids.push_back(i.texture);
    }
    CHECK(ids == std::vector<uint32_t>{3, 1, 4, 0, 2, 9});
    list.finish();  // finishing twice changes nothing
    CHECK(list.instances()[0].texture == 3);
}

TEST_CASE("SpriteList: drawing before begin() still works") {
    SpriteList list;
    list.draw(Sprite{});
    REQUIRE(list.groups().size() == 1);
    CHECK(list.groups()[0].count == 1);
}

// --- Atlas --------------------------------------------------------------------

TEST_CASE("AtlasData parses sprites into UV rectangles") {
    AtlasData atlas;
    std::string error;
    REQUIRE(atlas.parse("# test\ntexture art.png 64 32\nsprite hero 16 0 16 16\nsprite tile 0 16 32 16\n", error));
    CHECK(atlas.imageFile == "art.png");
    const AtlasRegion* hero = atlas.find("hero");
    REQUIRE(hero != nullptr);
    CHECK(hero->uv.x == doctest::Approx(0.25f));
    CHECK(hero->uv.z == doctest::Approx(0.5f));
    CHECK(hero->uv.w == doctest::Approx(0.5f));
    CHECK(hero->pixelSize.x == 16.0f);
    CHECK(atlas.find("nobody") == nullptr);
}

TEST_CASE("AtlasData reports bad lines with their number") {
    AtlasData atlas;
    std::string error;
    CHECK_FALSE(atlas.parse("texture art.png 64 32\nsprite broken 1 2\n", error));
    CHECK(error.find("line 2") != std::string::npos);
    CHECK_FALSE(AtlasData{}.parse("sprite early 0 0 1 1\n", error));
}

TEST_CASE("The Gem Arena atlas has every sprite the game draws") {
    std::string text;
    REQUIRE(readTextFile(std::string(AE_SAMPLES_DIR) + "/GemArena/assets/textures/gem_arena.atlas", text));
    AtlasData atlas;
    std::string error;
    REQUIRE_MESSAGE(atlas.parse(text, error), error);
    for (const char* name : {"floor_0", "floor_1", "floor_2", "wall", "player_down_0", "player_down_1", "player_up_0",
                             "player_up_1", "player_side_0", "player_side_1", "slime_0", "slime_1", "gem_0", "gem_1",
                             "gem_2", "gem_3", "heart_full", "heart_empty", "spark", "shadow", "white"}) {
        CHECK_MESSAGE(atlas.find(name) != nullptr, name);
    }
}

// --- Font ---------------------------------------------------------------------

TEST_CASE("The sample font parses: printable ASCII, blank space") {
    const FontData font = loadSampleFont();
    CHECK(font.glyphs.size() == 95);
    CHECK(font.distanceRange == 6.0f);
    REQUIRE(font.glyphs.count(' ') == 1);
    CHECK_FALSE(font.glyphs.at(' ').visible);
    CHECK(font.glyphs.at('A').visible);
    CHECK(font.ascender < 0.0f);  // y is down
}

TEST_CASE("Text measures as the sum of advances, times the size") {
    const FontData font = loadSampleFont();
    const float a = font.glyphs.at('A').advance;
    const glm::vec2 size = font.measure("AAA", 20.0f);
    CHECK(size.x == doctest::Approx(3.0f * a * 20.0f));
    CHECK(size.y == doctest::Approx(font.lineHeight * 20.0f));
    CHECK(font.measure("AAA\nA", 20.0f).y == doctest::Approx(2.0f * font.lineHeight * 20.0f));
    CHECK(font.measure("", 20.0f).x == 0.0f);
}

TEST_CASE("Layout: one quad per visible glyph, inside the line box") {
    const FontData font = loadSampleFont();
    const auto quads = font.layout("Hi there", {10.0f, 100.0f}, 32.0f);
    CHECK(quads.size() == 7);  // the space has no quad
    for (const GlyphQuad& q : quads) {
        // Glyph tops sit at or below the top of the line, and above its bottom.
        CHECK(q.center.y - q.size.y * 0.5f >= 100.0f - 32.0f * 0.1f);
        CHECK(q.center.y + q.size.y * 0.5f <= 100.0f + font.lineHeight * 32.0f);
        CHECK(q.uv.x < q.uv.z);
    }
    // Left to right.
    CHECK(quads.front().center.x < quads.back().center.x);
}

TEST_CASE("Layout: new lines move down by the line height") {
    const FontData font = loadSampleFont();
    const auto quads = font.layout("A\nA", {0.0f, 0.0f}, 10.0f);
    REQUIRE(quads.size() == 2);
    CHECK(quads[1].center.y - quads[0].center.y == doctest::Approx(font.lineHeight * 10.0f));
    CHECK(quads[1].center.x == doctest::Approx(quads[0].center.x));
}

TEST_CASE("Layout: centered and right-aligned text") {
    const FontData font = loadSampleFont();
    const float width = font.measure("Score", 40.0f).x;
    const auto left = font.layout("Score", {500.0f, 0.0f}, 40.0f, TextAlign::Left);
    const auto center = font.layout("Score", {500.0f, 0.0f}, 40.0f, TextAlign::Center);
    const auto right = font.layout("Score", {500.0f, 0.0f}, 40.0f, TextAlign::Right);
    CHECK(center.front().center.x == doctest::Approx(left.front().center.x - width * 0.5f));
    CHECK(right.front().center.x == doctest::Approx(left.front().center.x - width));
}

TEST_CASE("Layout: characters the font lacks draw as '?'") {
    const FontData font = loadSampleFont();
    const auto quads = font.layout("\x7f", {0.0f, 0.0f}, 10.0f);  // DEL is not in the font
    const auto question = font.layout("?", {0.0f, 0.0f}, 10.0f);
    REQUIRE(quads.size() == 1);
    CHECK(quads[0].uv == question[0].uv);
}

// --- Tilemap ------------------------------------------------------------------

namespace {
constexpr const char* kRoom =
    "#####\n"
    "#..P#\r\n"  // Windows line endings are fine
    "#.#.#\n"
    "#####\n";
}

TEST_CASE("Tilemap parses rows, finds tiles, treats off-map as solid") {
    Tilemap map;
    std::string error;
    REQUIRE_MESSAGE(map.parse(kRoom, error), error);
    CHECK(map.width() == 5);
    CHECK(map.height() == 4);
    CHECK(map.at(3, 1) == 'P');
    CHECK(map.solid(0, 0));
    CHECK_FALSE(map.solid(1, 1));
    CHECK(map.solid(-1, 2));
    CHECK(map.solid(5, 1));
    REQUIRE(map.find('P').size() == 1);
    CHECK(map.find('P')[0] == glm::ivec2(3, 1));
}

TEST_CASE("Tilemap rejects ragged rows") {
    Tilemap map;
    std::string error;
    CHECK_FALSE(map.parse("###\n##\n", error));
    CHECK(error.find("row 2") != std::string::npos);
}

TEST_CASE("Tilemap::move stops flush against walls and slides along them") {
    Tilemap map;
    std::string error;
    REQUIRE(map.parse(kRoom, error));
    map.tileSize = 16.0f;
    const glm::vec2 half(4.0f);
    const glm::vec2 start = map.tileCenter(1, 1);  // (24, 24)

    // Into the wall above: stops with the box's top on the wall's bottom edge (y = 16).
    const glm::vec2 up = map.move(start, half, {0.0f, -10.0f});
    CHECK(up.y - half.y == doctest::Approx(16.0f));
    CHECK(up.x == doctest::Approx(start.x));

    // Diagonally up-right: blocked vertically, still moves right.
    const glm::vec2 diag = map.move(start, half, {6.0f, -10.0f});
    CHECK(diag.x == doctest::Approx(start.x + 6.0f));
    CHECK(diag.y - half.y == doctest::Approx(16.0f));

    // Into the wall on the left: stops at x = 16.
    CHECK(map.move(start, half, {-10.0f, 0.0f}).x - half.x == doctest::Approx(16.0f));

    // Free movement is unchanged, and the result never overlaps a wall.
    CHECK(map.move(start, half, {5.0f, 0.0f}).x == doctest::Approx(start.x + 5.0f));
    CHECK_FALSE(map.overlapsSolid(diag, half));
}

TEST_CASE("Tilemap::forEachTileIn visits only tiles in the rectangle") {
    Tilemap map;
    std::string error;
    REQUIRE(map.parse(kRoom, error));
    map.tileSize = 16.0f;
    int count = 0;
    map.forEachTileIn({16.0f, 16.0f}, {47.0f, 31.0f}, [&](int, int, char) { ++count; });  // tiles x 1..2, y 1
    CHECK(count == 2);
    int all = 0;
    map.forEachTileIn({-100.0f, -100.0f}, {1000.0f, 1000.0f}, [&](int, int, char) { ++all; });  // clamped to the map
    CHECK(all == 20);
}
