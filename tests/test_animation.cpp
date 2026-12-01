#include "engine/core/Vfs.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/render/EnvironmentSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/RenderContext.h"
#include "engine/render/RenderSystem.h"

#include <filament/Camera.h>
#include <filament/Engine.h>
#include <filament/TransformManager.h>
#include <gltfio/FilamentAsset.h>
#include <gltfio/FilamentInstance.h>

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
    VirtualFileSystem vfs;
    vfs.Mount("res", "", 0, std::make_shared<PhysicalMount>(TUNGSTEN_SOURCE_DIR "/assets", true));
    RenderContext render;
    RenderConfig config;
    config.width = 192;
    config.height = 192;
    config.headless = true;
    config.settings.dithering = DitheringMode::None;
    CHECK(render.Initialize(config));

    GltfLoader gltf;
    CHECK(gltf.Initialize(render.GetEngine(), &vfs));
    const auto model = gltf.LoadModel("res://models/character.glb");
    CHECK(model.IsValid());

    auto* visible = gltf.CreateInstance(model, render.GetScene());
    auto* reference = gltf.CreateInstance(model, nullptr);
    CHECK(visible && reference);
    CHECK(visible->asset->getInstance()->getSkinCount() == 1);
    CHECK(model->animationClips.size() == 5);

    // Match the character's orientation in Beacon Run.
    gltf.SetInstanceTransform(visible, ComposeMatrix(
        Vec3{0, 0, 0}, QuatFromWXYZ(0.5f, -0.5f, -0.5f, 0.5f), Vec3{2, 2, 2}));
    auto& transforms = render.GetEngine()->getTransformManager();
    const auto joint = [&](GltfInstance* instance) {
        const auto entity = instance->asset->getFirstEntityByName("mixamorig:LeftArm");
        CHECK(entity && transforms.getInstance(entity));
        return transforms.getTransform(transforms.getInstance(entity));
    };

    const Mat4 bindPose = joint(visible);
    AnimationComponent playback{.clip = "Idle"};
    visible->animation.Update(&playback, 0.0f);
    const Mat4 idleStart = joint(visible);
    CHECK(idleStart != bindPose && joint(reference) == bindPose);
    visible->animation.Update(&playback, 0.35f);
    const Mat4 idle = joint(visible);
    CHECK(idle != idleStart && joint(reference) == bindPose);

    playback.clip = "Run";
    visible->animation.Update(&playback, 0.05f);
    CHECK(joint(visible) == idle);
    visible->animation.Update(&playback, 0.1f);
    const Mat4 blended = joint(visible);
    reference->animation.Update(&playback, 0.0f);
    reference->animation.Update(&playback, 0.1f);
    CHECK(blended != idle && blended != joint(reference));

    // Interrupt a cross-fade and verify its replacement starts from the displayed pose.
    playback.clip = "Sprint";
    visible->animation.Update(&playback, 0.05f);
    CHECK(joint(visible) == blended);
    visible->animation.Update(&playback, 0.21f);
    reference->animation.Reset();
    reference->animation.Update(&playback, 0.0f);
    reference->animation.Update(&playback, 0.21f);
    CHECK(joint(visible) == joint(reference));

    playback.clip = "Walk";
    playback.loop = false;
    playback.blendSeconds = 0.0f;
    visible->animation.Update(&playback, 0.0f);
    visible->animation.Update(&playback, 5.0f);
    const Mat4 finished = joint(visible);
    visible->animation.Update(&playback, 5.0f);
    CHECK(joint(visible) == finished);
    ++playback.restart;
    visible->animation.Update(&playback, 0.0f);
    CHECK(joint(visible) != finished);
    visible->animation.Update(nullptr, 0.0f);
    CHECK(joint(visible) == bindPose);

    // Render the supplied skinned mesh through ECS and compare two poses with a fixed camera.
    gltf.DestroyInstance(visible);
    gltf.DestroyInstance(reference);
    EnvironmentSystem env;
    CHECK(env.Initialize(render.GetEngine(), &vfs));
    CHECK(env.LoadKtxDirectory("res://ibl", render.GetScene()));
    env.SetIndirectIntensity(30000);
    World world;
    const Entity character = world.CreateEntity("Character");
    world.AddComponent<GltfInstanceComponent>(character).asset = model;
    world.AddComponent<AnimationComponent>(character).clip = "Run";
    world.GetComponent<TransformComponent>(character).Teleport(
        Vec3{0, 0, 0}, QuatFromWXYZ(0.5f, -0.5f, -0.5f, 0.5f), Vec3{2, 2, 2});
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    RenderSystem renderer;
    CHECK(renderer.Initialize(render.GetEngine()));
    render.GetCamera()->setProjection(45, 1, 0.1, 50, filament::Camera::Fov::VERTICAL);
    render.GetCamera()->lookAt({2.8, 1.5, -2.8}, {0, 0.9, 0});

    std::vector<uint8_t> initial, animated, frozen;
    renderer.Sync(world, render.GetScene(), &gltf);
    CHECK(renderer.GetGltfInstanceCount() == 1);
    CHECK(render.ReadPixels(config.width, config.height, initial));
    renderer.Sync(world, render.GetScene(), &gltf, 0.34f);
    CHECK(render.ReadPixels(config.width, config.height, animated));
    renderer.Sync(world, render.GetScene(), &gltf, 0.0f);
    CHECK(render.ReadPixels(config.width, config.height, frozen));
    size_t changedPixels = 0;
    for (size_t i = 0; i < initial.size(); i += 4) {
        for (size_t channel = 0; channel < 3; ++channel) {
            if (std::abs(int(initial[i + channel]) - int(animated[i + channel])) > 12) {
                ++changedPixels;
                break;
            }
        }
    }
    CHECK(changedPixels > 150);
    CHECK(frozen == animated);

    renderer.Shutdown(render.GetScene(), &gltf);
    env.Shutdown(render.GetScene());
}
