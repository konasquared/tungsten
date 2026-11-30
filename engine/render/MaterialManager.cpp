#include "engine/render/MaterialManager.h"

#include "engine/core/Log.h"

#include <filamat/MaterialBuilder.h>
#include <filament-matp/Config.h>
#include <filament-matp/MaterialParser.h>
#include <filament/Engine.h>
#include <filament/Material.h>
#include <utils/Path.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

namespace tungsten {

namespace {

class RuntimeMatConfig final : public matp::Config {
public:
    RuntimeMatConfig() {
        mPlatform = Platform::DESKTOP;
        mTargetApi = TargetApi::VULKAN | TargetApi::OPENGL;
        mOptimizationLevel = Optimization::PERFORMANCE;
        mFeatureLevel = filament::backend::FeatureLevel::FEATURE_LEVEL_3;
        mInsertLineDirectives = false;
        mInsertLineDirectiveChecks = false;
        mIncludeSourceMaterial = false;
    }

    Output* getOutput() const noexcept override { return nullptr; }
    Input* getInput() const noexcept override { return nullptr; }
    std::string toString() const noexcept override { return ""; }
    std::string toPIISafeString() const noexcept override { return ""; }
};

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

bool ReadBinaryFile(const std::string& path, std::vector<uint8_t>& outBytes) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return false;
    }
    const std::streamsize size = file.tellg();
    if (size <= 0) {
        return false;
    }
    outBytes.resize(static_cast<size_t>(size));
    file.seekg(0, std::ios::beg);
    return file.read(reinterpret_cast<char*>(outBytes.data()), size).good();
}

bool ReadTextBuffer(const std::string& path, std::unique_ptr<const char[]>& outBuffer, ssize_t& outSize) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return false;
    }
    const std::streamsize sz = file.tellg();
    if (sz <= 0) {
        return false;
    }
    auto buf = std::make_unique<char[]>(static_cast<size_t>(sz));
    file.seekg(0, std::ios::beg);
    if (!file.read(buf.get(), sz)) {
        return false;
    }
    outBuffer = std::move(buf);
    outSize = static_cast<ssize_t>(sz);
    return true;
}

} // namespace

MaterialManager::~MaterialManager() {
    Shutdown();
}

bool MaterialManager::Initialize(filament::Engine* engine) {
    if (!engine) {
        return false;
    }
    m_engine = engine;
    if (!m_filamatInitialized) {
        filamat::MaterialBuilder::init();
        m_filamatInitialized = true;
    }
    m_registry.SetUnloadCallback([this](MaterialAsset& asset) {
        if (m_engine && asset.material) {
            m_engine->destroy(asset.material);
            asset.material = nullptr;
        }
    });
    return true;
}

void MaterialManager::Shutdown() {
    m_registry.Clear();
    FlushRetiredMaterials();
    if (m_filamatInitialized) {
        filamat::MaterialBuilder::shutdown();
        m_filamatInitialized = false;
    }
    m_engine = nullptr;
}

AssetHandle<MaterialAsset> MaterialManager::LoadPrecompiled(std::string_view key,
                                                            const std::string& filamatPath,
                                                            bool isPbr) {
    if (!m_engine) {
        return {};
    }
    return m_registry.Load(key, [this, &filamatPath, isPbr](std::string_view k) -> std::unique_ptr<MaterialAsset> {
        std::vector<uint8_t> bytes;
        if (!ReadBinaryFile(filamatPath, bytes)) {
            TUNGSTEN_LOG_ERROR("Material", "Failed to read .filamat file: {}", filamatPath);
            return nullptr;
        }
        filament::Material* mat = filament::Material::Builder()
                                      .package(bytes.data(), bytes.size())
                                      .build(*m_engine);
        if (!mat) {
            TUNGSTEN_LOG_ERROR("Material", "Failed to build Material from {}", filamatPath);
            return nullptr;
        }
        auto asset = std::make_unique<MaterialAsset>();
        asset->name = std::string(k);
        asset->material = mat;
        asset->isPbr = isPbr;
        asset->sourcePath = filamatPath;
        asset->isMatSource = false;
        return asset;
    });
}

