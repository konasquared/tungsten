#include "engine/render/MaterialManager.h"

#include "engine/core/Log.h"
#include "engine/core/Vfs.h"

#include <filamat/MaterialBuilder.h>
#include <filament-matp/Config.h>
#include <filament-matp/MaterialParser.h>
#include <filament/Engine.h>
#include <filament/Material.h>

#include <cctype>
#include <cstring>
#include <limits>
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

bool ReadMaterialSource(
    const VirtualFileSystem& vfs, const std::string& path, std::string& output,
    std::string* outError, size_t depth = 0) {
    if (depth > 30) {
        if (outError) *outError = "Material include depth exceeded at " + path;
        return false;
    }
    const auto source = vfs.ReadAllText(path);
    if (!source) {
        if (outError) *outError = "Failed to read material file: " + path;
        return false;
    }

    const std::string_view text = *source;
    size_t copied = 0;
    for (size_t cursor = 0; cursor < text.size();) {
        const size_t token = text.find_first_of("/#\"", cursor);
        if (token == text.npos) {
            break;
        }
        cursor = token + 1;
        const auto rest = text.substr(token);
        if (rest.starts_with("//") || rest.starts_with("/*")) {
            const bool block = rest[1] == '*';
            const auto end = text.find(block ? "*/" : "\n", token + 2);
            cursor = end == text.npos ? text.size() : end + (block ? 2 : 1);
        } else if (text[token] == '"') {
            while (cursor < text.size()) {
                const char ch = text[cursor++];
                if (ch == '"') break;
                if (ch == '\\' && cursor < text.size()) ++cursor;
            }
        } else if (text[token] == '#') {
            auto skipWhitespace = [&] {
                while (cursor < text.size() && std::isspace(static_cast<unsigned char>(text[cursor]))) {
                    ++cursor;
                }
            };
            skipWhitespace();
            if (!text.substr(cursor).starts_with("include")) {
                continue;
            }
            cursor += std::string_view("include").size();
            skipWhitespace();
            if (cursor == text.size() || text[cursor] != '"') {
                continue;
            }
            const auto end = text.find('"', ++cursor);
            const auto parent = VirtualPathParent(path);
            const auto include = end != text.npos && parent
                ? JoinVirtualPath(*parent, text.substr(cursor, end - cursor)) : std::nullopt;
            if (!include) {
                if (outError) *outError = "Invalid material include in " + path;
                return false;
            }
            output.append(text.substr(copied, token - copied));
            if (!ReadMaterialSource(vfs, *include, output, outError, depth + 1)) {
                return false;
            }
            copied = cursor = end + 1;
        }
    }
    output.append(text.substr(copied));
    return true;
}

} // namespace

MaterialManager::~MaterialManager() {
    Shutdown();
}

bool MaterialManager::Initialize(filament::Engine* engine, VirtualFileSystem* vfs) {
    if (!engine || !vfs) {
        return false;
    }
    m_engine = engine;
    m_vfs = vfs;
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
    m_vfs = nullptr;
}

