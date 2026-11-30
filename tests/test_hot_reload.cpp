#include "engine/audio/AudioEngine.h"
#include "engine/core/HotReloader.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/render/EnvironmentSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"
#include "engine/render/RenderContext.h"
#include "engine/render/RenderSystem.h"

#include <filament/Camera.h>
#include <filament/Engine.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

using namespace tungsten;

namespace {

std::string ResolveAsset(const std::string& rel) {
    namespace fs = std::filesystem;
    const fs::path p1 = fs::path("assets") / rel;
    if (fs::exists(p1)) {
        return p1.string();
    }
#ifdef TUNGSTEN_SOURCE_DIR
    const fs::path p2 = fs::path(TUNGSTEN_SOURCE_DIR) / "assets" / rel;
    if (fs::exists(p2)) {
        return p2.string();
    }
#endif
    return p1.string();
}

void BumpFileTimestamp(const std::filesystem::path& p) {
    std::error_code ec;
    const auto now = std::filesystem::file_time_type::clock::now();
    std::filesystem::last_write_time(p, now + std::chrono::seconds(2), ec);
}

} // namespace

int main() {
    namespace fs = std::filesystem;
    const fs::path tempDir = fs::temp_directory_path() / "tungsten_hot_reload_test";
    fs::remove_all(tempDir);
    fs::create_directories(tempDir);

    const fs::path tempMat = tempDir / "test_pbr.mat";
    const fs::path tempGlb = tempDir / "test_crate.glb";
    const fs::path tempWav = tempDir / "test_clip.wav";

    fs::copy_file(ResolveAsset("materials/standard_pbr.mat"), tempMat, fs::copy_options::overwrite_existing);
    fs::copy_file(ResolveAsset("models/wooden_crate.glb"), tempGlb, fs::copy_options::overwrite_existing);
    fs::copy_file(ResolveAsset("audio/pickup.wav"), tempWav, fs::copy_options::overwrite_existing);

    RenderContext render;
    RenderConfig cfg;
    cfg.headless = true;
    cfg.width = 128;
    cfg.height = 128;
    cfg.backend = filament::backend::Backend::VULKAN;
    CHECK(render.Initialize(cfg));

    MaterialManager materials;
    CHECK(materials.Initialize(render.GetEngine()));
    std::string matErr;
    auto matHandle = materials.LoadFromMatFile("TempPBR", tempMat.string(), true, &matErr);
    CHECK(matHandle.IsValid());
    CHECK(matHandle->version == 1);
    filament::Material* initialMatPtr = matHandle->material;
    CHECK(initialMatPtr != nullptr);

    MeshManager meshes;
    CHECK(meshes.Initialize(render.GetEngine()));
    auto boxMesh = meshes.CreateBox(Vec3{1.0f, 1.0f, 1.0f}, "UnitBox");
    CHECK(boxMesh.IsValid());

    GltfLoader gltf;
    CHECK(gltf.Initialize(render.GetEngine()));
    auto gltfHandle = gltf.LoadModel(tempGlb.string());
    CHECK(gltfHandle.IsValid());
    CHECK(gltfHandle->version == 1);

    AudioEngine audio;
    AudioConfig acfg;
    acfg.preferNoDevice = true;
    CHECK(audio.Initialize(acfg));
    auto audioHandle = audio.LoadClip(tempWav.string());
    CHECK(audioHandle.IsValid());
    CHECK(audioHandle->version == 1);

    EnvironmentSystem env;
    CHECK(env.Initialize(render.GetEngine()));
    env.SetupProceduralFallback(render.GetScene());

    RenderSystem renderSystem;
    CHECK(renderSystem.Initialize(render.GetEngine()));

    World world;
    Entity boxEnt = world.CreateEntity("TestBox");
    world.GetComponent<TransformComponent>(boxEnt).Teleport(Vec3{-1.0f, 0.0f, 0.0f}, QuatIdentity());
    auto& mc = world.AddComponent<MeshComponent>(boxEnt);
    mc.mesh = boxMesh;
    mc.material = matHandle;

    Entity gltfEnt = world.CreateEntity("TestCrate");
    world.GetComponent<TransformComponent>(gltfEnt).Teleport(Vec3{1.0f, 0.0f, 0.0f}, QuatIdentity());
    world.AddComponent<GltfInstanceComponent>(gltfEnt).asset = gltfHandle;

    Entity audEnt = world.CreateEntity("TestAudio");
    auto& asc = world.AddComponent<AudioSourceComponent>(audEnt);
    asc.clip = audioHandle;

    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);

    render.GetCamera()->setProjection(60.0, 1.0, 0.1, 100.0, filament::Camera::Fov::VERTICAL);
    render.GetCamera()->setModelMatrix(ComposeMatrix(Vec3{0.0f, 1.5f, 5.0f}, QuatIdentity(), Vec3{1, 1, 1}));

    renderSystem.Sync(world, render.GetScene(), &gltf);
    audio.Update(world);

    for (int i = 0; i < 3; ++i) {
        if (render.BeginFrame()) {
            render.RenderMainView();
            render.EndFrame();
        } else {
            render.GetEngine()->flushAndWait();
        }
    }

    AssetHotReloader reloader;
    reloader.BindSubsystems(&materials, &gltf, &audio);
    reloader.SetPollInterval(0.05f);
    reloader.WatchFile(tempMat.string(), HotReloadAssetType::Material);
    reloader.WatchFile(tempGlb.string(), HotReloadAssetType::GltfModel);
    reloader.WatchFile(tempWav.string(), HotReloadAssetType::AudioClip);
    CHECK(reloader.GetWatchedFileCount() == 3);

    // 1. Modify .mat with valid change -> reload succeeds, version increments, handle stays valid
    {
        std::ofstream out(tempMat, std::ios::binary | std::ios::trunc);
        out << R"(material {
    name : StandardPBR_Edited,
    shadingModel : lit,
    doubleSided : true,
    parameters : [
        { type : float4, name : baseColor },
        { type : float, name : metallic },
        { type : float, name : roughness },
        { type : float, name : reflectance },
        { type : float4, name : emissive }
    ]
}
fragment {
    void material(inout MaterialInputs material) {
        prepareMaterial(material);
        material.baseColor = materialParams.baseColor;
        material.metallic = materialParams.metallic;
        material.roughness = materialParams.roughness;
        material.reflectance = materialParams.reflectance;
        material.emissive = materialParams.emissive;
    }
}
)";
    }
    BumpFileTimestamp(tempMat);
    const size_t reloadedMat = reloader.Poll(0.1f);
    CHECK(reloadedMat == 1);
    CHECK(matHandle.IsValid());
    CHECK(matHandle->version == 2);
    CHECK(matHandle->material != nullptr);
    CHECK(matHandle->material != initialMatPtr);
    filament::Material* v2MatPtr = matHandle->material;

    renderSystem.Sync(world, render.GetScene(), &gltf);
    materials.FlushRetiredMaterials();

    for (int i = 0; i < 2; ++i) {
        if (render.BeginFrame()) {
            render.RenderMainView();
            render.EndFrame();
        } else {
            render.GetEngine()->flushAndWait();
        }
    }

    // 2. Write invalid syntax into .mat -> reload fails cleanly and preserves v2MatPtr
    {
        std::ofstream out(tempMat, std::ios::binary | std::ios::trunc);
        out << "this is invalid material syntax {{{ !!!";
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    BumpFileTimestamp(tempMat);
    {
        std::error_code ec;
        fs::last_write_time(tempMat, fs::file_time_type::clock::now() + std::chrono::seconds(5), ec);
    }
    const size_t failedPoll = reloader.Poll(0.1f);
    CHECK(failedPoll == 1);
    CHECK(matHandle.IsValid());
    CHECK(matHandle->version == 2);
    CHECK(matHandle->material == v2MatPtr);
    CHECK(!reloader.GetRecentEvents().empty());
    CHECK(reloader.GetRecentEvents().back().success == false);

    // 3. Hot-reload .glb and .wav
    {
        std::error_code ec;
        fs::last_write_time(tempGlb, fs::file_time_type::clock::now() + std::chrono::seconds(4), ec);
        fs::last_write_time(tempWav, fs::file_time_type::clock::now() + std::chrono::seconds(4), ec);
    }
    const size_t reloadedAssets = reloader.Poll(0.1f);
    CHECK(reloadedAssets == 2);
    CHECK(gltfHandle.IsValid() && gltfHandle->version == 2);
    CHECK(audioHandle.IsValid() && audioHandle->version == 2);

    renderSystem.Sync(world, render.GetScene(), &gltf);
    audio.Update(world);

    renderSystem.Shutdown(render.GetScene(), &gltf);
    env.Shutdown(render.GetScene());
    world.Clear();
    boxMesh.Reset();
    matHandle.Reset();
    gltfHandle.Reset();
    audioHandle.Reset();
    audio.Shutdown();
    gltf.Shutdown();
    meshes.Shutdown();
    materials.Shutdown();
    render.Shutdown();

    fs::remove_all(tempDir);
    std::printf("test_hot_reload: ALL CHECKS PASSED\n");
    return 0;
}
