// Settings files, undo/redo, editor camera controls and gizmo rotation maths.
#include <adventure/core/IniFile.h>
#include <adventure/core/Project.h>
#include <adventure/core/UndoStack.h>
#include <adventure/scene/Components.h>
#include <adventure/scene/FlyCamera.h>

#include <doctest/doctest.h>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <memory>
#include <string>

using namespace ae;

// --- IniFile ------------------------------------------------------------------

TEST_CASE("IniFile reads sections, keys, comments and types") {
    IniFile ini;
    std::string error;
    REQUIRE(ini.parse("# comment\ntop = 1\n[camera]\n  fly_speed = 4.5 \n; another\ninvert_y = yes\n"
                      "[gizmo]\nsnap=false\nname = Gem Arena\n",
                      error));
    CHECK(ini.getInt("", "top", 0) == 1);
    CHECK(ini.getFloat("camera", "fly_speed", 0.0f) == doctest::Approx(4.5f));
    CHECK(ini.getBool("camera", "invert_y", false));
    CHECK_FALSE(ini.getBool("gizmo", "snap", true));
    CHECK(ini.get("gizmo", "name") == "Gem Arena");  // spaces inside values are kept
    CHECK(ini.getFloat("camera", "missing", 7.0f) == 7.0f);
    CHECK(ini.getInt("gizmo", "name", -1) == -1);  // not a number: the default
    CHECK_FALSE(ini.has("camera", "snap"));
}

TEST_CASE("IniFile reports malformed lines") {
    IniFile ini;
    std::string error;
    CHECK_FALSE(ini.parse("[ok]\nthis line has no equals sign\n", error));
    CHECK(error.find("line 2") != std::string::npos);
    CHECK_FALSE(ini.parse("[unclosed\n", error));
}

TEST_CASE("IniFile writes what it reads, in order") {
    IniFile ini;
    ini.setFloat("camera", "fly_speed", 2.5f);
    ini.setBool("camera", "invert_y", true);
    ini.setInt("interface", "undo_limit", 300);
    ini.set("camera", "fly_speed", "3");  // overwrite keeps its place
    const std::string text = ini.toString();
    CHECK(text == "[camera]\nfly_speed = 3\ninvert_y = true\n\n[interface]\nundo_limit = 300\n");
    IniFile again;
    std::string error;
    REQUIRE(again.parse(text, error));
    CHECK(again.getInt("interface", "undo_limit", 0) == 300);
}

// --- ProjectSettings ----------------------------------------------------------

TEST_CASE("The sample projects' settings load") {
    ProjectSettings sandbox;
    ProjectSettings arena;
    std::string error;
    REQUIRE(sandbox.load(std::string(AE_SAMPLES_DIR) + "/Sandbox", error));
    REQUIRE(arena.load(std::string(AE_SAMPLES_DIR) + "/GemArena", error));
    CHECK(sandbox.game == "scene");
    CHECK(sandbox.scene == "scenes/main.scene.json");
    CHECK(arena.game == "gem-arena");
    CHECK(arena.name == "Gem Arena");
    CHECK(arena.fixedTimestep() == doctest::Approx(1.0 / 60.0));
}

TEST_CASE("ProjectSettings save and load round-trip; a missing file means defaults") {
    const auto dir = std::filesystem::temp_directory_path() / "ae_test_project";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    ProjectSettings defaults;
    std::string error;
    CHECK(defaults.load(dir, error));  // no project.ini yet
    CHECK(defaults.name == "Untitled");

    ProjectSettings settings;
    settings.name = "My Game";
    settings.game = "gem-arena";
    settings.windowWidth = 800;
    settings.fixedUpdateHz = 120;
    REQUIRE(settings.save(dir));
    ProjectSettings loaded;
    REQUIRE(loaded.load(dir, error));
    CHECK(loaded.name == "My Game");
    CHECK(loaded.game == "gem-arena");
    CHECK(loaded.windowWidth == 800);
    CHECK(loaded.fixedTimestep() == doctest::Approx(1.0 / 120.0));
    std::filesystem::remove_all(dir);
}

TEST_CASE("ProjectSettings clamps silly update rates") {
    ProjectSettings s;
    s.fixedUpdateHz = 0;
    CHECK(s.fixedTimestep() == doctest::Approx(0.1));  // 10 Hz minimum
    s.fixedUpdateHz = 100000;
    CHECK(s.fixedTimestep() == doctest::Approx(0.001));
}

