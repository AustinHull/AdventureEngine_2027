#include "adventure/render/Light.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>

namespace ae {

const char* lightTypeName(LightType type) {
    switch (type) {
        case LightType::Directional: return "Directional";
        case LightType::Point: return "Point";
        case LightType::Spot: return "Spot";
    }
    return "Unknown";
}

Light Light::make(LightType type, const glm::vec3& position) {
    Light light;
    light.type = type;
    light.position = position;
    switch (type) {
        case LightType::Directional:
            light.name = "Directional Light";
            light.color = {1.0f, 0.96f, 0.9f};
            light.intensity = 1.0f;
            light.direction = {-0.45f, -1.0f, -0.35f};
            break;
        case LightType::Point:
            light.name = "Point Light";
            light.color = {1.0f, 0.75f, 0.45f};
            light.intensity = 6.0f;
            light.range = 8.0f;
            break;
        case LightType::Spot:
            light.name = "Spot Light";
            light.color = {0.55f, 0.75f, 1.0f};
            light.intensity = 12.0f;
            light.direction = {0.0f, -1.0f, 0.0f};
            light.range = 12.0f;
            break;
    }
    return light;
}

glm::vec3 Light::unitDirection() const {
    const float len = glm::length(direction);
    return len > 1e-6f ? direction / len : glm::vec3(0, -1, 0);
}

float Light::effectiveRange() const {
    return std::max(range, 0.01f);
}

float Light::outerConeRadians() const {
    return glm::radians(std::clamp(outerConeDegrees, 1.0f, 89.0f));
}

float Light::innerConeRadians() const {
    // Keep inner below outer so the shader's smoothstep never divides by zero.
    return std::min(glm::radians(std::clamp(innerConeDegrees, 0.0f, 89.0f)), outerConeRadians() - 0.001f);
}

namespace {

// Points on a circle (or an arc of one) around `center` in the plane of the
// unit vectors u and v, from angle a0 to a1.
Polyline arc(const glm::vec3& center, const glm::vec3& u, const glm::vec3& v, float radius, float a0, float a1,
             int segments) {
    Polyline points;
    points.reserve(static_cast<size_t>(segments) + 1);
    for (int i = 0; i <= segments; ++i) {
        const float a = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(segments);
        points.push_back(center + (u * std::cos(a) + v * std::sin(a)) * radius);
    }
    return points;
}

// Two unit vectors perpendicular to `axis` and to each other.
void perpendiculars(const glm::vec3& axis, glm::vec3& u, glm::vec3& v) {
    const glm::vec3 helper = std::abs(axis.y) < 0.99f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    u = glm::normalize(glm::cross(axis, helper));
    v = glm::cross(axis, u);
}

}  // namespace

std::vector<Polyline> lightReachOutline(const Light& light, const glm::vec3& eye, int segments) {
    constexpr float kTau = 6.28318531f;
    const glm::vec3 p = light.position;
    const float r = light.effectiveRange();
    std::vector<Polyline> out;

    if (light.type == LightType::Point) {
        out.push_back(arc(p, {1, 0, 0}, {0, 1, 0}, r, 0.0f, kTau, segments));
        out.push_back(arc(p, {1, 0, 0}, {0, 0, 1}, r, 0.0f, kTau, segments));
        out.push_back(arc(p, {0, 1, 0}, {0, 0, 1}, r, 0.0f, kTau, segments));

        // The outline seen from the eye. A line from the eye E touches the
        // sphere at X when X - P is perpendicular to X - E. Those points form
        // a circle around the eye-to-center axis: with D = |P - E| and w the
        // unit vector from P toward E, its center is P + w * r^2 / D and its
        // radius r * sqrt(1 - r^2 / D^2). From inside the sphere there is no
        // outline (every direction hits the sphere).
        const glm::vec3 toEye = eye - p;
        const float d = glm::length(toEye);
        if (d > r * 1.0001f) {
            const glm::vec3 w = toEye / d;
            glm::vec3 u;
            glm::vec3 v;
            perpendiculars(w, u, v);
            const float radius = r * std::sqrt(1.0f - (r * r) / (d * d));
            out.push_back(arc(p + w * (r * r / d), u, v, radius, 0.0f, kTau, segments));
        }
    } else if (light.type == LightType::Spot) {
        const glm::vec3 dir = light.unitDirection();
        const float theta = light.outerConeRadians();
        glm::vec3 u;
        glm::vec3 v;
        perpendiculars(dir, u, v);

        // Rim: where the cone (angle theta) meets the sphere of radius r.
        out.push_back(arc(p + dir * (r * std::cos(theta)), u, v, r * std::sin(theta), 0.0f, kTau, segments));
        // Edge lines from the light to the rim, each exactly r long.
        for (const glm::vec3& side : {u, -u, v, -v}) {
            out.push_back({p, p + (dir * std::cos(theta) + side * std::sin(theta)) * r});
        }
        // The rounded cap: arcs of the range sphere across the cone, in the
        // two planes through the axis. Angle 0 is straight along `dir`.
        const int capSegments = std::max(4, segments / 4);
        out.push_back(arc(p, dir, u, r, -theta, theta, capSegments));
        out.push_back(arc(p, dir, v, r, -theta, theta, capSegments));
    }
    return out;
}

}  // namespace ae
