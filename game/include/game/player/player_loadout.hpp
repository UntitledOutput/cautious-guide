#pragma once

#include "ecs/entity.hpp"

#include <string>

class Engine;
struct SplatGame;

ecs::Entity setup_player(SplatGame& game, Engine& engine, bool local = true, int team = 0);
void switch_weapon(Engine& engine, ecs::Entity playerEntity, const std::string& name);
void warm_player_packs(Engine& engine);
