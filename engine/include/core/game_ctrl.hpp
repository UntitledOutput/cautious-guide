#pragma once

class Engine;

class GameCtrl
{
public:
    virtual ~GameCtrl() = default;

    virtual void on_init(Engine&) {}

    virtual void on_fixed_update(Engine&, double delta) {}

    virtual void on_update(Engine&, double delta) {}

    virtual void on_render(Engine&, double alpha) {}

    virtual void on_shutdown(Engine&) {}
};
