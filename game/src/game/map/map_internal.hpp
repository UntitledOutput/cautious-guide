#pragma once

#include "core/types.hpp"
#include "graphics/model_data.hpp"

#include <initializer_list>
#include <string>
#include <string_view>

class Engine;
struct KclFile;
struct MapScene;
struct StageResources;

constexpr u16 kcl_grate = 0x4000;

void exclude_grates_from_paint(graphics::ModelData& data, const KclFile& kcl);
void spawn_map_objects(Engine& engine, const MapScene& mapScene, std::initializer_list<std::string_view> layers,
                       StageResources& resources);
graphics::TextureHandle load_env_texture(Engine& engine, const std::string& name, StageResources& resources);
bool load_snapshot_cubemaps(Engine& engine, StageResources& resources);