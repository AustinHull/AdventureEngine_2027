// The asset pipeline: importers, KTX2, and the asset database.
#include <adventure/assets/AssetDatabase.h>
#include <adventure/assets/AudioClip.h>
#include <adventure/assets/Importers.h>
#include <adventure/assets/Model.h>
#include <adventure/render/Ktx2.h>
#include <adventure/scene/Scene.h>
#include <adventure/scene/SceneSerializer.h>

#include <doctest/doctest.h>
#include <glm/geometric.hpp>

#include <chrono>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <thread>
#include <vector>

using namespace ae;
namespace fs = std::filesystem;

namespace {

// An empty project in the temp folder, removed afterwards.
struct TempProject {
    fs::path root;
    TempProject() {
        static int n = 0;
        root = fs::temp_directory_path() /
               ("ae_assets_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" + std::to_string(n++));
        fs::create_directories(root / "assets");
    }
    ~TempProject() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    fs::path asset(const std::string& path) const { return root / "assets" / path; }
    void write(const std::string& path, const std::string& bytes) const {
        fs::create_directories(asset(path).parent_path());
        std::ofstream(asset(path), std::ios::binary) << bytes;
    }
    // An uncompressed TGA: the simplest image format there is to write.
    void image(const std::string& path, int w, int h, const std::function<glm::ivec4(int, int)>& pixel) const {
        std::string b(18, '\0');
        b[2] = 2;
        b[12] = static_cast<char>(w & 255), b[13] = static_cast<char>(w >> 8);
        b[14] = static_cast<char>(h & 255), b[15] = static_cast<char>(h >> 8);
        b[16] = 32, b[17] = 0x28;  // 32 bits, top row first
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const glm::ivec4 p = pixel(x, y);
                for (int c : {p.b, p.g, p.r, p.a}) b += static_cast<char>(c);
            }
        }
        write(path, b);
    }
    void solid(const std::string& path, int size, glm::ivec4 color) const {
        image(path, size, size, [&](int, int) { return color; });
    }
    void copySample(const std::string& from, const std::string& to) const {
        fs::create_directories(asset(to).parent_path());
        fs::copy_file(fs::path(AE_SAMPLES_DIR) / "Sandbox/assets" / from, asset(to));
    }
};

constexpr AssetDatabase::Options kSync{.background = false, .writeMeta = true};

std::string slurp(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

int cachedFiles(const TempProject& p) {
    int n = 0;
    std::error_code ec;
    for ([[maybe_unused]] const auto& f : fs::directory_iterator(p.root / ".cache/assets", ec)) ++n;
    return n;
}

const uint8_t* pixel(const ktx2::Image& image, uint32_t level, uint32_t x, uint32_t y) {
    return image.data.data() + image.levels[level].offset + (y * std::max(1u, image.width >> level) + x) * 4;
}

}  // namespace

// --- Textures -------------------------------------------------------------------

TEST_CASE("Uncompressed import keeps every pixel, and its mips average light, not bytes") {
    TempProject p;
    p.image("checker.tga", 4, 2, [](int x, int y) { return (x + y) % 2 ? glm::ivec4(255) : glm::ivec4(0, 0, 0, 255); });
    ImportSettings settings;
    settings.compress = false;
    std::string error;
    const fs::path out = p.root / "out.ktx2";
    REQUIRE_MESSAGE(importTexture(p.asset("checker.tga"), settings, out, error), error);
    ktx2::Image image;
    REQUIRE_MESSAGE(ktx2::load(out, image, error), error);
    CHECK(image.format == VK_FORMAT_R8G8B8A8_SRGB);
    CHECK(image.levels.size() == 3);  // 4x2, 2x1, 1x1
    CHECK(pixel(image, 0, 0, 0)[0] == 0);
    CHECK(pixel(image, 0, 1, 0)[0] == 255);
    CHECK(int(pixel(image, 1, 0, 0)[0]) == 188);  // half the light of white is sRGB 188, not 128
    settings.color = false;
    REQUIRE(importTexture(p.asset("checker.tga"), settings, out, error));
    REQUIRE(ktx2::load(out, image, error));
    CHECK(image.format == VK_FORMAT_R8G8B8A8_UNORM);
    CHECK(int(pixel(image, 1, 0, 0)[0]) == 128);
}