// --- UndoStack ----------------------------------------------------------------

namespace {
// A value and a stack that records changes to it, like the editor does.
struct Counter {
    int value = 0;
    UndoStack stack;
    void set(int v, const std::string& what = "set") {
        const int before = value;
        value = v;
        stack.push(std::make_unique<ValueCommand<int>>(what, before, v, [this](const int& x) { value = x; }));
    }
};
}  // namespace

TEST_CASE("Undo and redo step through recorded changes") {
    Counter c;
    c.set(1, "one");
    c.set(2, "two");
    c.set(3, "three");
    CHECK(c.stack.undoDescription() == "three");
    c.stack.undo();
    CHECK(c.value == 2);
    c.stack.undo();
    CHECK(c.value == 1);
    CHECK(c.stack.redoDescription() == "two");
    c.stack.redo();
    CHECK(c.value == 2);
    c.stack.undo();
    c.stack.undo();
    CHECK(c.value == 0);
    CHECK_FALSE(c.stack.canUndo());
    c.stack.undo();  // nothing left: no effect
    CHECK(c.value == 0);
}

TEST_CASE("A new change after undoing discards the undone ones") {
    Counter c;
    c.set(1);
    c.set(2);
    c.stack.undo();  // back to 1, "2" can be redone
    c.set(5);        // a different future
    CHECK_FALSE(c.stack.canRedo());
    CHECK(c.stack.commands().size() == 2);
    c.stack.undo();
    CHECK(c.value == 1);
}

TEST_CASE("jumpTo moves through history in either direction") {
    Counter c;
    for (int i = 1; i <= 5; ++i) {
        c.set(i * 10);
    }
    c.stack.jumpTo(2);
    CHECK(c.value == 20);
    c.stack.jumpTo(5);
    CHECK(c.value == 50);
    c.stack.jumpTo(0);
    CHECK(c.value == 0);
}

TEST_CASE("The undo limit forgets the oldest steps") {
    Counter c;
    c.stack.setLimit(3);
    for (int i = 1; i <= 5; ++i) {
        c.set(i);
    }
    CHECK(c.stack.commands().size() == 3);
    while (c.stack.canUndo()) {
        c.stack.undo();
    }
    CHECK(c.value == 2);  // steps 1 and 2 were forgotten: can't go back past "2"
}

TEST_CASE("FunctionCommand runs its undo and redo functions") {
    std::vector<int> list{1, 2, 3};
    UndoStack stack;
    list.push_back(4);
    stack.push(std::make_unique<FunctionCommand>("add 4", [&] { list.pop_back(); }, [&] { list.push_back(4); }));
    stack.undo();
    CHECK(list.size() == 3);
    stack.redo();
    CHECK(list.back() == 4);
}

// --- Editor camera ------------------------------------------------------------

TEST_CASE("FlyCamera::lookAt faces the target") {
    FlyCamera camera;
    camera.position = {3.0f, 4.0f, -2.0f};
    const glm::vec3 target(-1.0f, 0.5f, 5.0f);
    camera.lookAt(target);
    const glm::vec3 expected = glm::normalize(target - camera.position);
    CHECK(glm::dot(camera.forward(), expected) == doctest::Approx(1.0f).epsilon(1e-4));
}

TEST_CASE("FlyCamera::orbit keeps the distance and keeps facing the pivot") {
    FlyCamera camera;
    camera.position = {0.0f, 2.0f, 6.0f};
    const glm::vec3 pivot(1.0f, 0.5f, 0.0f);
    const float distance = glm::length(camera.position - pivot);
    camera.orbit(pivot, 40.0f, -15.0f);
    CHECK(glm::length(camera.position - pivot) == doctest::Approx(distance));
    CHECK(glm::dot(camera.forward(), glm::normalize(pivot - camera.position)) == doctest::Approx(1.0f).epsilon(1e-4));
    camera.orbit(pivot, 0.0f, 500.0f);  // can't go over the top
    CHECK(camera.pitch >= -89.0f);
    CHECK(camera.pitch <= 89.0f);
}

