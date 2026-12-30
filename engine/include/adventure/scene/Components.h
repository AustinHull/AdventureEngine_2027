#pragma once

#include "adventure/assets/AssetRef.h"
#include "adventure/render/Light.h"

#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <string>

namespace ae {

// Components are plain data; an entity is whatever set of them it has. To add
// a new kind, write the struct here and describe it in ComponentRegistry.cpp:
// the Inspector, scene files, undo and play mode all follow from that.
//
// Directions: like glTF, cameras and lights point along their local -Z.

// Where an entity is, relative to its parent. Every entity has one.
struct TransformComponent {
    glm::vec3 position{0.0f};
    glm::vec3 rotation{0.0f};  // Euler angles in degrees, applied Y, then X, then Z
    glm::vec3 scale{1.0f};

    glm::mat4 matrix() const;

    // Euler angles for a rotation matrix, the inverse of what matrix() does.
    static glm::vec3 eulerFromRotation(const glm::mat3& rotation);
    // Euler angles that point local -Z along `direction` (no roll).
    static glm::vec3 eulerLookingAlong(const glm::vec3& direction);
    // Splits a matrix into position, rotation and scale. Shear, which a
    // rotated child of a non-uniformly scaled parent can have, is dropped.
    static TransformComponent fromMatrix(const glm::mat4& matrix);
};

// Cube and Plane are built in, 1 unit across; Plane faces +Y. Model uses `model`.
enum class MeshShape : uint32_t { Cube = 0, Plane = 1, Model = 2 };

struct MeshRendererComponent {
    MeshShape mesh = MeshShape::Cube;
    AssetRef model;             // an imported glTF file
    AssetRef texture;           // empty = the model's own textures, or plain white
    glm::vec4 tint{1.0f};
    glm::vec2 tiling{1.0f};     // how many times the texture repeats across the mesh
};

// A flat image in the entity's XY plane, facing +Z, visible from both sides.
struct SpriteRendererComponent {
    AssetRef texture;
    glm::vec4 color{1.0f};
    glm::vec2 size{1.0f};       // world units, before the transform's scale
    int order = 0;              // higher draws on top; equal orders sort by distance
    bool pixelArt = false;      // sharp pixels instead of smooth filtering
};

enum class CameraProjection : uint32_t { Perspective = 0, Orthographic = 1 };

struct CameraComponent {
    CameraProjection projection = CameraProjection::Perspective;
    float fovY = 60.0f;         // degrees; perspective only
    float orthoHeight = 10.0f;  // world units from top to bottom; orthographic only
    float nearPlane = 0.05f;
    float farPlane = 200.0f;
    bool primary = true;        // the runtime looks through the first primary camera
};

// Position and direction come from the transform.
struct LightComponent {
    LightType type = LightType::Point;
    bool enabled = true;
    glm::vec3 color{1.0f};
    float intensity = 6.0f;
    float range = 8.0f;
    float innerConeDegrees = 20.0f;
    float outerConeDegrees = 30.0f;

    // Sensible color, brightness and range for a type (see Light::make).
    static LightComponent make(LightType type);
    // The renderer's light, placed by the entity's world matrix.
    Light toLight(const glm::mat4& world) const;
};

// Turns the entity around its Y axis. A stand-in for gameplay code until
// scripting (milestone 8).
struct SpinComponent {
    float degreesPerSecond = 45.0f;
};

}  // namespace ae