TEST_CASE("Compressed import comes back close to the original, as BC7 or as plain pixels") {
    TempProject p;
    const auto color = [](int x, int y) { return glm::ivec4(x * 2, y * 2, 128, 255); };
    p.image("ramp.tga", 100, 60, color);  // not a multiple of the 4x4 block size
    std::string error;
    const fs::path out = p.root / "out.ktx2";
    REQUIRE_MESSAGE(importTexture(p.asset("ramp.tga"), {}, out, error), error);
    CHECK(fs::file_size(out) < 100 * 60 * 4 / 2);

    ktx2::Image bc7;
    REQUIRE_MESSAGE(ktx2::load(out, bc7, error, true), error);
    CHECK(bc7.format == VK_FORMAT_BC7_SRGB_BLOCK);
    CHECK(bc7.width == 100);
    CHECK(bc7.levels.size() == 7);
    CHECK(bc7.levels[0].size == 25 * 15 * 16);
    for (const auto& level : bc7.levels) CHECK(level.offset % 16 == 0);

    ktx2::Image plain;
    REQUIRE_MESSAGE(ktx2::load(out, plain, error, false), error);
    REQUIRE(plain.format == VK_FORMAT_R8G8B8A8_SRGB);
    int worst = 0;
    for (int y = 0; y < 60; ++y) {
        for (int x = 0; x < 100; ++x) {
            const uint8_t* got = pixel(plain, 0, static_cast<uint32_t>(x), static_cast<uint32_t>(y));
            for (int c = 0; c < 4; ++c) worst = std::max(worst, std::abs(int(got[c]) - color(x, y)[c]));
        }
    }
    CHECK(worst <= 8);
}

TEST_CASE("max_size shrinks to fit and keeps the shape; see-through pixels don't darken edges") {
    TempProject p;
    p.image("wide.tga", 64, 16, [](int x, int) { return x % 2 ? glm::ivec4(200, 100, 50, 255) : glm::ivec4(0, 0, 0, 0); });
    ImportSettings settings;
    settings.compress = false;
    settings.mipmaps = false;
    settings.maxSize = 32;
    std::string error;
    REQUIRE(importTexture(p.asset("wide.tga"), settings, p.root / "o.ktx2", error));
    ktx2::Image image;
    REQUIRE(ktx2::load(p.root / "o.ktx2", image, error));
    CHECK(image.width == 32);
    CHECK(image.height == 8);
    CHECK(image.levels.size() == 1);
    CHECK(int(pixel(image, 0, 3, 3)[0]) == 200);
    CHECK(int(pixel(image, 0, 3, 3)[3]) == 128);
}

TEST_CASE("Images that aren't images are refused with a reason") {
    TempProject p;
    p.write("bad.png", "definitely not a png");
    p.write("empty.png", "");
    std::string error;
    CHECK_FALSE(importTexture(p.asset("bad.png"), {}, p.root / "o", error));
    CHECK(error.find("not an image") != std::string::npos);
    CHECK_FALSE(importTexture(p.asset("empty.png"), {}, p.root / "o", error));
    CHECK_FALSE(importTexture(p.asset("missing.png"), {}, p.root / "o", error));
}

TEST_CASE("Damaged KTX2 files never crash the loader") {
    TempProject p;
    p.image("t.tga", 32, 32, [](int x, int y) { return glm::ivec4(x * 8, y * 8, x ^ y, 255); });
    for (bool compress : {true, false}) {
        ImportSettings settings;
        settings.compress = compress;
        std::string error;
        REQUIRE(importTexture(p.asset("t.tga"), settings, p.root / "good", error));
        const std::string good = slurp(p.root / "good");
        const auto attempt = [&](const std::string& bytes) {
            std::ofstream(p.root / "bad", std::ios::binary | std::ios::trunc) << bytes;
            ktx2::Image image;
            return ktx2::load(p.root / "bad", image, error);
        };
        for (size_t cut = 0; cut < good.size(); cut += 1 + good.size() / 40) {
            CHECK_FALSE(attempt(good.substr(0, cut)));
        }
        for (size_t at = 12; at < std::min<size_t>(good.size(), 300); ++at) {  // header, index, descriptor
            for (int bits : {0xFF, 0x80, 0x01}) {
                std::string bytes = good;
                bytes[at] = static_cast<char>(bytes[at] ^ bits);
                attempt(bytes);  // may or may not load; must not crash
            }
        }
    }
}

