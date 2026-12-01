#pragma once

#include <chrono>

struct lua_State;

namespace tungsten {

class AudioEngine;
class CameraController;
class Input;
class PhysicsWorld;
class World;

struct ScriptContext {
    World& world;
    const Input& input;
    PhysicsWorld& physics;
    AudioEngine& audio;
    const CameraController& camera;
    std::chrono::steady_clock::time_point deadline;
    bool allowMutation = false;
};

void RegisterScriptBindings(lua_State* state);

} // namespace tungsten