filament::Material* MaterialManager::CompileMatFile(const std::string& matPath, std::string* outError) {
    if (!m_engine) {
        if (outError) {
            *outError = "MaterialManager is not initialized";
        }
        return nullptr;
    }

    std::unique_ptr<const char[]> buffer;
    ssize_t size = 0;
    if (!ReadTextBuffer(matPath, buffer, size)) {
        if (outError) {
            *outError = "Failed to read material file: " + matPath;
        }
        return nullptr;
    }

    RuntimeMatConfig cfg;
    matp::MaterialParser parser;
    const utils::Path absPath = utils::Path(matPath).getAbsolutePath();

    auto [incStatus, resolved] = parser.resolveIncludes(buffer, size, absPath, false, false);
    if (!incStatus.isOk()) {
        if (outError) {
            *outError = std::string(incStatus.getMessage());
        }
        return nullptr;
    }

    size = static_cast<ssize_t>(resolved.size());
    if (size > 0) {
        auto resolvedBuf = std::make_unique<char[]>(static_cast<size_t>(size));
        std::memcpy(resolvedBuf.get(), resolved.c_str(), static_cast<size_t>(size));
        buffer = std::move(resolvedBuf);
    }

    utils::Status subStatus = parser.processTemplateSubstitutions(cfg, size, buffer);
    if (!subStatus.isOk()) {
        if (outError) {
            *outError = std::string(subStatus.getMessage());
        }
        return nullptr;
    }

    filamat::MaterialBuilder builder;
    utils::Status parseStatus = parser.parse(builder, cfg, size, buffer);
    if (!parseStatus.isOk()) {
        if (outError) {
            *outError = std::string(parseStatus.getMessage());
        }
        return nullptr;
    }

    filamat::Package pkg = builder.build(m_engine->getJobSystem());
    if (!pkg.isValid()) {
        if (outError) {
            *outError = "filamat failed to compile material package for " + matPath;
        }
        return nullptr;
    }

    filament::Material* mat = filament::Material::Builder()
                                  .package(pkg.getData(), pkg.getSize())
                                  .build(*m_engine);
    if (!mat && outError) {
        *outError = "Filament rejected compiled material package for " + matPath;
    }
    return mat;
}

AssetHandle<MaterialAsset> MaterialManager::LoadFromMatFile(
    std::string_view key,
    const std::string& matPath,
    bool isPbr,
    std::string* outError) {
    if (!m_engine || matPath.empty()) {
        return {};
    }

    const std::string resolvedKey = key.empty() ? matPath : std::string(key);
    return m_registry.Load(resolvedKey, [this, &matPath, isPbr, outError](std::string_view k) -> std::unique_ptr<MaterialAsset> {
        filament::Material* mat = CompileMatFile(matPath, outError);
        if (!mat) {
            TUNGSTEN_LOG_ERROR("Material", "Failed to compile .mat '{}': {}",
                               matPath, outError ? *outError : "unknown error");
            return nullptr;
        }
        auto asset = std::make_unique<MaterialAsset>();
        asset->name = std::string(k);
        asset->material = mat;
        asset->isPbr = isPbr;
        asset->sourcePath = matPath;
        asset->isMatSource = true;
        return asset;
    });
}

