#include "adventure/scene/SceneSerializer.h"

#include "adventure/core/Log.h"
#include "adventure/scene/ComponentRegistry.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace ae {
namespace {

// Keeps keys in the order they're written, so files read naturally and
// diffs stay small.
using Json = nlohmann::ordered_json;

constexpr int kMaxDepth = 200;  // nesting limit, so a broken file can't overflow the stack

// A float as the shortest decimal that reads back as the same float: 0.18,
// not 0.18000000715255737 (which is what converting to double shows).
Json number(float v) {
    if (!std::isfinite(v)) {
        return 0.0;
    }
    char text[64];
    const auto end = std::to_chars(text, text + sizeof(text), v).ptr;
    double d = 0.0;
    std::from_chars(text, end, d);
    return d;
}

std::string idToText(uint64_t id) {
    // As text: many JSON tools read numbers as doubles, which would round it.
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(id));
    return text;
}

bool idFromJson(const Json& json, uint64_t& id) {
    if (!json.is_string()) return false;
    const auto text = json.get<std::string>();
    const auto [end, ec] = std::from_chars(text.data(), text.data() + text.size(), id, 16);
    return ec == std::errc{} && end == text.data() + text.size() && id != 0;
}

int floatCount(FieldType type) {
    switch (type) {
        case FieldType::Float: return 1;
        case FieldType::Vec2: return 2;
        case FieldType::Vec3:
        case FieldType::Color3: return 3;
        case FieldType::Color4: return 4;
        default: return 0;
    }
}

Json fieldToJson(const FieldInfo& field, void* component) {
    switch (field.type) {
        case FieldType::Bool: return *static_cast<bool*>(field.get(component));
        case FieldType::Int: return *static_cast<int*>(field.get(component));
        case FieldType::Float: return number(*static_cast<float*>(field.get(component)));
        case FieldType::Asset: {
            const AssetRef& ref = *static_cast<AssetRef*>(field.get(component));
            if (ref.id == 0) {
                return ref.path;  // empty, or an asset without an ID
            }
            return Json{{"id", idToText(ref.id)}, {"path", ref.path}};
        }
        case FieldType::Enum: {
            const auto value = static_cast<size_t>(field.getEnum(component));
            return value < field.options.size() ? field.options[value] : field.options[0];
        }
        default: {
            const auto* v = static_cast<const float*>(field.get(component));
            Json out = Json::array();
            for (int i = 0; i < floatCount(field.type); ++i) {
                out.push_back(number(v[i]));
            }
            return out;
        }
    }
}

bool fieldFromJson(const FieldInfo& field, void* component, const Json& json) {
    const bool limited = field.min < field.max;
    switch (field.type) {
        case FieldType::Bool:
            if (!json.is_boolean()) return false;
            *static_cast<bool*>(field.get(component)) = json.get<bool>();
            return true;
        case FieldType::Int:
            if (!json.is_number_integer()) return false;
            *static_cast<int*>(field.get(component)) = json.get<int>();
            return true;
        case FieldType::Asset: {
            AssetRef ref;
            if (json.is_string()) {  // how scenes before asset IDs stored them
                ref.path = json.get<std::string>();
            } else {
                const auto id = json.is_object() ? json.find("id") : json.end();
                if (!json.is_object() || id == json.end() || !idFromJson(*id, ref.id)) return false;
                if (const auto path = json.find("path"); path != json.end() && path->is_string()) {
                    ref.path = path->get<std::string>();
                }
            }
            *static_cast<AssetRef*>(field.get(component)) = std::move(ref);
            return true;
        }
        case FieldType::Enum: {
            if (!json.is_string()) return false;
            const auto name = json.get<std::string>();
            for (size_t i = 0; i < field.options.size(); ++i) {
                if (name == field.options[i]) {
                    field.setEnum(component, static_cast<int>(i));
                    return true;
                }
            }
            return false;
        }
        default: {
            const int n = floatCount(field.type);
            float v[4] = {};
            if (n == 1) {
                if (!json.is_number()) return false;
                v[0] = json.get<float>();
            } else {
                if (!json.is_array() || json.size() != static_cast<size_t>(n)) return false;
                for (int i = 0; i < n; ++i) {
                    const Json& e = json[static_cast<size_t>(i)];
                    if (!e.is_number()) return false;
                    v[i] = e.get<float>();
                }
            }
            auto* out = static_cast<float*>(field.get(component));
            for (int i = 0; i < n; ++i) {
                if (!std::isfinite(v[i])) return false;  // e.g. 1e999
            }
            for (int i = 0; i < n; ++i) {
                out[i] = limited ? std::clamp(v[i], field.min, field.max) : v[i];
            }
            return true;
        }
    }
}