// --- Models ---------------------------------------------------------------------

TEST_CASE("The sample rocket imports: parts, materials, embedded texture, winding") {
    TempProject p;
    p.copySample("models/rocket.glb", "models/rocket.glb");
    std::string error;
    const fs::path out = p.root / "rocket";
    REQUIRE_MESSAGE(importModel(p.asset("models/rocket.glb"), "models/rocket.glb", {}, out, error), error);
    ModelData model;
    REQUIRE_MESSAGE(model.load(out, error), error);
    REQUIRE(model.submeshes.size() == 3);
    CHECK(model.submeshes[0].embedded == 0);
    CHECK(model.submeshes[1].embedded == -1);
    CHECK(model.submeshes[2].color.r == doctest::Approx(0.65f));
    CHECK(model.max.y == doctest::Approx(1.98f));
    CHECK(model.min.x == doctest::Approx(-0.72f));  // the mirrored fin
    CHECK(model.max.x == doctest::Approx(0.72f));
    CHECK(model.min.z == doctest::Approx(-0.72f));  // the turned ones
    ktx2::Image texture;
    auto embedded = out;
    embedded += ".0";
    REQUIRE_MESSAGE(ktx2::load(embedded, texture, error), error);
    CHECK(texture.width == 128);
    // Every triangle's winding agrees with its normals, mirrored parts included.
    size_t wrong = 0;
    for (size_t i = 0; i < model.mesh.indices.size(); i += 3) {
        const Vertex& a = model.mesh.vertices[model.mesh.indices[i]];
        const Vertex& b = model.mesh.vertices[model.mesh.indices[i + 1]];
        const Vertex& c = model.mesh.vertices[model.mesh.indices[i + 2]];
        const glm::vec3 face = glm::cross(b.position - a.position, c.position - a.position);
        wrong += glm::dot(face, a.normal + b.normal + c.normal) < -1e-6f;
        CHECK(glm::length(a.normal) == doctest::Approx(1.0f));
    }
    CHECK(wrong == 0);
    Thumbnail thumb;
    auto thumbPath = out;
    thumbPath += ".thumb";
    REQUIRE(loadThumbnail(thumbPath, thumb));
    size_t drawn = 0;
    for (size_t i = 3; i < thumb.size(); i += 4) drawn += thumb[i] != 0;
    CHECK(drawn > 500);
}

TEST_CASE("glTF: external textures become asset paths; scale applies; bad files say why") {
    TempProject p;
    // One triangle: 3 positions as base64, no normals.
    const std::string buffer = "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA";
    const auto gltf = [&](const std::string& extra, const std::string& uri) {
        return R"({"asset":{"version":"2.0"},)" + extra + R"("nodes":[{"mesh":0}],
            "meshes":[{"primitives":[{"attributes":{"POSITION":0},"material":0}]}],
            "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
            "textures":[{"source":0}],"images":[{"uri":"../textures/my%20wood.png"}],
            "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,0,0],"max":[1,1,0]}],
            "bufferViews":[{"buffer":0,"byteLength":36}],"buffers":[{"byteLength":36,"uri":")" + uri + R"("}]})";
    };
    std::string error;
    ImportSettings settings;
    settings.scale = 2.0f;
    p.write("models/t.gltf", gltf("", buffer));
    REQUIRE_MESSAGE(importModel(p.asset("models/t.gltf"), "models/t.gltf", settings, p.root / "o", error), error);
    ModelData model;
    REQUIRE(model.load(p.root / "o", error));
    CHECK(model.submeshes.at(0).texture == "textures/my wood.png");
    CHECK(model.max.x == 2.0f);
    CHECK(model.mesh.vertices[0].normal.z == doctest::Approx(1.0f));  // worked out from the triangle

    const auto fails = [&](const std::string& text, const char* reason) {
        CAPTURE(text.substr(0, 80));
        p.write("models/bad.gltf", text);
        CHECK_FALSE(importModel(p.asset("models/bad.gltf"), "models/bad.gltf", {}, p.root / "b", error));
        CHECK_MESSAGE(error.find(reason) != std::string::npos, error);
    };
    fails("this is certainly not a 3D model", "not a valid");
    fails(gltf(R"("extensionsRequired":["KHR_draco_mesh_compression"],)", buffer), "KHR_draco_mesh_compression");
    fails(gltf("", "gone.bin"), "missing");
    fails(gltf("", buffer.substr(0, buffer.size() - 24)), "");
    fails(R"({"asset":{"version":"2.0"}})", "no triangles");
    p.write("models/t.bin", "x");
    fails(gltf("", "t.bin"), "");
    CHECK(importDependencies(p.asset("models/bad.gltf")).size() == 1);
}