AssetHandle<MaterialAsset> MaterialManager::BuildStandardPBRRuntime(std::string_view key) {
    if (!m_engine) {
        return {};
    }
    return m_registry.Load(key, [this](std::string_view k) -> std::unique_ptr<MaterialAsset> {
        filamat::MaterialBuilder builder;
        builder
            .name("StandardPBR_Runtime")
            .shading(filamat::MaterialBuilder::Shading::LIT)
            .doubleSided(false)
            .specularAntiAliasing(true)
            .parameter("baseColor", filamat::MaterialBuilder::UniformType::FLOAT4)
            .parameter("metallic", filamat::MaterialBuilder::UniformType::FLOAT)
            .parameter("roughness", filamat::MaterialBuilder::UniformType::FLOAT)
            .parameter("reflectance", filamat::MaterialBuilder::UniformType::FLOAT)
            .parameter("emissive", filamat::MaterialBuilder::UniformType::FLOAT4)
            .material(R"GLSL(
                void material(inout MaterialInputs material) {
                    prepareMaterial(material);
                    material.baseColor = materialParams.baseColor;
                    material.metallic = materialParams.metallic;
                    material.roughness = materialParams.roughness;
                    material.reflectance = materialParams.reflectance;
                    material.emissive = materialParams.emissive;
                }
            )GLSL")
            .targetApi(filamat::MaterialBuilder::TargetApi::VULKAN |
                       filamat::MaterialBuilder::TargetApi::OPENGL)
            .platform(filamat::MaterialBuilder::Platform::DESKTOP);

        filamat::Package pkg = builder.build(m_engine->getJobSystem());
        if (!pkg.isValid()) {
            TUNGSTEN_LOG_ERROR("Material", "filamat failed to compile runtime StandardPBR material.");
            return nullptr;
        }

        filament::Material* mat = filament::Material::Builder()
                                      .package(pkg.getData(), pkg.getSize())
                                      .build(*m_engine);
        if (!mat) {
            TUNGSTEN_LOG_ERROR("Material", "Failed to create Filament Material from runtime StandardPBR package.");
            return nullptr;
        }
        auto asset = std::make_unique<MaterialAsset>();
        asset->name = std::string(k);
        asset->material = mat;
        asset->isPbr = true;
        return asset;
    });
}

AssetHandle<MaterialAsset> MaterialManager::BuildDebugLineRuntime(std::string_view key) {
    if (!m_engine) {
        return {};
    }
    return m_registry.Load(key, [this](std::string_view k) -> std::unique_ptr<MaterialAsset> {
        filamat::MaterialBuilder builder;
        builder
            .name("DebugLine_Runtime")
            .shading(filamat::MaterialBuilder::Shading::UNLIT)
            .require(filament::VertexAttribute::COLOR)
            .culling(filamat::MaterialBuilder::CullingMode::NONE)
            .depthWrite(true)
            .depthCulling(true)
            .featureLevel(filament::backend::FeatureLevel::FEATURE_LEVEL_0)
            .material(R"GLSL(
                void material(inout MaterialInputs material) {
                    prepareMaterial(material);
                    material.baseColor = getColor();
                }
            )GLSL")
            .targetApi(filamat::MaterialBuilder::TargetApi::VULKAN |
                       filamat::MaterialBuilder::TargetApi::OPENGL)
            .platform(filamat::MaterialBuilder::Platform::DESKTOP);

        filamat::Package pkg = builder.build(m_engine->getJobSystem());
        if (!pkg.isValid()) {
            TUNGSTEN_LOG_ERROR("Material", "filamat failed to compile runtime DebugLine material.");
            return nullptr;
        }

        filament::Material* mat = filament::Material::Builder()
                                      .package(pkg.getData(), pkg.getSize())
                                      .build(*m_engine);
        if (!mat) {
            TUNGSTEN_LOG_ERROR("Material", "Failed to create Filament Material from runtime DebugLine package.");
            return nullptr;
        }
        auto asset = std::make_unique<MaterialAsset>();
        asset->name = std::string(k);
        asset->material = mat;
        asset->isPbr = false;
        return asset;
    });
}

