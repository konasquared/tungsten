#include "engine/scripting/ScriptBindings.h"

#include "engine/audio/AudioEngine.h"
#include "engine/core/Log.h"
#include "engine/core/Vfs.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/platform/Input.h"
#include "engine/render/CameraController.h"

#include <lua.h>
#include <lualib.h>

#include <limits>
#include <string_view>

namespace tungsten {

namespace {

ScriptContext& Context(lua_State* state) {
    return *static_cast<ScriptContext*>(lua_callbacks(state)->userdata);
}

ScriptContext& WriteContext(lua_State* state) {
    auto& ctx = Context(state);
    if (!ctx.allowMutation) {
        luaL_error(state, "engine state can only be changed from a lifecycle function");
    }
    return ctx;
}

std::string_view String(lua_State* state, int index) {
    size_t length = 0;
    const char* value = luaL_checklstring(state, index, &length);
    return {value, length};
}

Entity ReadEntity(lua_State* state, int index) {
    const double id = luaL_checknumber(state, index);
    if (!(id >= 0.0 && id <= std::numeric_limits<uint32_t>::max()) || id != std::floor(id)) {
        luaL_argerror(state, index, "expected an entity ID");
    }
    return static_cast<Entity>(static_cast<uint32_t>(id));
}

int PushEntity(lua_State* state, Entity entity) {
    if (entity == NullEntity) {
        lua_pushnil(state);
    } else {
        lua_pushnumber(state, static_cast<double>(entt::to_integral(entity)));
    }
    return 1;
}

template <typename Component>
const Component& ReadComponent(lua_State* state, int index = 1) {
    if (const auto* component = Context(state).world.TryGetComponent<Component>(ReadEntity(state, index))) {
        return *component;
    }
    luaL_argerror(state, index, "entity does not have the required component");
}

template <typename Component>
Component& WriteComponent(lua_State* state, int index = 1) {
    if (auto* component = WriteContext(state).world.TryGetComponent<Component>(ReadEntity(state, index))) {
        return *component;
    }
    luaL_argerror(state, index, "entity does not have the required component");
}

Vec3 ReadVector(lua_State* state, int index) {
    const auto* value = luaL_checkvector(state, index);
    if (!std::isfinite(value[0]) || !std::isfinite(value[1]) || !std::isfinite(value[2])) {
        luaL_argerror(state, index, "expected a finite vector");
    }
    return Vec3{value[0], value[1], value[2]};
}

int PushVector(lua_State* state, const Vec3& value) {
    lua_pushvector(state, value.x, value.y, value.z);
    return 1;
}

int PushBool(lua_State* state, bool value) {
    lua_pushboolean(state, value);
    return 1;
}

float FiniteNumber(lua_State* state, int index, float fallback) {
    const double value = luaL_optnumber(state, index, fallback);
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) {
        luaL_argerror(state, index, "expected a finite number");
    }
    return static_cast<float>(value);
}

void RegisterLibrary(lua_State* state, const char* name, const luaL_Reg* functions) {
    luaL_register(state, name, functions);
    lua_pop(state, 1);
}

} // namespace

