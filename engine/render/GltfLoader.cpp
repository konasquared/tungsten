#include "engine/render/GltfLoader.h"

#include "engine/core/Log.h"

#include <filament/Engine.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/TransformManager.h>
#include <gltfio/AssetLoader.h>
#include <gltfio/FilamentAsset.h>
#include <gltfio/MaterialProvider.h>
#include <gltfio/ResourceLoader.h>
#include <gltfio/TextureProvider.h>
#include <gltfio/materials/uberarchive.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace tungsten {

namespace {

std::vector<uint8_t> ReadBinaryFile(const std::filesystem::path& filePath) {
    std::ifstream file(filePath, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return {};
    }
    const auto endPos = file.tellg();
    if (endPos <= 0) {
        return {};
    }
    std::vector<uint8_t> data(static_cast<size_t>(endPos));
    file.seekg(0, std::ios::beg);
    if (!file.read(reinterpret_cast<char*>(data.data()), endPos)) {
        return {};
    }
    return data;
}

bool PathsEqual(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) {
        return false;
    }
    if (a == b) {
        return true;
    }
    std::error_code ec1;
    std::error_code ec2;
    const auto pa = std::filesystem::weakly_canonical(a, ec1);
    const auto pb = std::filesystem::weakly_canonical(b, ec2);
    if (!ec1 && !ec2) {
        return pa == pb;
    }
    return std::filesystem::path(a).lexically_normal() == std::filesystem::path(b).lexically_normal();
}

} // namespace

GltfLoader::~GltfLoader() {
    Shutdown();
}

bool GltfLoader::Initialize(filament::Engine* engine) {
    if (!engine) {
        TUNGSTEN_LOG_ERROR("GltfLoader", "Initialize called with null filament::Engine");
        return false;
    }
    if (m_engine == engine && m_assetLoader) {
        return true;
    }
    Shutdown();

    m_engine = engine;
    m_materialProvider = filament::gltfio::createUbershaderProvider(
        m_engine, UBERARCHIVE_DEFAULT_DATA, UBERARCHIVE_DEFAULT_SIZE);
    if (!m_materialProvider) {
        TUNGSTEN_LOG_ERROR("GltfLoader", "Failed to create gltfio UbershaderProvider");
        m_engine = nullptr;
        return false;
    }

    m_assetLoader = filament::gltfio::AssetLoader::create({
        m_engine,
        m_materialProvider,
        nullptr
    });
    if (!m_assetLoader) {
        TUNGSTEN_LOG_ERROR("GltfLoader", "Failed to create gltfio AssetLoader");
        m_materialProvider->destroyMaterials();
        delete m_materialProvider;
        m_materialProvider = nullptr;
        m_engine = nullptr;
        return false;
    }

    filament::gltfio::ResourceConfiguration config{};
    config.engine = m_engine;
    config.gltfPath = "";
    config.normalizeSkinningWeights = true;
    m_resourceLoader = new filament::gltfio::ResourceLoader(config);

    m_stbDecoder = filament::gltfio::createStbProvider(m_engine);
    m_ktxDecoder = filament::gltfio::createKtx2Provider(m_engine);
    if (m_stbDecoder) {
        m_resourceLoader->addTextureProvider("image/png", m_stbDecoder);
        m_resourceLoader->addTextureProvider("image/jpeg", m_stbDecoder);
    }
    if (m_ktxDecoder) {
        m_resourceLoader->addTextureProvider("image/ktx2", m_ktxDecoder);
    }

    TUNGSTEN_LOG_INFO("GltfLoader", "Initialized gltfio AssetLoader with UbershaderProvider");
    return true;
}

void GltfLoader::Shutdown() {
    DestroyAllInstances();
    m_registry.Clear();

    if (m_resourceLoader) {
        delete m_resourceLoader;
        m_resourceLoader = nullptr;
    }
    if (m_stbDecoder) {
        delete m_stbDecoder;
        m_stbDecoder = nullptr;
    }
    if (m_ktxDecoder) {
        delete m_ktxDecoder;
        m_ktxDecoder = nullptr;
    }
    if (m_assetLoader) {
        filament::gltfio::AssetLoader::destroy(&m_assetLoader);
        m_assetLoader = nullptr;
    }
    if (m_materialProvider) {
        m_materialProvider->destroyMaterials();
        delete m_materialProvider;
        m_materialProvider = nullptr;
    }
    m_engine = nullptr;
}

