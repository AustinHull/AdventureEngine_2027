#include "adventure/render/Light.h"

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

}  // namespace ae
