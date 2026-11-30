#pragma once

#include "editor/EditorState.h"
#include "engine/core/Math.h"
#include "engine/core/Types.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/SceneSerializer.h"
#include "engine/render/MeshManager.h"

#include <string>

namespace tungsten {

class AudioEngine;
class World;

class EditorSession {
public:
    EditorSession() = default;

    void NewScene(World& world, const SceneAssetContext& ctx);
    bool OpenScene(
        const std::string& path,
        World& world,
        const SceneAssetContext& ctx,
        std::string* outError = nullptr);
    bool SaveScene(
        const std::string& path,
        const World& world,
        const SceneAssetContext& ctx,
        std::string* outError = nullptr);

    bool EnterPlayMode(World& world, const SceneAssetContext& ctx);
    bool TogglePausePlayMode(AudioEngine* audio = nullptr);
    bool StopPlayMode(World& world, const SceneAssetContext& ctx);

    EditorPlayMode GetPlayMode() const { return m_playMode; }
    bool IsPlayingOrPaused() const { return m_playMode != EditorPlayMode::Edit; }
    bool IsPaused() const { return m_playMode == EditorPlayMode::Paused; }

    SceneMetadata& GetMetadata() { return m_metadata; }
    const SceneMetadata& GetMetadata() const { return m_metadata; }

    const std::string& GetCurrentScenePath() const { return m_currentScenePath; }
    void SetCurrentScenePath(std::string path) { m_currentScenePath = std::move(path); }

    bool IsDirty() const { return m_dirty; }
    void MarkDirty() { m_dirty = true; }
    void ClearDirty() { m_dirty = false; }

    Entity GetSelectedEntity() const { return m_selectedEntity; }
    void SetSelectedEntity(Entity e) { m_selectedEntity = e; }

    Entity CreateEmptyEntity(World& world, const std::string& name = "EmptyEntity", Entity parent = NullEntity);
    Entity CreatePrimitiveEntity(
        World& world,
        const SceneAssetContext& ctx,
        const std::string& name,
        PrimitiveMeshType type,
        bool addPhysics = false);
    Entity CreateGltfEntity(
        World& world,
        const SceneAssetContext& ctx,
        const std::string& gltfPath,
        const Vec3& position = Vec3{0.0f, 1.0f, 0.0f});
    Entity CreateLightEntity(World& world, LightType type);
    Entity CreateCameraEntity(World& world);
    Entity CreatePlayerEntity(World& world, const SceneAssetContext& ctx);

    Entity DuplicateEntity(World& world, Entity source);
    void DeleteEntity(World& world, Entity entity);

private:
    Entity DuplicateEntityRecursive(World& world, Entity source, Entity targetParent);

    SceneMetadata m_metadata{};
    std::string m_currentScenePath;
    bool m_dirty = false;

    EditorPlayMode m_playMode = EditorPlayMode::Edit;
    Entity m_selectedEntity = NullEntity;

    std::string m_playSnapshotJson;
    std::string m_selectedEntityNameBeforePlay;
    bool m_dirtyBeforePlay = false;
};

} // namespace tungsten