TEST_CASE("Damaged model files never crash the loader") {
    TempProject p;
    ModelData model;
    model.mesh = makeCube(1.0f);
    model.submeshes.push_back({0, 36, {1, 0, 0, 1}, "textures/a.png", -1});
    REQUIRE(model.save(p.root / "good"));
    const std::string good = slurp(p.root / "good");
    std::string error;
    ModelData loaded;
    REQUIRE(loaded.load(p.root / "good", error));
    CHECK(loaded.submeshes[0].texture == "textures/a.png");
    for (size_t cut = 0; cut < good.size(); cut += 7) {
        std::ofstream(p.root / "bad", std::ios::binary | std::ios::trunc) << good.substr(0, cut);
        CHECK_FALSE(loaded.load(p.root / "bad", error));
    }
    for (size_t at = 0; at < good.size(); at += at < 64 || at > good.size() - 64 ? 1 : 37) {
        std::string bytes = good;
        bytes[at] = static_cast<char>(~bytes[at]);
        std::ofstream(p.root / "bad", std::ios::binary | std::ios::trunc) << bytes;
        if (loaded.load(p.root / "bad", error)) {
            for (uint32_t i : loaded.mesh.indices) REQUIRE(i < loaded.mesh.vertices.size());
            for (const Submesh& s : loaded.submeshes) REQUIRE(s.firstIndex + s.indexCount <= loaded.mesh.indices.size());
        }
    }
}

// --- Audio ----------------------------------------------------------------------

TEST_CASE("Audio imports to 16-bit WAV") {
    std::string error;
    AudioClip clip;
    REQUIRE_MESSAGE(clip.load(fs::path(AE_SAMPLES_DIR) / "Sandbox/assets/audio/chime.wav", error), error);
    CHECK(clip.channels == 1);
    CHECK(clip.sampleRate == 22050);
    CHECK(clip.seconds() == doctest::Approx(0.9).epsilon(0.01));
    TempProject p;
    REQUIRE(clip.saveWav(p.root / "copy.wav"));
    AudioClip again;
    REQUIRE(again.load(p.root / "copy.wav", error));
    CHECK(again.samples == clip.samples);
    for (const char* name : {"x.wav", "x.mp3", "x.ogg", "x.flac"}) {
        CAPTURE(name);
        p.write(name, "this is not sound at all, whatever its name says");
        CHECK_FALSE(again.load(p.asset(name), error));
    }
}

// --- The database ---------------------------------------------------------------

TEST_CASE("Assets get a .meta file once, and keep their ID across restarts and moves") {
    TempProject p;
    p.solid("a.tga", 8, {255, 0, 0, 255});
    p.write("notes.txt", "not an asset");
    uint64_t id = 0;
    {
        AssetDatabase db;
        db.open(p.root, kSync);
        REQUIRE(db.list().size() == 1);
        id = db.list()[0]->id;
        CHECK(id != 0);
        CHECK_FALSE(db.list()[0]->settings.compress);  // tiny images stay as they are
    }
    CHECK(fs::exists(p.asset("a.tga.meta")));
    // Moved outside the editor, .meta included.
    fs::create_directories(p.asset("sub"));
    fs::rename(p.asset("a.tga"), p.asset("sub/b.tga"));
    fs::rename(p.asset("a.tga.meta"), p.asset("sub/b.tga.meta"));
    AssetDatabase db;
    db.open(p.root, kSync);
    REQUIRE(db.find(id) != nullptr);
    CHECK(db.find(id)->path == "sub/b.tga");
    CHECK(db.find(AssetRef(id, "a.tga"))->path == "sub/b.tga");
    // And while it's open.
    CHECK(db.request(id) != nullptr);
    fs::rename(p.asset("sub/b.tga"), p.asset("c.tga"));
    fs::rename(p.asset("sub/b.tga.meta"), p.asset("c.tga.meta"));
    CHECK(db.rescan());
    REQUIRE(db.find(id) != nullptr);
    CHECK(db.find(id)->path == "c.tga");
    CHECK(db.request(id) != nullptr);
    CHECK(db.list().size() == 1);
}

