#pragma once

#include "adventure/scene/Components.h"

#include <entt/entity/registry.hpp>

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ae {


class FlyCamera;

// A handle to an entity. Only valid for the Scene that made it, and only
// until it's destroyed or the scene is reloaded; to remember an entity for
// longer, keep its EntityInfo::id.
using Entity = entt::entity;
inline constexpr Entity kNoEntity = entt::null;

// What every entity has besides its TransformComponent. Managed by Scene.
struct EntityInfo {
    uint64_t id = 0;  // stable: saved in scene files, used by undo and selection
    std::string name;
    // Static scenery, like the ground: drawn, but the editor won't select or
    // edit it. Set in the scene file.
    bool isStatic = false;
    Entity parent = kNoEntity;
    std::vector<Entity> children;
};

// Settings that belong to the scene as a whole.
struct SceneEnvironment {
    float ambient = 0.18f;
    glm::vec4 clearColor{0.08f, 0.09f, 0.12f, 1.0f};
    bool operator==(const SceneEnvironment&) const = default;
};

// The world: entities and their components (in an EnTT registry), arranged in
// a tree. Moving a parent moves its children. No GPU objects live here, so a
// scene can be built, saved and tested without a window (SceneRenderer draws
// it).
//
//   Entity crate = scene.create("Crate");
//   scene.registry().emplace<MeshRendererComponent>(crate);
//   scene.transform(crate).position.y = 1.0f;
//   for (auto [e, t, spin] : scene.registry().view<TransformComponent, SpinComponent>().each()) ...
class Scene {
public:
    Scene() = default;
    Scene(Scene&&) = default;
    Scene& operator=(Scene&&) = default;

    entt::registry& registry() { return m_registry; }
    const entt::registry& registry() const { return m_registry; }

    // `id` 0 picks a new random one. `index` is the position among its
    // siblings; -1 = last.
    Entity create(std::string name, Entity parent = kNoEntity, uint64_t id = 0, int index = -1);
    // Destroys the entity and everything under it.
    void destroy(Entity entity);
    void clear();

    bool valid(Entity entity) const { return m_registry.valid(entity); }
    size_t size() const { return m_byId.size(); }
    Entity find(uint64_t id) const;  // kNoEntity if there's none
    Entity findByName(std::string_view name) const;

    EntityInfo& info(Entity entity) { return m_registry.get<EntityInfo>(entity); }
    const EntityInfo& info(Entity entity) const { return m_registry.get<EntityInfo>(entity); }
    TransformComponent& transform(Entity entity) { return m_registry.get<TransformComponent>(entity); }
    const TransformComponent& transform(Entity entity) const { return m_registry.get<TransformComponent>(entity); }

    // --- The tree ---
    const std::vector<Entity>& roots() const { return m_roots; }
    const std::vector<Entity>& siblings(Entity entity) const;  // including itself
    int siblingIndex(Entity entity) const;
    bool isInside(Entity entity, Entity ancestor) const;  // true for the ancestor itself too
    // Moves an entity under a new parent (kNoEntity = top level). Refuses,
    // returning false, if that would put it inside itself. With `keepWorld`
    // it stays where it is on screen (its local transform changes).
    bool setParent(Entity entity, Entity parent, int index = -1, bool keepWorld = true);
    glm::mat4 worldMatrix(Entity entity) const;
    glm::mat4 parentMatrix(Entity entity) const;  // identity at the top level

    // Calls fn(entity) for every entity, parents before children, in the
    // order the Hierarchy shows them.
    template <typename Fn>
    void forEach(Fn&& fn) const {
        for (Entity root : m_roots) {
            visit(root, fn);
        }
    }

    // One fixed gameplay step: runs the systems.
    void update(float dt);
    // The camera the runtime looks through: the first primary one, else any.
    Entity primaryCamera() const;

    SceneEnvironment environment;

    static uint64_t newId();

private:
    template <typename Fn>
    void visit(Entity entity, Fn& fn) const {
        fn(entity);
        for (Entity child : info(entity).children) {
            visit(child, fn);
        }
    }
    std::vector<Entity>& childList(Entity parent);
    void detach(Entity entity);

    entt::registry m_registry;
    std::vector<Entity> m_roots;
    std::unordered_map<uint64_t, Entity> m_byId;
};

// The matrices to look at a scene with, whichever camera they came from.
struct SceneCamera {
    glm::mat4 view{1.0f};
    glm::mat4 projection{1.0f};
    glm::vec3 position{0.0f};

    static SceneCamera fromEntity(const Scene& scene, Entity camera, float aspect);
    static SceneCamera fromFlyCamera(const FlyCamera& camera, float aspect);
};

class AssetDatabase;
// Brings every asset reference in the scene up to date: fills in IDs for
// references that only have a path, and paths for assets that have moved.
void updateAssetRefs(Scene& scene, const AssetDatabase& assets);

// A camera and a sun: what File > New Scene starts with.
Scene makeDefaultScene();

}  // namespace ae