AssetHandle<GltfAsset> GltfLoader::LoadModel(const std::string& path) {
    if (path.empty()) {
        return {};
    }

    return m_registry.Load(path, [](std::string_view key) -> std::unique_ptr<GltfAsset> {
        const std::filesystem::path fsPath(key);
        std::vector<uint8_t> bytes = ReadBinaryFile(fsPath);
        if (bytes.empty()) {
            TUNGSTEN_LOG_ERROR("GltfLoader", "Failed to read glTF file '{}'", key);
            return nullptr;
        }
        auto asset = std::make_unique<GltfAsset>();
        asset->name = fsPath.filename().string();
        asset->path = std::string(key);
        asset->bytes = std::move(bytes);
        TUNGSTEN_LOG_INFO("GltfLoader", "Cached glTF source '{}' ({} bytes)", asset->name, asset->bytes.size());
        return asset;
    });
}

bool GltfLoader::ReloadModel(const AssetHandle<GltfAsset>& handle, std::string* outError) {
    if (!handle.IsValid()) {
        if (outError) {
            *outError = "Invalid glTF handle";
        }
        return false;
    }
    const GltfAsset* current = handle.Get();
    if (!current || current->path.empty()) {
        if (outError) {
            *outError = "glTF asset has no source path";
        }
        return false;
    }
    const std::filesystem::path fsPath(current->path);
    std::vector<uint8_t> bytes = ReadBinaryFile(fsPath);
    if (bytes.empty()) {
        if (outError) {
            *outError = "Failed to read glTF file '" + current->path + "'";
        }
        return false;
    }

    auto replacement = std::make_unique<GltfAsset>();
    replacement->name = current->name;
    replacement->path = current->path;
    replacement->bytes = std::move(bytes);
    replacement->version = current->version + 1;
    replacement->boundingBox = current->boundingBox;
    return m_registry.Reload(handle, std::move(replacement));
}

bool GltfLoader::ReloadByPath(const std::string& path, std::string* outError) {
    std::vector<AssetHandle<GltfAsset>> matching;
    m_registry.ForEachHandle([&](const AssetHandle<GltfAsset>& handle) {
        const GltfAsset* asset = handle.Get();
        if (asset && PathsEqual(asset->path, path)) {
            matching.push_back(handle);
        }
    });
    if (matching.empty()) {
        if (outError) {
            *outError = "No loaded glTF model matches " + path;
        }
        return false;
    }
    bool allOk = true;
    for (const auto& h : matching) {
        if (!ReloadModel(h, outError)) {
            allOk = false;
        }
    }
    return allOk;
}

GltfInstance* GltfLoader::CreateInstance(
    const AssetHandle<GltfAsset>& model,
    filament::Scene* scene,
    bool visible,
    bool castShadows,
    bool receiveShadows) {
    if (!m_engine || !m_assetLoader || !m_resourceLoader || !model.IsValid()) {
        return nullptr;
    }

    const GltfAsset* src = model.Get();
    if (!src || src->bytes.empty()) {
        return nullptr;
    }

    filament::gltfio::FilamentAsset* asset =
        m_assetLoader->createAsset(src->bytes.data(), static_cast<uint32_t>(src->bytes.size()));
    if (!asset) {
        TUNGSTEN_LOG_ERROR("GltfLoader", "gltfio failed to parse asset '{}'", src->path);
        return nullptr;
    }

    const std::filesystem::path fsPath = std::filesystem::absolute(src->path);
    const std::string absPathStr = fsPath.string();
    const std::filesystem::path parentDir = fsPath.parent_path();

    filament::gltfio::ResourceConfiguration config{};
    config.engine = m_engine;
    config.gltfPath = absPathStr.c_str();
    config.normalizeSkinningWeights = true;
    m_resourceLoader->setConfiguration(config);

    const char* const* uris = asset->getResourceUris();
    const size_t uriCount = asset->getResourceUriCount();
    for (size_t i = 0; i < uriCount; ++i) {
        const char* uri = uris[i];
        if (!uri || uri[0] == '\0') {
            continue;
        }
        const std::filesystem::path resPath = parentDir / uri;
        std::vector<uint8_t> resBytes = ReadBinaryFile(resPath);
        if (!resBytes.empty()) {
            auto* heapVec = new std::vector<uint8_t>(std::move(resBytes));
            filament::gltfio::ResourceLoader::BufferDescriptor desc(
                heapVec->data(),
                heapVec->size(),
                [](void*, size_t, void* user) {
                    delete static_cast<std::vector<uint8_t>*>(user);
                },
                heapVec);
            m_resourceLoader->addResourceData(uri, std::move(desc));
        }
    }

    if (!m_resourceLoader->loadResources(asset)) {
        TUNGSTEN_LOG_ERROR("GltfLoader", "Failed to upload glTF resources for '{}'", src->path);
        m_assetLoader->destroyAsset(asset);
        return nullptr;
    }

    asset->releaseSourceData();

    const filament::Aabb aabb = asset->getBoundingBox();
    if (aabb.min.x <= aabb.max.x && aabb.min.y <= aabb.max.y && aabb.min.z <= aabb.max.z) {
        const_cast<GltfAsset*>(src)->boundingBox.set(aabb.min, aabb.max);
    }

    auto instance = std::make_unique<GltfInstance>();
    instance->asset = asset;
    instance->scene = scene;
    instance->model = model;
    instance->visible = visible;
    instance->castShadows = castShadows;
    instance->receiveShadows = receiveShadows;

    auto& rm = m_engine->getRenderableManager();
    const utils::Entity* entities = asset->getEntities();
    const size_t entityCount = asset->getEntityCount();
    for (size_t i = 0; i < entityCount; ++i) {
        const auto ri = rm.getInstance(entities[i]);
        if (ri) {
            rm.setCastShadows(ri, castShadows);
            rm.setReceiveShadows(ri, receiveShadows);
        }
    }

    if (scene && visible && entityCount > 0) {
        scene->addEntities(entities, entityCount);
        instance->inScene = true;
    }

    GltfInstance* rawPtr = instance.get();
    m_instances.push_back(std::move(instance));
    return rawPtr;
}

