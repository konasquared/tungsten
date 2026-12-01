#include <nlohmann/json.hpp>

#include "engine/render/GltfLoader.h"

#include "engine/core/Log.h"
#include "engine/core/Vfs.h"

#include <filament/Engine.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/TransformManager.h>
#include <gltfio/Animator.h>
#include <gltfio/AssetLoader.h>
#include <gltfio/FilamentAsset.h>
#include <gltfio/MaterialProvider.h>
#include <gltfio/ResourceLoader.h>
#include <gltfio/TextureProvider.h>
#include <gltfio/materials/uberarchive.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <map>

namespace tungsten {

namespace {

std::optional<std::string> ResolveResourceUri(std::string_view directory, std::string_view uri) {
    // Decode URI escapes before normalization so encoded traversal is checked too.
    auto hex = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    };
    if (uri.find_first_of(":?#") != uri.npos) {
        return std::nullopt;
    }
    std::string relative;
    for (size_t i = 0; i < uri.size(); ++i) {
        if (uri[i] != '%') {
            relative += uri[i];
            continue;
        }
        if (uri.size() - i < 3 || hex(uri[i + 1]) < 0 || hex(uri[i + 2]) < 0) {
            return std::nullopt;
        }
        relative += static_cast<char>(hex(uri[i + 1]) * 16 + hex(uri[i + 2]));
        i += 2;
    }
    return JoinVirtualPath(directory, relative);
}

using ExternalResources = std::map<std::string, std::vector<uint8_t>, std::less<>>;

bool IsExternalResource(std::string_view uri) {
    return !uri.empty() && !uri.starts_with("data:");
}

std::string BufferDataUri(std::span<const uint8_t> bytes) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string uri = "data:application/octet-stream;base64,";
    uri.reserve(uri.size() + (bytes.size() + 2) / 3 * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const bool second = bytes.size() - i > 1;
        const bool third = bytes.size() - i > 2;
        const uint32_t value = (uint32_t{bytes[i]} << 16) |
            (second ? uint32_t{bytes[i + 1]} << 8 : 0) | (third ? bytes[i + 2] : 0);
        uri += alphabet[value >> 18];
        uri += alphabet[(value >> 12) & 63];
        uri += second ? alphabet[(value >> 6) & 63] : '=';
        uri += third ? alphabet[value & 63] : '=';
    }
    return uri;
}

void WriteLe32(std::vector<uint8_t>& bytes, size_t offset, uint32_t value) {
    for (size_t i = 0; i < 4; ++i) {
        bytes[offset + i] = static_cast<uint8_t>(value >> (i * 8));
    }
}

// Desktop Filament builds can use cgltf's disk reader for external geometry buffers
// even when they are registered with ResourceLoader. Inline those buffers in memory.
// Image URIs stay intact and continue to use ResourceLoader's data cache.
std::optional<std::vector<uint8_t>> EmbedGltfBuffers(
    std::span<const uint8_t> source, const ExternalResources& resources) {
    using nlohmann::json;
    constexpr size_t glbHeaderSize = 20; // GLB header and first (JSON) chunk header.
    const bool isGlb = source.size() >= 4 && std::memcmp(source.data(), "glTF", 4) == 0;
    auto jsonBytes = source;
    if (isGlb) {
        if (source.size() < glbHeaderSize) {
            return std::nullopt;
        }
        uint32_t jsonSize = 0;
        for (size_t i = 0; i < 4; ++i) {
            jsonSize |= uint32_t{source[12 + i]} << (i * 8);
        }
        if (jsonSize > source.size() - glbHeaderSize) {
            return std::nullopt;
        }
        jsonBytes = source.subspan(glbHeaderSize, jsonSize);
    }

    auto document = json::parse(jsonBytes.begin(), jsonBytes.end(), nullptr, false);
    if (!document.is_object()) {
        return std::nullopt;
    }
    bool changed = false;
    const auto buffers = document.find("buffers");
    if (buffers != document.end() && buffers->is_array()) {
        for (auto& buffer : *buffers) {
            const auto uri = buffer.find("uri");
            if (uri == buffer.end() || !uri->is_string() || !IsExternalResource(uri->get_ref<const std::string&>())) {
                continue;
            }
            const auto data = resources.find(uri->get_ref<const std::string&>());
            const auto size = buffer.find("byteLength");
            if (data == resources.end() || size == buffer.end() || !size->is_number_unsigned() ||
                size->get<uint64_t>() > data->second.size()) {
                return std::nullopt;
            }
            *uri = BufferDataUri(std::span(data->second).first(size->get<size_t>()));
            changed = true;
        }
    }
    if (!changed) {
        return std::vector<uint8_t>{};
    }

    std::string rewritten = document.dump();
    if (!isGlb) {
        if (rewritten.size() > std::numeric_limits<uint32_t>::max()) {
            return std::nullopt;
        }
        return std::vector<uint8_t>(rewritten.begin(), rewritten.end());
    }

    rewritten.append((4 - rewritten.size() % 4) % 4, ' ');
    const auto remaining = source.subspan(glbHeaderSize + jsonBytes.size());
    const size_t total = glbHeaderSize + rewritten.size() + remaining.size();
    if (total > std::numeric_limits<uint32_t>::max()) {
        return std::nullopt;
    }
    std::vector<uint8_t> glb(source.begin(), source.begin() + glbHeaderSize);
    WriteLe32(glb, 8, static_cast<uint32_t>(total));
    WriteLe32(glb, 12, static_cast<uint32_t>(rewritten.size()));
    glb.insert(glb.end(), rewritten.begin(), rewritten.end());
    glb.insert(glb.end(), remaining.begin(), remaining.end());
    return glb;
}

} // namespace

