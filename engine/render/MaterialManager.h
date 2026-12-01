#pragma once

#include "engine/core/AssetHandle.h"
#include "engine/core/AssetRegistry.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace filament {
class Engine;
class Material;
} // namespace filament

namespace tungsten {

class VirtualFileSystem;

struct MaterialAsset {
    std::string name;
    filament::Material* material = nullptr;
    bool isPbr = true;
    std::string sourcePath;
    bool isMatSource = false;
    uint64_t version = 1;
};

class MaterialManager {
public:
    MaterialManager() = default;
    ~MaterialManager();

    MaterialManager(const MaterialManager&) = delete;
    MaterialManager& operator=(const MaterialManager&) = delete;

    bool Initialize(filament::Engine* engine, VirtualFileSystem* vfs);
    void Shutdown();

    AssetHandle<MaterialAsset> LoadPrecompiled(std::string_view key, const std::string& filamatPath, bool isPbr = true);
    AssetHandle<MaterialAsset> LoadFromMatFile(
        std::string_view key,
        const std::string& matPath,
        bool isPbr = true,
        std::string* outError = nullptr);
    AssetHandle<MaterialAsset> BuildStandardPBRRuntime(std::string_view key = "StandardPBR");
    AssetHandle<MaterialAsset> BuildDebugLineRuntime(std::string_view key = "DebugLine");

    bool ReloadFromFilamat(const AssetHandle<MaterialAsset>& handle, const std::string& filamatPath);
    bool ReloadFromMatFile(
        const AssetHandle<MaterialAsset>& handle,
        const std::string& matPath,
        std::string* outError = nullptr);
    bool ReloadByPath(const std::string& path, std::string* outError = nullptr);
    void SetSourcePath(const AssetHandle<MaterialAsset>& handle, const std::string& sourcePath, bool isMatSource);
    void FlushRetiredMaterials();

    std::vector<AssetHandle<MaterialAsset>> GetAllMaterials() const;

    AssetRegistry<MaterialAsset>& Registry() { return m_registry; }
    const AssetRegistry<MaterialAsset>& Registry() const { return m_registry; }

private:
    filament::Material* CompileMatFile(const std::string& matPath, std::string* outError);

    VirtualFileSystem* m_vfs = nullptr;
    filament::Engine* m_engine = nullptr;
    AssetRegistry<MaterialAsset> m_registry;
    std::vector<filament::Material*> m_retiredMaterials;
    bool m_filamatInitialized = false;
};

} // namespace tungsten
