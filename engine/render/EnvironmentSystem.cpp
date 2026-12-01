#include "engine/render/EnvironmentSystem.h"

#include "engine/core/Log.h"
#include "engine/core/Vfs.h"
#include "engine/ecs/World.h"

#include <filament/Color.h>
#include <filament/Engine.h>
#include <filament/IndirectLight.h>
#include <filament/LightManager.h>
#include <filament/Scene.h>
#include <filament/Skybox.h>
#include <filament/Texture.h>
#include <image/Ktx1Bundle.h>
#include <ktxreader/Ktx1Reader.h>
#include <utils/EntityManager.h>

#include <array>
#include <vector>

namespace tungsten {

namespace {

std::string FindKtxBySuffix(
    const std::vector<VfsDirEntry>& entries, std::string_view directory, const std::string& suffix) {
    const std::string dirNamed = VirtualPathFilename(directory) + suffix;
    const std::string iblNamed = "ibl" + suffix;
    std::string fallback;
    for (const auto& entry : entries) {
        if (entry.isDirectory || !entry.name.ends_with(suffix)) {
            continue;
        }
        if (entry.name == dirNamed) {
            return entry.virtualPath;
        }
        if (entry.name == iblNamed || fallback.empty()) {
            fallback = entry.virtualPath;
        }
    }
    return fallback;
}

filament::LightManager::Type ToFilamentLightType(LightType type) {
    switch (type) {
    case LightType::Directional:
        return filament::LightManager::Type::DIRECTIONAL;
    case LightType::Point:
        return filament::LightManager::Type::POINT;
    case LightType::Spot:
        return filament::LightManager::Type::FOCUSED_SPOT;
    }
    return filament::LightManager::Type::DIRECTIONAL;
}

Vec3 SafeLightForward(const Mat4& worldMatrix) {
    const Vec3 raw = worldMatrix.upperLeft() * Vec3(0.0f, 0.0f, -1.0f);
    const float len = Length(raw);
    return (len > 1e-6f) ? (raw / len) : Vec3(0.0f, -1.0f, 0.0f);
}

} // namespace

EnvironmentSystem::~EnvironmentSystem() {
    Shutdown(nullptr);
}

bool EnvironmentSystem::Initialize(filament::Engine* engine, VirtualFileSystem* vfs) {
    if (!engine || !vfs) {
        TUNGSTEN_LOG_ERROR("EnvironmentSystem", "Initialize called with null engine or VFS");
        return false;
    }
    m_engine = engine;
    m_vfs = vfs;
    return true;
}

void EnvironmentSystem::Shutdown(filament::Scene* scene) {
    if (!m_engine) {
        m_lights.clear();
        return;
    }

    for (const auto& [entity, record] : m_lights) {
        (void)entity;
        DestroyLightRecord(record, scene);
    }
    m_lights.clear();

    DestroyEnvironment(scene);
    m_engine = nullptr;
    m_vfs = nullptr;
}

void EnvironmentSystem::DestroyEnvironment(filament::Scene* scene) {
    if (!m_engine) {
        return;
    }

    if (scene) {
        if (scene->getIndirectLight() == m_indirectLight) {
            scene->setIndirectLight(nullptr);
        }
        if (scene->getSkybox() == m_skybox) {
            scene->setSkybox(nullptr);
        }
    }

    if (m_indirectLight) {
        m_engine->destroy(m_indirectLight);
        m_indirectLight = nullptr;
    }
    if (m_iblTexture) {
        m_engine->destroy(m_iblTexture);
        m_iblTexture = nullptr;
    }
    if (m_skybox) {
        m_engine->destroy(m_skybox);
        m_skybox = nullptr;
    }
    if (m_skyboxTexture) {
        m_engine->destroy(m_skyboxTexture);
        m_skyboxTexture = nullptr;
    }
}

bool EnvironmentSystem::LoadKtxDirectory(const std::string& directory, filament::Scene* scene) {
    if (!m_engine || !m_vfs || !scene) {
        return false;
    }

    if (!m_vfs->Stat(directory).isDirectory) {
        TUNGSTEN_LOG_WARN("EnvironmentSystem", "IBL directory '{}' missing; using procedural fallback", directory);
        SetupProceduralFallback(scene);
        return false;
    }

    const auto entries = m_vfs->ListDir(directory);
    const std::string iblPath = FindKtxBySuffix(entries, directory, "_ibl.ktx");
    const std::string skyboxPath = FindKtxBySuffix(entries, directory, "_skybox.ktx");
    if (iblPath.empty()) {
        TUNGSTEN_LOG_WARN("EnvironmentSystem", "No *_ibl.ktx found in '{}'; using procedural fallback", directory);
        SetupProceduralFallback(scene);
        return false;
    }

    const auto iblBytes = m_vfs->ReadAllBytes(iblPath);
    if (!iblBytes || iblBytes->empty()) {
        TUNGSTEN_LOG_WARN("EnvironmentSystem", "Failed to read '{}'; using procedural fallback", iblPath);
        SetupProceduralFallback(scene);
        return false;
    }

    DestroyEnvironment(scene);

    auto* iblBundle = new image::Ktx1Bundle(iblBytes->data(), static_cast<uint32_t>(iblBytes->size()));
    std::array<filament::math::float3, 9> shBands{};
    const bool hasSh = iblBundle->getSphericalHarmonics(shBands.data());

    // createTexture takes ownership of and destroys iblBundle.
    m_iblTexture = ktxreader::Ktx1Reader::createTexture(m_engine, iblBundle, false);
    if (!m_iblTexture) {
        TUNGSTEN_LOG_WARN("EnvironmentSystem", "Ktx1Reader failed on '{}'; using procedural fallback", iblPath);
        SetupProceduralFallback(scene);
        return false;
    }

    filament::IndirectLight::Builder iblBuilder;
    iblBuilder.reflections(m_iblTexture);
    if (hasSh) {
        iblBuilder.irradiance(3, shBands.data());
    } else {
        std::array<filament::math::float3, 9> fallbackSh{};
        fallbackSh[0] = {0.35f, 0.38f, 0.42f};
        iblBuilder.irradiance(3, fallbackSh.data());
    }
    iblBuilder.intensity(m_indirectIntensity);
    m_indirectLight = iblBuilder.build(*m_engine);
    scene->setIndirectLight(m_indirectLight);

    if (!skyboxPath.empty()) {
        const auto skyBytes = m_vfs->ReadAllBytes(skyboxPath);
        if (skyBytes && !skyBytes->empty()) {
            auto* skyBundle = new image::Ktx1Bundle(skyBytes->data(), static_cast<uint32_t>(skyBytes->size()));
            m_skyboxTexture = ktxreader::Ktx1Reader::createTexture(m_engine, skyBundle, false);
            if (m_skyboxTexture) {
                m_skybox = filament::Skybox::Builder()
                               .environment(m_skyboxTexture)
                               .showSun(true)
                               .build(*m_engine);
            }
        }
    }

    if (!m_skybox) {
        m_skybox = filament::Skybox::Builder()
                       .color({0.14f, 0.22f, 0.36f, 1.0f})
                       .build(*m_engine);
    }
    scene->setSkybox(m_skybox);
    m_iblDirectory = NormalizeVirtualPath(directory).value();

    TUNGSTEN_LOG_INFO(
        "EnvironmentSystem",
        "Loaded IBL '{}' (SH={}, skybox={})",
        iblPath,
        hasSh ? "yes" : "fallback",
        skyboxPath.empty() ? "procedural" : skyboxPath);
    return true;
}

void EnvironmentSystem::SetupProceduralFallback(filament::Scene* scene) {
    if (!m_engine || !scene) {
        return;
    }
    DestroyEnvironment(scene);

    std::array<filament::math::float3, 9> sh{};
    sh[0] = {0.42f, 0.46f, 0.52f};
    sh[1] = {0.06f, 0.08f, 0.12f};
    sh[2] = {0.02f, 0.02f, 0.02f};
    sh[3] = {0.02f, 0.02f, 0.01f};

    m_indirectLight = filament::IndirectLight::Builder()
                          .irradiance(3, sh.data())
                          .intensity(m_indirectIntensity)
                          .build(*m_engine);
    m_skybox = filament::Skybox::Builder()
                   .color({0.14f, 0.22f, 0.36f, 1.0f})
                   .build(*m_engine);

    scene->setIndirectLight(m_indirectLight);
    scene->setSkybox(m_skybox);
    m_iblDirectory.clear();
    TUNGSTEN_LOG_INFO("EnvironmentSystem", "Configured procedural fallback IBL and Skybox");
}

void EnvironmentSystem::SetIndirectIntensity(float intensity) {
    m_indirectIntensity = intensity;
    if (m_indirectLight) {
        m_indirectLight->setIntensity(intensity);
    }
}

void EnvironmentSystem::DestroyLightRecord(const FilamentLightRecord& record, filament::Scene* scene) {
    if (!m_engine) {
        return;
    }
    if (scene) {
        scene->remove(record.filamentEntity);
    }
    m_engine->getLightManager().destroy(record.filamentEntity);
    m_engine->destroy(record.filamentEntity);
    utils::EntityManager::get().destroy(record.filamentEntity);
}

EnvironmentSystem::FilamentLightRecord EnvironmentSystem::CreateFilamentLight(
    const LightComponent& light,
    const Mat4& worldMatrix,
    filament::Scene* scene) {
    FilamentLightRecord record;
    record.filamentEntity = utils::EntityManager::get().create();
    record.type = light.type;
    record.castShadows = light.castShadows;

    const Vec3 worldPos = ExtractPosition(worldMatrix);
    const Vec3 forward = SafeLightForward(worldMatrix);

    filament::LightManager::Builder builder(ToFilamentLightType(light.type));
    builder.color(filament::LinearColor(light.color.x, light.color.y, light.color.z));
    builder.intensity(light.intensity);
    builder.position(worldPos);
    builder.direction(forward);
    builder.castShadows(light.castShadows);

    if (light.type == LightType::Directional && light.castShadows) {
        filament::LightManager::ShadowOptions shadowOpts{};
        shadowOpts.mapSize = 2048;
        shadowOpts.shadowCascades = 4;
        shadowOpts.shadowFar = 120.0f;
        shadowOpts.shadowNearHint = 0.5f;
        shadowOpts.shadowFarHint = 120.0f;
        filament::LightManager::ShadowCascades::computePracticalSplits(
            shadowOpts.cascadeSplitPositions, shadowOpts.shadowCascades, 0.1f, shadowOpts.shadowFar, 0.5f);
        shadowOpts.screenSpaceContactShadows = true;
        shadowOpts.stepCount = 12;
        shadowOpts.maxShadowDistance = 0.5f;
        shadowOpts.shadowBulbRadius = 0.025f;
        builder.shadowOptions(shadowOpts);
    }

    if (light.type == LightType::Point || light.type == LightType::Spot) {
        builder.falloff(light.falloffRadius);
    }
    if (light.type == LightType::Spot) {
        builder.spotLightCone(light.innerConeRad, light.outerConeRad);
    }

    builder.build(*m_engine, record.filamentEntity);
    if (scene) {
        scene->addEntity(record.filamentEntity);
    }
    return record;
}

void EnvironmentSystem::SyncLights(World& world, filament::Scene* scene) {
    if (!m_engine || !scene) {
        return;
    }

    for (auto it = m_lights.begin(); it != m_lights.end();) {
        const Entity entity = it->first;
        const LightComponent* lc = world.IsValid(entity) ? world.TryGetComponent<LightComponent>(entity) : nullptr;
        if (!lc || lc->type != it->second.type || lc->castShadows != it->second.castShadows) {
            DestroyLightRecord(it->second, scene);
            it = m_lights.erase(it);
        } else {
            ++it;
        }
    }

    auto& lm = m_engine->getLightManager();
    auto view = world.Registry().view<LightComponent>();
    for (auto entity : view) {
        const auto& light = view.get<LightComponent>(entity);
        Mat4 worldMat{1.0f};
        if (const auto* tc = world.TryGetComponent<TransformComponent>(entity)) {
            worldMat = tc->interpolatedWorldMatrix;
        }

        auto existing = m_lights.find(entity);
        if (existing == m_lights.end()) {
            m_lights.emplace(entity, CreateFilamentLight(light, worldMat, scene));
            continue;
        }

        const auto li = lm.getInstance(existing->second.filamentEntity);
        if (!li) {
            continue;
        }

        const Vec3 worldPos = ExtractPosition(worldMat);
        const Vec3 forward = SafeLightForward(worldMat);
        lm.setPosition(li, worldPos);
        lm.setDirection(li, forward);
        lm.setColor(li, filament::LinearColor(light.color.x, light.color.y, light.color.z));
        lm.setIntensity(li, light.intensity);
        if (light.type == LightType::Point || light.type == LightType::Spot) {
            lm.setFalloff(li, light.falloffRadius);
        }
        if (light.type == LightType::Spot) {
            lm.setSpotLightCone(li, light.innerConeRad, light.outerConeRad);
        }
    }
}

} // namespace tungsten