TEST_CASE("Without writeMeta, nothing is written next to the assets") {
    TempProject p;
    p.solid("a.tga", 8, {255, 0, 0, 255});
    AssetDatabase db;
    db.open(p.root, {.background = false, .writeMeta = false});
    CHECK(db.request(db.findByPath("a.tga")->id) != nullptr);
    CHECK_FALSE(fs::exists(p.asset("a.tga.meta")));
}

TEST_CASE("A copied file gets its own ID; the original keeps its one") {
    TempProject p;
    p.solid("z_original.tga", 8, {255, 0, 0, 255});
    AssetDatabase db;
    db.open(p.root, kSync);
    const uint64_t id = db.findByPath("z_original.tga")->id;
    fs::copy_file(p.asset("z_original.tga"), p.asset("a_copy.tga"));
    fs::copy_file(p.asset("z_original.tga.meta"), p.asset("a_copy.tga.meta"));
    SUBCASE("while the editor is open") { db.rescan(); }
    SUBCASE("while it's closed") {
        fs::last_write_time(p.asset("a_copy.tga.meta"), fs::last_write_time(p.asset("z_original.tga.meta")) + std::chrono::seconds(5));
        db.open(p.root, kSync);
    }
    REQUIRE(db.findByPath("a_copy.tga") != nullptr);
    CHECK(db.findByPath("z_original.tga")->id == id);
    CHECK(db.findByPath("a_copy.tga")->id != id);
}

TEST_CASE("A damaged .meta is left alone, not replaced with a new ID") {
    TempProject p;
    p.solid("a.tga", 8, {255, 0, 0, 255});
    const std::string conflict = "<<<<<<< HEAD\n[asset]\nid = 12\n";
    p.write("a.tga.meta", conflict);
    AssetDatabase db;
    db.open(p.root, kSync);
    CHECK(db.list().empty());
    CHECK(slurp(p.asset("a.tga.meta")) == conflict);
    p.write("a.tga.meta", "[asset]\nid = 12\n\n[texture]\ncompress = false\n");
    db.rescan();
    REQUIRE(db.find(0x12) != nullptr);
}

TEST_CASE("Imports are cached, and redone when the file or its settings change") {
    TempProject p;
    p.solid("a.tga", 16, {255, 0, 0, 255});
    AssetDatabase db;
    db.open(p.root, kSync);
    const uint64_t id = db.list()[0]->id;
    const Asset* asset = db.request(id);
    REQUIRE(asset != nullptr);
    const fs::path first = asset->artifact;
    const auto written = fs::last_write_time(first);
    CHECK(asset->version == 1);
    db.request(id);
    CHECK(asset->version == 1);
    {
        AssetDatabase other;
        other.open(p.root, kSync);
        CHECK(other.request(id)->artifact == first);
        CHECK(fs::last_write_time(first) == written);  // reused
    }
    p.solid("a.tga", 16, {0, 255, 0, 255});
    fs::last_write_time(p.asset("a.tga"), fs::last_write_time(p.asset("a.tga")) + std::chrono::seconds(2));
    db.rescan();
    CHECK(asset->version == 2);
    CHECK(asset->artifact != first);
    CHECK(cachedFiles(p) == 2);  // the old result and its preview are gone
    ktx2::Image image;
    std::string error;
    REQUIRE(ktx2::load(asset->artifact, image, error));
    CHECK(int(pixel(image, 0, 0, 0)[1]) == 255);

    ImportSettings settings = asset->settings;
    settings.maxSize = 4;
    db.setSettings(id, settings);
    CHECK(asset->version == 3);
    REQUIRE(ktx2::load(asset->artifact, image, error));
    CHECK(image.width == 4);
    CHECK(slurp(p.asset("a.tga.meta")).find("max_size = 4") != std::string::npos);
    db.rescan();
    CHECK(asset->version == 3);  // our own write to the .meta isn't a change
}

