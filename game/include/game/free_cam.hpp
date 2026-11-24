#pragma once

struct FreeCam
{
    float speed = 50.0f;
    float sensitivity = 0.002f;

    bool looking = false;
    bool followCemu = false;
    bool mirrorPlayer = false;
    bool cemuConnected = false;
};

class Engine;

void free_cam(Engine& engine, float dt);
