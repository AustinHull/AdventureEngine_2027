#include "adventure/scene/ComponentRegistry.h"

#include <algorithm>

namespace ae {
namespace {

// &Component::member -> a function returning a pointer to it, and accessors
// for enum members.
template <typename T>
struct MemberOf;
template <typename C, typename M>
struct MemberOf<M C::*> {
    using Class = C;
    using Type = M;
};

template <auto Member>
void* ptr(void* component) {
    return &(static_cast<typename MemberOf<decltype(Member)>::Class*>(component)->*Member);
}
template <auto Member>
int getEnum(const void* component) {
    return static_cast<int>(static_cast<const typename MemberOf<decltype(Member)>::Class*>(component)->*Member);
}
template <auto Member>
void setEnum(void* component, int value) {
    static_cast<typename MemberOf<decltype(Member)>::Class*>(component)->*Member =
        static_cast<typename MemberOf<decltype(Member)>::Type>(value);
}

template <typename T>
ComponentInfo describe(const char* key, const char* label, std::span<const FieldInfo> fields, bool removable = true) {
    return ComponentInfo{
        .key = key,
        .label = label,
        .fields = fields,
        .removable = removable,
        .get = [](entt::registry& r, Entity e) -> void* { return r.try_get<T>(e); },
        .add = [](entt::registry& r, Entity e) -> void* { return &r.emplace_or_replace<T>(e); },
        .remove = [](entt::registry& r, Entity e) { r.remove<T>(e); },
    };
}

const CameraComponent& camera(const void* c) {
    return *static_cast<const CameraComponent*>(c);
}
const LightComponent& light(const void* c) {
    return *static_cast<const LightComponent*>(c);
}

// --- Transform ---

const FieldInfo kTransform[] = {
    {.key = "position", .label = "Position", .type = FieldType::Vec3, .get = ptr<&TransformComponent::position>},
    {.key = "rotation", .label = "Rotation", .type = FieldType::Vec3, .get = ptr<&TransformComponent::rotation>,
     .speed = 0.5f, .format = "%.1f", .tooltip = "Degrees around X, Y and Z"},
    {.key = "scale", .label = "Scale", .type = FieldType::Vec3, .get = ptr<&TransformComponent::scale>, .speed = 0.01f},
};

// --- Mesh Renderer ---

constexpr const char* kMeshes[] = {"Cube", "Plane", "Model"};
const FieldInfo kMeshRenderer[] = {
    {.key = "mesh", .label = "Mesh", .type = FieldType::Enum, .get = nullptr, .options = kMeshes,
     .getEnum = getEnum<&MeshRendererComponent::mesh>, .setEnum = setEnum<&MeshRendererComponent::mesh>},
    {.key = "model", .label = "Model", .type = FieldType::Asset, .get = ptr<&MeshRendererComponent::model>,
     .asset = AssetType::Model,
     .visible = [](const void* c) { return static_cast<const MeshRendererComponent*>(c)->mesh == MeshShape::Model; }},
    {.key = "texture", .label = "Texture", .type = FieldType::Asset, .get = ptr<&MeshRendererComponent::texture>,
     .tooltip = "Used instead of a model's own textures. None: keep them (plain white for Cube and Plane)."},
    {.key = "tint", .label = "Tint", .type = FieldType::Color4, .get = ptr<&MeshRendererComponent::tint>},
    {.key = "tiling", .label = "Tiling", .type = FieldType::Vec2, .get = ptr<&MeshRendererComponent::tiling>,
     .format = "%.2f", .tooltip = "How many times the texture repeats across the mesh"},
};

// --- Sprite Renderer ---

const FieldInfo kSpriteRenderer[] = {
    {.key = "texture", .label = "Texture", .type = FieldType::Asset, .get = ptr<&SpriteRendererComponent::texture>},
    {.key = "color", .label = "Color", .type = FieldType::Color4, .get = ptr<&SpriteRendererComponent::color>},
    {.key = "size", .label = "Size", .type = FieldType::Vec2, .get = ptr<&SpriteRendererComponent::size>,
     .speed = 0.01f, .min = 0.001f, .max = 10000.0f, .format = "%.2f"},
    {.key = "order", .label = "Order", .type = FieldType::Int, .get = ptr<&SpriteRendererComponent::order>,
     .speed = 0.1f, .tooltip = "Higher draws on top. Sprites with the same order sort by distance."},
    {.key = "pixelArt", .label = "Pixel art", .type = FieldType::Bool, .get = ptr<&SpriteRendererComponent::pixelArt>,
     .tooltip = "Keep pixels sharp instead of smoothing them"},
};

// --- Camera ---

constexpr const char* kProjections[] = {"Perspective", "Orthographic"};
const FieldInfo kCamera[] = {
    {.key = "projection", .label = "Projection", .type = FieldType::Enum, .get = nullptr, .options = kProjections,
     .getEnum = getEnum<&CameraComponent::projection>, .setEnum = setEnum<&CameraComponent::projection>},
    {.key = "fovY", .label = "Field of view", .type = FieldType::Float, .get = ptr<&CameraComponent::fovY>,
     .speed = 0.2f, .min = 1.0f, .max = 179.0f, .format = "%.1f deg",
     .visible = [](const void* c) { return camera(c).projection == CameraProjection::Perspective; }},
    {.key = "orthoHeight", .label = "Height", .type = FieldType::Float, .get = ptr<&CameraComponent::orthoHeight>,
     .min = 0.01f, .max = 10000.0f, .format = "%.2f", .tooltip = "World units from the top of the screen to the bottom",
     .visible = [](const void* c) { return camera(c).projection == CameraProjection::Orthographic; }},
    {.key = "near", .label = "Near", .type = FieldType::Float, .get = ptr<&CameraComponent::nearPlane>,
     .speed = 0.01f, .min = 0.001f, .max = 1000.0f},
    {.key = "far", .label = "Far", .type = FieldType::Float, .get = ptr<&CameraComponent::farPlane>, .speed = 1.0f,
     .min = 0.01f, .max = 100000.0f, .format = "%.1f"},
    {.key = "primary", .label = "Primary", .type = FieldType::Bool, .get = ptr<&CameraComponent::primary>,
     .tooltip = "The runtime looks through the first primary camera"},
};

// --- Light ---

constexpr const char* kLightTypes[] = {"Directional", "Point", "Spot"};
const FieldInfo kLight[] = {
    {.key = "type", .label = "Type", .type = FieldType::Enum, .get = nullptr,
     .tooltip = "Directional: parallel light, like the sun\nPoint: shines every way, like a bulb\n"
                "Spot: shines in a cone, like a flashlight\nDirectional and spot lights shine along the entity's -Z.",
     .options = kLightTypes, .getEnum = getEnum<&LightComponent::type>, .setEnum = setEnum<&LightComponent::type>,
     // Keep the color, but take the new type's brightness and range: a sun's
     // intensity of 1 is far too dim for a bulb, which fades with distance.
     .changed =
         [](void* c) {
             auto& l = *static_cast<LightComponent*>(c);
             LightComponent fresh = LightComponent::make(l.type);
             fresh.color = l.color;
             fresh.enabled = l.enabled;
             l = fresh;
         }},
    {.key = "enabled", .label = "Enabled", .type = FieldType::Bool, .get = ptr<&LightComponent::enabled>},
    {.key = "color", .label = "Color", .type = FieldType::Color3, .get = ptr<&LightComponent::color>},
    {.key = "intensity", .label = "Intensity", .type = FieldType::Float, .get = ptr<&LightComponent::intensity>,
     .min = 0.0f, .max = 1000.0f, .format = "%.2f"},
    {.key = "range", .label = "Range", .type = FieldType::Float, .get = ptr<&LightComponent::range>, .min = 0.1f,
     .max = 1000.0f, .format = "%.1f", .tooltip = "The light fades to nothing at this distance",
     .visible = [](const void* c) { return light(c).type != LightType::Directional; }},
    {.key = "innerCone", .label = "Inner angle", .type = FieldType::Float,
     .get = ptr<&LightComponent::innerConeDegrees>, .speed = 0.2f, .min = 0.0f, .max = 89.0f, .format = "%.1f deg",
     .tooltip = "Full brightness inside this angle from the center of the cone",
     .visible = [](const void* c) { return light(c).type == LightType::Spot; },
     .changed =
         [](void* c) {
             auto& l = *static_cast<LightComponent*>(c);
             l.outerConeDegrees = std::max(l.outerConeDegrees, l.innerConeDegrees);
         }},
    {.key = "outerCone", .label = "Outer angle", .type = FieldType::Float,
     .get = ptr<&LightComponent::outerConeDegrees>, .speed = 0.2f, .min = 1.0f, .max = 89.0f, .format = "%.1f deg",
     .tooltip = "The light fades out between the inner and outer angles",
     .visible = [](const void* c) { return light(c).type == LightType::Spot; },
     .changed =
         [](void* c) {
             auto& l = *static_cast<LightComponent*>(c);
             l.innerConeDegrees = std::min(l.innerConeDegrees, l.outerConeDegrees);
         }},
};

// --- Spin ---

const FieldInfo kSpin[] = {
    {.key = "degreesPerSecond", .label = "Speed", .type = FieldType::Float, .get = ptr<&SpinComponent::degreesPerSecond>,
     .speed = 0.5f, .min = -3600.0f, .max = 3600.0f, .format = "%.0f deg/s", .tooltip = "Turns while playing"},
};

}  // namespace

std::span<const ComponentInfo> componentRegistry() {
    static const ComponentInfo kComponents[] = {
        describe<TransformComponent>("Transform", "Transform", kTransform, /*removable=*/false),
        describe<MeshRendererComponent>("MeshRenderer", "Mesh Renderer", kMeshRenderer),
        describe<SpriteRendererComponent>("SpriteRenderer", "Sprite Renderer", kSpriteRenderer),
        describe<CameraComponent>("Camera", "Camera", kCamera),
        describe<LightComponent>("Light", "Light", kLight),
        describe<SpinComponent>("Spin", "Spin", kSpin),
    };
    return kComponents;
}

const ComponentInfo* findComponent(std::string_view key) {
    for (const ComponentInfo& c : componentRegistry()) {
        if (key == c.key) {
            return &c;
        }
    }
    return nullptr;
}

}  // namespace ae
