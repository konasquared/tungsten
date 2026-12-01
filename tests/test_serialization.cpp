#include "engine/audio/AudioEngine.h"
#include "engine/core/Vfs.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/SceneSerializer.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/render/EnvironmentSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"
#include "engine/render/RenderContext.h"
#include "engine/render/RenderSystem.h"

#include <filament/Camera.h>
#include <filament/Engine.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

using namespace tungsten;

namespace {

bool Near(float a, float b, float eps = 1e-3f) {
    return std::abs(a - b) <= eps;
}

bool NearVec3(const Vec3& a, const Vec3& b, float eps = 1e-3f) {
    return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
}

void TestPureEcsRoundTrip() {
    World src;
    SceneMetadata srcMeta;
    srcMeta.name = "Hierarchy & All Components";
    srcMeta.iblDirectory = "ibl";
    srcMeta.indirectIntensity = 42000.0f;
    srcMeta.clearColor = Vec4{0.1f, 0.2f, 0.3f, 1.0f};
    srcMeta.gravity = Vec3{0.0f, -12.0f, 0.0f};

    Entity root = src.CreateEntity("RootObj");
    src.GetComponent<TransformComponent>(root).Teleport(
        Vec3{1.0f, 2.0f, 3.0f},
        QuatFromEulerDeg(Vec3{15.0f, 45.0f, 0.0f}),
        Vec3{2.0f, 2.0f, 2.0f});
    auto& rootLight = src.AddComponent<LightComponent>(root);
    rootLight.type = LightType::Spot;
    rootLight.color = Vec3{0.2f, 0.8f, 1.0f};
    rootLight.intensity = 55000.0f;
    rootLight.falloffRadius = 18.0f;
    rootLight.innerConeRad = 0.25f;
    rootLight.outerConeRad = 0.65f;
    rootLight.castShadows = true;

    Entity c1 = src.CreateEntity("Child_First");
    src.GetComponent<TransformComponent>(c1).Teleport(Vec3{0.0f, 1.0f, 0.0f}, QuatIdentity());
    auto& c1Rb = src.AddComponent<RigidBodyComponent>(c1);
    c1Rb.type = BodyType::Dynamic;
    c1Rb.mass = 15.0f;
    c1Rb.lockRotationY = true;
    auto& c1Col = src.AddComponent<ColliderComponent>(c1);
    c1Col.shape = ColliderShapeType::Capsule;
    c1Col.radius = 0.4f;
    c1Col.halfHeight = 0.8f;
    c1Col.isTrigger = true;

    Entity c2 = src.CreateEntity("Child_Second");
    src.GetComponent<TransformComponent>(c2).Teleport(Vec3{2.0f, 0.0f, -1.0f}, QuatIdentity());
    auto& c2Cam = src.AddComponent<CameraComponent>(c2);
    c2Cam.mode = CameraMode::Orbit;
    c2Cam.fovYDeg = 72.0f;
    c2Cam.primary = true;
    auto& c2Al = src.AddComponent<AudioListenerComponent>(c2);
    c2Al.active = true;
    c2Al.masterGain = 0.75f;

    Entity c3 = src.CreateEntity("Child_Third");
    auto& c3Char = src.AddComponent<CharacterControllerComponent>(c3);
    c3Char.moveSpeed = 9.5f;
    c3Char.jumpSpeed = 8.0f;

    // Note: SetParent prepends to firstChild, so attach c3, c2, c1 to verify order [c1, c2, c3]
    CHECK(src.SetParent(c3, root));
    CHECK(src.SetParent(c2, root));
    CHECK(src.SetParent(c1, root));
    const auto origChildren = src.GetChildren(root);
    CHECK(origChildren.size() == 3);
    CHECK(origChildren[0] == c1 && origChildren[1] == c2 && origChildren[2] == c3);

    TransformSystem::UpdateWorldTransforms(src);

    const std::string jsonStr = SceneSerializer::SerializeToString(src, srcMeta);
    CHECK(!jsonStr.empty());

    VirtualFileSystem vfs;
    vfs.Mount("user", "", 0, std::make_shared<MemoryMount>());
    SceneAssetContext ctx;
    ctx.vfs = &vfs;
    constexpr auto path = "user://scenes/roundtrip.scene.json";
    std::string err;
    CHECK(SceneSerializer::SaveToFile(path, src, srcMeta, ctx, &err));

    World dst;
    SceneMetadata dstMeta;
    CHECK(SceneSerializer::LoadFromFile(path, dst, dstMeta, ctx, &err));
    CHECK(dstMeta.iblDirectory == "res://ibl");

    CHECK(dstMeta.name == srcMeta.name);
    CHECK(Near(dstMeta.indirectIntensity, 42000.0f));
    CHECK(NearVec3(dstMeta.gravity, Vec3{0.0f, -12.0f, 0.0f}));
    CHECK(dst.EntityCount() == src.EntityCount());

    Entity dstRoot = dst.FindByName("RootObj");
    CHECK(dst.IsValid(dstRoot));
    const auto& dstRootTc = dst.GetComponent<TransformComponent>(dstRoot);
    CHECK(NearVec3(dstRootTc.position, Vec3{1.0f, 2.0f, 3.0f}));
    CHECK(NearVec3(dstRootTc.scale, Vec3{2.0f, 2.0f, 2.0f}));
    CHECK(dst.GetComponent<LightComponent>(dstRoot).type == LightType::Spot);
    CHECK(dst.GetComponent<LightComponent>(dstRoot).castShadows == true);

    const auto dstChildren = dst.GetChildren(dstRoot);
    CHECK(dstChildren.size() == 3);
    CHECK(dst.GetComponent<TagComponent>(dstChildren[0]).name == "Child_First");
    CHECK(dst.GetComponent<TagComponent>(dstChildren[1]).name == "Child_Second");
    CHECK(dst.GetComponent<TagComponent>(dstChildren[2]).name == "Child_Third");

    CHECK(dst.GetComponent<RigidBodyComponent>(dstChildren[0]).mass == 15.0f);
    CHECK(dst.GetComponent<RigidBodyComponent>(dstChildren[0]).lockRotationY == true);
    CHECK(dst.GetComponent<ColliderComponent>(dstChildren[0]).shape == ColliderShapeType::Capsule);
    CHECK(dst.GetComponent<ColliderComponent>(dstChildren[0]).isTrigger == true);
    CHECK(dst.GetComponent<CameraComponent>(dstChildren[1]).fovYDeg == 72.0f);
    CHECK(Near(dst.GetComponent<AudioListenerComponent>(dstChildren[1]).masterGain, 0.75f));
    CHECK(Near(dst.GetComponent<CharacterControllerComponent>(dstChildren[2]).moveSpeed, 9.5f));

    // Malformed JSON error handling
    World badWorld;
    SceneMetadata badMeta;
    err.clear();
    CHECK(!SceneSerializer::DeserializeFromString("{ invalid json !!!", badWorld, badMeta, {}, &err));
    CHECK(!err.empty());
}

void TestFullHeadlessRoundTripAndPlaygroundLoad() {
    VirtualFileSystem vfs;
    vfs.Mount("res", "", 0, std::make_shared<PhysicalMount>(TUNGSTEN_SOURCE_DIR "/assets", true));
    RenderContext render;
    RenderConfig cfg;
    cfg.headless = true;
    cfg.width = 192;
    cfg.height = 192;
    cfg.backend = filament::backend::Backend::VULKAN;
    CHECK(render.Initialize(cfg));

    MaterialManager materials;
    CHECK(materials.Initialize(render.GetEngine(), &vfs));
    auto pbrMat = materials.LoadFromMatFile("StandardPBR", "res://materials/standard_pbr.mat", true);
    CHECK(pbrMat.IsValid());

    MeshManager meshes;
    CHECK(meshes.Initialize(render.GetEngine()));
    auto boxMesh = meshes.CreateBox(Vec3{1.0f, 1.0f, 1.0f}, "UnitBox");
    auto sphereMesh = meshes.CreateSphere(0.75f, 16, 24, "TestSphere");
    CHECK(boxMesh.IsValid() && sphereMesh.IsValid());

    GltfLoader gltf;
    CHECK(gltf.Initialize(render.GetEngine(), &vfs));

    EnvironmentSystem env;
    CHECK(env.Initialize(render.GetEngine(), &vfs));

    AudioEngine audio;
    AudioConfig acfg;
    acfg.preferNoDevice = true;
    acfg.vfs = &vfs;
    CHECK(audio.Initialize(acfg));

    PhysicsWorld physics;
    CHECK(physics.Initialize());

    RenderSystem renderSystem;
    CHECK(renderSystem.Initialize(render.GetEngine()));

    SceneAssetContext ctx{};
    ctx.meshes = &meshes;
    ctx.materials = &materials;
    ctx.gltf = &gltf;
    ctx.audio = &audio;
    ctx.env = &env;
    ctx.filamentScene = render.GetScene();
    ctx.physics = &physics;
    ctx.vfs = &vfs;
    ctx.defaultPbrMaterial = pbrMat;

    // 1. Load default_playground.scene.json and render it
    World playgroundWorld;
    SceneMetadata playgroundMeta;
    std::string err;
    CHECK(SceneSerializer::LoadFromFile(
        "res://scenes/default_playground.scene.json",
        playgroundWorld,
        playgroundMeta,
        ctx,
        &err));
    CHECK(playgroundWorld.EntityCount() >= 10);
    CHECK(playgroundWorld.IsValid(playgroundWorld.FindByName("BeaconMonument")));
    CHECK(playgroundWorld.IsValid(playgroundWorld.FindByName("Player")));
    CHECK(env.HasIBL());

    // 2. Serialize, reset MeshManager to prove primitive reconstruction, deserialize, and render
    const std::string serialized = SceneSerializer::SerializeToString(playgroundWorld, playgroundMeta, ctx);
    CHECK(playgroundMeta.iblDirectory == "res://ibl");
    CHECK(serialized.find("res://models/") != std::string::npos);
    CHECK(serialized.find("res://audio/") != std::string::npos);
    CHECK(serialized.find("res://materials/") != std::string::npos);
    playgroundWorld.Clear();
    boxMesh.Reset();
    sphereMesh.Reset();
    meshes.Shutdown();
    CHECK(meshes.Initialize(render.GetEngine()));

    World reloadedWorld;
    SceneMetadata reloadedMeta;
    CHECK(SceneSerializer::DeserializeFromString(serialized, reloadedWorld, reloadedMeta, ctx, &err));
    CHECK(reloadedWorld.EntityCount() >= 10);

    Entity floorEnt = reloadedWorld.FindByName("Floor");
    CHECK(reloadedWorld.IsValid(floorEnt));
    CHECK(reloadedWorld.HasComponent<MeshComponent>(floorEnt));
    CHECK(reloadedWorld.GetComponent<MeshComponent>(floorEnt).mesh.IsValid());

    Entity crateEnt = reloadedWorld.FindByName("Crate_1");
    CHECK(reloadedWorld.IsValid(crateEnt));
    CHECK(reloadedWorld.GetComponent<GltfInstanceComponent>(crateEnt).asset.IsValid());

    Entity monumentEnt = reloadedWorld.FindByName("BeaconMonument");
    CHECK(reloadedWorld.IsValid(monumentEnt));
    CHECK(reloadedWorld.GetComponent<AudioSourceComponent>(monumentEnt).clip.IsValid());

    render.GetCamera()->setProjection(60.0, 1.0, 0.1, 200.0, filament::Camera::Fov::VERTICAL);
    render.GetCamera()->setModelMatrix(
        ComposeMatrix(Vec3{0.0f, 3.5f, 9.0f}, LookRotation(Vec3{0.0f, -0.3f, -1.0f}), Vec3{1.0f, 1.0f, 1.0f}));

    env.SyncLights(reloadedWorld, render.GetScene());
    renderSystem.Sync(reloadedWorld, render.GetScene(), &gltf);
    CHECK(renderSystem.GetMeshRenderableCount() >= 3);
    CHECK(renderSystem.GetGltfInstanceCount() >= 4);

    int rendered = 0;
    for (int i = 0; i < 20 && rendered < 3; ++i) {
        if (render.BeginFrame()) {
            render.RenderMainView();
            render.EndFrame();
            ++rendered;
        } else {
            render.GetEngine()->flushAndWait();
        }
    }
    CHECK(rendered == 3);

    std::vector<uint8_t> rgba;
    CHECK(render.ReadPixels(192, 192, rgba));
    uint64_t sumLum = 0;
    for (size_t i = 0; i < rgba.size(); i += 4) {
        sumLum += rgba[i] + rgba[i + 1] + rgba[i + 2];
    }
    CHECK(sumLum > 5000);

    renderSystem.Shutdown(render.GetScene(), &gltf);
    env.Shutdown(render.GetScene());
    reloadedWorld.Clear();
    pbrMat.Reset();
    physics.Shutdown();
    audio.Shutdown();
    gltf.Shutdown();
    meshes.Shutdown();
    materials.Shutdown();
    render.Shutdown();
}

} // namespace

int main() {
    TestPureEcsRoundTrip();
    TestFullHeadlessRoundTripAndPlaygroundLoad();
    std::printf("test_serialization: ALL CHECKS PASSED\n");
    return 0;
}
