#pragma once

#include "core/types.hpp"
#include "graphics/model_data.hpp"

#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

class Engine;
struct KclFile;
struct MapScene;
struct StageResources;
struct MapObjectPrefab;

constexpr u16 kcl_grate = 0x4000;

void exclude_grates_from_paint(graphics::ModelData& data, const KclFile& kcl);
std::vector<MapObjectPrefab> prefetch_map_objects(Engine& engine, const MapScene& mapScene,
                                                  std::initializer_list<std::string_view> layers,
                                                  StageResources& resources);
void spawn_map_objects(Engine& engine, const MapScene& mapScene, std::initializer_list<std::string_view> layers,
                       std::vector<MapObjectPrefab>& prefabs, StageResources& resources);
void warm_env_resources(Engine& engine);
void generate_map_object(Engine& engine, MapObjectPrefab& prefab, StageResources& resources);
graphics::TextureHandle load_env_texture(Engine& engine, const std::string& name, StageResources& resources);
bool load_snapshot_cubemaps(Engine& engine, StageResources& resources);