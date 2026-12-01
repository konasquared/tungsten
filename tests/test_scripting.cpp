#include "engine/audio/AudioEngine.h"
#include "engine/core/HotReloader.h"
#include "engine/core/Vfs.h"
#include "engine/ecs/SceneSerializer.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/platform/Input.h"
#include "engine/render/CameraController.h"
#include "engine/render/MaterialManager.h"
#include "engine/scripting/ScriptSystem.h"

#include <cstdio>
#include <cstdlib>

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort(); \
        } \
    } while (0)

using namespace tungsten;

int main() {
    constexpr float dt = 1.0f / 60.0f;
    constexpr auto path = "user://driver.luau";
    VirtualFileSystem vfs;
    vfs.Mount("res", "", 0, std::make_shared<PhysicalMount>(TUNGSTEN_SOURCE_DIR "/assets", true));
    vfs.Mount("user", "", 0, std::make_shared<MemoryMount>());
    CHECK(vfs.WriteAllText(path, R"(
        assert(io == nil and os.execute == nil and setfenv == nil)
        local frames = 0
        return {
            start = function(self)
                assert(World.isValid(self))
                assert(World.find(World.getName(self)) == self)
            end,
            update = function(self, dt)
                frames += 1
                assert(dt > 0)
                World.setPosition(self, vector.create(frames, Input.axis("Move"), 0))
                assert(World.getWorldPosition(self).x == frames)
                if Input.pressed("Fire") then
                    Animation.play(self, "Run", 0.3, false, 1.25)
                    Audio.play(self)
                end
            end,
            fixedUpdate = function(self)
                local hit = Physics.raycast(vector.create(0, 3, 0), vector.create(0, -1, 0), 5)
                assert(hit and hit.entity == World.find("Floor"))
                assert(Physics.addForce(self, vector.create(1, 0, 0)))
                assert(Physics.addImpulse(self, vector.create(0, 1, 0)))
            end,
        }
    )"));

    World world;
    const Entity floor = world.CreateEntity("Floor");
    world.GetComponent<TransformComponent>(floor).SetPosition(Vec3{0, -0.5f, 0});
    world.AddComponent<RigidBodyComponent>(floor).type = BodyType::Static;
    world.AddComponent<ColliderComponent>(floor).halfExtents = Vec3{10, 0.5f, 10};
    const Entity first = world.CreateEntity("First");
    const Entity second = world.CreateEntity("Second");
    for (Entity entity : {first, second}) {
        world.AddComponent<ScriptComponent>(entity).path = path;
        world.AddComponent<RigidBodyComponent>(entity);
        world.AddComponent<AnimationComponent>(entity);
        world.AddComponent<AudioSourceComponent>(entity);
    }

    PhysicsWorld physics;
    CHECK(physics.Initialize());
    TransformSystem::UpdateWorldTransforms(world);
    physics.SyncEntities(world);
    physics.OptimizeBroadPhase();
    AudioEngine audio;
    AudioConfig audioConfig;
    audioConfig.preferNoDevice = true;
    audioConfig.vfs = &vfs;
    CHECK(audio.Initialize(audioConfig));
    CameraController camera;
    Input input;
    input.BindAxis("Move", SDL_SCANCODE_W, SDL_SCANCODE_S);
    input.BindAxis("MoveForward", SDL_SCANCODE_W, SDL_SCANCODE_S);
    input.BindAction("Fire", SDL_SCANCODE_SPACE);
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_W, true);
    input.InjectKey(SDL_SCANCODE_SPACE, true);
    input.Update();

    ScriptSystem scripts;
    CHECK(scripts.Initialize(world, input, physics, audio, camera, vfs));
    AssetHotReloader watcher;
    watcher.BindSubsystems(nullptr, nullptr, nullptr, &vfs, &scripts);
    watcher.WatchFile(path);

    scripts.Update(dt);
    scripts.FixedUpdate(dt);
    for (Entity entity : {first, second}) {
        CHECK((world.GetComponent<TransformComponent>(entity).position == Vec3{1, 1, 0}));
        const auto& animation = world.GetComponent<AnimationComponent>(entity);
        CHECK(animation.clip == "Run" && !animation.loop && animation.speed == 1.25f);
        CHECK(world.GetComponent<AudioSourceComponent>(entity).playRequested);
        CHECK(world.GetComponent<RigidBodyComponent>(entity).pendingForce.x == 1);
        CHECK(world.GetComponent<RigidBodyComponent>(entity).pendingImpulse.y == 1);
    }

    CHECK(vfs.WriteAllText(path, "return {update = function("));
    CHECK(watcher.Poll(0.5f) == 1);
    CHECK(!watcher.GetRecentEvents().back().success);
    scripts.Update(dt);
    CHECK(world.GetComponent<TransformComponent>(first).position.x == 2);
    CHECK(world.GetComponent<TransformComponent>(second).position.x == 2);

    CHECK(vfs.WriteAllText(path, "World.destroy(World.find('First')); return {}"));
    CHECK(watcher.Poll(0.5f) == 1);
    CHECK(!watcher.GetRecentEvents().back().success && world.IsValid(first));
    scripts.Update(dt);
    CHECK(world.GetComponent<TransformComponent>(first).position.x == 3);

    CHECK(vfs.Remove(path));
    CHECK(watcher.Poll(0.5f) == 0);
    CHECK(vfs.WriteAllText(path, R"(
        return {start = function(self) World.setPosition(self, vector.create(20, 0, 0)) end}
    )"));
    CHECK(watcher.Poll(0.5f) == 1);
    CHECK(watcher.GetRecentEvents().back().success);
    scripts.FixedUpdate(dt);
    CHECK(world.GetComponent<TransformComponent>(first).position.x == 20);
    CHECK(world.GetComponent<TransformComponent>(second).position.x == 20);

    CHECK(vfs.WriteAllText(path, "return {update = function() while true do end end}"));
    CHECK(watcher.Poll(0.5f) == 1);
    CHECK(watcher.GetRecentEvents().back().success);
    scripts.Update(dt);
    CHECK(world.GetComponent<TransformComponent>(first).position.x == 20);

    SceneAssetContext assetContext;
    assetContext.vfs = &vfs;
    SceneMetadata metadata;
    scripts.Reset();
    world.Clear();
    physics.Reset();
    CHECK(SceneSerializer::LoadFromFile("res://scenes/playertest.scene.json", world, metadata, assetContext));
    const Entity player = world.FindByName("Player");
    const Entity character = world.FindByName("Character");
    CHECK(world.GetComponent<ScriptComponent>(player).path == "res://scripts/beacon_run.luau");
    CHECK(world.GetComponent<AnimationComponent>(character).clip == "Idle");

    scripts.Update(dt);
    CHECK(world.GetComponent<CharacterControllerComponent>(player).desiredMoveDir.z < -0.9f);
    CHECK(world.GetComponent<AnimationComponent>(character).clip == "Run");
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_LSHIFT, true);
    input.BindAction("Sprint", SDL_SCANCODE_LSHIFT);
    input.Update();
    scripts.Update(dt);
    CHECK(world.GetComponent<CharacterControllerComponent>(player).sprint);
    CHECK(world.GetComponent<AnimationComponent>(character).clip == "Sprint");

    // Use keyboard input and Jolt to reach the first beacon.
    input.BindAxis("MoveRight", SDL_SCANCODE_D, SDL_SCANCODE_A);
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_A, true);
    input.InjectKey(SDL_SCANCODE_LSHIFT, false);
    input.Update();
    const Entity west = world.FindByName("Beacon West");
    CHECK(world.IsValid(west));
    for (int tick = 0; tick < 120 && world.IsValid(west); ++tick) {
        scripts.Update(dt);
        scripts.FixedUpdate(dt);
        physics.Step(world, dt);
        TransformSystem::UpdateWorldTransforms(world);
    }
    CHECK(!world.IsValid(west));

    // Place the player at the remaining targets to verify completion.
    for (const char* name : {"Beacon North", "Beacon East"}) {
        const Entity beacon = world.FindByName(name);
        CHECK(world.IsValid(beacon));
        const auto position = world.GetComponent<TransformComponent>(beacon).position;
        world.GetComponent<TransformComponent>(player).SetPosition(position + Vec3{0, 0.9f, 0});
        TransformSystem::UpdateWorldTransforms(world);
        scripts.FixedUpdate(dt);
        CHECK(!world.IsValid(beacon));
    }
    CHECK(audio.GetActiveOneShotCount() == 3);

    const std::string saved = SceneSerializer::SerializeToString(world, metadata, assetContext);
    World restored;
    CHECK(SceneSerializer::DeserializeFromString(saved, restored, metadata, assetContext));
    CHECK(restored.GetComponent<ScriptComponent>(restored.FindByName("Player")).path ==
          "res://scripts/beacon_run.luau");
    CHECK(restored.GetComponent<AnimationComponent>(restored.FindByName("Character")).clip == "Run");
}