GltfInstance* GltfLoader::LoadAndCreateInstance(const std::string& path, filament::Scene* scene) {
    AssetHandle<GltfAsset> model = LoadModel(path);
    if (!model.IsValid()) {
        return nullptr;
    }
    return CreateInstance(model, scene);
}

void GltfLoader::DestroyInstance(GltfInstance* instance) {
    if (!instance) {
        return;
    }

    auto it = std::find_if(
        m_instances.begin(),
        m_instances.end(),
        [instance](const std::unique_ptr<GltfInstance>& ptr) {
            return ptr.get() == instance;
        });

    if (instance->asset) {
        if (instance->scene && instance->inScene) {
            instance->scene->removeEntities(
                instance->asset->getEntities(),
                instance->asset->getEntityCount());
            instance->inScene = false;
        }
        if (m_assetLoader) {
            m_assetLoader->destroyAsset(instance->asset);
        }
        instance->asset = nullptr;
    }

    if (it != m_instances.end()) {
        m_instances.erase(it);
    }
}

void GltfLoader::DestroyAllInstances() {
    for (auto& instance : m_instances) {
        if (instance && instance->asset) {
            if (instance->scene && instance->inScene) {
                instance->scene->removeEntities(
                    instance->asset->getEntities(),
                    instance->asset->getEntityCount());
                instance->inScene = false;
            }
            if (m_assetLoader) {
                m_assetLoader->destroyAsset(instance->asset);
            }
            instance->asset = nullptr;
        }
    }
    m_instances.clear();
}

void GltfLoader::SetInstanceTransform(GltfInstance* instance, const Mat4& worldMatrix) {
    if (!m_engine || !instance || !instance->asset) {
        return;
    }
    auto& tcm = m_engine->getTransformManager();
    const auto ti = tcm.getInstance(instance->asset->getRoot());
    if (ti) {
        tcm.setTransform(ti, worldMatrix);
    }
}

void GltfLoader::SetInstanceVisibility(
    GltfInstance* instance,
    bool visible,
    bool castShadows,
    bool receiveShadows) {
    if (!m_engine || !instance || !instance->asset) {
        return;
    }

    if (instance->castShadows != castShadows || instance->receiveShadows != receiveShadows) {
        auto& rm = m_engine->getRenderableManager();
        const utils::Entity* entities = instance->asset->getEntities();
        const size_t entityCount = instance->asset->getEntityCount();
        for (size_t i = 0; i < entityCount; ++i) {
            const auto ri = rm.getInstance(entities[i]);
            if (ri) {
                rm.setCastShadows(ri, castShadows);
                rm.setReceiveShadows(ri, receiveShadows);
            }
        }
        instance->castShadows = castShadows;
        instance->receiveShadows = receiveShadows;
    }

    if (instance->visible != visible && instance->scene) {
        const utils::Entity* entities = instance->asset->getEntities();
        const size_t entityCount = instance->asset->getEntityCount();
        if (visible && !instance->inScene && entityCount > 0) {
            instance->scene->addEntities(entities, entityCount);
            instance->inScene = true;
        } else if (!visible && instance->inScene && entityCount > 0) {
            instance->scene->removeEntities(entities, entityCount);
            instance->inScene = false;
        }
        instance->visible = visible;
    }
}

} // namespace tungsten
