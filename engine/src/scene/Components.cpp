#include "adventure/scene/Components.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace ae {

glm::mat4 TransformComponent::matrix() const {
    glm::mat4 m = glm::translate(glm::mat4(1.0f), position);
    m = glm::rotate(m, glm::radians(rotation.y), glm::vec3(0, 1, 0));
    m = glm::rotate(m, glm::radians(rotation.x), glm::vec3(1, 0, 0));
    m = glm::rotate(m, glm::radians(rotation.z), glm::vec3(0, 0, 1));
    return glm::scale(m, scale);
}

glm::vec3 TransformComponent::eulerFromRotation(const glm::mat3& m) {
    // matrix() builds R = Ry(y) * Rx(x) * Rz(z). Multiplying that out, the
    // entries we need are (row, column; GLM stores m[column][row]):
    //   r12 = -sin x
    //   r02 =  sin y cos x,   r22 = cos y cos x   -> y = atan2(r02, r22)
    //   r10 =  cos x sin z,   r11 = cos x cos z   -> z = atan2(r10, r11)
    // When cos x is 0 (x = +-90 degrees, "gimbal lock") y and z turn about the
    // same axis, so z is set to 0 and y takes the whole turn.
    const float sx = std::clamp(-m[2][1], -1.0f, 1.0f);
    const float x = std::asin(sx);
    float y = 0.0f;
    float z = 0.0f;
    if (std::abs(sx) < 0.9999f) {
        y = std::atan2(m[2][0], m[2][2]);
        z = std::atan2(m[0][1], m[1][1]);
    } else {
        y = std::atan2(-m[0][2], m[0][0]);
    }
    return glm::degrees(glm::vec3(x, y, z));
}

glm::vec3 TransformComponent::eulerLookingAlong(const glm::vec3& direction) {
    const float len = glm::length(direction);
    if (len < 1e-6f) {
        return glm::vec3(0.0f);
    }
    // -Z after Ry * Rx is (-sin y cos x, sin x, -cos y cos x).
    const glm::vec3 d = direction / len;
    const float x = std::asin(std::clamp(d.y, -1.0f, 1.0f));
    const bool vertical = std::abs(d.x) < 1e-6f && std::abs(d.z) < 1e-6f;
    const float y = vertical ? 0.0f : std::atan2(-d.x, -d.z);
    return glm::degrees(glm::vec3(x, y, 0.0f));
}

TransformComponent TransformComponent::fromMatrix(const glm::mat4& m) {
    TransformComponent t;
    t.position = glm::vec3(m[3]);
    glm::mat3 axes(m);
    for (int i = 0; i < 3; ++i) {
        t.scale[i] = std::max(glm::length(axes[i]), 1e-6f);
        axes[i] /= t.scale[i];
    }
    // A mirrored matrix can't be a rotation: put the mirroring in the scale.
    if (glm::determinant(axes) < 0.0f) {
        t.scale.x = -t.scale.x;
        axes[0] = -axes[0];
    }
    t.rotation = eulerFromRotation(axes);
    return t;
}

LightComponent LightComponent::make(LightType type) {
    const Light light = Light::make(type, {});
    return LightComponent{
        .type = type,
        .enabled = true,
        .color = light.color,
        .intensity = light.intensity,
        .range = light.range,
        .innerConeDegrees = light.innerConeDegrees,
        .outerConeDegrees = light.outerConeDegrees,
    };
}

Light LightComponent::toLight(const glm::mat4& world) const {
    Light light;
    light.type = type;
    light.enabled = enabled;
    light.color = color;
    light.intensity = intensity;
    light.position = glm::vec3(world[3]);
    light.direction = -glm::vec3(world[2]);
    light.range = range;
    light.innerConeDegrees = innerConeDegrees;
    light.outerConeDegrees = outerConeDegrees;
    return light;
}

}  // namespace ae