bool MaterialManager::ReloadFromFilamat(const AssetHandle<MaterialAsset>& handle,
                                        const std::string& filamatPath) {
    if (!m_engine || !handle.IsValid()) {
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!ReadBinaryFile(filamatPath, bytes)) {
        return false;
    }
    filament::Material* mat = filament::Material::Builder()
                                  .package(bytes.data(), bytes.size())
                                  .build(*m_engine);
    if (!mat) {
        return false;
    }
    MaterialAsset* oldAsset = handle.Get();
    auto replacement = std::make_unique<MaterialAsset>();
    replacement->name = oldAsset->name;
    replacement->material = mat;
    replacement->isPbr = oldAsset->isPbr;
    replacement->sourcePath = oldAsset->sourcePath.empty() ? filamatPath : oldAsset->sourcePath;
    replacement->isMatSource = oldAsset->isMatSource;
    replacement->version = oldAsset->version + 1;

    if (oldAsset->material) {
        m_retiredMaterials.push_back(oldAsset->material);
        oldAsset->material = nullptr;
    }
    return m_registry.Reload(handle, std::move(replacement));
}

bool MaterialManager::ReloadFromMatFile(
    const AssetHandle<MaterialAsset>& handle,
    const std::string& matPath,
    std::string* outError) {
    if (!m_engine || !handle.IsValid()) {
        if (outError) {
            *outError = "Invalid material handle or uninitialized MaterialManager";
        }
        return false;
    }

    filament::Material* mat = CompileMatFile(matPath, outError);
    if (!mat) {
        return false;
    }

    MaterialAsset* oldAsset = handle.Get();
    auto replacement = std::make_unique<MaterialAsset>();
    replacement->name = oldAsset->name;
    replacement->material = mat;
    replacement->isPbr = mat->hasParameter("baseColor") && mat->hasParameter("roughness");
    replacement->sourcePath = matPath;
    replacement->isMatSource = true;
    replacement->version = oldAsset->version + 1;

    if (oldAsset->material) {
        m_retiredMaterials.push_back(oldAsset->material);
        oldAsset->material = nullptr;
    }
    return m_registry.Reload(handle, std::move(replacement));
}

bool MaterialManager::ReloadByPath(const std::string& path, std::string* outError) {
    std::vector<AssetHandle<MaterialAsset>> matching;
    m_registry.ForEachHandle([&](const AssetHandle<MaterialAsset>& handle) {
        const MaterialAsset* asset = handle.Get();
        if (asset && PathsEqual(asset->sourcePath, path)) {
            matching.push_back(handle);
        }
    });

    if (matching.empty()) {
        if (outError) {
            *outError = "No loaded material is associated with " + path;
        }
        return false;
    }

    bool allOk = true;
    const std::string ext = std::filesystem::path(path).extension().string();
    for (const auto& handle : matching) {
        if (ext == ".mat" || handle->isMatSource) {
            if (!ReloadFromMatFile(handle, path, outError)) {
                allOk = false;
            }
        } else {
            if (!ReloadFromFilamat(handle, path)) {
                if (outError) {
                    *outError = "Failed to reload precompiled filamat: " + path;
                }
                allOk = false;
            }
        }
    }
    return allOk;
}

void MaterialManager::SetSourcePath(
    const AssetHandle<MaterialAsset>& handle,
    const std::string& sourcePath,
    bool isMatSource) {
    if (MaterialAsset* asset = handle.Get()) {
        asset->sourcePath = sourcePath;
        asset->isMatSource = isMatSource;
    }
}

void MaterialManager::FlushRetiredMaterials() {
    if (!m_engine) {
        m_retiredMaterials.clear();
        return;
    }
    for (filament::Material* mat : m_retiredMaterials) {
        if (mat) {
            m_engine->destroy(mat);
        }
    }
    m_retiredMaterials.clear();
}

std::vector<AssetHandle<MaterialAsset>> MaterialManager::GetAllMaterials() const {
    std::vector<AssetHandle<MaterialAsset>> result;
    m_registry.ForEachHandle([&](const AssetHandle<MaterialAsset>& handle) {
        result.push_back(handle);
    });
    return result;
}

} // namespace tungsten