GltfLoader::~GltfLoader() {
    Shutdown();
}

bool GltfLoader::Initialize(filament::Engine* engine, VirtualFileSystem* vfs) {
    if (!engine || !vfs) {
        TUNGSTEN_LOG_ERROR("GltfLoader", "Initialize called with null engine or VFS");
        return false;
    }
    if (m_engine == engine && m_vfs == vfs && m_assetLoader) {
        return true;
    }
    Shutdown();

    m_engine = engine;
    m_vfs = vfs;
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

    m_stbDecoder = filament::gltfio::createStbProvider(m_engine);
    m_ktxDecoder = filament::gltfio::createKtx2Provider(m_engine);

    TUNGSTEN_LOG_INFO("GltfLoader", "Initialized gltfio AssetLoader with UbershaderProvider");
    return true;
}

void GltfLoader::Shutdown() {
    DestroyAllInstances();
    m_registry.Clear();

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
    m_vfs = nullptr;
}

AssetHandle<GltfAsset> GltfLoader::LoadModel(const std::string& path) {
    const auto normalized = NormalizeVirtualPath(path);
    if (!m_vfs || !normalized) {
        return {};
    }

    return m_registry.Load(*normalized, [this](std::string_view key) -> std::unique_ptr<GltfAsset> {
        auto bytes = m_vfs->ReadAllBytes(key);
        if (!bytes || bytes->empty()) {
            TUNGSTEN_LOG_ERROR("GltfLoader", "Failed to read glTF file '{}'", key);
            return nullptr;
        }
        auto asset = std::make_unique<GltfAsset>();
        asset->name = VirtualPathFilename(key);
        asset->path = std::string(key);
        asset->bytes = std::move(*bytes);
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
    auto bytes = m_vfs->ReadAllBytes(current->path);
    if (!bytes || bytes->empty()) {
        if (outError) {
            *outError = "Failed to read glTF file '" + current->path + "'";
        }
        return false;
    }

    auto replacement = std::make_unique<GltfAsset>();
    replacement->name = current->name;
    replacement->path = current->path;
    replacement->bytes = std::move(*bytes);
    replacement->version = current->version + 1;
    replacement->boundingBox = current->boundingBox;
    return m_registry.Reload(handle, std::move(replacement));
}

bool GltfLoader::ReloadByPath(const std::string& path, std::string* outError) {
    const auto normalized = NormalizeVirtualPath(path);
    std::vector<AssetHandle<GltfAsset>> matching;
    m_registry.ForEachHandle([&](const AssetHandle<GltfAsset>& handle) {
        const GltfAsset* asset = handle.Get();
        if (asset && normalized && asset->path == *normalized) {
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
    if (!m_engine || !m_assetLoader || !m_vfs || !model.IsValid()) {
        return nullptr;
    }

    GltfAsset* const src = model.Get();
    if (!src || src->bytes.empty() || src->bytes.size() > std::numeric_limits<uint32_t>::max()) {
        return nullptr;
    }

    filament::gltfio::FilamentAsset* asset =
        m_assetLoader->createAsset(src->bytes.data(), static_cast<uint32_t>(src->bytes.size()));
    if (!asset) {
        TUNGSTEN_LOG_ERROR("GltfLoader", "gltfio failed to parse asset '{}'", src->path);
        return nullptr;
    }

    const auto parent = VirtualPathParent(src->path);
    ExternalResources externalResources;
    const char* const* uris = asset->getResourceUris();
    for (size_t i = 0; i < asset->getResourceUriCount(); ++i) {
        const char* uri = uris[i];
        if (!uri || !IsExternalResource(uri) || externalResources.contains(uri)) {
            continue;
        }
        const auto path = parent ? ResolveResourceUri(*parent, uri) : std::nullopt;
        auto bytes = path ? m_vfs->ReadAllBytes(*path) : std::nullopt;
        if (!bytes || bytes->empty()) {
            TUNGSTEN_LOG_ERROR("GltfLoader", "Failed to read glTF resource '{}' for '{}'", uri, src->path);
            m_assetLoader->destroyAsset(asset);
            return nullptr;
        }
        externalResources.emplace(uri, std::move(*bytes));
    }

    if (!externalResources.empty()) {
        const auto embedded = EmbedGltfBuffers(src->bytes, externalResources);
        if (!embedded) {
            TUNGSTEN_LOG_ERROR("GltfLoader", "Invalid external buffer declaration in '{}'", src->path);
            m_assetLoader->destroyAsset(asset);
            return nullptr;
        }
        if (!embedded->empty()) {
            m_assetLoader->destroyAsset(asset);
            asset = m_assetLoader->createAsset(embedded->data(), static_cast<uint32_t>(embedded->size()));
            if (!asset) {
                TUNGSTEN_LOG_ERROR("GltfLoader", "gltfio failed to parse '{}' with embedded buffers", src->path);
                return nullptr;
            }
        }
    }

    // A loader per asset keeps identical relative URIs in different models independent.
    filament::gltfio::ResourceConfiguration config{};
    config.engine = m_engine;
    config.normalizeSkinningWeights = true;
    filament::gltfio::ResourceLoader resources(config);
    if (m_stbDecoder) {
        resources.addTextureProvider("image/png", m_stbDecoder);
        resources.addTextureProvider("image/jpeg", m_stbDecoder);
    }
    if (m_ktxDecoder) {
        resources.addTextureProvider("image/ktx2", m_ktxDecoder);
    }

    for (auto& [uri, bytes] : externalResources) {
        auto* buffer = new std::vector<uint8_t>(std::move(bytes));
        resources.addResourceData(uri.c_str(), {
            buffer->data(), buffer->size(),
            [](void*, size_t, void* user) { delete static_cast<std::vector<uint8_t>*>(user); },
            buffer
        });
    }

    if (!resources.loadResources(asset)) {
        TUNGSTEN_LOG_ERROR("GltfLoader", "Failed to upload glTF resources for '{}'", src->path);
        m_assetLoader->destroyAsset(asset);
        return nullptr;
    }

    asset->releaseSourceData();

    const filament::Aabb aabb = asset->getBoundingBox();
    if (aabb.min.x <= aabb.max.x && aabb.min.y <= aabb.max.y && aabb.min.z <= aabb.max.z) {
        src->boundingBox.set(aabb.min, aabb.max);
    }

    auto instance = std::make_unique<GltfInstance>();
    instance->asset = asset;
    instance->scene = scene;
    instance->model = model;
    instance->visible = visible;
    instance->castShadows = castShadows;
    instance->receiveShadows = receiveShadows;
    auto* gltfInstance = asset->getInstance();
    if (gltfInstance) {
        instance->animation.Initialize(m_engine->getTransformManager(), *gltfInstance);
        if (const auto* animator = gltfInstance->getAnimator(); animator && src->animationClips.empty()) {
            for (size_t i = 0; i < animator->getAnimationCount(); ++i) {
                const char* name = animator->getAnimationName(i);
                src->animationClips.push_back(*name ? name : "#" + std::to_string(i));
            }
        }
        instance->animation.Update(nullptr, 0.0f);
    }

    auto& rm = m_engine->getRenderableManager();
    const utils::Entity* entities = asset->getEntities();
    const size_t entityCount = asset->getEntityCount();
    const bool hasSkin = gltfInstance && gltfInstance->getSkinCount() > 0;
    for (size_t i = 0; i < entityCount; ++i) {
        const auto ri = rm.getInstance(entities[i]);
        if (ri) {
            rm.setCastShadows(ri, castShadows);
            rm.setReceiveShadows(ri, receiveShadows);
            if (hasSkin) {
                for (size_t primitive = 0; primitive < rm.getPrimitiveCount(ri); ++primitive) {
                    if (rm.getEnabledAttributesAt(ri, primitive).test(filament::VertexAttribute::BONE_WEIGHTS)) {
                        // The glTF bounding box describes the bind pose and can clip animated limbs.
                        rm.setCulling(ri, false);
                        break;
                    }
                }
            }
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
