#include "engine/scripting/ScriptSystem.h"

#include "engine/core/Log.h"
#include "engine/core/Vfs.h"
#include "engine/ecs/World.h"
#include "engine/scripting/ScriptBindings.h"

#include <Luau/Compiler.h>
#include <lua.h>
#include <lualib.h>

#include <array>
#include <vector>

namespace tungsten {

namespace {

constexpr std::array kHookNames{"start", "update", "fixedUpdate"};
constexpr auto kScriptBudget = std::chrono::milliseconds(25);

const char* ReadError(lua_State* thread) {
    const char* message = lua_tostring(thread, -1);
    return message ? message : "Luau raised a non-string error";
}

void Interrupt(lua_State* thread, int gc) {
    const auto& context = *static_cast<ScriptContext*>(lua_callbacks(thread)->userdata);
    if (gc < 0 && std::chrono::steady_clock::now() >= context.deadline) {
        luaL_error(thread, "script execution budget exceeded");
    }
}

} // namespace

ScriptSystem::ScriptSystem() = default;

ScriptSystem::~ScriptSystem() {
    Shutdown();
}

bool ScriptSystem::Initialize(
    World& world, const Input& input, PhysicsWorld& physics, AudioEngine& audio,
    const CameraController& camera, const VirtualFileSystem& vfs) {
    Shutdown();
    m_vm = luaL_newstate();
    if (!m_vm) {
        return false;
    }
    m_vfs = &vfs;
    m_context = std::make_unique<ScriptContext>(ScriptContext{world, input, physics, audio, camera, {}});
    lua_callbacks(m_vm)->userdata = m_context.get();
    lua_callbacks(m_vm)->interrupt = Interrupt;
    luaL_openlibs(m_vm);
    for (const char* name : {"getfenv", "setfenv"}) {
        lua_pushnil(m_vm);
        lua_setglobal(m_vm, name);
    }
    RegisterScriptBindings(m_vm);
    luaL_sandbox(m_vm);
    return true;
}

void ScriptSystem::Reset() {
    for (auto& [entity, instance] : m_instances) {
        Release(instance);
    }
    m_instances.clear();
}

void ScriptSystem::Shutdown() {
    Reset();
    if (m_vm) {
        lua_close(m_vm);
        m_vm = nullptr;
    }
    m_context.reset();
    m_vfs = nullptr;
}

bool ScriptSystem::Compile(const std::string& path, std::string& bytecode, std::string& error) const {
    const auto source = m_vfs->ReadAllText(path);
    if (!source) {
        error = "Could not read " + path;
        return false;
    }
    bytecode = Luau::compile(*source);
    return true;
}

bool ScriptSystem::Load(Instance& instance, const std::string& bytecode, std::string& error) {
    auto* thread = lua_newthread(m_vm);
    instance.thread = thread;
    instance.threadRef = lua_ref(m_vm, -1);
    lua_pop(m_vm, 1);
    luaL_sandboxthread(thread);

    m_context->deadline = std::chrono::steady_clock::now() + kScriptBudget;
    const std::string chunkName = "@" + instance.path;
    if (luau_load(thread, chunkName.c_str(), bytecode.data(), bytecode.size(), 0) != LUA_OK ||
        lua_pcall(thread, 0, 1, 0) != LUA_OK) {
        error = ReadError(thread);
    } else if (!lua_istable(thread, 1)) {
        error = instance.path + " must return a table of lifecycle functions";
    } else {
        for (const char* hook : kHookNames) {
            lua_rawgetfield(thread, 1, hook);
            if (!lua_isnil(thread, -1) && !lua_isfunction(thread, -1)) {
                error = instance.path + " has a non-function '" + hook + "' hook";
                break;
            }
        }
    }
    if (!error.empty()) {
        Release(instance);
        return false;
    }
    lua_remove(thread, 1);
    return true;
}

void ScriptSystem::Release(Instance& instance) {
    if (instance.thread) {
        lua_unref(m_vm, instance.threadRef);
        instance.thread = nullptr;
    }
}

bool ScriptSystem::Matches(Entity entity, const Instance& instance) const {
    const auto* script = m_context->world.TryGetComponent<ScriptComponent>(entity);
    return script && script->IsActive() && instance.path == ProjectAssetPath(script->path);
}

bool ScriptSystem::Call(Instance& instance, Hook hook, Entity self, float dt) {
    auto* thread = instance.thread;
    const int slot = static_cast<int>(hook);
    if (lua_isnil(thread, slot)) {
        return true;
    }
    lua_pushvalue(thread, slot);
    lua_pushnumber(thread, static_cast<double>(entt::to_integral(self)));
    lua_pushnumber(thread, dt);
    m_context->allowMutation = true;
    m_context->deadline = std::chrono::steady_clock::now() + kScriptBudget;
    const int result = lua_pcall(thread, 2, 0, 0);
    m_context->allowMutation = false;
    if (result != LUA_OK) {
        TUNGSTEN_LOG_ERROR("Luau", "{} [{}]: {}", instance.path, kHookNames[slot - 1], ReadError(thread));
        lua_pop(thread, 1);
        Release(instance);
        instance.failed = true;
        return false;
    }
    return true;
}

void ScriptSystem::Run(Hook hook, float dt) {
    if (!m_vm) {
        return;
    }
    for (auto it = m_instances.begin(); it != m_instances.end();) {
        if (Matches(it->first, it->second)) {
            ++it;
        } else {
            Release(it->second);
            it = m_instances.erase(it);
        }
    }
    auto scripts = m_context->world.Registry().view<const ScriptComponent>();
    for (const Entity entity : scripts) {
        const auto& script = scripts.get<const ScriptComponent>(entity);
        if (!script.IsActive() || m_instances.contains(entity)) {
            continue;
        }
        auto& instance = m_instances[entity];
        instance.path = ProjectAssetPath(script.path);
        std::string bytecode, error;
        if (!Compile(instance.path, bytecode, error) || !Load(instance, bytecode, error)) {
            instance.failed = true;
            TUNGSTEN_LOG_ERROR("Luau", "{}: {}", script.path, error);
        }
    }
    for (auto& [entity, instance] : m_instances) {
        if (instance.failed || !Matches(entity, instance)) {
            continue;
        }
        if (!instance.started) {
            instance.started = true;
            if (!Call(instance, Hook::Start, entity, 0.0f) || !Matches(entity, instance)) {
                continue;
            }
        }
        Call(instance, hook, entity, dt);
    }
}

void ScriptSystem::Update(float dt) {
    Run(Hook::Update, dt);
}

void ScriptSystem::FixedUpdate(float dt) {
    Run(Hook::FixedUpdate, dt);
}

bool ScriptSystem::ReloadByPath(const std::string& path, std::string* outError) {
    const std::string normalized = ProjectAssetPath(path);
    std::string bytecode, error;
    if (!m_vm) {
        error = "Luau VM is not initialized";
    } else if (Compile(normalized, bytecode, error)) {
        std::vector<std::pair<Instance*, Instance>> replacements;
        for (auto& [entity, instance] : m_instances) {
            if (instance.path == normalized && Matches(entity, instance)) {
                auto& replacement = replacements.emplace_back(&instance, Instance{normalized}).second;
                if (!Load(replacement, bytecode, error)) {
                    break;
                }
            }
        }
        if (replacements.empty()) {
            Instance check{normalized};
            Load(check, bytecode, error);
            Release(check);
        }
        for (auto& [old, replacement] : replacements) {
            if (error.empty()) {
                Release(*old);
                *old = std::move(replacement);
            } else {
                Release(replacement);
            }
        }
    }
    if (outError) {
        *outError = error;
    }
    return error.empty();
}

} // namespace tungsten
