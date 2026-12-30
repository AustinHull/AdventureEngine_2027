#pragma once

#include "adventure/scene/Scene.h"

#include <span>
#include <string_view>

namespace ae {

// Reflection for components: a table saying which components exist and what
// fields they have. C++20 can't list a struct's members, so each component is
// described once, in ComponentRegistry.cpp. Everything generic reads the
// table: the Inspector draws its widgets from it, and scene files, undo and
// play-mode snapshots save and load with it.

enum class FieldType {
    Bool,     // bool
    Int,      // int
    Float,    // float
    Vec2,     // glm::vec2
    Vec3,     // glm::vec3
    Color3,   // glm::vec3
    Color4,   // glm::vec4
    Asset,    // AssetRef, of the type in FieldInfo::asset
    Enum,     // an enum; read and written through getEnum / setEnum
};

struct FieldInfo {
    const char* key;    // its name in scene files; never change one that's shipped
    const char* label;  // its name in the Inspector
    FieldType type;
    void* (*get)(void* component);  // pointer to the member, of the type above

    float speed = 0.05f;  // how fast dragging changes it
    float min = 0.0f;     // limits, enforced in the Inspector and on load; none if min == max
    float max = 0.0f;
    const char* format = "%.3f";
    const char* tooltip = nullptr;

    std::span<const char* const> options{};  // Enum: the name of each value, from 0
    int (*getEnum)(const void* component) = nullptr;
    void (*setEnum)(void* component, int value) = nullptr;

    AssetType asset = AssetType::Texture;  // Asset: what kind it can be

    // Shown only when this returns true (e.g. cone angles, for spot lights).
    bool (*visible)(const void* component) = nullptr;
    // Called after the Inspector changes it, to adjust fields that depend on it.
    void (*changed)(void* component) = nullptr;
};

struct ComponentInfo {
    const char* key;    // its name in scene files
    const char* label;
    std::span<const FieldInfo> fields;
    bool removable;     // false for Transform, which every entity has

    void* (*get)(entt::registry&, Entity);  // null if the entity doesn't have one
    void* (*add)(entt::registry&, Entity);  // adds a default one (or resets it)
    void (*remove)(entt::registry&, Entity);
};

// Every component type, in the order the Inspector shows them.
std::span<const ComponentInfo> componentRegistry();
const ComponentInfo* findComponent(std::string_view key);

}  // namespace ae
