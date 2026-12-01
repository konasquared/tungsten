#pragma once

#include "engine/core/Math.h"
#include "engine/core/Types.h"

#include <utils/Entity.h>

#include <cstdint>
#include <unordered_map>

namespace filament {
class Engine;
class Material;
class MaterialInstance;
class Scene;
} // namespace filament

namespace tungsten {

class GltfLoader;
struct GltfInstance;
struct MeshComponent;
class World;

class RenderSystem {
public:
    RenderSystem() = default;
    ~RenderSystem();

    RenderSystem(const RenderSystem&) = delete;
    RenderSystem& operator=(const RenderSystem&) = delete;

    bool Initialize(filament::Engine* engine);
    void Shutdown(filament::Scene* scene = nullptr, GltfLoader* gltfLoader = nullptr);

    void Sync(World& world, filament::Scene* scene, GltfLoader* gltfLoader = nullptr, float animationDt = 0.0f);
    void ResetAnimations();

    size_t GetMeshRenderableCount() const { return m_meshRecords.size(); }
    size_t GetGltfInstanceCount() const { return m_gltfRecords.size(); }

private:
    struct MeshRenderRecord {
        utils::Entity filamentEntity;
        filament::MaterialInstance* matInstance = nullptr;
        filament::Material* boundMaterial = nullptr;
        uint32_t meshSlot = 0;
        uint32_t meshGen = 0;
        uint32_t materialSlot = 0;
        uint32_t materialGen = 0;
        bool isPbr = true;
        bool inScene = false;
        bool castShadows = true;
        bool receiveShadows = true;
    };

    struct GltfRenderRecord {
        GltfInstance* instance = nullptr;
        uint32_t modelSlot = 0;
        uint32_t modelGen = 0;
        uint64_t modelVersion = 0;
    };

    void DestroyMeshRecord(const MeshRenderRecord& record, filament::Scene* scene);
    void ApplyMaterialParameters(const MeshComponent& mc, const MeshRenderRecord& record);

    filament::Engine* m_engine = nullptr;
    std::unordered_map<Entity, MeshRenderRecord> m_meshRecords;
    std::unordered_map<Entity, GltfRenderRecord> m_gltfRecords;
};

} // namespace tungsten
