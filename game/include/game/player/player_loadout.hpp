#pragma once

#include "ecs/entity.hpp"

#include <string>

class Engine;
struct SplatGame;

ecs::Entity setup_player(SplatGame& game, Engine& engine);
void switch_weapon(Engine& engine, ecs::Entity playerEntity, const std::string& name);
