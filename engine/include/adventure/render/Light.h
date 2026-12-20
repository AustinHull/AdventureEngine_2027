#pragma once

#include <glm/vec3.hpp>

#include <vector>

#include <cstdint>
#include <string>

namespace ae {

// The three classic real-time light types. The numbers are what the shader
// sees (see GpuLight in MeshPass.cpp and mesh.frag), so don't reorder them.
enum class LightType : uint32_t {
    Directional = 0,  // a "sun": parallel rays from one direction, lights everything equally
    Point = 1,        // a bulb: shines in all directions from a position, fading with distance
    Spot = 2,         // a flashlight: a point light limited to a cone around a direction
};

const char* lightTypeName(LightType type);

// One light in the scene. Which fields matter depends on the type:
//
//   field        Directional      Point   Spot
//   position     editor icon only   yes    yes
//   direction    yes                 -      yes
//   range        -                  yes    yes
//   cone angles  -                   -      yes
//
// A directional light has no position (it's infinitely far away), but the
// editor still needs somewhere to draw its icon, so it uses `position`.
struct Light {
    std::string name = "Light";
    LightType type = LightType::Point;
    bool enabled = true;
    glm::vec3 color{1.0f};
    float intensity = 1.0f;            // multiplies color; point/spot lights need more (see falloff)
    glm::vec3 position{0.0f, 3.0f, 0.0f};
    glm::vec3 direction{0.0f, -1.0f, 0.0f};  // the way the light travels; needn't be normalized
    float range = 10.0f;               // point/spot: distance at which the light reaches zero
    float innerConeDegrees = 20.0f;    // spot: full brightness inside this half-angle
    float outerConeDegrees = 30.0f;    // spot: fades to zero at this half-angle

    // A light with sensible defaults for its type, placed at `position`.
    static Light make(LightType type, const glm::vec3& position);
    bool operator==(const Light&) const = default;

    // The values the renderer actually uses, after clamping. The editor's
    // outlines use these too, so they always match what's lit.
    glm::vec3 unitDirection() const;     // normalized; straight down if direction is zero
    float effectiveRange() const;        // at least 0.01
    float outerConeRadians() const;      // 1..89 degrees
    float innerConeRadians() const;      // 0..89 degrees, and a little below outer
};

// A connected run of 3D points; consecutive points are joined by lines.
using Polyline = std::vector<glm::vec3>;

// The edge of the space a point or spot light reaches, as 3D polylines for
// the editor to draw. Directional lights reach everywhere and return nothing.
//
// Point light: the sphere of radius `range` (the shader's falloff is exactly
// zero there), drawn as three circles through its center plus its outline as
// seen from `eye`. The outline is the circle where lines from the eye just
// touch the sphere, which is what makes a sphere look like a sphere; the
// three center circles alone look smaller than the sphere from up close.
//
// Spot light: the shader cuts the light off at the outer cone angle and at
// distance `range` from the light (straight-line distance, not along the
// axis). So the lit space is a cone with a rounded end: four edge lines of
// length `range`, the rim circle where the cone meets that sphere, and two
// arcs across the rounded cap.
std::vector<Polyline> lightReachOutline(const Light& light, const glm::vec3& eye, int segments = 48);

}  // namespace ae