void RegisterScriptBindings(lua_State* state) {
    const luaL_Reg world[] = {
        {"find", [](lua_State* L) {
            return PushEntity(L, Context(L).world.FindByName(String(L, 1)));
        }},
        {"isValid", [](lua_State* L) {
            return PushBool(L, !lua_isnoneornil(L, 1) && Context(L).world.IsValid(ReadEntity(L, 1)));
        }},
        {"create", [](lua_State* L) {
            return PushEntity(L, WriteContext(L).world.CreateEntity(String(L, 1)));
        }},
        {"destroy", [](lua_State* L) {
            WriteContext(L).world.DestroyEntity(ReadEntity(L, 1));
            return 0;
        }},
        {"getParent", [](lua_State* L) {
            return PushEntity(L, Context(L).world.GetParent(ReadEntity(L, 1)));
        }},
        {"setParent", [](lua_State* L) {
            const auto parent = lua_isnoneornil(L, 2) ? NullEntity : ReadEntity(L, 2);
            return PushBool(L, WriteContext(L).world.SetParent(ReadEntity(L, 1), parent));
        }},
        {"getName", [](lua_State* L) {
            const auto& name = ReadComponent<TagComponent>(L).name;
            lua_pushlstring(L, name.data(), name.size());
            return 1;
        }},
        {"setName", [](lua_State* L) {
            WriteComponent<TagComponent>(L).name = String(L, 2);
            return 0;
        }},
        {"getPosition", [](lua_State* L) {
            return PushVector(L, ReadComponent<TransformComponent>(L).position);
        }},
        {"getWorldPosition", [](lua_State* L) {
            const auto entity = ReadEntity(L, 1);
            const auto& world = Context(L).world;
            if (!world.HasComponent<TransformComponent>(entity)) {
                luaL_argerror(L, 1, "entity does not have a transform");
            }
            return PushVector(L, ExtractPosition(TransformSystem::ComputeWorldMatrix(world, entity)));
        }},
        {"setPosition", [](lua_State* L) {
            WriteComponent<TransformComponent>(L).SetPosition(ReadVector(L, 2));
            return 0;
        }},
        {"setEulerDegrees", [](lua_State* L) {
            WriteComponent<TransformComponent>(L).SetRotation(QuatFromEulerDeg(ReadVector(L, 2)));
            return 0;
        }},
        {"setScale", [](lua_State* L) {
            WriteComponent<TransformComponent>(L).SetScale(ReadVector(L, 2));
            return 0;
        }},
        {"face", [](lua_State* L) {
            const auto dir = ReadVector(L, 2);
            if (Length2(Vec2{dir.x, dir.z}) > 1e-8f) {
                WriteComponent<TransformComponent>(L).SetRotation(LookRotation(Vec3{dir.x, 0, dir.z}));
            }
            return 0;
        }},
        {"setVisible", [](lua_State* L) {
            auto& world = WriteContext(L).world;
            const auto entity = ReadEntity(L, 1);
            const bool visible = luaL_checkboolean(L, 2);
            if (auto* model = world.TryGetComponent<GltfInstanceComponent>(entity)) {
                model->visible = visible;
            }
            if (auto* mesh = world.TryGetComponent<MeshComponent>(entity)) {
                mesh->visible = visible;
            }
            return 0;
        }},
        {nullptr, nullptr}
    };

    const luaL_Reg input[] = {
        {"axis", [](lua_State* L) {
            lua_pushnumber(L, Context(L).input.GetAxis(String(L, 1)));
            return 1;
        }},
        {"down", [](lua_State* L) {
            return PushBool(L, Context(L).input.IsActionDown(String(L, 1)));
        }},
        {"pressed", [](lua_State* L) {
            return PushBool(L, Context(L).input.IsActionPressed(String(L, 1)));
        }},
        {"released", [](lua_State* L) {
            return PushBool(L, Context(L).input.IsActionReleased(String(L, 1)));
        }},
        {"cameraMove", [](lua_State* L) {
            const auto& camera = Context(L).camera;
            const float forward = std::clamp(FiniteNumber(L, 1, 0.0f), -1.0f, 1.0f);
            const float right = std::clamp(FiniteNumber(L, 2, 0.0f), -1.0f, 1.0f);
            const Vec3 direction = camera.ForwardXZ() * forward + camera.RightXZ() * right;
            return PushVector(L, direction / std::max(1.0f, Length(direction)));
        }},
        {nullptr, nullptr}
    };

    const luaL_Reg physics[] = {
        {"addForce", [](lua_State* L) {
            auto& body = WriteComponent<RigidBodyComponent>(L);
            const Vec3 force = ReadVector(L, 2);
            if (body.type == BodyType::Dynamic) {
                body.pendingForce += force;
            }
            return PushBool(L, body.type == BodyType::Dynamic);
        }},
        {"addImpulse", [](lua_State* L) {
            auto& body = WriteComponent<RigidBodyComponent>(L);
            const Vec3 impulse = ReadVector(L, 2);
            if (body.type == BodyType::Dynamic) {
                body.pendingImpulse += impulse;
            }
            return PushBool(L, body.type == BodyType::Dynamic);
        }},
        {"raycast", [](lua_State* L) {
            const Vec3 origin = ReadVector(L, 1);
            const Vec3 direction = ReadVector(L, 2);
            const auto ignore = lua_isnoneornil(L, 4) ? NullEntity : ReadEntity(L, 4);
            const auto hit = Context(L).physics.Raycast(origin, direction, FiniteNumber(L, 3, 0.0f),
                                                      ignore, luaL_optboolean(L, 5, false));
            if (!hit.hit) {
                lua_pushnil(L);
                return 1;
            }
            lua_createtable(L, 0, 4);
            PushEntity(L, hit.entity);
            lua_setfield(L, -2, "entity");
            PushVector(L, hit.point);
            lua_setfield(L, -2, "point");
            PushVector(L, hit.normal);
            lua_setfield(L, -2, "normal");
            lua_pushnumber(L, hit.distance);
            lua_setfield(L, -2, "distance");
            return 1;
        }},
        {"moveCharacter", [](lua_State* L) {
            auto& character = WriteComponent<CharacterControllerComponent>(L);
            const Vec3 direction = ReadVector(L, 2);
            const bool sprint = luaL_optboolean(L, 3, false);
            character.desiredMoveDir = direction;
            character.sprint = sprint;
            return 0;
        }},
        {"jump", [](lua_State* L) {
            auto& character = WriteComponent<CharacterControllerComponent>(L);
            const bool canJump = character.grounded && !character.jumpRequested;
            if (canJump) {
                character.jumpRequested = true;
            }
            return PushBool(L, canJump);
        }},
        {"isGrounded", [](lua_State* L) {
            return PushBool(L, ReadComponent<CharacterControllerComponent>(L).grounded);
        }},
        {nullptr, nullptr}
    };

    const luaL_Reg audio[] = {
        {"play", [](lua_State* L) {
            auto& source = WriteComponent<AudioSourceComponent>(L);
            source.playRequested = true;
            source.stopRequested = false;
            source.pauseRequested = false;
            return 0;
        }},
        {"stop", [](lua_State* L) {
            auto& source = WriteComponent<AudioSourceComponent>(L);
            source.stopRequested = true;
            source.playRequested = false;
            source.pauseRequested = false;
            return 0;
        }},
        {"isPlaying", [](lua_State* L) {
            return PushBool(L, ReadComponent<AudioSourceComponent>(L).isPlaying);
        }},
        {"play2D", [](lua_State* L) {
            auto& audio = WriteContext(L).audio;
            const auto path = String(L, 1);
            const float volume = std::max(0.0f, FiniteNumber(L, 2, 1.0f));
            return PushBool(L, audio.PlayOneShot2D(audio.LoadClip(ProjectAssetPath(path)), volume));
        }},
        {"play3D", [](lua_State* L) {
            auto& audio = WriteContext(L).audio;
            const auto path = String(L, 1);
            const Vec3 position = ReadVector(L, 2);
            const float volume = std::max(0.0f, FiniteNumber(L, 3, 1.0f));
            return PushBool(L, audio.PlayOneShot3D(audio.LoadClip(ProjectAssetPath(path)), position, volume));
        }},
        {nullptr, nullptr}
    };

    const luaL_Reg animation[] = {
        {"play", [](lua_State* L) {
            auto& animation = WriteComponent<AnimationComponent>(L);
            const auto clip = String(L, 2);
            const float blend = std::max(0.0f, FiniteNumber(L, 3, animation.blendSeconds));
            const bool loop = luaL_optboolean(L, 4, animation.loop);
            const float speed = std::max(0.0f, FiniteNumber(L, 5, animation.speed));
            const bool restart = luaL_optboolean(L, 6, false);
            animation.clip = clip;
            animation.blendSeconds = blend;
            animation.loop = loop;
            animation.speed = speed;
            if (restart) {
                ++animation.restart;
            }
            return 0;
        }},
        {"stop", [](lua_State* L) {
            WriteComponent<AnimationComponent>(L).clip.clear();
            return 0;
        }},
        {nullptr, nullptr}
    };

    RegisterLibrary(state, "World", world);
    RegisterLibrary(state, "Input", input);
    RegisterLibrary(state, "Physics", physics);
    RegisterLibrary(state, "Audio", audio);
    RegisterLibrary(state, "Animation", animation);
    lua_pushcfunction(state, [](lua_State* L) {
        std::string message;
        const int count = lua_gettop(L);
        for (int i = 1; i <= count; ++i) {
            size_t length = 0;
            const char* value = luaL_tolstring(L, i, &length);
            if (i > 1) {
                message += '\t';
            }
            message.append(value, length);
            lua_pop(L, 1);
        }
        TUNGSTEN_LOG_INFO("Luau", "{}", message);
        return 0;
    }, "print");
    lua_setglobal(state, "print");
}

} // namespace tungsten
