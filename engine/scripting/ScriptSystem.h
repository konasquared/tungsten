#pragma once

#include "engine/core/Types.h"

#include <memory>
#include <string>
#include <unordered_map>

struct lua_State;

namespace tungsten {

class AudioEngine;
class CameraController;
class Input;
class PhysicsWorld;
class VirtualFileSystem;
class World;
struct ScriptContext;

class ScriptSystem {
public:
    ScriptSystem();
    ~ScriptSystem();

    ScriptSystem(const ScriptSystem&) = delete;
    ScriptSystem& operator=(const ScriptSystem&) = delete;

    bool Initialize(World& world, const Input& input, PhysicsWorld& physics, AudioEngine& audio,
                    const CameraController& camera, const VirtualFileSystem& vfs);
    void Shutdown();
    void Reset();
    void Update(float dt);
    void FixedUpdate(float dt);
    bool ReloadByPath(const std::string& path, std::string* outError = nullptr);

private:
    enum class Hook { Start = 1, Update, FixedUpdate };

    struct Instance {
        std::string path;
        lua_State* thread = nullptr;
        int threadRef = 0;
        bool started = false;
        bool failed = false;
    };

    bool Compile(const std::string& path, std::string& bytecode, std::string& error) const;
    bool Load(Instance& instance, const std::string& bytecode, std::string& error);
    void Release(Instance& instance);
    void Run(Hook hook, float dt);
    bool Call(Instance& instance, Hook hook, Entity self, float dt);
    bool Matches(Entity entity, const Instance& instance) const;

    lua_State* m_vm = nullptr;
    std::unique_ptr<ScriptContext> m_context;
    const VirtualFileSystem* m_vfs = nullptr;
    std::unordered_map<Entity, Instance> m_instances;
};

} // namespace tungsten
