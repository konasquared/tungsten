#include "engine/core/Vfs.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/render/DebugDraw.h"
#include "engine/render/EnvironmentSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"
#include "engine/render/RenderContext.h"
#include "engine/render/RenderSystem.h"

#include <filament/Camera.h>
#include <filament/Engine.h>
#include <filament/Fence.h>

#include <algorithm>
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

int main() {
    VirtualFileSystem vfs;
    vfs.Mount("res", "", 0, std::make_shared<PhysicalMount>(TUNGSTEN_SOURCE_DIR "/assets", true));
    vfs.Mount("res", "compiled_materials", 10, std::make_shared<PhysicalMount>(TUNGSTEN_COMPILED_MATERIALS_DIR, true));
    RenderContext render;
    RenderConfig cfg;
    cfg.headless = true;
    cfg.width = 256;
    cfg.height = 256;
    cfg.backend = filament::backend::Backend::VULKAN;
    CHECK(render.Initialize(cfg));

    MaterialManager materials;
    CHECK(materials.Initialize(render.GetEngine(), &vfs));

    auto pbrMatc = materials.LoadPrecompiled("StandardPBR", "res://compiled_materials/standard_pbr.filamat", true);
    CHECK(pbrMatc.IsValid());
    auto pbrJit = materials.BuildStandardPBRRuntime("StandardPBR_Runtime");
    CHECK(pbrJit.IsValid());
    auto dbgMat = materials.BuildDebugLineRuntime("DebugLine_Runtime");
    CHECK(dbgMat.IsValid());

    MeshManager meshes;
    CHECK(meshes.Initialize(render.GetEngine()));
    auto boxMesh = meshes.CreateBox(Vec3{1.0f, 1.0f, 1.0f});
    auto sphereMesh = meshes.CreateSphere(0.6f, 16, 24);
    auto capsuleMesh = meshes.CreateCapsule(0.35f, 0.5f, 12, 16);
    CHECK(boxMesh.IsValid() && sphereMesh.IsValid() && capsuleMesh.IsValid());

    GltfLoader gltf;
    CHECK(gltf.Initialize(render.GetEngine(), &vfs));
    auto crateModel = gltf.LoadModel("res://models/wooden_crate.glb");
    auto beaconModel = gltf.LoadModel("res://models/beacon_monument.glb");
    CHECK(crateModel.IsValid() && beaconModel.IsValid());

    // Exercise external buffers through a memory-only prefix, including escaped URI characters.
    vfs.Mount("res", "external", 10, std::make_shared<MemoryMount>());
    CHECK(vfs.CreateDirectories("res://external/mesh"));
    const float geometry[] = {
        -1, -1, 0, 1, -1, 0, 0, 1, 0, // Positions
        0, 0, 1, 0, 0.5f, 1           // Texture coordinates
    };
    constexpr uint8_t pixelPng[] = {
        0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
        0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x06, 0x00, 0x00, 0x00, 0x1f, 0x15, 0xc4, 0x89, 0x00, 0x00, 0x00,
        0x0d, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xef, 0xe0, 0xf0,
        0x1f, 0x00, 0x06, 0x40, 0x02, 0x7f, 0x56, 0xa4, 0x2f, 0x25, 0x00, 0x00,
        0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
    };
    constexpr auto externalGltf = R"({
        "asset":{"version":"2.0"},
        "buffers":[{"uri":"../triangle%20data.bin","byteLength":60}],
        "bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36,"target":34962},
                       {"buffer":0,"byteOffset":36,"byteLength":24,"target":34962}],
        "accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3",
                      "min":[-1,-1,0],"max":[1,1,0]},
                     {"bufferView":1,"componentType":5126,"count":3,"type":"VEC2"}],
        "images":[{"uri":"pixel.png"}],
        "textures":[{"source":0}],
        "materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":0}}}],
        "meshes":[{"primitives":[{"attributes":{"POSITION":0,"TEXCOORD_0":1},"material":0}]}],
        "nodes":[{"mesh":0}],"scenes":[{"nodes":[0]}],"scene":0
    })";
    CHECK(vfs.WriteAllText("res://external/mesh/triangle.gltf", externalGltf));
    CHECK(vfs.WriteAllBytes("res://external/triangle data.bin",
                            {reinterpret_cast<const uint8_t*>(geometry), sizeof(geometry)}));
    CHECK(vfs.WriteAllBytes("res://external/mesh/pixel.png", pixelPng));
    auto externalModel = gltf.LoadModel("res://external/mesh/./triangle.gltf");
    CHECK(externalModel.IsValid() && externalModel->path == "res://external/mesh/triangle.gltf");
    auto* externalInstance = gltf.CreateInstance(externalModel, nullptr, false, false, false);
    CHECK(externalInstance);
    gltf.DestroyInstance(externalInstance);
    CHECK(vfs.Remove("res://external/triangle data.bin"));
    CHECK(!gltf.CreateInstance(externalModel, nullptr, false, false, false));
    externalModel.Reset();

    EnvironmentSystem env;
    CHECK(env.Initialize(render.GetEngine(), &vfs));
    CHECK(env.LoadKtxDirectory("res://ibl", render.GetScene()));
    CHECK(env.HasIBL() && env.HasSkybox());

    DebugDraw debugDraw;
    CHECK(debugDraw.Initialize(render.GetEngine(), dbgMat->material));

    RenderSystem renderSystem;
    CHECK(renderSystem.Initialize(render.GetEngine()));

    World world;

    Entity sun = world.CreateEntity("Sun");
    world.AddComponent<TransformComponent>(sun).Teleport(
        Vec3{0.0f, 10.0f, 0.0f},
        LookRotation(Vec3{-0.4f, -0.8f, -0.4f}));
    auto& sunLight = world.AddComponent<LightComponent>(sun);
    sunLight.type = LightType::Directional;
    sunLight.intensity = 100000.0f;
    sunLight.castShadows = true;

    Entity floor = world.CreateEntity("Floor");
    world.AddComponent<TransformComponent>(floor).Teleport(Vec3{0.0f, -0.5f, 0.0f}, QuatIdentity(), Vec3{12.0f, 0.5f, 12.0f});
    auto& floorMc = world.AddComponent<MeshComponent>(floor);
    floorMc.mesh = boxMesh;
    floorMc.material = pbrMatc;
    floorMc.baseColor = Vec4{0.25f, 0.28f, 0.32f, 1.0f};

    Entity crate = world.CreateEntity("Crate");
    world.AddComponent<TransformComponent>(crate).Teleport(Vec3{-1.4f, 0.5f, 0.0f}, QuatIdentity());
    world.AddComponent<GltfInstanceComponent>(crate).asset = crateModel;

    Entity beacon = world.CreateEntity("Beacon");
    world.AddComponent<TransformComponent>(beacon).Teleport(Vec3{1.6f, 0.0f, -1.5f}, QuatIdentity());
    world.AddComponent<GltfInstanceComponent>(beacon).asset = beaconModel;

    Entity ball = world.CreateEntity("MetallicSphere");
    world.AddComponent<TransformComponent>(ball).Teleport(Vec3{0.0f, 1.0f, 0.5f}, QuatIdentity());
    auto& ballMc = world.AddComponent<MeshComponent>(ball);
    ballMc.mesh = sphereMesh;
    ballMc.material = pbrJit;
    ballMc.baseColor = Vec4{0.95f, 0.65f, 0.25f, 1.0f};
    ballMc.metallic = 1.0f;
    ballMc.roughness = 0.2f;

    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::CapturePreviousTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);

    render.GetCamera()->setProjection(60.0, 1.0, 0.1, 200.0, filament::Camera::Fov::VERTICAL);
    render.GetCamera()->setModelMatrix(
        ComposeMatrix(Vec3{0.0f, 2.2f, 5.2f}, LookRotation(Vec3{0.0f, -0.25f, -1.0f}), Vec3{1.0f, 1.0f, 1.0f}));

    env.SyncLights(world, render.GetScene());
    renderSystem.Sync(world, render.GetScene(), &gltf);
    CHECK(renderSystem.GetMeshRenderableCount() == 2);
    CHECK(renderSystem.GetGltfInstanceCount() == 2);

    debugDraw.Clear();
    debugDraw.DrawAxes(Mat4{1.0f}, 1.5f);
    debugDraw.DrawBox(Vec3{0.0f, 1.0f, 0.5f}, Vec3{0.7f, 0.7f, 0.7f}, QuatIdentity(), Vec4{0.2f, 1.0f, 0.4f, 1.0f});
    debugDraw.Flush(render.GetScene());

    std::vector<uint8_t> rgba;
    int rendered = 0;
    for (int attempt = 0; attempt < 30 && rendered < 5; ++attempt) {
        if (render.BeginFrame()) {
            render.RenderMainView();
            render.EndFrame();
            ++rendered;
        } else {
            render.GetEngine()->flushAndWait();
        }
    }
    std::printf("test_render_headless: rendered=%d\n", rendered);
    CHECK(rendered == 5);
    CHECK(render.ReadPixels(256, 256, rgba));

    CHECK(rgba.size() == 256u * 256u * 4u);
    uint8_t minR = 255, maxR = 0, minG = 255, maxG = 0, minB = 255, maxB = 0;
    uint64_t sumLum = 0;
    for (size_t i = 0; i < rgba.size(); i += 4) {
        minR = std::min(minR, rgba[i + 0]);
        maxR = std::max(maxR, rgba[i + 0]);
        minG = std::min(minG, rgba[i + 1]);
        maxG = std::max(maxG, rgba[i + 1]);
        minB = std::min(minB, rgba[i + 2]);
        maxB = std::max(maxB, rgba[i + 2]);
        sumLum += rgba[i + 0] + rgba[i + 1] + rgba[i + 2];
    }
    std::printf("test_render_headless: backend=%s sumLum=%llu R=[%u..%u] G=[%u..%u] B=[%u..%u]\n",
                render.GetBackendName(),
                static_cast<unsigned long long>(sumLum),
                minR, maxR, minG, maxG, minB, maxB);
    CHECK(sumLum > 10000);
    CHECK((maxR - minR) > 10 || (maxG - minG) > 10 || (maxB - minB) > 10);

    // Point light illumination check under physical Sunny 16 exposure
    world.RemoveComponent<LightComponent>(sun);
    env.SetIndirectIntensity(50.0f);
    env.SyncLights(world, render.GetScene());
    for (int i = 0; i < 3; ++i) {
        if (render.BeginFrame()) {
            render.RenderMainView();
            render.EndFrame();
        } else {
            render.GetEngine()->flushAndWait();
        }
    }
    std::vector<uint8_t> darkRgba;
    CHECK(render.ReadPixels(256, 256, darkRgba));
    uint64_t darkLum = 0;
    for (size_t i = 0; i < darkRgba.size(); i += 4) {
        darkLum += darkRgba[i + 0] + darkRgba[i + 1] + darkRgba[i + 2];
    }

    Entity ptLight = world.CreateEntity("PointLightTest");
    world.GetComponent<TransformComponent>(ptLight).Teleport(Vec3{0.0f, 2.2f, 0.5f}, QuatIdentity());
    auto& ptLc = world.AddComponent<LightComponent>(ptLight);
    ptLc.type = LightType::Point;
    ptLc.color = Vec3{1.0f, 0.9f, 0.7f};
    ptLc.intensity = 5000000.0f;
    ptLc.falloffRadius = 12.0f;
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    env.SyncLights(world, render.GetScene());
    for (int i = 0; i < 3; ++i) {
        if (render.BeginFrame()) {
            render.RenderMainView();
            render.EndFrame();
        } else {
            render.GetEngine()->flushAndWait();
        }
    }
    std::vector<uint8_t> litRgba;
    CHECK(render.ReadPixels(256, 256, litRgba));
    uint64_t litLum = 0;
    for (size_t i = 0; i < litRgba.size(); i += 4) {
        litLum += litRgba[i + 0] + litRgba[i + 1] + litRgba[i + 2];
    }
    std::printf("test_render_headless: pointLight darkLum=%llu litLum=%llu\n",
                static_cast<unsigned long long>(darkLum),
                static_cast<unsigned long long>(litLum));
    CHECK(litLum > darkLum + 100000);

    // Strict teardown before Engine::destroy:
    // destroy Filament instances and renderables before releasing AssetHandles/Materials.
    renderSystem.Shutdown(render.GetScene(), &gltf);
    debugDraw.Shutdown(render.GetScene());
    env.Shutdown(render.GetScene());

    world.Clear();
    pbrMatc.Reset();
    pbrJit.Reset();
    dbgMat.Reset();
    boxMesh.Reset();
    sphereMesh.Reset();
    capsuleMesh.Reset();
    crateModel.Reset();
    beaconModel.Reset();

    gltf.Shutdown();
    meshes.Shutdown();
    materials.Shutdown();
    render.Shutdown();

    std::printf("test_render_headless: ALL CHECKS PASSED\n");
    return 0;
}
