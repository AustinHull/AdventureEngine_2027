// Scenes: the entity tree, component reflection and scene files.
#include <adventure/scene/ComponentRegistry.h>
#include <adventure/scene/FlyCamera.h>
#include <adventure/scene/Scene.h>
#include <adventure/scene/SceneSerializer.h>

#include <doctest/doctest.h>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace ae;

namespace {

void checkSame(const glm::mat4& a, const glm::mat4& b, float epsilon = 1e-4f) {
    for (int c = 0; c < 4; ++c) {
        CHECK(glm::length(a[c] - b[c]) < epsilon);
    }
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

std::string wrap(const std::string& entities) {
    return R"({"format":"adventure-scene","version":1,"entities":[)" + entities + "]}";
}

// Every kind of component, a tree, and values that aren't round numbers.
Scene makeBusyScene() {
    Scene scene;
    scene.environment = {.ambient = 0.33f, .clearColor = {0.1f, 0.2f, 0.3f, 1.0f}};
    const Entity a = scene.create("A \"quoted\" [1, 2] name");
    scene.transform(a) = {{0.1f, -2.7f, 1e-7f}, {12.34f, -56.7f, 89.0f}, {1.0f / 3.0f, 2.0f, 3.0f}};
    scene.registry().emplace<MeshRendererComponent>(
        a, MeshRendererComponent{MeshShape::Model, {0xabcdef, "models/m.glb"}, "textures/x.png", {0.1f, 0.2f, 0.3f, 0.4f}, {3.0f, 4.0f}});
    const Entity b = scene.create("B", a);
    scene.registry().emplace<SpriteRendererComponent>(
        b, SpriteRendererComponent{"y.png", {1, 0, 0, 0.5f}, {2.0f, 0.5f}, -3, true});
    scene.registry().emplace<SpinComponent>(b, SpinComponent{-12.5f});
    const Entity c = scene.create("C", b);
    scene.registry().emplace<LightComponent>(c, LightComponent::make(LightType::Spot));
    const Entity d = scene.create("D");
    scene.info(d).isStatic = true;
    CameraComponent camera;
    camera.projection = CameraProjection::Orthographic;
    camera.primary = false;
    scene.registry().emplace<CameraComponent>(d, camera);
    return scene;
}

}  // namespace

// --- The tree -----------------------------------------------------------------

TEST_CASE("Scene: children follow their parent, and destroying a parent destroys them") {
    Scene scene;
    const Entity parent = scene.create("parent");
    const Entity child = scene.create("child", parent);
    const Entity grandchild = scene.create("grandchild", child);
    scene.transform(parent).position = {10, 0, 0};
    scene.transform(parent).rotation = {0, 90, 0};
    scene.transform(child).position = {0, 0, 1};  // +Z turned 90 degrees about Y is +X
    scene.transform(grandchild).position = {0, 2, 0};
    const glm::vec3 p(scene.worldMatrix(grandchild)[3]);
    CHECK(glm::length(p - glm::vec3(11, 2, 0)) < 1e-4f);

    const uint64_t id = scene.info(grandchild).id;
    CHECK(scene.find(id) == grandchild);
    scene.destroy(parent);
    CHECK(scene.size() == 0);
    CHECK(scene.roots().empty());
    CHECK(scene.find(id) == kNoEntity);
    CHECK_FALSE(scene.valid(child));
}

TEST_CASE("Scene::setParent keeps an entity where it is, in the order asked for") {
    Scene scene;
    const Entity parent = scene.create("parent");
    scene.transform(parent) = {{1, 2, 3}, {20, 50, -10}, {2, 2, 2}};
    const Entity a = scene.create("a", parent);
    const Entity b = scene.create("b");
    scene.transform(b) = {{-4, 0.5f, 7}, {5, -80, 30}, {1, 3, 0.5f}};
    const glm::mat4 before = scene.worldMatrix(b);

    REQUIRE(scene.setParent(b, parent, 0));
    checkSame(scene.worldMatrix(b), before);
    CHECK(scene.info(parent).children == std::vector<Entity>{b, a});
    CHECK(scene.siblingIndex(a) == 1);
    CHECK(scene.roots() == std::vector<Entity>{parent});

    REQUIRE(scene.setParent(b, kNoEntity));
    checkSame(scene.worldMatrix(b), before);
    CHECK(scene.roots() == std::vector<Entity>{parent, b});
}

TEST_CASE("Scene::setParent refuses to put an entity inside itself") {
    Scene scene;
    const Entity a = scene.create("a");
    const Entity b = scene.create("b", a);
    const Entity c = scene.create("c", b);
    CHECK_FALSE(scene.setParent(a, c));
    CHECK_FALSE(scene.setParent(a, a));
    CHECK(scene.info(a).parent == kNoEntity);
    CHECK(scene.isInside(c, a));
    CHECK_FALSE(scene.isInside(a, c));
}

TEST_CASE("Scene::update spins only entities with a Spin component") {
    Scene scene;
    const Entity still = scene.create("still");
    const Entity spinning = scene.create("spinning");
    scene.registry().emplace<SpinComponent>(spinning, SpinComponent{90.0f});
    for (int i = 0; i < 30; ++i) {
        scene.update(1.0f / 60.0f);
    }
    CHECK(scene.transform(spinning).rotation.y == doctest::Approx(45.0f));
    CHECK(scene.transform(still).rotation.y == 0.0f);
}

// --- Transforms, cameras, lights ------------------------------------------------

TEST_CASE("TransformComponent::fromMatrix undoes matrix(), including mirroring") {
    for (const TransformComponent& t : {TransformComponent{{1, 2, 3}, {10, 20, 30}, {1, 2, 3}},
                                        TransformComponent{{0, 0, 0}, {-80, 170, 5}, {0.1f, 5, 1}},
                                        TransformComponent{{4, 5, 6}, {0, 45, 0}, {-1, 1, 2}}}) {
        checkSame(TransformComponent::fromMatrix(t.matrix()).matrix(), t.matrix());
    }
}

TEST_CASE("eulerLookingAlong points local -Z along a direction") {
    for (const glm::vec3 d : {glm::vec3(0, 0, -1), glm::vec3(-0.45f, -1, -0.35f), glm::vec3(0, -1, 0),
                              glm::vec3(0, 1, 0), glm::vec3(3, 2, 1)}) {
        TransformComponent t;
        t.rotation = TransformComponent::eulerLookingAlong(d);
        CHECK(glm::dot(-glm::vec3(t.matrix()[2]), glm::normalize(d)) == doctest::Approx(1.0f).epsilon(1e-4));
    }
}

TEST_CASE("A camera entity sees what a FlyCamera in the same place sees") {
    const Scene scene = makeDefaultScene();
    const FlyCamera fly;  // starts where the default scene's camera is
    const SceneCamera a = SceneCamera::fromEntity(scene, scene.primaryCamera(), 1.6f);
    const SceneCamera b = SceneCamera::fromFlyCamera(fly, 1.6f);
    checkSame(a.view, b.view);
    checkSame(a.projection, b.projection);
}

TEST_CASE("An orthographic camera shows orthoHeight world units, y up") {
    Scene scene;
    const Entity e = scene.create("camera");
    CameraComponent camera;
    camera.projection = CameraProjection::Orthographic;
    camera.orthoHeight = 10.0f;
    scene.registry().emplace<CameraComponent>(e, camera);
    const SceneCamera view = SceneCamera::fromEntity(scene, e, 2.0f);
    const glm::vec4 corner = view.projection * view.view * glm::vec4(10.0f, 5.0f, -1.0f, 1.0f);
    CHECK(corner.x == doctest::Approx(1.0f));
    CHECK(corner.y == doctest::Approx(-1.0f));  // Vulkan's y points down, so the top is -1
}

TEST_CASE("The primary camera wins over earlier ones") {
    Scene scene;
    CHECK(scene.primaryCamera() == kNoEntity);
    const Entity first = scene.create("first");
    scene.registry().emplace<CameraComponent>(first).primary = false;
    CHECK(scene.primaryCamera() == first);
    const Entity second = scene.create("second");
    scene.registry().emplace<CameraComponent>(second);
    CHECK(scene.primaryCamera() == second);
}

// --- Reflection -----------------------------------------------------------------

TEST_CASE("Every reflected component can be added, read and removed") {
    for (const ComponentInfo& type : componentRegistry()) {
        CAPTURE(type.key);
        Scene scene;
        const Entity e = scene.create("e");
        CHECK(findComponent(type.key) == &type);
        CHECK((type.get(scene.registry(), e) != nullptr) == !type.removable);
        void* c = type.add(scene.registry(), e);
        REQUIRE(c == type.get(scene.registry(), e));
        for (const FieldInfo& field : type.fields) {
            CAPTURE(field.key);
            if (field.type == FieldType::Enum) {
                REQUIRE(field.options.size() > 0);
                for (int i = 0; i < static_cast<int>(field.options.size()); ++i) {
                    field.setEnum(c, i);
                    CHECK(field.getEnum(c) == i);
                }
            } else {
                CHECK(field.get(c) != nullptr);
            }
        }
        if (type.removable) {
            type.remove(scene.registry(), e);
            CHECK(type.get(scene.registry(), e) == nullptr);
        }
    }
}

// --- Scene files ----------------------------------------------------------------

TEST_CASE("A scene survives saving and loading exactly") {
    const Scene scene = makeBusyScene();
    const std::string text = sceneToJson(scene);
    Scene loaded;
    std::string error;
    REQUIRE_MESSAGE(sceneFromJson(loaded, text, error), error);
    CHECK(sceneToJson(loaded) == text);
    CHECK(loaded.environment == scene.environment);

    const Entity a = loaded.findByName("A \"quoted\" [1, 2] name");
    REQUIRE(a != kNoEntity);
    CHECK(loaded.transform(a).scale.x == 1.0f / 3.0f);  // floats come back bit for bit
    CHECK(loaded.transform(a).position.z == 1e-7f);
    const Entity b = loaded.info(a).children.at(0);
    CHECK(loaded.registry().get<SpriteRendererComponent>(b).order == -3);
    CHECK(loaded.registry().get<LightComponent>(loaded.info(b).children.at(0)).type == LightType::Spot);
    CHECK(loaded.info(loaded.findByName("D")).isStatic);
}

TEST_CASE("The sample scenes load, and saving them again changes nothing") {
    for (const char* name : {"main", "components", "models"}) {
        CAPTURE(name);
        const auto path = std::filesystem::path(AE_SAMPLES_DIR) / "Sandbox/assets/scenes" / (std::string(name) + kSceneExtension);
        Scene scene;
        std::string error;
        REQUIRE_MESSAGE(loadScene(scene, path, error), error);
        CHECK(scene.primaryCamera() != kNoEntity);
        CHECK(scene.info(scene.findByName("Ground")).isStatic);
        std::string onDisk = readFile(path);
        std::erase(onDisk, '\r');  // a Windows checkout may have converted line endings
        CHECK(sceneToJson(scene) == onDisk);
    }
}

TEST_CASE("Bad scene files are refused with a reason, leaving the scene alone") {
    const std::string cube = R"({"id":"01","name":"Cube","components":{}})";
    const struct {
        std::string text;
        const char* reason;
    } cases[] = {
        {"", "parse"},
        {"{\"format\":", "parse"},
        {"[]", "not a scene"},
        {R"({"format":"something-else"})", "not a scene"},
        {R"({"format":"adventure-scene"})", "version"},
        {R"({"format":"adventure-scene","version":99})", "newer"},
        {R"({"format":"adventure-scene","version":1,"entities":5})", "list"},
        {wrap("5"), "object"},
        {wrap(R"({"name":"no id"})"), "id"},
        {wrap(R"({"id":"not hex"})"), "id"},
        {wrap(cube + "," + cube), "two entities"},
        {wrap(R"({"id":"01","name":"X","components":{"Nope":{}}})"), "Nope"},
        {wrap(R"({"id":"01","name":"X","components":{"Transform":{"position":[1,2]}}})"), "Transform.position"},
        {wrap(R"({"id":"01","name":"X","components":{"Light":{"type":"Lava"}}})"), "Light.type"},
        {wrap(R"({"id":"01","name":"X","components":{"Spin":{"degreesPerSecond":"fast"}}})"), "Spin"},
        {wrap(R"({"id":"01","children":{}})"), "children"},
    };
    for (const auto& c : cases) {
        CAPTURE(c.text);
        Scene scene = makeBusyScene();
        const std::string before = sceneToJson(scene);
        std::string error;
        CHECK_FALSE(sceneFromJson(scene, c.text, error));
        CHECK_MESSAGE(error.find(c.reason) != std::string::npos, error);
        CHECK(sceneToJson(scene) == before);
    }
}

TEST_CASE("Absurdly deep nesting is refused, not a crash") {
    std::string text;
    for (int i = 0; i < 1000; ++i) {
        text += R"({"id":")" + std::to_string(i + 1) + R"(","children":[)";
    }
    for (int i = 0; i < 1000; ++i) {
        text += "]}";
    }
    Scene scene;
    std::string error;
    CHECK_FALSE(sceneFromJson(scene, wrap(text), error));
}

TEST_CASE("Missing fields keep their defaults; out-of-range ones are clamped") {
    Scene scene;
    std::string error;
    REQUIRE(sceneFromJson(scene, wrap(R"({"id":"0a","name":"L","components":{"Light":{"range":-5}}})"), error));
    const Entity e = scene.find(10);
    REQUIRE(e != kNoEntity);
    const auto& light = scene.registry().get<LightComponent>(e);
    CHECK(light.range == doctest::Approx(0.1f));
    CHECK(light.enabled);
    CHECK(scene.transform(e).scale == glm::vec3(1.0f));  // no Transform in the file: a default one
}

TEST_CASE("saveScene creates folders, replaces the old file, leaves no temporary") {
    const auto dir = std::filesystem::temp_directory_path() / "ae_test_scene";
    std::filesystem::remove_all(dir);
    const auto path = dir / "new folder" / "level.scene.json";
    std::string error;
    REQUIRE_MESSAGE(saveScene(makeDefaultScene(), path, error), error);
    const Scene busy = makeBusyScene();
    REQUIRE_MESSAGE(saveScene(busy, path, error), error);
    Scene loaded;
    REQUIRE_MESSAGE(loadScene(loaded, path, error), error);
    CHECK(sceneToJson(loaded) == sceneToJson(busy));
    int files = 0;
    for ([[maybe_unused]] const auto& entry : std::filesystem::directory_iterator(path.parent_path())) {
        ++files;
    }
    CHECK(files == 1);
    std::filesystem::remove_all(dir);
    CHECK_FALSE(loadScene(loaded, path, error));
}

// --- Single entities (undo, duplicate) --------------------------------------------

TEST_CASE("Deleting an entity and restoring it from text gives the same scene") {
    Scene scene = makeBusyScene();
    const std::string before = sceneToJson(scene);
    const Entity b = scene.info(scene.roots()[0]).children[0];
    const Entity parent = scene.info(b).parent;
    const int index = scene.siblingIndex(b);
    const std::string saved = entityToJson(scene, b, true);
    scene.destroy(b);
    CHECK(sceneToJson(scene) != before);
    REQUIRE(entityFromJson(scene, saved, parent, index, false) != kNoEntity);
    CHECK(sceneToJson(scene) == before);
}

TEST_CASE("Duplicating gives every copy a new id") {
    Scene scene = makeBusyScene();
    const size_t count = scene.size();
    const Entity a = scene.roots()[0];
    const Entity copy = entityFromJson(scene, entityToJson(scene, a, true), kNoEntity, 1, true);
    REQUIRE(copy != kNoEntity);
    CHECK(scene.roots()[1] == copy);
    CHECK(scene.info(copy).id != scene.info(a).id);
    CHECK(scene.size() == count + 3);
}

TEST_CASE("applyEntityJson restores components but not children") {
    Scene scene = makeBusyScene();
    const std::string before = sceneToJson(scene);
    const Entity a = scene.roots()[0];
    const std::string saved = entityToJson(scene, a, false);
    scene.info(a).name = "renamed";
    scene.registry().remove<MeshRendererComponent>(a);
    scene.registry().emplace<SpinComponent>(a);
    REQUIRE(applyEntityJson(scene, a, saved));
    CHECK(sceneToJson(scene) == before);
}

TEST_CASE("Bad entity data adds nothing") {
    Scene scene = makeBusyScene();
    const std::string before = sceneToJson(scene);
    CHECK(entityFromJson(scene, R"({"id":"77","children":[{"id":"78","components":5}]})", kNoEntity, -1, false) ==
          kNoEntity);
    CHECK(sceneToJson(scene) == before);
}
