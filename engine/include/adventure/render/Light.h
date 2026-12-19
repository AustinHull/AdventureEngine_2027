#pragma once

#include <glm/vec3.hpp>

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
};

}  // namespace ae
