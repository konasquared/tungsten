#pragma once

#include "engine/core/Math.h"
#include "engine/core/Types.h"
#include "engine/ecs/Components.h"

#include <utils/Entity.h>

#include <string>
#include <unordered_map>

namespace filament {
class Engine;
class IndirectLight;
class Scene;
class Skybox;
class Texture;
} // namespace filament

namespace tungsten {

class VirtualFileSystem;

class World;

class EnvironmentSystem {
public:
    EnvironmentSystem() = default;
    ~EnvironmentSystem();

    EnvironmentSystem(const EnvironmentSystem&) = delete;
    EnvironmentSystem& operator=(const EnvironmentSystem&) = delete;

    bool Initialize(filament::Engine* engine, VirtualFileSystem* vfs);
    void Shutdown(filament::Scene* scene = nullptr);

    bool LoadKtxDirectory(const std::string& directory, filament::Scene* scene);
    void SetupProceduralFallback(filament::Scene* scene);

    void SetIndirectIntensity(float intensity);
    float GetIndirectIntensity() const { return m_indirectIntensity; }

    void SyncLights(World& world, filament::Scene* scene);

    bool HasIBL() const { return m_indirectLight != nullptr; }
    bool HasSkybox() const { return m_skybox != nullptr; }
    const std::string& GetIblDirectory() const { return m_iblDirectory; }
    size_t GetSyncedLightCount() const { return m_lights.size(); }

private:
    struct FilamentLightRecord {
        utils::Entity filamentEntity;
        LightType type = LightType::Directional;
        bool castShadows = false;
    };

    void DestroyEnvironment(filament::Scene* scene);
    void DestroyLightRecord(const FilamentLightRecord& record, filament::Scene* scene);
    FilamentLightRecord CreateFilamentLight(
        const LightComponent& light,
        const Mat4& worldMatrix,
        filament::Scene* scene);

    VirtualFileSystem* m_vfs = nullptr;
    filament::Engine* m_engine = nullptr;
    filament::IndirectLight* m_indirectLight = nullptr;
    filament::Texture* m_iblTexture = nullptr;
    filament::Skybox* m_skybox = nullptr;
    filament::Texture* m_skyboxTexture = nullptr;
    float m_indirectIntensity = 30000.0f;
    std::string m_iblDirectory;

    std::unordered_map<Entity, FilamentLightRecord> m_lights;
};

} // namespace tungsten