AssetHandle<MaterialAsset> MaterialManager::LoadPrecompiled(std::string_view key,
                                                            const std::string& filamatPath,
                                                            bool isPbr) {
    const auto path = NormalizeVirtualPath(filamatPath);
    if (!m_engine || !path) {
        return {};
    }
    const std::string_view resolvedKey = key.empty() ? std::string_view(*path) : key;
    return m_registry.Load(resolvedKey, [this, &path, isPbr](std::string_view k) -> std::unique_ptr<MaterialAsset> {
        const auto bytes = m_vfs->ReadAllBytes(*path);
        if (!bytes || bytes->empty()) {
            TUNGSTEN_LOG_ERROR("Material", "Failed to read .filamat file: {}", *path);
            return nullptr;
        }
        filament::Material* mat = filament::Material::Builder()
                                      .package(bytes->data(), bytes->size())
                                      .build(*m_engine);
        if (!mat) {
            TUNGSTEN_LOG_ERROR("Material", "Failed to build Material from {}", *path);
            return nullptr;
        }
        auto asset = std::make_unique<MaterialAsset>();
        asset->name = std::string(k);
        asset->material = mat;
        asset->isPbr = isPbr;
        asset->sourcePath = *path;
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

    std::string source;
    if (!ReadMaterialSource(*m_vfs, matPath, source, outError)) {
        return nullptr;
    }
    if (source.empty() || source.size() > static_cast<size_t>(std::numeric_limits<ssize_t>::max())) {
        if (outError) *outError = "Invalid material source size: " + matPath;
        return nullptr;
    }
    ssize_t size = static_cast<ssize_t>(source.size());
    auto sourceBuffer = std::make_unique<char[]>(source.size());
    std::memcpy(sourceBuffer.get(), source.data(), source.size());
    std::unique_ptr<const char[]> buffer = std::move(sourceBuffer);
    RuntimeMatConfig cfg;
    matp::MaterialParser parser;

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
    const auto path = NormalizeVirtualPath(matPath);
    if (!m_engine || !path) {
        return {};
    }

    const std::string resolvedKey = key.empty() ? *path : std::string(key);
    return m_registry.Load(resolvedKey, [this, &path, isPbr, outError](std::string_view k) -> std::unique_ptr<MaterialAsset> {
        filament::Material* mat = CompileMatFile(*path, outError);
        if (!mat) {
            TUNGSTEN_LOG_ERROR("Material", "Failed to compile .mat '{}': {}",
                               *path, outError ? *outError : "unknown error");
            return nullptr;
        }
        auto asset = std::make_unique<MaterialAsset>();
        asset->name = std::string(k);
        asset->material = mat;
        asset->isPbr = isPbr;
        asset->sourcePath = *path;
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
    const auto path = NormalizeVirtualPath(filamatPath);
    if (!m_engine || !handle.IsValid() || !path) {
        return false;
    }
    const auto bytes = m_vfs->ReadAllBytes(*path);
    if (!bytes || bytes->empty()) {
        return false;
    }
    filament::Material* mat = filament::Material::Builder()
                                  .package(bytes->data(), bytes->size())
                                  .build(*m_engine);
    if (!mat) {
        return false;
    }
    MaterialAsset* oldAsset = handle.Get();
    auto replacement = std::make_unique<MaterialAsset>();
    replacement->name = oldAsset->name;
    replacement->material = mat;
    replacement->isPbr = oldAsset->isPbr;
    replacement->sourcePath = oldAsset->sourcePath.empty() ? *path : oldAsset->sourcePath;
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
    const auto path = NormalizeVirtualPath(matPath);
    if (!m_engine || !handle.IsValid() || !path) {
        if (outError) {
            *outError = "Invalid material path, handle, or uninitialized MaterialManager";
        }
        return false;
    }

    filament::Material* mat = CompileMatFile(*path, outError);
    if (!mat) {
        return false;
    }

    MaterialAsset* oldAsset = handle.Get();
    auto replacement = std::make_unique<MaterialAsset>();
    replacement->name = oldAsset->name;
    replacement->material = mat;
    replacement->isPbr = mat->hasParameter("baseColor") && mat->hasParameter("roughness");
    replacement->sourcePath = *path;
    replacement->isMatSource = true;
    replacement->version = oldAsset->version + 1;

    if (oldAsset->material) {
        m_retiredMaterials.push_back(oldAsset->material);
        oldAsset->material = nullptr;
    }
    return m_registry.Reload(handle, std::move(replacement));
}

bool MaterialManager::ReloadByPath(const std::string& path, std::string* outError) {
    const auto normalized = NormalizeVirtualPath(path);
    std::vector<AssetHandle<MaterialAsset>> matching;
    m_registry.ForEachHandle([&](const AssetHandle<MaterialAsset>& handle) {
        const MaterialAsset* asset = handle.Get();
        if (asset && normalized && asset->sourcePath == *normalized) {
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
    const std::string ext = VirtualPathExtension(path);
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
        asset->sourcePath = NormalizeVirtualPath(sourcePath).value_or("");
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
