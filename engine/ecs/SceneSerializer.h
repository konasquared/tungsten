#pragma once

#include "engine/core/AssetHandle.h"
#include "engine/core/Math.h"
#include "engine/core/Types.h"

#include <cstdint>
#include <string>

namespace filament {
class Scene;
} // namespace filament

namespace tungsten {

class AudioEngine;
class EnvironmentSystem;
class GltfLoader;
class MaterialManager;
struct MaterialAsset;
class MeshManager;
class PhysicsWorld;
class VirtualFileSystem;
class World;

struct SceneMetadata {
    uint32_t schemaVersion = 1;
    std::string name = "Untitled Scene";
    std::string iblDirectory = "res://ibl";
    float indirectIntensity = 30000.0f;
    Vec4 clearColor{0.05f, 0.07f, 0.11f, 1.0f};
    Vec3 gravity{0.0f, -9.81f, 0.0f};
};

struct SceneAssetContext {
    MeshManager* meshes = nullptr;
    MaterialManager* materials = nullptr;
    GltfLoader* gltf = nullptr;
    AudioEngine* audio = nullptr;
    EnvironmentSystem* env = nullptr;
    filament::Scene* filamentScene = nullptr;
    PhysicsWorld* physics = nullptr;
    VirtualFileSystem* vfs = nullptr;
    AssetHandle<MaterialAsset> defaultPbrMaterial;
};

class SceneSerializer {
public:
    static std::string SerializeToString(
        const World& world,
        const SceneMetadata& metadata,
        const SceneAssetContext& ctx = {});

    static bool SaveToFile(
        const std::string& path,
        const World& world,
        const SceneMetadata& metadata,
        const SceneAssetContext& ctx = {},
        std::string* outError = nullptr);

    static bool DeserializeFromString(
        const std::string& jsonText,
        World& outWorld,
        SceneMetadata& outMetadata,
        const SceneAssetContext& ctx = {},
        std::string* outError = nullptr);

    static bool LoadFromFile(
        const std::string& path,
        World& outWorld,
        SceneMetadata& outMetadata,
        const SceneAssetContext& ctx = {},
        std::string* outError = nullptr);
};

} // namespace tungsten
