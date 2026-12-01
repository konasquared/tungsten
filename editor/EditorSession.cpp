#include "editor/EditorSession.h"

#include "engine/core/Vfs.h"
#include "engine/audio/AudioEngine.h"
#include "engine/audio/AudioTypes.h"
#include "engine/core/Log.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/render/EnvironmentSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"

#include <vector>

namespace tungsten {

namespace {

void CopyEntityComponents(World& world, Entity src, Entity dst) {
    if (const auto* tc = world.TryGetComponent<TransformComponent>(src)) {
        auto& dstTc = world.GetComponent<TransformComponent>(dst);
        dstTc.Teleport(tc->position, tc->rotation, tc->scale);
        dstTc.interpolate = tc->interpolate;
    }
    if (const auto* mc = world.TryGetComponent<MeshComponent>(src)) {
        world.AddComponent<MeshComponent>(dst, *mc);
    }
    if (const auto* gc = world.TryGetComponent<GltfInstanceComponent>(src)) {
        world.AddComponent<GltfInstanceComponent>(dst, *gc);
    }
    if (const auto* animation = world.TryGetComponent<AnimationComponent>(src)) {
        auto& copy = world.AddComponent<AnimationComponent>(dst, *animation);
        copy.restart = 0;
    }
    if (const auto* script = world.TryGetComponent<ScriptComponent>(src)) {
        world.AddComponent<ScriptComponent>(dst, *script);
    }
    if (const auto* lc = world.TryGetComponent<LightComponent>(src)) {
        world.AddComponent<LightComponent>(dst, *lc);
    }
    if (const auto* cc = world.TryGetComponent<CameraComponent>(src)) {
        CameraComponent copy = *cc;
        copy.primary = false;
        world.AddComponent<CameraComponent>(dst, copy);
    }
    if (const auto* rb = world.TryGetComponent<RigidBodyComponent>(src)) {
        RigidBodyComponent copy = *rb;
        copy.joltBodyId = InvalidBodyId;
        world.AddComponent<RigidBodyComponent>(dst, copy);
    }
    if (const auto* col = world.TryGetComponent<ColliderComponent>(src)) {
        world.AddComponent<ColliderComponent>(dst, *col);
    }
    if (const auto* ccc = world.TryGetComponent<CharacterControllerComponent>(src)) {
        CharacterControllerComponent copy = *ccc;
        copy.grounded = false;
        world.AddComponent<CharacterControllerComponent>(dst, copy);
    }
    if (const auto* asc = world.TryGetComponent<AudioSourceComponent>(src)) {
        AudioSourceComponent copy = *asc;
        copy.isPlaying = false;
        copy.playRequested = false;
        copy.stopRequested = false;
        copy.pauseRequested = false;
        world.AddComponent<AudioSourceComponent>(dst, copy);
    }
    if (const auto* alc = world.TryGetComponent<AudioListenerComponent>(src)) {
        world.AddComponent<AudioListenerComponent>(dst, *alc);
    }
}

void SyncWorldImmediate(World& world, const SceneAssetContext& ctx) {
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::CapturePreviousTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    if (ctx.physics) {
        ctx.physics->SyncEntities(world);
        ctx.physics->OptimizeBroadPhase();
    }
}

} // namespace

void EditorSession::NewScene(World& world, const SceneAssetContext& ctx) {
    if (m_playMode != EditorPlayMode::Edit) {
        StopPlayMode(world, ctx);
    }
    if (ctx.audio) {
        ctx.audio->StopAll();
    }
    if (ctx.physics) {
        ctx.physics->Reset();
    }

    world.Clear();
    m_metadata = SceneMetadata{};
    m_metadata.name = "Untitled Scene";
    m_currentScenePath.clear();
    m_selectedEntity = NullEntity;
    m_dirty = false;

    // Default Sun
    Entity sun = world.CreateEntity("Sun");
    world.GetComponent<TransformComponent>(sun).Teleport(
        Vec3{0.0f, 12.0f, 0.0f},
        LookRotation(Vec3{-0.4f, -0.8f, -0.4f}));
    auto& sunLight = world.AddComponent<LightComponent>(sun);
    sunLight.type = LightType::Directional;
    sunLight.intensity = 100000.0f;
    sunLight.castShadows = true;

    // Default Floor
    Entity floor = world.CreateEntity("Floor");
    world.GetComponent<TransformComponent>(floor).Teleport(
        Vec3{0.0f, -0.5f, 0.0f},
        QuatIdentity(),
        Vec3{16.0f, 0.5f, 16.0f});
    auto& floorMc = world.AddComponent<MeshComponent>(floor);
    if (ctx.meshes) {
        floorMc.mesh = ctx.meshes->CreateBox(Vec3{1.0f, 1.0f, 1.0f}, "UnitBox");
    }
    floorMc.material = ctx.defaultPbrMaterial;
    floorMc.baseColor = Vec4{0.25f, 0.28f, 0.32f, 1.0f};
    floorMc.roughness = 0.85f;
    floorMc.castShadows = false;
    auto& floorRb = world.AddComponent<RigidBodyComponent>(floor);
    floorRb.type = BodyType::Static;
    auto& floorCol = world.AddComponent<ColliderComponent>(floor);
    floorCol.shape = ColliderShapeType::Box;
    floorCol.halfExtents = Vec3{16.0f, 0.5f, 16.0f};

    // Default Camera
    Entity cam = world.CreateEntity("MainCamera");
    world.GetComponent<TransformComponent>(cam).Teleport(Vec3{0.0f, 4.0f, 10.0f}, QuatIdentity());
    world.AddComponent<CameraComponent>(cam);
    world.AddComponent<AudioListenerComponent>(cam);

    if (ctx.physics) {
        ctx.physics->SetGravity(m_metadata.gravity);
    }
    if (ctx.env && ctx.filamentScene && !m_metadata.iblDirectory.empty()) {
        ctx.env->LoadKtxDirectory(m_metadata.iblDirectory, ctx.filamentScene);
        ctx.env->SetIndirectIntensity(m_metadata.indirectIntensity);
    }

    SyncWorldImmediate(world, ctx);
}

bool EditorSession::OpenScene(
    const std::string& path,
    World& world,
    const SceneAssetContext& ctx,
    std::string* outError) {
    if (m_playMode != EditorPlayMode::Edit) {
        StopPlayMode(world, ctx);
    }
    if (ctx.audio) {
        ctx.audio->StopAll();
    }
    if (ctx.physics) {
        ctx.physics->Reset();
    }

    const std::string targetPath = ctx.vfs ? NormalizeVirtualPath(path).value_or("") : path;
    World loadedWorld;
    SceneMetadata loadedMeta;
    if (!SceneSerializer::LoadFromFile(targetPath, loadedWorld, loadedMeta, ctx, outError)) {
        return false;
    }

    world = std::move(loadedWorld);
    m_metadata = std::move(loadedMeta);
    m_currentScenePath = targetPath;
    m_selectedEntity = NullEntity;
    m_dirty = false;

    SyncWorldImmediate(world, ctx);
    TUNGSTEN_LOG_INFO("Editor", "Opened scene '{}'", path);
    return true;
}

bool EditorSession::SaveScene(
    const std::string& path,
    const World& world,
    const SceneAssetContext& ctx,
    std::string* outError) {
    if (m_playMode != EditorPlayMode::Edit) {
        if (outError) {
            *outError = "Stop Play mode before saving the scene.";
        }
        return false;
    }
    std::string targetPath = path.empty() ? m_currentScenePath : path;
    if (ctx.vfs) {
        targetPath = NormalizeVirtualPath(targetPath).value_or("");
    }
    if (targetPath.empty()) {
        if (outError) {
            *outError = "No scene file path specified.";
        }
        return false;
    }
    if (!SceneSerializer::SaveToFile(targetPath, world, m_metadata, ctx, outError)) {
        return false;
    }
    m_currentScenePath = targetPath;
    m_dirty = false;
    TUNGSTEN_LOG_INFO("Editor", "Saved scene '{}'", targetPath);
    return true;
}

bool EditorSession::EnterPlayMode(World& world, const SceneAssetContext& ctx) {
    if (m_playMode != EditorPlayMode::Edit) {
        return false;
    }

    m_selectedEntityNameBeforePlay.clear();
    if (m_selectedEntity != NullEntity && world.IsValid(m_selectedEntity)) {
        if (const auto* tag = world.TryGetComponent<TagComponent>(m_selectedEntity)) {
            m_selectedEntityNameBeforePlay = tag->name;
        }
    }
    m_dirtyBeforePlay = m_dirty;
    m_playSnapshotJson = SceneSerializer::SerializeToString(world, m_metadata, ctx);

    if (ctx.audio) {
        ctx.audio->StopAll();
    }
    if (ctx.physics) {
        ctx.physics->Reset();
    }
    SyncWorldImmediate(world, ctx);

    m_playMode = EditorPlayMode::Playing;
    TUNGSTEN_LOG_INFO("Editor", "Entered Play mode");
    return true;
}

bool EditorSession::TogglePausePlayMode(AudioEngine* audio) {
    if (m_playMode == EditorPlayMode::Playing) {
        m_playMode = EditorPlayMode::Paused;
        if (audio) {
            audio->SetPaused(true);
        }
        TUNGSTEN_LOG_INFO("Editor", "Paused simulation");
        return true;
    }
    if (m_playMode == EditorPlayMode::Paused) {
        m_playMode = EditorPlayMode::Playing;
        if (audio) {
            audio->SetPaused(false);
        }
        TUNGSTEN_LOG_INFO("Editor", "Resumed simulation");
        return true;
    }
    return false;
}

bool EditorSession::StopPlayMode(World& world, const SceneAssetContext& ctx) {
    if (m_playMode == EditorPlayMode::Edit) {
        return false;
    }

    if (ctx.audio) {
        ctx.audio->StopAll();
    }
    if (ctx.physics) {
        ctx.physics->Reset();
    }

    std::string err;
    if (!m_playSnapshotJson.empty()) {
        World restoredWorld;
        SceneMetadata restoredMeta;
        if (SceneSerializer::DeserializeFromString(m_playSnapshotJson, restoredWorld, restoredMeta, ctx, &err)) {
            world = std::move(restoredWorld);
            m_metadata = std::move(restoredMeta);
        } else {
            TUNGSTEN_LOG_ERROR("Editor", "Failed to restore play snapshot: {}", err);
        }
    }

    m_selectedEntity = m_selectedEntityNameBeforePlay.empty()
                           ? NullEntity
                           : world.FindByName(m_selectedEntityNameBeforePlay);
    m_playSnapshotJson.clear();
    m_selectedEntityNameBeforePlay.clear();
    m_playMode = EditorPlayMode::Edit;
    m_dirty = m_dirtyBeforePlay;

    SyncWorldImmediate(world, ctx);
    TUNGSTEN_LOG_INFO("Editor", "Stopped Play mode and restored scene");
    return true;
}

Entity EditorSession::CreateEmptyEntity(World& world, const std::string& name, Entity parent) {
    const Entity e = world.CreateEntity(name);
    if (parent != NullEntity && world.IsValid(parent)) {
        world.SetParent(e, parent);
    }
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    m_selectedEntity = e;
    m_dirty = true;
    return e;
}

Entity EditorSession::CreatePrimitiveEntity(
    World& world,
    const SceneAssetContext& ctx,
    const std::string& name,
    PrimitiveMeshType type,
    bool addPhysics) {
    const Entity e = world.CreateEntity(name);
    world.GetComponent<TransformComponent>(e).Teleport(Vec3{0.0f, 1.5f, 0.0f}, QuatIdentity());

    auto& mc = world.AddComponent<MeshComponent>(e);
    mc.material = ctx.defaultPbrMaterial;
    mc.baseColor = Vec4{0.78f, 0.80f, 0.84f, 1.0f};
    mc.roughness = 0.45f;

    if (ctx.meshes) {
        switch (type) {
        case PrimitiveMeshType::Box:
            mc.mesh = ctx.meshes->CreateBox(Vec3{1.0f, 1.0f, 1.0f}, "UnitBox");
            break;
        case PrimitiveMeshType::Sphere:
            mc.mesh = ctx.meshes->CreateSphere(1.0f, 20, 32, "UnitSphere");
            break;
        case PrimitiveMeshType::Capsule:
            mc.mesh = ctx.meshes->CreateCapsule(0.35f, 0.55f, 16, 24, "UnitCapsule");
            break;
        case PrimitiveMeshType::Cylinder:
            mc.mesh = ctx.meshes->CreateCylinder(1.0f, 1.0f, 24, "UnitCylinder");
            break;
        case PrimitiveMeshType::Plane:
            mc.mesh = ctx.meshes->CreatePlane(10.0f, 10.0f, 1.0f, "UnitPlane");
            break;
        case PrimitiveMeshType::Custom:
            mc.mesh = ctx.meshes->CreateBox(Vec3{0.5f, 0.5f, 0.5f}, "HalfBox");
            break;
        }
    }

    if (addPhysics) {
        auto& rb = world.AddComponent<RigidBodyComponent>(e);
        rb.type = (type == PrimitiveMeshType::Plane) ? BodyType::Static : BodyType::Dynamic;
        auto& col = world.AddComponent<ColliderComponent>(e);
        switch (type) {
        case PrimitiveMeshType::Sphere:
            col.shape = ColliderShapeType::Sphere;
            col.radius = 1.0f;
            break;
        case PrimitiveMeshType::Capsule:
            col.shape = ColliderShapeType::Capsule;
            col.radius = 0.35f;
            col.halfHeight = 0.55f;
            break;
        case PrimitiveMeshType::Cylinder:
            col.shape = ColliderShapeType::Cylinder;
            col.radius = 1.0f;
            col.halfHeight = 1.0f;
            break;
        case PrimitiveMeshType::Plane:
            col.shape = ColliderShapeType::Box;
            col.halfExtents = Vec3{5.0f, 0.05f, 5.0f};
            break;
        case PrimitiveMeshType::Box:
        case PrimitiveMeshType::Custom:
            col.shape = ColliderShapeType::Box;
            col.halfExtents = Vec3{1.0f, 1.0f, 1.0f};
            break;
        }
    }

    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    m_selectedEntity = e;
    m_dirty = true;
    return e;
}

Entity EditorSession::CreateGltfEntity(
    World& world,
    const SceneAssetContext& ctx,
    const std::string& gltfPath,
    const Vec3& position) {
    std::string stem = VirtualPathFilename(gltfPath);
    stem.resize(stem.size() - VirtualPathExtension(gltfPath).size());
    const Entity e = world.CreateEntity(stem.empty() ? "GltfModel" : stem);
    world.GetComponent<TransformComponent>(e).Teleport(position, QuatIdentity());
    auto& gc = world.AddComponent<GltfInstanceComponent>(e);
    if (ctx.gltf && !gltfPath.empty()) {
        gc.asset = ctx.gltf->LoadModel(gltfPath);
    }
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    m_selectedEntity = e;
    m_dirty = true;
    return e;
}

Entity EditorSession::CreateLightEntity(World& world, LightType type) {
    const char* name = (type == LightType::Directional)
                           ? "DirectionalLight"
                           : (type == LightType::Point ? "PointLight" : "SpotLight");
    const Entity e = world.CreateEntity(name);
    if (type == LightType::Directional) {
        world.GetComponent<TransformComponent>(e).Teleport(
            Vec3{0.0f, 8.0f, 0.0f},
            LookRotation(Vec3{-0.4f, -0.8f, -0.3f}));
    } else {
        world.GetComponent<TransformComponent>(e).Teleport(Vec3{0.0f, 3.0f, 0.0f}, QuatIdentity());
    }
    auto& lc = world.AddComponent<LightComponent>(e);
    lc.type = type;
    lc.intensity = (type == LightType::Directional) ? 100000.0f : 4000000.0f;
    lc.falloffRadius = 16.0f;
    lc.castShadows = (type == LightType::Directional);

    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    m_selectedEntity = e;
    m_dirty = true;
    return e;
}

Entity EditorSession::CreateCameraEntity(World& world) {
    const Entity e = world.CreateEntity("Camera");
    world.GetComponent<TransformComponent>(e).Teleport(Vec3{0.0f, 3.0f, 8.0f}, QuatIdentity());
    auto& cc = world.AddComponent<CameraComponent>(e);
    cc.primary = false;
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    m_selectedEntity = e;
    m_dirty = true;
    return e;
}

Entity EditorSession::CreatePlayerEntity(World& world, const SceneAssetContext& ctx) {
    const Entity e = world.CreateEntity("Player");
    world.GetComponent<TransformComponent>(e).Teleport(Vec3{0.0f, 1.1f, 3.0f}, QuatIdentity());
    auto& mc = world.AddComponent<MeshComponent>(e);
    if (ctx.meshes) {
        mc.mesh = ctx.meshes->CreateCapsule(0.35f, 0.55f, 16, 24, "PlayerCapsule");
    }
    mc.material = ctx.defaultPbrMaterial;
    mc.baseColor = Vec4{0.22f, 0.68f, 0.96f, 1.0f};
    mc.roughness = 0.35f;
    world.AddComponent<CharacterControllerComponent>(e);

    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    m_selectedEntity = e;
    m_dirty = true;
    return e;
}

Entity EditorSession::DuplicateEntityRecursive(World& world, Entity source, Entity targetParent) {
    std::string copyName = "Entity";
    if (const auto* tag = world.TryGetComponent<TagComponent>(source)) {
        copyName = tag->name + (targetParent == world.GetParent(source) ? " Copy" : "");
    }
    const Entity dst = world.CreateEntity(copyName);
    CopyEntityComponents(world, source, dst);

    // Collect children before mutating hierarchy
    const std::vector<Entity> children = world.GetChildren(source);
    // Reverse order so SetParent head-prepend preserves child order
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
        DuplicateEntityRecursive(world, *it, dst);
    }

    if (targetParent != NullEntity && world.IsValid(targetParent)) {
        world.SetParent(dst, targetParent);
    }
    return dst;
}

Entity EditorSession::DuplicateEntity(World& world, Entity source) {
    if (!world.IsValid(source)) {
        return NullEntity;
    }
    const Entity dup = DuplicateEntityRecursive(world, source, world.GetParent(source));
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    m_selectedEntity = dup;
    m_dirty = true;
    return dup;
}

void EditorSession::DeleteEntity(World& world, Entity entity) {
    if (!world.IsValid(entity)) {
        return;
    }
    if (m_selectedEntity == entity || world.IsDescendantOf(m_selectedEntity, entity)) {
        m_selectedEntity = NullEntity;
    }
    world.DestroyEntity(entity);
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    m_dirty = true;
}

} // namespace tungsten