TEST_CASE("FlyCamera::pan slides without turning; dolly moves along the view") {
    FlyCamera camera;
    const float yaw = camera.yaw;
    const glm::vec3 start = camera.position;
    camera.pan(2.0f, 1.0f);
    CHECK(camera.yaw == yaw);
    CHECK(glm::dot(camera.position - start, camera.right()) == doctest::Approx(2.0f));
    CHECK(glm::dot(camera.position - start, camera.up()) == doctest::Approx(1.0f));
    const glm::vec3 before = camera.position;
    camera.dolly(3.0f);
    CHECK(glm::length(camera.position - before) == doctest::Approx(3.0f));
}

TEST_CASE("FlyCamera::frame fits a sphere in the vertical field of view") {
    FlyCamera camera;
    camera.fovY = 60.0f;
    camera.frame({0.0f, 1.0f, 0.0f}, 2.0f);
    // sin(30 deg) = radius / distance, so distance = 4.
    CHECK(glm::length(camera.position - glm::vec3(0.0f, 1.0f, 0.0f)) == doctest::Approx(4.0f));
}

// --- Gizmo rotation maths -----------------------------------------------------

TEST_CASE("eulerFromRotation inverts the transform's rotation order") {
    for (const glm::vec3 angles : {glm::vec3(0.0f), glm::vec3(30.0f, 45.0f, 60.0f), glm::vec3(-70.0f, 170.0f, -20.0f),
                                   glm::vec3(10.0f, -120.0f, 135.0f), glm::vec3(85.0f, 5.0f, -90.0f)}) {
        TransformComponent obj;
        obj.rotation = angles;
        const glm::mat3 r(obj.matrix());
        const glm::vec3 back = TransformComponent::eulerFromRotation(r);
        // Different angles can give the same rotation, so compare rotations.
        TransformComponent again;
        again.rotation = back;
        const glm::mat3 r2(again.matrix());
        for (int c = 0; c < 3; ++c) {
            for (int row = 0; row < 3; ++row) {
                CHECK(r2[c][row] == doctest::Approx(r[c][row]).epsilon(1e-4));
            }
        }
        if (std::abs(angles.x) < 89.0f) {
            CHECK(back.x == doctest::Approx(angles.x).epsilon(1e-3));  // and away from gimbal lock, the same numbers
            CHECK(back.y == doctest::Approx(angles.y).epsilon(1e-3));
            CHECK(back.z == doctest::Approx(angles.z).epsilon(1e-3));
        }
    }
}

TEST_CASE("eulerFromRotation handles gimbal lock (x = 90 degrees)") {
    TransformComponent obj;
    obj.rotation = {90.0f, 30.0f, 20.0f};
    const glm::mat3 r(obj.matrix());
    TransformComponent again;
    again.rotation = TransformComponent::eulerFromRotation(r);
    const glm::mat3 r2(again.matrix());
    for (int c = 0; c < 3; ++c) {
        for (int row = 0; row < 3; ++row) {
            CHECK(r2[c][row] == doctest::Approx(r[c][row]).epsilon(1e-3));
        }
    }
}

TEST_CASE("Unsaved changes: undoing back to the saved point counts as saved") {
    Counter c;
    CHECK_FALSE(c.stack.isModified());
    c.set(1);
    CHECK(c.stack.isModified());
    c.stack.markSaved();
    CHECK_FALSE(c.stack.isModified());
    c.set(2);
    CHECK(c.stack.isModified());
    c.stack.undo();
    CHECK_FALSE(c.stack.isModified());
    c.stack.undo();  // now before the save
    CHECK(c.stack.isModified());
    c.set(9);  // the saved state can't be reached any more
    CHECK(c.stack.isModified());
    c.stack.undo();
    CHECK(c.stack.isModified());
}

TEST_CASE("Unsaved changes survive the undo limit") {
    Counter c;
    c.stack.setLimit(3);
    c.set(1);
    c.stack.markSaved();
    c.set(2);
    c.set(3);
    c.set(4);  // forgets step 1; the saved state is now the oldest one
    c.stack.jumpTo(0);
    CHECK_FALSE(c.stack.isModified());
    c.stack.jumpTo(3);
    c.set(5);  // now the saved state itself is out of reach
    c.stack.jumpTo(0);
    CHECK(c.stack.isModified());
}