Json entityJson(const Scene& scene, Entity entity, bool withChildren) {
    const EntityInfo& info = scene.info(entity);
    // The table's accessors take a mutable registry; nothing here writes.
    auto& registry = const_cast<entt::registry&>(scene.registry());
    Json out;
    out["id"] = idToText(info.id);
    out["name"] = info.name;
    if (info.isStatic) {
        out["static"] = true;
    }
    Json& components = out["components"] = Json::object();
    for (const ComponentInfo& type : componentRegistry()) {
        if (void* component = type.get(registry, entity)) {
            Json& c = components[type.key] = Json::object();
            for (const FieldInfo& field : type.fields) {
                c[field.key] = fieldToJson(field, component);
            }
        }
    }
    if (withChildren && !info.children.empty()) {
        Json& children = out["children"] = Json::array();
        for (Entity child : info.children) {
            children.push_back(entityJson(scene, child, true));
        }
    }
    return out;
}

// Name, static flag and components; not the ID, parent or children.
bool readEntity(Scene& scene, Entity entity, const Json& json, std::string& error) {
    EntityInfo& info = scene.info(entity);
    if (const auto it = json.find("name"); it != json.end() && it->is_string()) {
        info.name = it->get<std::string>();
    }
    const auto isStatic = json.find("static");
    info.isStatic = isStatic != json.end() && isStatic->is_boolean() && isStatic->get<bool>();

    const auto components = json.find("components");
    const bool any = components != json.end();
    if (any && !components->is_object()) {
        error = "'" + info.name + "': 'components' must be an object";
        return false;
    }
    entt::registry& registry = scene.registry();
    for (const ComponentInfo& type : componentRegistry()) {
        if (!any || !components->contains(type.key)) {
            if (type.removable) {
                type.remove(registry, entity);
            } else {
                type.add(registry, entity);
            }
            continue;
        }
        const Json& c = (*components)[type.key];
        if (!c.is_object()) {
            error = "'" + info.name + "': " + type.key + " must be an object";
            return false;
        }
        void* component = type.add(registry, entity);
        for (const FieldInfo& field : type.fields) {
            const auto value = c.find(field.key);
            if (value != c.end() && !fieldFromJson(field, component, *value)) {
                error = "'" + info.name + "': " + type.key + "." + field.key + " has a bad value: " + value->dump();
                return false;
            }
        }
    }
    if (any) {
        for (const auto& [key, value] : components->items()) {
            if (findComponent(key) == nullptr) {
                error = "'" + info.name + "' has an unknown component '" + key + "'";
                return false;
            }
        }
    }
    return true;
}

Entity createFromJson(Scene& scene, const Json& json, Entity parent, int index, bool newIds, int depth,
                      std::string& error) {
    if (!json.is_object()) {
        error = "an entity must be an object";
        return kNoEntity;
    }
    if (depth > kMaxDepth) {
        error = "entities are nested more than " + std::to_string(kMaxDepth) + " deep";
        return kNoEntity;
    }
    uint64_t id = 0;
    if (!newIds) {
        const auto it = json.find("id");
        if (it == json.end() || !idFromJson(*it, id)) {
            error = "an entity has a missing or bad 'id'";
            return kNoEntity;
        }
        if (scene.find(id) != kNoEntity) {
            error = "two entities have the id " + idToText(id);
            return kNoEntity;
        }
    }
    const Entity entity = scene.create("Entity", parent, id, index);
    if (!readEntity(scene, entity, json, error)) {
        return kNoEntity;
    }
    if (const auto children = json.find("children"); children != json.end()) {
        if (!children->is_array()) {
            error = "'children' must be a list";
            return kNoEntity;
        }
        for (const Json& child : *children) {
            if (createFromJson(scene, child, entity, -1, newIds, depth + 1, error) == kNoEntity) {
                return kNoEntity;
            }
        }
    }
    return entity;
}

// Puts lists of numbers on one line ([0.0, 1.0, 0.0]) where the JSON library
// would use a line per number, so scene files are readable and diffs short.
std::string collapseNumberLists(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    bool inString = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == '"' && !(inString && i > 0 && text[i - 1] == '\\')) {
            inString = !inString;
        }
        if (c == '[' && !inString) {
            const size_t end = text.find_first_not_of("0123456789+-.eE, \n", i + 1);
            if (end != std::string::npos && text[end] == ']') {
                out += c;
                for (size_t k = i + 1; k < end; ++k) {
                    if (text[k] == ',') {
                        out += ", ";
                    } else if (text[k] != ' ' && text[k] != '\n') {
                        out += text[k];
                    }
                }
                i = end - 1;
                continue;
            }
        }
        out += c;
    }
    return out;
}

