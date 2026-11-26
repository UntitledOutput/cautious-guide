#pragma once
#include "graphics/model_data.hpp"

class Engine;

struct SceneCamera
{
    const graphics::CameraAnimData* anim = nullptr;
    float frame = 0.0f;
    float speed = 1.0f;
    bool playing = false;
    bool holdAtEnd = false;
    bool holding = false;
    float savedFov = 0.0f;
};

void play_scene_camera(Engine& engine, const graphics::CameraAnimData& anim, float speed = 1.0f,
                       bool holdAtEnd = false);
void stop_scene_camera(Engine& engine);
bool scene_camera_active(Engine& engine);
void apply_scene_camera(Engine& engine, float delta);