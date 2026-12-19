#include <adventure/core/Input.h>
#include <adventure/scene/FlyCamera.h>

#include <SDL3/SDL_events.h>
#include <doctest/doctest.h>
#include <glm/geometric.hpp>
#include <glm/vec4.hpp>

using namespace ae;

TEST_CASE("FlyCamera looks down -Z at yaw -90, pitch 0") {
    FlyCamera camera;
    camera.yaw = -90.0f;
    camera.pitch = 0.0f;
    const glm::vec3 f = camera.forward();
    CHECK(f.x == doctest::Approx(0.0f).epsilon(1e-5));
    CHECK(f.y == doctest::Approx(0.0f).epsilon(1e-5));
    CHECK(f.z == doctest::Approx(-1.0f));
}

TEST_CASE("FlyCamera never pitches past straight up or down") {
    FlyCamera camera;
    FlyCameraInput input;
    input.lookDelta = {0.0f, -100000.0f};  // a huge upward mouse move
    camera.update(0.016f, input);
    CHECK(camera.pitch == doctest::Approx(89.0f));
    input.lookDelta = {0.0f, 100000.0f};
    camera.update(0.016f, input);
    CHECK(camera.pitch == doctest::Approx(-89.0f));
}

TEST_CASE("FlyCamera moves along where it looks") {
    FlyCamera camera;
    camera.position = glm::vec3(0.0f);
    camera.yaw = -90.0f;
    camera.pitch = 0.0f;
    camera.moveSpeed = 2.0f;
    FlyCameraInput input;
    input.move = {0.0f, 0.0f, 1.0f};  // forward
    camera.update(1.0f, input);
    CHECK(camera.position.z == doctest::Approx(-2.0f));
    input.fast = true;
    camera.update(1.0f, input);
    CHECK(camera.position.z == doctest::Approx(-10.0f));  // 4x faster
}

TEST_CASE("Stick look turns at a rate, mouse look by distance") {
    FlyCamera camera;
    camera.yaw = 0.0f;
    camera.stickLookSpeed = 90.0f;
    FlyCameraInput input;
    input.lookRate = {1.0f, 0.0f};  // full right
    camera.update(0.5f, input);     // half a second
    CHECK(camera.yaw == doctest::Approx(45.0f));
}

TEST_CASE("Projection flips Y for Vulkan and maps depth to 0..1") {
    FlyCamera camera;
    const glm::mat4 proj = camera.projection(16.0f / 9.0f);
    CHECK(proj[1][1] < 0.0f);
    const glm::vec4 nearPoint = proj * glm::vec4(0.0f, 0.0f, -camera.nearPlane, 1.0f);
    const glm::vec4 farPoint = proj * glm::vec4(0.0f, 0.0f, -camera.farPlane, 1.0f);
    CHECK(nearPoint.z / nearPoint.w == doctest::Approx(0.0f).epsilon(1e-4));
    CHECK(farPoint.z / farPoint.w == doctest::Approx(1.0f).epsilon(1e-4));
}

TEST_CASE("readFlyCameraInput maps WASD/QE and respects disabled sources") {
    Input input;
    SDL_Event e{};
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.scancode = SDL_SCANCODE_W;
    input.handleEvent(e);
    e.key.scancode = SDL_SCANCODE_Q;
    input.handleEvent(e);

    const FlyCameraInput all = readFlyCameraInput(input);
    CHECK(all.move.z == 1.0f);   // forward
    CHECK(all.move.y == -1.0f);  // down

    const FlyCameraInput none = readFlyCameraInput(input, {.keyboard = false, .mouse = false, .gamepad = false});
    CHECK(none.move.z == 0.0f);
}