bool parse(std::string_view text, Json& out, std::string& error) {
    try {
        out = Json::parse(text);
        return true;
    } catch (const Json::exception& e) {
        error = e.what();
        return false;
    }
}

}  // namespace

std::string sceneToJson(const Scene& scene) {
    Json out;
    out["format"] = "adventure-scene";
    out["version"] = kSceneVersion;
    Json& env = out["environment"];
    env["ambient"] = number(scene.environment.ambient);
    env["clearColor"] = Json::array();
    for (int i = 0; i < 4; ++i) {
        env["clearColor"].push_back(number(scene.environment.clearColor[i]));
    }
    Json& entities = out["entities"] = Json::array();
    for (Entity root : scene.roots()) {
        entities.push_back(entityJson(scene, root, true));
    }
    // `replace`: a name with broken UTF-8 must not make saving throw.
    return collapseNumberLists(out.dump(2, ' ', false, Json::error_handler_t::replace)) + "\n";
}

bool sceneFromJson(Scene& scene, std::string_view text, std::string& error) {
    Json json;
    if (!parse(text, json, error)) {
        return false;
    }
    if (!json.is_object() || json.value("format", Json()) != "adventure-scene") {
        error = "not a scene file";
        return false;
    }
    const auto version = json.find("version");
    if (version == json.end() || !version->is_number_integer() || version->get<int>() < 1) {
        error = "missing or bad 'version'";
        return false;
    }
    if (version->get<int>() > kSceneVersion) {
        error = "it was saved by a newer version of the engine";
        return false;
    }

    // Build a new scene and swap it in only once everything has worked.
    Scene fresh;
    if (const auto env = json.find("environment"); env != json.end() && env->is_object()) {
        if (const auto a = env->find("ambient"); a != env->end() && a->is_number()) {
            fresh.environment.ambient = std::clamp(a->get<float>(), 0.0f, 1.0f);
        }
        if (const auto c = env->find("clearColor"); c != env->end() && c->is_array() && c->size() == 4) {
            for (size_t i = 0; i < 4; ++i) {
                if ((*c)[i].is_number()) {
                    fresh.environment.clearColor[static_cast<int>(i)] = std::clamp((*c)[i].get<float>(), 0.0f, 1.0f);
                }
            }
        }
    }
    if (const auto entities = json.find("entities"); entities != json.end()) {
        if (!entities->is_array()) {
            error = "'entities' must be a list";
            return false;
        }
        for (const Json& e : *entities) {
            if (createFromJson(fresh, e, kNoEntity, -1, false, 0, error) == kNoEntity) {
                return false;
            }
        }
    }
    scene = std::move(fresh);
    return true;
}

bool saveScene(const Scene& scene, const std::filesystem::path& path, std::string& error) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto temp = path;
    temp += ".tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file << sceneToJson(scene);
        file.close();
        if (!file) {
            error = "could not write " + temp.string();
            std::filesystem::remove(temp, ec);
            return false;
        }
    }
    std::filesystem::rename(temp, path, ec);
    if (ec) {
        error = "could not replace " + path.string() + ": " + ec.message();
        std::filesystem::remove(temp, ec);
        return false;
    }
    return true;
}

bool loadScene(Scene& scene, const std::filesystem::path& path, std::string& error) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        error = "can't open the file";
        return false;
    }
    std::ostringstream text;
    text << file.rdbuf();
    return sceneFromJson(scene, text.str(), error);
}

std::string entityToJson(const Scene& scene, Entity entity, bool withChildren) {
    return entityJson(scene, entity, withChildren).dump(-1, ' ', false, Json::error_handler_t::replace);
}

Entity entityFromJson(Scene& scene, std::string_view text, Entity parent, int index, bool newIds) {
    Json json;
    std::string error;
    if (!parse(text, json, error)) {
        log::error("Bad entity data: {}", error);
        return kNoEntity;
    }
    // Try it in a scratch scene first, so bad input never leaves half an entity behind.
    Scene scratch;
    if (createFromJson(scratch, json, kNoEntity, -1, newIds, 0, error) == kNoEntity) {
        log::error("Bad entity data: {}", error);
        return kNoEntity;
    }
    const Entity entity = createFromJson(scene, json, parent, index, newIds, 0, error);
    if (entity == kNoEntity) {
        log::error("Could not create entity: {}", error);
    }
    return entity;
}

bool applyEntityJson(Scene& scene, Entity entity, std::string_view text) {
    Json json;
    std::string error;
    if (!parse(text, json, error) || !readEntity(scene, entity, json, error)) {
        log::error("Bad entity data: {}", error);
        return false;
    }
    return true;
}

}  // namespace ae
