#pragma once

#include "adventure/scene/Scene.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace ae {

// Scenes as JSON, in <project>/assets/, ending in .scene.json:
//
//   {
//     "format": "adventure-scene",
//     "version": 1,
//     "environment": { "ambient": 0.18, "clearColor": [0.08, 0.09, 0.12, 1.0] },
//     "entities": [
//       { "id": "00c0ffee00c0ffee", "name": "Crate",
//         "components": { "Transform": { "position": [0, 1, 0], ... }, ... },
//         "children": [ ... ] }
//     ]
//   }
//
// Which components and fields exist comes from componentRegistry(). A field
// missing from a file keeps its default, so adding one doesn't break old
// scenes. The same text form is used for undo steps and play-mode snapshots.
inline constexpr const char* kSceneExtension = ".scene.json";
inline constexpr int kSceneVersion = 1;

std::string sceneToJson(const Scene& scene);
// On failure `error` says why and `scene` is left exactly as it was.
bool sceneFromJson(Scene& scene, std::string_view json, std::string& error);

// Written to a temporary file first, so a crash or full disk while saving
// can't destroy the previous version.
bool saveScene(const Scene& scene, const std::filesystem::path& path, std::string& error);
bool loadScene(Scene& scene, const std::filesystem::path& path, std::string& error);

// One entity, with or without everything under it.
std::string entityToJson(const Scene& scene, Entity entity, bool withChildren);
// Creates an entity (and its children) from entityToJson(). `newIds` gives
// them fresh IDs, for duplicating. Returns kNoEntity on bad input.
Entity entityFromJson(Scene& scene, std::string_view json, Entity parent, int index, bool newIds);
// Makes an existing entity's name and components match entityToJson(). Its
// place in the tree and its children stay as they are.
bool applyEntityJson(Scene& scene, Entity entity, std::string_view json);

}  // namespace ae
