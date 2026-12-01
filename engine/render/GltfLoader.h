#pragma once

#include "engine/core/AssetHandle.h"
#include "engine/core/AssetRegistry.h"
#include "engine/core/Math.h"
#include "engine/render/AnimationPlayer.h"

#include <filament/Box.h>
#include <math/mat4.h>
#include <math/vec3.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace filament {
class Engine;
class MaterialInstance;
class Scene;
class Texture;

namespace gltfio {
class AssetLoader;
class FilamentAsset;
class MaterialProvider;
class TextureProvider;
} // namespace gltfio
} // namespace filament

namespace tungsten {

class VirtualFileSystem;

struct GltfTextureBinding {
    filament::MaterialInstance* material = nullptr;
    std::string parameterName;
    const filament::Texture* texture = nullptr;
    uint8_t minFilter = 0;
    uint8_t magFilter = 0;
    uint8_t wrapS = 0;
    uint8_t wrapT = 0;
};

struct GltfAsset {
    std::string name;
    std::string path;
    std::vector<uint8_t> bytes;
    uint64_t version = 1;
    std::vector<std::string> animationClips;
    filament::Box boundingBox = filament::Box().set({-0.5f, -0.5f, -0.5f}, {0.5f, 0.5f, 0.5f});
};

struct GltfInstance {
    filament::gltfio::FilamentAsset* asset = nullptr;
    filament::Scene* scene = nullptr;
    AssetHandle<GltfAsset> model;
    bool inScene = false;
    bool visible = true;
    bool castShadows = true;
    bool receiveShadows = true;
    AnimationPlayer animation;
    std::vector<GltfTextureBinding> textureBindings;
};

class GltfLoader {
public:
    GltfLoader() = default;
    ~GltfLoader();

    GltfLoader(const GltfLoader&) = delete;
    GltfLoader& operator=(const GltfLoader&) = delete;

    bool Initialize(filament::Engine* engine, VirtualFileSystem* vfs);
    void Shutdown();

    void SetTextureAnisotropy(uint8_t anisotropy);
    uint8_t GetTextureAnisotropy() const { return m_textureAnisotropy; }

    AssetHandle<GltfAsset> LoadModel(const std::string& path);
    bool ReloadModel(const AssetHandle<GltfAsset>& handle, std::string* outError = nullptr);
    bool ReloadByPath(const std::string& path, std::string* outError = nullptr);

    GltfInstance* CreateInstance(
        const AssetHandle<GltfAsset>& model,
        filament::Scene* scene,
        bool visible = true,
        bool castShadows = true,
        bool receiveShadows = true);

    GltfInstance* LoadAndCreateInstance(const std::string& path, filament::Scene* scene);

    void DestroyInstance(GltfInstance* instance);
    void DestroyAllInstances();

    void SetInstanceTransform(GltfInstance* instance, const Mat4& worldMatrix);
    void SetInstanceVisibility(
        GltfInstance* instance,
        bool visible,
        bool castShadows,
        bool receiveShadows);

    AssetRegistry<GltfAsset>& Registry() { return m_registry; }
    const AssetRegistry<GltfAsset>& Registry() const { return m_registry; }

private:
    VirtualFileSystem* m_vfs = nullptr;
    filament::Engine* m_engine = nullptr;
    filament::gltfio::MaterialProvider* m_materialProvider = nullptr;
    filament::gltfio::AssetLoader* m_assetLoader = nullptr;
    filament::gltfio::TextureProvider* m_stbDecoder = nullptr;
    filament::gltfio::TextureProvider* m_ktxDecoder = nullptr;
    uint8_t m_textureAnisotropy = 8;

    AssetRegistry<GltfAsset> m_registry;
    std::vector<std::unique_ptr<GltfInstance>> m_instances;
};

} // namespace tungsten
