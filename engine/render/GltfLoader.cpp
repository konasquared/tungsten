#include <nlohmann/json.hpp>

#include "engine/render/GltfLoader.h"

#include "engine/core/Log.h"
#include "engine/core/Vfs.h"

#include <filament/Engine.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/Texture.h>
#include <filament/TextureSampler.h>
#include <filament/TransformManager.h>
#include <gltfio/Animator.h>
#include <gltfio/AssetLoader.h>
#include <gltfio/FilamentAsset.h>
#include <gltfio/FilamentInstance.h>
#include <gltfio/MaterialProvider.h>
#include <gltfio/ResourceLoader.h>
#include <gltfio/TextureProvider.h>
#include <gltfio/materials/uberarchive.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <map>
#include <unordered_map>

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

uint8_t SanitizeAnisotropy(uint8_t raw) {
    if (raw <= 1) return 1;
    if (raw <= 2) return 2;
    if (raw <= 4) return 4;
    if (raw <= 8) return 8;
    return 16;
}

struct TextureBlobKey {
    size_t size = 0;
    uint64_t hash = 0;
    bool isSrgb = false;

    bool operator==(const TextureBlobKey&) const = default;
};

struct TextureBlobKeyHash {
    size_t operator()(const TextureBlobKey& k) const noexcept {
        size_t h = std::hash<size_t>{}(k.size);
        h ^= std::hash<uint64_t>{}(k.hash) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<bool>{}(k.isSrgb) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return h;
    }
};

uint64_t HashTextureSample(const uint8_t* data, size_t size) {
    constexpr uint64_t kOffset = 14695981039346656037ULL;
    constexpr uint64_t kPrime = 1099511628211ULL;
    uint64_t h = kOffset;
    auto feed = [&](const uint8_t* ptr, size_t count) {
        for (size_t i = 0; i < count; ++i) {
            h ^= static_cast<uint64_t>(ptr[i]);
            h *= kPrime;
        }
    };
    if (!data || size == 0) {
        return h;
    }
    constexpr size_t kWindow = 4096;
    if (size <= kWindow * 3) {
        feed(data, size);
    } else {
        feed(data, kWindow);
        feed(data + (size / 2) - (kWindow / 2), kWindow);
        feed(data + size - kWindow, kWindow);
    }
    return h;
}

using TextureBlobMap = std::unordered_map<TextureBlobKey, const filament::Texture*, TextureBlobKeyHash>;

class TrackingTextureProvider final : public filament::gltfio::TextureProvider {
public:
    TrackingTextureProvider(TextureProvider* inner, TextureBlobMap& tracked)
        : m_inner(inner), m_tracked(tracked) {}

    Texture* pushTexture(
        const uint8_t* data,
        size_t byteCount,
        const char* mimeType,
        TextureFlags flags) override {
        if (!m_inner) {
            return nullptr;
        }
        Texture* tex = m_inner->pushTexture(data, byteCount, mimeType, flags);
        if (tex && data && byteCount > 0) {
            const bool isSrgb = any(flags & TextureFlags::sRGB);
            m_tracked[TextureBlobKey{byteCount, HashTextureSample(data, byteCount), isSrgb}] = tex;
        }
        return tex;
    }

    Texture* popTexture() override { return m_inner ? m_inner->popTexture() : nullptr; }
    void updateQueue() override { if (m_inner) m_inner->updateQueue(); }
    const char* getPushMessage() const override { return m_inner ? m_inner->getPushMessage() : nullptr; }
    const char* getPopMessage() const override { return m_inner ? m_inner->getPopMessage() : nullptr; }
    void waitForCompletion() override { if (m_inner) m_inner->waitForCompletion(); }
    void cancelDecoding() override { if (m_inner) m_inner->cancelDecoding(); }
    size_t getPushedCount() const override { return m_inner ? m_inner->getPushedCount() : 0; }
    size_t getPoppedCount() const override { return m_inner ? m_inner->getPoppedCount() : 0; }
    size_t getDecodedCount() const override { return m_inner ? m_inner->getDecodedCount() : 0; }

private:
    TextureProvider* m_inner = nullptr;
    TextureBlobMap& m_tracked;
};

uint32_t ReadLe32(const uint8_t* data) {
    return uint32_t{data[0]}
         | (uint32_t{data[1]} << 8)
         | (uint32_t{data[2]} << 16)
         | (uint32_t{data[3]} << 24);
}

