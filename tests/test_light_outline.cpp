// Checks that the editor's light outlines (lightReachOutline) trace exactly
// where the shader's light falls to zero. The two functions below are the
// shader's formulas from shaders/mesh.frag, reproduced on the CPU.
#include <adventure/render/Light.h>

#include <doctest/doctest.h>
#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>

using namespace ae;

namespace {

float distanceFalloff(float d, float range) {
    const float ratio = d / range;
    const float window = std::clamp(1.0f - ratio * ratio * ratio * ratio, 0.0f, 1.0f);
    return window * window / (d * d + 1.0f);
}

float smoothstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// How much of a point or spot light reaches world position x (mesh.frag, minus N·L).
float lightAt(const Light& light, const glm::vec3& x) {
    const glm::vec3 toLight = light.position - x;
    const float d = glm::length(toLight);
    float strength = distanceFalloff(d, light.effectiveRange());
    if (light.type == LightType::Spot) {
        const float cosAngle = glm::dot(-toLight / d, light.unitDirection());
        strength *= smoothstep(std::cos(light.outerConeRadians()), std::cos(light.innerConeRadians()), cosAngle);
    }
    return strength;
}

Light spotLight() {
    Light light = Light::make(LightType::Spot, {1.0f, 4.0f, -2.0f});
    light.direction = {0.3f, -1.0f, 0.2f};  // not axis-aligned, not normalized
    light.range = 12.0f;
    light.innerConeDegrees = 20.0f;
    light.outerConeDegrees = 30.0f;
    return light;
}

}  // namespace

TEST_CASE("Spot outline: every point is within range, the far ends exactly at it") {
    const Light light = spotLight();
    const float r = light.effectiveRange();
    const auto lines = lightReachOutline(light, {0, 2, 6});
    REQUIRE(lines.size() == 7);  // rim, 4 edges, 2 cap arcs
    for (const Polyline& line : lines) {
        for (const glm::vec3& x : line) {
            CHECK(glm::length(x - light.position) <= doctest::Approx(r).epsilon(1e-4));
        }
    }
    // The rim (0) and cap arcs (5, 6) lie on the range sphere; edges end on it.
    for (size_t i : {size_t(0), size_t(5), size_t(6)}) {
        for (const glm::vec3& x : lines[i]) {
            CHECK(glm::length(x - light.position) == doctest::Approx(r).epsilon(1e-4));
        }
    }
    for (size_t i = 1; i <= 4; ++i) {
        CHECK(glm::length(lines[i].back() - light.position) == doctest::Approx(r).epsilon(1e-4));
    }
}

TEST_CASE("Spot outline: the rim and edges sit at the outer cone angle") {
    const Light light = spotLight();
    const glm::vec3 dir = light.unitDirection();
    const auto lines = lightReachOutline(light, {0, 2, 6});
    auto angleOf = [&](const glm::vec3& x) {
        return std::acos(std::clamp(glm::dot(glm::normalize(x - light.position), dir), -1.0f, 1.0f));
    };
    for (const glm::vec3& x : lines[0]) {
        CHECK(angleOf(x) == doctest::Approx(light.outerConeRadians()).epsilon(1e-3));
    }
    for (size_t i = 1; i <= 4; ++i) {
        CHECK(angleOf(lines[i].back()) == doctest::Approx(light.outerConeRadians()).epsilon(1e-3));
    }
    // The cap arcs run from the outer angle on one side, through the axis, to the other.
    for (size_t i : {size_t(5), size_t(6)}) {
        CHECK(angleOf(lines[i].front()) == doctest::Approx(light.outerConeRadians()).epsilon(1e-3));
        CHECK(angleOf(lines[i][lines[i].size() / 2]) == doctest::Approx(0.0f).epsilon(1e-3));
    }
}

TEST_CASE("Spot outline: no light on the outline, some just inside it") {
    const Light light = spotLight();
    for (const Polyline& line : lightReachOutline(light, {0, 2, 6})) {
        for (const glm::vec3& x : line) {
            if (glm::length(x - light.position) < 1e-3f) {
                continue;  // the apex, where the edge lines start
            }
            CHECK(lightAt(light, x) == doctest::Approx(0.0f).epsilon(1e-6));
            // Pull the point 2% toward the cone's axis at 98% of the distance: lit.
            const glm::vec3 dir = light.unitDirection();
            const glm::vec3 rel = x - light.position;
            const glm::vec3 axial = dir * glm::dot(rel, dir);
            const glm::vec3 inside = light.position + (axial + (rel - axial) * 0.5f) * 0.98f;
            CHECK(lightAt(light, inside) > 0.0f);
        }
    }
}

TEST_CASE("Spot outline uses the same clamped angle as the renderer") {
    Light light = spotLight();
    light.outerConeDegrees = 120.0f;  // the renderer clamps to 89
    const auto lines = lightReachOutline(light, {0, 2, 6});
    const glm::vec3 x = lines[0].front();
    const float angle = std::acos(glm::dot(glm::normalize(x - light.position), light.unitDirection()));
    CHECK(glm::degrees(angle) == doctest::Approx(89.0f).epsilon(1e-3));
}

TEST_CASE("Point outline: three circles on the range sphere, plus the outline seen from the eye") {
    const Light light = Light::make(LightType::Point, {-2.0f, 1.8f, 2.0f});
    const float r = light.effectiveRange();
    const glm::vec3 eye(5.0f, 3.0f, 9.0f);
    REQUIRE(glm::length(eye - light.position) > r);
    const auto lines = lightReachOutline(light, eye);
    REQUIRE(lines.size() == 4);
    for (const Polyline& line : lines) {
        for (const glm::vec3& x : line) {
            CHECK(glm::length(x - light.position) == doctest::Approx(r).epsilon(1e-4));
            CHECK(lightAt(light, x) == doctest::Approx(0.0f).epsilon(1e-6));
            CHECK(lightAt(light, light.position + (x - light.position) * 0.98f) > 0.0f);
        }
    }
    // The outline is where sight lines just touch the sphere: there, the
    // direction from the center is perpendicular to the direction from the eye.
    for (const glm::vec3& x : lines[3]) {
        const glm::vec3 fromCenter = glm::normalize(x - light.position);
        const glm::vec3 fromEye = glm::normalize(x - eye);
        CHECK(glm::dot(fromCenter, fromEye) == doctest::Approx(0.0f).epsilon(1e-4));
    }
}

TEST_CASE("Point outline from inside the sphere has no eye outline") {
    const Light light = Light::make(LightType::Point, {0, 0, 0});
    CHECK(lightReachOutline(light, {1.0f, 0.0f, 0.0f}).size() == 3);
}

TEST_CASE("Directional lights reach everywhere, so they have no outline") {
    CHECK(lightReachOutline(Light::make(LightType::Directional, {}), {0, 0, 5}).empty());
}