TEST_CASE("A file that breaks keeps showing the last good version, and recovers") {
    TempProject p;
    p.solid("a.tga", 16, {255, 0, 0, 255});
    AssetDatabase db;
    db.open(p.root, kSync);
    const uint64_t id = db.list()[0]->id;
    const Asset* asset = db.request(id);
    const fs::path good = asset->artifact;
    p.write("a.tga", "oops");
    db.rescan();
    CHECK(asset->state == Asset::State::Failed);
    CHECK_FALSE(asset->error.empty());
    CHECK(db.request(id) == asset);
    CHECK(fs::exists(good));
    p.solid("a.tga", 16, {0, 0, 255, 255});
    db.rescan();
    CHECK(asset->state == Asset::State::Ready);
}

TEST_CASE("Moving never replaces a file, and removing cleans up") {
    TempProject p;
    p.solid("a.tga", 8, {255, 0, 0, 255});
    p.solid("b.tga", 8, {0, 255, 0, 255});
    AssetDatabase db;
    db.open(p.root, kSync);
    const uint64_t id = db.findByPath("a.tga")->id;
    db.request(id);
    std::string error;
    CHECK_FALSE(db.move(id, "b.tga", error));
    CHECK_FALSE(db.move(id, "../escape.tga", error));
    CHECK_FALSE(db.move(id, "a.png", error));
    CHECK(fs::exists(p.asset("a.tga")));
    REQUIRE_MESSAGE(db.move(id, "new/folder/c.tga", error), error);
    CHECK(fs::exists(p.asset("new/folder/c.tga.meta")));
    CHECK_FALSE(db.rescan());  // nothing it doesn't know
    CHECK(db.find(id)->path == "new/folder/c.tga");
    REQUIRE(db.remove(id, error));
    CHECK_FALSE(fs::exists(p.asset("new/folder/c.tga")));
    CHECK_FALSE(fs::exists(p.asset("new/folder/c.tga.meta")));
    CHECK(cachedFiles(p) == 0);
    CHECK(fs::exists(p.asset("b.tga")));
}

TEST_CASE("In the background: imports arrive later, and edits on disk are noticed") {
    TempProject p;
    p.solid("a.tga", 16, {255, 0, 0, 255});
    AssetDatabase db;
    db.open(p.root, {.background = true, .writeMeta = true});
    const auto until = [&](const std::function<bool()>& done) {
        for (int i = 0; i < 500 && !done(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            db.update();
        }
        return done();
    };
    const uint64_t id = db.list()[0]->id;
    const Asset* asset = db.find(id);
    CHECK(until([&] { return db.request(id) != nullptr; }));
    CHECK(asset->version == 1);
    p.solid("a.tga", 32, {0, 255, 0, 255});
    p.solid("later.tga", 8, {1, 2, 3, 255});
    CHECK(until([&] { return asset->version == 2 && db.findByPath("later.tga") != nullptr; }));
    // Many changes in a row: only the last one has to count.
    ImportSettings settings = asset->settings;
    for (int size : {1, 2, 3, 4, 5, 6, 7, 8}) {
        settings.maxSize = size;
        db.setSettings(id, settings);
    }
    CHECK(until([&] { return asset->state == Asset::State::Ready; }));
    ktx2::Image image;
    std::string error;
    REQUIRE(ktx2::load(asset->artifact, image, error));
    CHECK(image.width == 8);
}

TEST_CASE("Scenes follow an asset that moves, and old scenes with plain paths still work") {
    TempProject p;
    p.solid("a.tga", 8, {255, 0, 0, 255});
    AssetDatabase db;
    db.open(p.root, kSync);
    Scene scene;
    std::string error;
    REQUIRE_MESSAGE(sceneFromJson(scene, R"({"format":"adventure-scene","version":1,"entities":[
        {"id":"01","name":"E","components":{"SpriteRenderer":{"texture":"a.tga"}}}]})", error), error);
    auto& texture = scene.registry().get<SpriteRendererComponent>(scene.find(1)).texture;
    CHECK(texture.id == 0);
    updateAssetRefs(scene, db);
    CHECK(texture.id == db.findByPath("a.tga")->id);
    const std::string saved = sceneToJson(scene);
    REQUIRE(db.move(texture.id, "moved.tga", error));
    Scene loaded;
    REQUIRE(sceneFromJson(loaded, saved, error));
    updateAssetRefs(loaded, db);
    CHECK(loaded.registry().get<SpriteRendererComponent>(loaded.find(1)).texture.path == "moved.tga");
}