bool ExtractGltfChunks(
    std::span<const uint8_t> source,
    std::span<const uint8_t>& outJson,
    std::span<const uint8_t>& outBin) {
    outJson = {};
    outBin = {};
    const bool isGlb = source.size() >= 12 && std::memcmp(source.data(), "glTF", 4) == 0;
    if (!isGlb) {
        outJson = source;
        return !outJson.empty();
    }
    constexpr size_t kGlbHeaderSize = 12;
    if (source.size() < kGlbHeaderSize + 8) {
        return false;
    }
    size_t offset = kGlbHeaderSize;
    while (offset + 8 <= source.size()) {
        const uint32_t chunkLen = ReadLe32(source.data() + offset);
        const uint32_t chunkType = ReadLe32(source.data() + offset + 4);
        offset += 8;
        if (chunkLen > source.size() - offset) {
            return false;
        }
        if (chunkType == 0x4E4F534Au && outJson.empty()) { // "JSON"
            outJson = source.subspan(offset, chunkLen);
        } else if (chunkType == 0x004E4942u && outBin.empty()) { // "BIN\0"
            outBin = source.subspan(offset, chunkLen);
        }
        offset += chunkLen;
    }
    return !outJson.empty();
}

filament::TextureSampler BuildGltfSampler(const nlohmann::json* samplerJson) {
    using TS = filament::TextureSampler;
    TS sampler(TS::MinFilter::LINEAR_MIPMAP_LINEAR, TS::MagFilter::LINEAR, TS::WrapMode::REPEAT);
    if (!samplerJson || !samplerJson->is_object()) {
        return sampler;
    }
    auto toWrap = [](int glVal) {
        switch (glVal) {
        case 33071: return TS::WrapMode::CLAMP_TO_EDGE;
        case 33648: return TS::WrapMode::MIRRORED_REPEAT;
        case 10497:
        default:    return TS::WrapMode::REPEAT;
        }
    };
    auto toMag = [](int glVal) {
        return (glVal == 9728) ? TS::MagFilter::NEAREST : TS::MagFilter::LINEAR;
    };
    auto toMin = [](int glVal) {
        switch (glVal) {
        case 9728: return TS::MinFilter::NEAREST;
        case 9729: return TS::MinFilter::LINEAR;
        case 9984: return TS::MinFilter::NEAREST_MIPMAP_NEAREST;
        case 9985: return TS::MinFilter::LINEAR_MIPMAP_NEAREST;
        case 9986: return TS::MinFilter::NEAREST_MIPMAP_LINEAR;
        case 9987:
        default:   return TS::MinFilter::LINEAR_MIPMAP_LINEAR;
        }
    };
    if (samplerJson->contains("wrapS") && (*samplerJson)["wrapS"].is_number_integer()) {
        sampler.setWrapModeS(toWrap((*samplerJson)["wrapS"].get<int>()));
    }
    if (samplerJson->contains("wrapT") && (*samplerJson)["wrapT"].is_number_integer()) {
        sampler.setWrapModeT(toWrap((*samplerJson)["wrapT"].get<int>()));
    }
    if (samplerJson->contains("magFilter") && (*samplerJson)["magFilter"].is_number_integer()) {
        sampler.setMagFilter(toMag((*samplerJson)["magFilter"].get<int>()));
    }
    if (samplerJson->contains("minFilter") && (*samplerJson)["minFilter"].is_number_integer()) {
        sampler.setMinFilter(toMin((*samplerJson)["minFilter"].get<int>()));
    }
    return sampler;
}

void ApplyAnisotropyToBinding(const GltfTextureBinding& binding, uint8_t anisotropy) {
    if (!binding.material || !binding.texture) {
        return;
    }
    using TS = filament::TextureSampler;
    TS sampler(
        static_cast<TS::MinFilter>(binding.minFilter),
        static_cast<TS::MagFilter>(binding.magFilter),
        static_cast<TS::WrapMode>(binding.wrapS),
        static_cast<TS::WrapMode>(binding.wrapT),
        TS::WrapMode::REPEAT);
    sampler.setAnisotropy(static_cast<float>(anisotropy));
    binding.material->setParameter(binding.parameterName.c_str(), binding.texture, sampler);
}

