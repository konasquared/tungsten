#include "engine/render/RenderSystem.h"

#include "engine/core/Log.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/World.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"

#include <filament/Engine.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/TransformManager.h>
#include <utils/EntityManager.h>

#include <algorithm>

namespace tungsten {

RenderSystem::~RenderSystem() {
    Shutdown(nullptr, nullptr);
}

bool RenderSystem::Initialize(filament::Engine* engine) {
    if (!engine) {
        TUNGSTEN_LOG_ERROR("RenderSystem", "Initialize called with null filament::Engine");
        return false;
    }
    m_engine = engine;
    return true;
}

void RenderSystem::Shutdown(filament::Scene* scene, GltfLoader* gltfLoader) {
    for (const auto& [entity, record] : m_meshRecords) {
        (void)entity;
        DestroyMeshRecord(record, scene);
    }
    m_meshRecords.clear();

    for (const auto& [entity, record] : m_gltfRecords) {
        (void)entity;
        if (gltfLoader && record.instance) {
            gltfLoader->DestroyInstance(record.instance);
        }
    }
    m_gltfRecords.clear();

    m_engine = nullptr;
}

void RenderSystem::DestroyMeshRecord(const MeshRenderRecord& record, filament::Scene* scene) {
    if (!m_engine) {
        return;
    }
    if (scene && record.inScene) {
        scene->remove(record.filamentEntity);
    }
    m_engine->getRenderableManager().destroy(record.filamentEntity);
    m_engine->getTransformManager().destroy(record.filamentEntity);
    m_engine->destroy(record.filamentEntity);
    utils::EntityManager::get().destroy(record.filamentEntity);
    if (record.matInstance) {
        m_engine->destroy(record.matInstance);
    }
}

void RenderSystem::ApplyMaterialParameters(const MeshComponent& mc, const MeshRenderRecord& record) {
    if (!record.matInstance || !record.boundMaterial || !record.isPbr) {
        return;
    }
    if (record.boundMaterial->hasParameter("baseColor")) {
        record.matInstance->setParameter("baseColor", filament::math::float4(mc.baseColor));
    }
    if (record.boundMaterial->hasParameter("metallic")) {
        record.matInstance->setParameter("metallic", mc.metallic);
    }
    if (record.boundMaterial->hasParameter("roughness")) {
        record.matInstance->setParameter("roughness", std::clamp(mc.roughness, 0.045f, 1.0f));
    }
    if (record.boundMaterial->hasParameter("reflectance")) {
        record.matInstance->setParameter("reflectance", mc.reflectance);
    }
    if (record.boundMaterial->hasParameter("emissive")) {
        record.matInstance->setParameter("emissive", filament::math::float4(mc.emissive));
    }
}

void RenderSystem::ResetAnimations() {
    for (auto& [entity, record] : m_gltfRecords) {
        record.instance->animation.Reset();
    }
}

void RenderSystem::Sync(World& world, filament::Scene* scene, GltfLoader* gltfLoader, float animationDt) {
    if (!m_engine || !scene) {
        return;
    }

    auto& tcm = m_engine->getTransformManager();
    auto& rm = m_engine->getRenderableManager();

    // 1. Prune removed or invalidated MeshComponents
    for (auto it = m_meshRecords.begin(); it != m_meshRecords.end();) {
        const Entity entity = it->first;
        const MeshComponent* mc = world.IsValid(entity) ? world.TryGetComponent<MeshComponent>(entity) : nullptr;
        const MeshAsset* meshPtr = mc ? mc->mesh.Get() : nullptr;
        const MaterialAsset* matPtr = mc ? mc->material.Get() : nullptr;

        const bool stale =
            !mc || !meshPtr || !matPtr || !matPtr->material ||
            it->second.meshSlot != mc->mesh.SlotIndex() ||
            it->second.meshGen != mc->mesh.Generation() ||
            it->second.materialSlot != mc->material.SlotIndex() ||
            it->second.materialGen != mc->material.Generation() ||
            it->second.boundMaterial != matPtr->material;

        if (stale) {
            DestroyMeshRecord(it->second, scene);
            it = m_meshRecords.erase(it);
        } else {
            ++it;
        }
    }

    // 2. Create or update MeshComponent renderables
    auto meshView = world.Registry().view<TransformComponent, MeshComponent>();
    for (auto entity : meshView) {
        const auto& tc = meshView.get<TransformComponent>(entity);
        const auto& mc = meshView.get<MeshComponent>(entity);

        const MeshAsset* meshPtr = mc.mesh.Get();
        const MaterialAsset* matPtr = mc.material.Get();
        if (!meshPtr || !meshPtr->vertexBuffer || !meshPtr->indexBuffer ||
            !matPtr || !matPtr->material) {
            continue;
        }

        auto existing = m_meshRecords.find(entity);
        if (existing == m_meshRecords.end()) {
            MeshRenderRecord record;
            record.filamentEntity = utils::EntityManager::get().create();
            record.boundMaterial = matPtr->material;
            record.matInstance = matPtr->material->createInstance();
            record.meshSlot = mc.mesh.SlotIndex();
            record.meshGen = mc.mesh.Generation();
            record.materialSlot = mc.material.SlotIndex();
            record.materialGen = mc.material.Generation();
            record.isPbr = matPtr->isPbr;
            record.castShadows = mc.castShadows;
            record.receiveShadows = mc.receiveShadows;

            tcm.create(record.filamentEntity);
            const auto ti = tcm.getInstance(record.filamentEntity);
            if (ti) {
                tcm.setTransform(ti, tc.interpolatedWorldMatrix);
            }

            filament::RenderableManager::Builder(1)
                .boundingBox(meshPtr->boundingBox)
                .material(0, record.matInstance)
                .geometry(
                    0,
                    filament::RenderableManager::PrimitiveType::TRIANGLES,
                    meshPtr->vertexBuffer,
                    meshPtr->indexBuffer,
                    0,
                    meshPtr->indexCount)
                .castShadows(mc.castShadows)
                .receiveShadows(mc.receiveShadows)
                .build(*m_engine, record.filamentEntity);

            ApplyMaterialParameters(mc, record);

            if (mc.visible) {
                scene->addEntity(record.filamentEntity);
                record.inScene = true;
            }
            m_meshRecords.emplace(entity, record);
            continue;
        }

        MeshRenderRecord& record = existing->second;
        const auto ti = tcm.getInstance(record.filamentEntity);
        if (ti) {
            tcm.setTransform(ti, tc.interpolatedWorldMatrix);
        }

        if (record.castShadows != mc.castShadows || record.receiveShadows != mc.receiveShadows) {
            const auto ri = rm.getInstance(record.filamentEntity);
            if (ri) {
                rm.setCastShadows(ri, mc.castShadows);
                rm.setReceiveShadows(ri, mc.receiveShadows);
            }
            record.castShadows = mc.castShadows;
            record.receiveShadows = mc.receiveShadows;
        }

        if (mc.visible && !record.inScene) {
            scene->addEntity(record.filamentEntity);
            record.inScene = true;
        } else if (!mc.visible && record.inScene) {
            scene->remove(record.filamentEntity);
            record.inScene = false;
        }

        ApplyMaterialParameters(mc, record);
    }

    // 3. Sync GltfInstanceComponent
    if (!gltfLoader) {
        return;
    }

    for (auto it = m_gltfRecords.begin(); it != m_gltfRecords.end();) {
        const Entity entity = it->first;
        const GltfInstanceComponent* gc =
            world.IsValid(entity) ? world.TryGetComponent<GltfInstanceComponent>(entity) : nullptr;
        const GltfAsset* gltfPtr = gc ? gc->asset.Get() : nullptr;
        const bool stale =
            !gc || !world.HasComponent<TransformComponent>(entity) || !gltfPtr ||
            it->second.modelSlot != gc->asset.SlotIndex() ||
            it->second.modelGen != gc->asset.Generation() ||
            it->second.modelVersion != gltfPtr->version;

        if (stale) {
            if (it->second.instance) {
                gltfLoader->DestroyInstance(it->second.instance);
            }
            it = m_gltfRecords.erase(it);
        } else {
            ++it;
        }
    }

    auto gltfView = world.Registry().view<TransformComponent, GltfInstanceComponent>();
    for (auto entity : gltfView) {
        const auto& tc = gltfView.get<TransformComponent>(entity);
        const auto& gc = gltfView.get<GltfInstanceComponent>(entity);
        if (!gc.asset.IsValid()) {
            continue;
        }

        auto existing = m_gltfRecords.find(entity);
        GltfInstance* instance = nullptr;
        if (existing == m_gltfRecords.end()) {
            instance = gltfLoader->CreateInstance(
                gc.asset, scene, gc.visible, gc.castShadows, gc.receiveShadows);
            if (!instance) {
                continue;
            }
            m_gltfRecords.emplace(
                entity,
                GltfRenderRecord{instance, gc.asset.SlotIndex(), gc.asset.Generation(), gc.asset->version});
        } else {
            instance = existing->second.instance;
            gltfLoader->SetInstanceVisibility(instance, gc.visible, gc.castShadows, gc.receiveShadows);
        }
        gltfLoader->SetInstanceTransform(instance, tc.interpolatedWorldMatrix);
        instance->animation.Update(world.TryGetComponent<AnimationComponent>(entity), animationDt);
    }
}

} // namespace tungsten
