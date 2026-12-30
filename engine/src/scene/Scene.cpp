#include "adventure/scene/Scene.h"

#include "adventure/assets/AssetDatabase.h"
#include "adventure/scene/ComponentRegistry.h"
#include "adventure/scene/FlyCamera.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <random>

namespace ae {

uint64_t Scene::newId() {
    static std::mt19937_64 rng = [] {
        std::random_device device;
        std::seed_seq seed{device(), device(), device(), device()};
        return std::mt19937_64(seed);
    }();
    uint64_t id = 0;
    while (id == 0) {
        id = rng();
    }
    return id;
}

std::vector<Entity>& Scene::childList(Entity parent) {
    return parent == kNoEntity ? m_roots : info(parent).children;
}

const std::vector<Entity>& Scene::siblings(Entity entity) const {
    const Entity parent = info(entity).parent;
    return parent == kNoEntity ? m_roots : info(parent).children;
}

int Scene::siblingIndex(Entity entity) const {
    const auto& list = siblings(entity);
    return static_cast<int>(std::find(list.begin(), list.end(), entity) - list.begin());
}

namespace {

void insertAt(std::vector<Entity>& list, Entity entity, int index) {
    const auto size = static_cast<int>(list.size());
    list.insert(list.begin() + (index < 0 ? size : std::min(index, size)), entity);
}

}  // namespace

Entity Scene::create(std::string name, Entity parent, uint64_t id, int index) {
    while (id == 0 || m_byId.contains(id)) {
        id = newId();
    }
    const Entity entity = m_registry.create();
    m_registry.emplace<EntityInfo>(entity, EntityInfo{.id = id, .name = std::move(name), .parent = parent, .children = {}});
    m_registry.emplace<TransformComponent>(entity);
    m_byId[id] = entity;
    insertAt(childList(parent), entity, index);
    return entity;
}

void Scene::detach(Entity entity) {
    std::erase(childList(info(entity).parent), entity);
}

void Scene::destroy(Entity entity) {
    detach(entity);
    std::vector<Entity> doomed;
    auto collect = [&](Entity e) { doomed.push_back(e); };
    visit(entity, collect);
    for (Entity e : doomed) {
        m_byId.erase(info(e).id);
        m_registry.destroy(e);
    }
}

void Scene::clear() {
    m_registry.clear();
    m_roots.clear();
    m_byId.clear();
    environment = {};
}

Entity Scene::find(uint64_t id) const {
    const auto it = m_byId.find(id);
    return it == m_byId.end() ? kNoEntity : it->second;
}

Entity Scene::findByName(std::string_view name) const {
    Entity found = kNoEntity;
    forEach([&](Entity e) {
        if (found == kNoEntity && info(e).name == name) {
            found = e;
        }
    });
    return found;
}

bool Scene::isInside(Entity entity, Entity ancestor) const {
    for (Entity e = entity; e != kNoEntity; e = info(e).parent) {
        if (e == ancestor) {
            return true;
        }
    }
    return false;
}

bool Scene::setParent(Entity entity, Entity parent, int index, bool keepWorld) {
    if (parent != kNoEntity && isInside(parent, entity)) {
        return false;
    }
    if (keepWorld && parent != info(entity).parent) {
        const glm::mat4 world = worldMatrix(entity);
        const glm::mat4 parentWorld = parent == kNoEntity ? glm::mat4(1.0f) : worldMatrix(parent);
        transform(entity) = TransformComponent::fromMatrix(glm::inverse(parentWorld) * world);
    }
    detach(entity);
    info(entity).parent = parent;
    insertAt(childList(parent), entity, index);
    return true;
}

glm::mat4 Scene::parentMatrix(Entity entity) const {
    const Entity parent = info(entity).parent;
    return parent == kNoEntity ? glm::mat4(1.0f) : worldMatrix(parent);
}

glm::mat4 Scene::worldMatrix(Entity entity) const {
    return parentMatrix(entity) * transform(entity).matrix();
}

void Scene::update(float dt) {
    for (auto [entity, t, spin] : m_registry.view<TransformComponent, SpinComponent>().each()) {
        t.rotation.y = std::fmod(t.rotation.y + spin.degreesPerSecond * dt, 360.0f);
    }
}

Entity Scene::primaryCamera() const {
    Entity any = kNoEntity;
    Entity primary = kNoEntity;
    forEach([&](Entity e) {
        if (const auto* camera = m_registry.try_get<CameraComponent>(e)) {
            any = any == kNoEntity ? e : any;
            primary = primary == kNoEntity && camera->primary ? e : primary;
        }
    });
    return primary != kNoEntity ? primary : any;
}

SceneCamera SceneCamera::fromEntity(const Scene& scene, Entity entity, float aspect) {
    const auto& camera = scene.registry().get<CameraComponent>(entity);
    const glm::mat4 world = scene.worldMatrix(entity);
    SceneCamera out;
    out.position = glm::vec3(world[3]);
    // Scaling a camera (or its parent) shouldn't squash the picture: use only
    // where it is and which way it faces.
    out.view = glm::lookAt(out.position, out.position - glm::normalize(glm::vec3(world[2])),
                           glm::normalize(glm::vec3(world[1])));
    const float nearPlane = std::max(camera.nearPlane, 0.001f);
    const float farPlane = std::max(camera.farPlane, nearPlane + 0.001f);
    if (camera.projection == CameraProjection::Orthographic) {
        const float h = std::max(camera.orthoHeight, 0.001f) * 0.5f;
        out.projection = glm::ortho(-h * aspect, h * aspect, -h, h, nearPlane, farPlane);
    } else {
        out.projection =
            glm::perspective(glm::radians(std::clamp(camera.fovY, 1.0f, 179.0f)), aspect, nearPlane, farPlane);
    }
    out.projection[1][1] *= -1.0f;  // flip Y for Vulkan
    return out;
}

SceneCamera SceneCamera::fromFlyCamera(const FlyCamera& camera, float aspect) {
    return {camera.view(), camera.projection(aspect), camera.position};
}

void updateAssetRefs(Scene& scene, const AssetDatabase& assets) {
    scene.forEach([&](Entity entity) {
        for (const ComponentInfo& type : componentRegistry()) {
            void* component = type.get(scene.registry(), entity);
            for (const FieldInfo& field : type.fields) {
                if (component == nullptr || field.type != FieldType::Asset) {
                    continue;
                }
                AssetRef& ref = *static_cast<AssetRef*>(field.get(component));
                if (const Asset* asset = assets.find(ref)) {
                    ref = AssetRef(asset->id, asset->path);
                }
            }
        }
    });
}

Scene makeDefaultScene() {
    Scene scene;
    const Entity camera = scene.create("Main Camera");
    scene.registry().emplace<CameraComponent>(camera);
    scene.transform(camera).position = {0.0f, 2.0f, 6.0f};
    scene.transform(camera).rotation = {-12.0f, 0.0f, 0.0f};
    const Entity sun = scene.create("Sun");
    scene.registry().emplace<LightComponent>(sun, LightComponent::make(LightType::Directional));
    scene.transform(sun).position = {-0.5f, 3.6f, -1.5f};
    scene.transform(sun).rotation = TransformComponent::eulerLookingAlong({-0.45f, -1.0f, -0.35f});
    return scene;
}

}  // namespace ae