void CollectAndApplyTextureBindings(
    std::span<const uint8_t> sourceBytes,
    const std::unordered_map<std::string, TextureBlobKey>& uriKeys,
    const TextureBlobMap& trackedTextures,
    filament::gltfio::FilamentInstance* gltfInstance,
    uint8_t anisotropy,
    std::vector<GltfTextureBinding>& outBindings) {
    if (!gltfInstance || trackedTextures.empty()) {
        return;
    }

    std::span<const uint8_t> jsonSpan;
    std::span<const uint8_t> binSpan;
    if (!ExtractGltfChunks(sourceBytes, jsonSpan, binSpan)) {
        return;
    }

    const auto doc = nlohmann::json::parse(jsonSpan.begin(), jsonSpan.end(), nullptr, false);
    if (!doc.is_object()) {
        return;
    }
    const auto materialsIt = doc.find("materials");
    const auto texturesIt = doc.find("textures");
    const auto imagesIt = doc.find("images");
    if (materialsIt == doc.end() || !materialsIt->is_array() ||
        texturesIt == doc.end() || !texturesIt->is_array() ||
        imagesIt == doc.end() || !imagesIt->is_array()) {
        return;
    }

    const auto samplersIt = doc.find("samplers");
    const auto bufferViewsIt = doc.find("bufferViews");

    // Precompute (size, hash) for each glTF image entry.
    struct ImageFingerprint {
        bool valid = false;
        size_t size = 0;
        uint64_t hash = 0;
    };
    std::vector<ImageFingerprint> imageFingerprints(imagesIt->size());
    for (size_t i = 0; i < imagesIt->size(); ++i) {
        const auto& img = (*imagesIt)[i];
        if (!img.is_object()) {
            continue;
        }
        if (const auto uriIt = img.find("uri"); uriIt != img.end() && uriIt->is_string()) {
            const auto found = uriKeys.find(uriIt->get_ref<const std::string&>());
            if (found != uriKeys.end()) {
                imageFingerprints[i] = {true, found->second.size, found->second.hash};
            }
        } else if (const auto bvIt = img.find("bufferView");
                   bvIt != img.end() && bvIt->is_number_unsigned() &&
                   bufferViewsIt != doc.end() && bufferViewsIt->is_array() && !binSpan.empty()) {
            const size_t bvIdx = bvIt->get<size_t>();
            if (bvIdx < bufferViewsIt->size() && (*bufferViewsIt)[bvIdx].is_object()) {
                const auto& bv = (*bufferViewsIt)[bvIdx];
                const size_t byteOffset = bv.value("byteOffset", size_t{0});
                const size_t byteLength = bv.value("byteLength", size_t{0});
                if (byteLength > 0 && byteOffset <= binSpan.size() && byteLength <= binSpan.size() - byteOffset) {
                    const uint8_t* ptr = binSpan.data() + byteOffset;
                    imageFingerprints[i] = {true, byteLength, HashTextureSample(ptr, byteLength)};
                }
            }
        }
    }

    auto resolveTexture = [&](size_t texIdx, bool isSrgb,
                              const filament::Texture*& outTex,
                              filament::TextureSampler& outSampler) -> bool {
        if (texIdx >= texturesIt->size() || !(*texturesIt)[texIdx].is_object()) {
            return false;
        }
        const auto& texObj = (*texturesIt)[texIdx];

        // Match gltfio priority: EXT_texture_webp -> KHR_texture_basisu -> source.
        std::optional<size_t> imgIdx;
        if (const auto extIt = texObj.find("extensions"); extIt != texObj.end() && extIt->is_object()) {
            if (const auto webpIt = extIt->find("EXT_texture_webp");
                webpIt != extIt->end() && webpIt->is_object() &&
                webpIt->contains("source") && (*webpIt)["source"].is_number_unsigned()) {
                imgIdx = (*webpIt)["source"].get<size_t>();
            } else if (const auto basisuIt = extIt->find("KHR_texture_basisu");
                       basisuIt != extIt->end() && basisuIt->is_object() &&
                       basisuIt->contains("source") && (*basisuIt)["source"].is_number_unsigned()) {
                imgIdx = (*basisuIt)["source"].get<size_t>();
            }
        }
        if (!imgIdx && texObj.contains("source") && texObj["source"].is_number_unsigned()) {
            imgIdx = texObj["source"].get<size_t>();
        }
        if (!imgIdx || *imgIdx >= imageFingerprints.size() || !imageFingerprints[*imgIdx].valid) {
            return false;
        }

        const auto& fp = imageFingerprints[*imgIdx];
        const auto foundTex = trackedTextures.find(TextureBlobKey{fp.size, fp.hash, isSrgb});
        if (foundTex == trackedTextures.end() || !foundTex->second) {
            return false;
        }
        outTex = foundTex->second;

        const nlohmann::json* samplerJson = nullptr;
        if (const auto sIt = texObj.find("sampler");
            sIt != texObj.end() && sIt->is_number_unsigned() &&
            samplersIt != doc.end() && samplersIt->is_array()) {
            const size_t sIdx = sIt->get<size_t>();
            if (sIdx < samplersIt->size()) {
                samplerJson = &(*samplersIt)[sIdx];
            }
        }
        outSampler = BuildGltfSampler(samplerJson);
        return true;
    };

    // Index glTF materials by unique name.
    std::unordered_map<std::string, size_t> uniqueMatByName;
    std::unordered_map<std::string, size_t> nameCounts;
    for (size_t i = 0; i < materialsIt->size(); ++i) {
        const auto& mat = (*materialsIt)[i];
        if (mat.is_object() && mat.contains("name") && mat["name"].is_string()) {
            const std::string& name = mat["name"].get_ref<const std::string&>();
            if (!name.empty()) {
                nameCounts[name]++;
                uniqueMatByName[name] = i;
            }
        }
    }

    filament::MaterialInstance* const* miList = gltfInstance->getMaterialInstances();
    const size_t miCount = gltfInstance->getMaterialInstanceCount();
    const bool allowIndexFallback = (miCount == materialsIt->size());

    auto tryBindSlot = [&](filament::MaterialInstance* mi,
                           const nlohmann::json* holder,
                           const char* jsonKey,
                           const char* filamentParam,
                           bool isSrgb) {
        if (!holder || !holder->is_object()) {
            return;
        }
        const auto slotIt = holder->find(jsonKey);
        if (slotIt == holder->end() || !slotIt->is_object() ||
            !slotIt->contains("index") || !(*slotIt)["index"].is_number_unsigned()) {
            return;
        }
        const filament::Material* mat = mi->getMaterial();
        if (!mat || !mat->hasParameter(filamentParam) || !mat->isSampler(filamentParam)) {
            return;
        }
        const filament::Texture* tex = nullptr;
        filament::TextureSampler baseSampler;
        if (!resolveTexture((*slotIt)["index"].get<size_t>(), isSrgb, tex, baseSampler)) {
            return;
        }
        GltfTextureBinding binding{
            mi,
            filamentParam,
            tex,
            static_cast<uint8_t>(baseSampler.getMinFilter()),
            static_cast<uint8_t>(baseSampler.getMagFilter()),
            static_cast<uint8_t>(baseSampler.getWrapModeS()),
            static_cast<uint8_t>(baseSampler.getWrapModeT())
        };
        ApplyAnisotropyToBinding(binding, anisotropy);
        outBindings.push_back(std::move(binding));
    };

    for (size_t i = 0; i < miCount; ++i) {
        filament::MaterialInstance* mi = miList[i];
        if (!mi) {
            continue;
        }
        std::optional<size_t> matIdx;
        const char* miName = mi->getName();
        if (miName && miName[0] != '\0') {
            const auto cntIt = nameCounts.find(miName);
            if (cntIt != nameCounts.end() && cntIt->second == 1) {
                matIdx = uniqueMatByName[miName];
            }
        }
        if (!matIdx && allowIndexFallback) {
            matIdx = i;
        }
        if (!matIdx || *matIdx >= materialsIt->size() || !(*materialsIt)[*matIdx].is_object()) {
            continue;
        }

        const auto& matJson = (*materialsIt)[*matIdx];
        if (const auto pbrIt = matJson.find("pbrMetallicRoughness"); pbrIt != matJson.end()) {
            tryBindSlot(mi, &(*pbrIt), "baseColorTexture", "baseColorMap", true);
            tryBindSlot(mi, &(*pbrIt), "metallicRoughnessTexture", "metallicRoughnessMap", false);
        }
        tryBindSlot(mi, &matJson, "normalTexture", "normalMap", false);
        tryBindSlot(mi, &matJson, "occlusionTexture", "occlusionMap", false);
        tryBindSlot(mi, &matJson, "emissiveTexture", "emissiveMap", true);

        if (const auto extIt = matJson.find("extensions"); extIt != matJson.end() && extIt->is_object()) {
            if (const auto sgIt = extIt->find("KHR_materials_pbrSpecularGlossiness"); sgIt != extIt->end()) {
                tryBindSlot(mi, &(*sgIt), "diffuseTexture", "baseColorMap", true);
                tryBindSlot(mi, &(*sgIt), "specularGlossinessTexture", "metallicRoughnessMap", false);
            }
            if (const auto ccIt = extIt->find("KHR_materials_clearcoat"); ccIt != extIt->end()) {
                tryBindSlot(mi, &(*ccIt), "clearcoatTexture", "clearCoatMap", false);
                tryBindSlot(mi, &(*ccIt), "clearcoatRoughnessTexture", "clearCoatRoughnessMap", false);
                tryBindSlot(mi, &(*ccIt), "clearcoatNormalTexture", "clearCoatNormalMap", false);
            }
            if (const auto shIt = extIt->find("KHR_materials_sheen"); shIt != extIt->end()) {
                tryBindSlot(mi, &(*shIt), "sheenColorTexture", "sheenColorMap", true);
                tryBindSlot(mi, &(*shIt), "sheenRoughnessTexture", "sheenRoughnessMap", false);
            }
            if (const auto trIt = extIt->find("KHR_materials_transmission"); trIt != extIt->end()) {
                tryBindSlot(mi, &(*trIt), "transmissionTexture", "transmissionMap", false);
            }
            if (const auto vlIt = extIt->find("KHR_materials_volume"); vlIt != extIt->end()) {
                tryBindSlot(mi, &(*vlIt), "thicknessTexture", "volumeThicknessMap", false);
            }
            if (const auto spIt = extIt->find("KHR_materials_specular"); spIt != extIt->end()) {
                tryBindSlot(mi, &(*spIt), "specularTexture", "specularMap", false);
                tryBindSlot(mi, &(*spIt), "specularColorTexture", "specularColorMap", true);
            }
            if (const auto anIt = extIt->find("KHR_materials_anisotropy"); anIt != extIt->end()) {
                tryBindSlot(mi, &(*anIt), "anisotropyTexture", "anisotropyMap", false);
            }
        }
    }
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

void GltfLoader::SetTextureAnisotropy(uint8_t anisotropy) {
    m_textureAnisotropy = SanitizeAnisotropy(anisotropy);
    for (auto& instance : m_instances) {
        if (!instance || !instance->asset) {
            continue;
        }
        for (const auto& binding : instance->textureBindings) {
            ApplyAnisotropyToBinding(binding, m_textureAnisotropy);
        }
    }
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
    TextureBlobMap trackedTextures;
    TrackingTextureProvider stbTracker(m_stbDecoder, trackedTextures);
    TrackingTextureProvider ktxTracker(m_ktxDecoder, trackedTextures);

    std::unordered_map<std::string, TextureBlobKey> uriKeys;
    uriKeys.reserve(externalResources.size());
    for (const auto& [uri, bytes] : externalResources) {
        if (!bytes.empty()) {
            uriKeys.emplace(uri, TextureBlobKey{bytes.size(), HashTextureSample(bytes.data(), bytes.size()), false});
        }
    }

    filament::gltfio::ResourceConfiguration config{};
    config.engine = m_engine;
    config.normalizeSkinningWeights = true;
    filament::gltfio::ResourceLoader resources(config);
    if (m_stbDecoder) {
        resources.addTextureProvider("image/png", &stbTracker);
        resources.addTextureProvider("image/jpeg", &stbTracker);
    }
    if (m_ktxDecoder) {
        resources.addTextureProvider("image/ktx2", &ktxTracker);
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
        CollectAndApplyTextureBindings(
            src->bytes,
            uriKeys,
            trackedTextures,
            gltfInstance,
            m_textureAnisotropy,
            instance->textureBindings);
        if (!instance->textureBindings.empty()) {
            TUNGSTEN_LOG_INFO(
                "GltfLoader",
                "Applied {}x anisotropic filtering to {} texture bindings on '{}'",
                static_cast<int>(m_textureAnisotropy),
                instance->textureBindings.size(),
                src->name);
        }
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
        instance->textureBindings.clear();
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
