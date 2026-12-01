#include "engine/core/ProjectManifest.h"

#include "engine/core/Log.h"
#include "engine/core/Vfs.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace tungsten {

namespace {

using json = nlohmann::json;

std::string ToLowerAscii(std::string_view value) {
    std::string out(value);
    for (char& ch : out) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
}

uint8_t SanitizeMsaaSamples(int raw) {
    if (raw <= 1) return 1;
    if (raw <= 2) return 2;
    if (raw <= 4) return 4;
    return 8;
}

uint8_t SanitizeAnisotropy(int raw) {
    if (raw <= 1) return 1;
    if (raw <= 2) return 2;
    if (raw <= 4) return 4;
    if (raw <= 8) return 8;
    return 16;
}

void SanitizeManifest(ProjectManifest& m) {
    if (m.schemaVersion == 0) {
        m.schemaVersion = ProjectManifest::kCurrentSchemaVersion;
    }
    if (!m.entryScene.empty()) {
        const std::string normalized = ProjectAssetPath(m.entryScene);
        if (!normalized.empty()) {
            m.entryScene = normalized;
        }
    }
    m.defaultWidth = std::max(64u, m.defaultWidth);
    m.defaultHeight = std::max(64u, m.defaultHeight);
    m.fixedTickHz = std::clamp(m.fixedTickHz, 5u, 240u);
    m.rendering.msaaSampleCount = SanitizeMsaaSamples(static_cast<int>(m.rendering.msaaSampleCount));
    m.rendering.bloomStrength = std::clamp(m.rendering.bloomStrength, 0.0f, 1.0f);
    m.rendering.ambientOcclusionRadius = std::clamp(m.rendering.ambientOcclusionRadius, 0.05f, 10.0f);
    m.rendering.ambientOcclusionIntensity = std::clamp(m.rendering.ambientOcclusionIntensity, 0.0f, 4.0f);
    m.rendering.ambientOcclusionPower = std::clamp(m.rendering.ambientOcclusionPower, 0.1f, 4.0f);
    m.rendering.fogDistance = std::clamp(m.rendering.fogDistance, 0.0f, 1000.0f);
    m.rendering.fogDensity = std::clamp(m.rendering.fogDensity, 0.0f, 1.0f);
    m.rendering.fogMaximumOpacity = std::clamp(m.rendering.fogMaximumOpacity, 0.0f, 1.0f);
    m.rendering.fogHeightFalloff = std::clamp(m.rendering.fogHeightFalloff, 0.0f, 10.0f);
    m.rendering.fogInScatteringSize = std::clamp(m.rendering.fogInScatteringSize, -1.0f, 200.0f);
    m.rendering.textureAnisotropy = SanitizeAnisotropy(static_cast<int>(m.rendering.textureAnisotropy));
}

bool ShouldUseVfs(const std::string& path, const VirtualFileSystem* vfs) {
    return vfs != nullptr && ParseVirtualPath(path).has_value();
}

} // namespace

const char* AntiAliasingModeToString(AntiAliasingMode mode) {
    switch (mode) {
    case AntiAliasingMode::None: return "None";
    case AntiAliasingMode::FXAA: return "FXAA";
    }
    return "FXAA";
}

AntiAliasingMode StringToAntiAliasingMode(std::string_view value) {
    const std::string lower = ToLowerAscii(value);
    if (lower == "none" || lower == "off") {
        return AntiAliasingMode::None;
    }
    return AntiAliasingMode::FXAA;
}

const char* DitheringModeToString(DitheringMode mode) {
    switch (mode) {
    case DitheringMode::None: return "None";
    case DitheringMode::Temporal: return "Temporal";
    }
    return "Temporal";
}

DitheringMode StringToDitheringMode(std::string_view value) {
    const std::string lower = ToLowerAscii(value);
    if (lower == "none" || lower == "off") {
        return DitheringMode::None;
    }
    return DitheringMode::Temporal;
}

const char* ShadowTypeModeToString(ShadowTypeMode mode) {
    switch (mode) {
    case ShadowTypeMode::PCF:  return "PCF";
    case ShadowTypeMode::VSM:  return "VSM";
    case ShadowTypeMode::DPCF: return "DPCF";
    case ShadowTypeMode::PCSS: return "PCSS";
    }
    return "PCF";
}

ShadowTypeMode StringToShadowTypeMode(std::string_view value) {
    const std::string lower = ToLowerAscii(value);
    if (lower == "vsm") return ShadowTypeMode::VSM;
    if (lower == "dpcf") return ShadowTypeMode::DPCF;
    if (lower == "pcss") return ShadowTypeMode::PCSS;
    return ShadowTypeMode::PCF;
}

const char* ToneMapperModeToString(ToneMapperMode mode) {
    switch (mode) {
    case ToneMapperMode::ACES:       return "ACES";
    case ToneMapperMode::AgX:        return "AgX";
    case ToneMapperMode::Filmic:     return "Filmic";
    case ToneMapperMode::PBRNeutral: return "PBRNeutral";
    case ToneMapperMode::Linear:     return "Linear";
    }
    return "ACES";
}

ToneMapperMode StringToToneMapperMode(std::string_view value) {
    const std::string lower = ToLowerAscii(value);
    if (lower == "agx") return ToneMapperMode::AgX;
    if (lower == "filmic") return ToneMapperMode::Filmic;
    if (lower == "pbrneutral" || lower == "pbr_neutral" || lower == "neutral") {
        return ToneMapperMode::PBRNeutral;
    }
    if (lower == "linear") return ToneMapperMode::Linear;
    return ToneMapperMode::ACES;
}

const char* AmbientOcclusionMethodToString(AmbientOcclusionMethod method) {
    switch (method) {
    case AmbientOcclusionMethod::SAO:  return "SAO";
    case AmbientOcclusionMethod::GTAO: return "GTAO";
    }
    return "SAO";
}

AmbientOcclusionMethod StringToAmbientOcclusionMethod(std::string_view value) {
    const std::string lower = ToLowerAscii(value);
    if (lower == "gtao") return AmbientOcclusionMethod::GTAO;
    return AmbientOcclusionMethod::SAO;
}

const char* AmbientOcclusionQualityToString(AmbientOcclusionQuality quality) {
    switch (quality) {
    case AmbientOcclusionQuality::Low:    return "Low";
    case AmbientOcclusionQuality::Medium: return "Medium";
    case AmbientOcclusionQuality::High:   return "High";
    case AmbientOcclusionQuality::Ultra:  return "Ultra";
    }
    return "Medium";
}

AmbientOcclusionQuality StringToAmbientOcclusionQuality(std::string_view value) {
    const std::string lower = ToLowerAscii(value);
    if (lower == "low") return AmbientOcclusionQuality::Low;
    if (lower == "high") return AmbientOcclusionQuality::High;
    if (lower == "ultra") return AmbientOcclusionQuality::Ultra;
    return AmbientOcclusionQuality::Medium;
}

std::string ProjectManifestSerializer::SerializeToString(const ProjectManifest& manifest) {
    ProjectManifest clean = manifest;
    SanitizeManifest(clean);

    json root;
    root["schemaVersion"] = clean.schemaVersion;

    json projectJson;
    projectJson["name"] = clean.name;
    projectJson["version"] = clean.version;
    projectJson["author"] = clean.author;
    projectJson["description"] = clean.description;
    projectJson["entryScene"] = clean.entryScene;
    root["project"] = std::move(projectJson);

    json windowJson;
    windowJson["width"] = clean.defaultWidth;
    windowJson["height"] = clean.defaultHeight;
    root["window"] = std::move(windowJson);

    json simJson;
    simJson["fixedTickHz"] = clean.fixedTickHz;
    root["simulation"] = std::move(simJson);

    json renderJson;
    renderJson["antiAliasing"] = AntiAliasingModeToString(clean.rendering.antiAliasing);
    renderJson["msaa"] = {
        {"enabled", clean.rendering.msaaEnabled},
        {"sampleCount", clean.rendering.msaaSampleCount}
    };
    renderJson["dithering"] = DitheringModeToString(clean.rendering.dithering);
    renderJson["shadowType"] = ShadowTypeModeToString(clean.rendering.shadowType);
    renderJson["toneMapper"] = ToneMapperModeToString(clean.rendering.toneMapper);
    renderJson["postProcessing"] = clean.rendering.postProcessingEnabled;
    renderJson["bloom"] = {
        {"enabled", clean.rendering.bloomEnabled},
        {"strength", clean.rendering.bloomStrength}
    };
    renderJson["ambientOcclusion"] = {
        {"enabled", clean.rendering.ambientOcclusionEnabled},
        {"method", AmbientOcclusionMethodToString(clean.rendering.ambientOcclusionMethod)},
        {"quality", AmbientOcclusionQualityToString(clean.rendering.ambientOcclusionQuality)},
        {"radius", clean.rendering.ambientOcclusionRadius},
        {"intensity", clean.rendering.ambientOcclusionIntensity},
        {"power", clean.rendering.ambientOcclusionPower},
        {"bentNormals", clean.rendering.ambientOcclusionBentNormals}
    };
    renderJson["fog"] = {
        {"enabled", clean.rendering.fogEnabled},
        {"distance", clean.rendering.fogDistance},
        {"density", clean.rendering.fogDensity},
        {"maximumOpacity", clean.rendering.fogMaximumOpacity},
        {"heightFalloff", clean.rendering.fogHeightFalloff},
        {"colorFromIbl", clean.rendering.fogColorFromIbl},
        {"inScatteringSize", clean.rendering.fogInScatteringSize}
    };
    renderJson["anisotropy"] = clean.rendering.textureAnisotropy;
    renderJson["vsync"] = clean.rendering.vsync;
    renderJson["maxFps"] = clean.rendering.maxFps;
    root["rendering"] = std::move(renderJson);

    return root.dump(2) + "\n";
}

bool ProjectManifestSerializer::DeserializeFromString(
    const std::string& jsonText,
    ProjectManifest& outManifest,
    std::string* outError) {
    try {
        const json root = json::parse(jsonText);
        if (!root.is_object()) {
            if (outError) {
                *outError = "Project manifest root must be a JSON object";
            }
            return false;
        }

        ProjectManifest parsed{};
        parsed.schemaVersion = root.value("schemaVersion", ProjectManifest::kCurrentSchemaVersion);
        if (parsed.schemaVersion == 0 || parsed.schemaVersion > ProjectManifest::kCurrentSchemaVersion) {
            if (outError) {
                *outError = "Unsupported project manifest schemaVersion: " + std::to_string(parsed.schemaVersion);
            }
            return false;
        }

        if (root.contains("project")) {
            if (!root["project"].is_object()) {
                if (outError) {
                    *outError = "Project manifest 'project' field must be an object";
                }
                return false;
            }
            const json& pj = root["project"];
            parsed.name = pj.value("name", parsed.name);
            parsed.version = pj.value("version", parsed.version);
            parsed.author = pj.value("author", parsed.author);
            parsed.description = pj.value("description", parsed.description);
            parsed.entryScene = pj.value("entryScene", parsed.entryScene);
        }

        if (root.contains("window") && root["window"].is_object()) {
            const json& wj = root["window"];
            parsed.defaultWidth = wj.value("width", parsed.defaultWidth);
            parsed.defaultHeight = wj.value("height", parsed.defaultHeight);
        }

        if (root.contains("simulation") && root["simulation"].is_object()) {
            const json& sj = root["simulation"];
            parsed.fixedTickHz = sj.value("fixedTickHz", parsed.fixedTickHz);
        }

        if (root.contains("rendering") && root["rendering"].is_object()) {
            const json& rj = root["rendering"];
            if (rj.contains("antiAliasing") && rj["antiAliasing"].is_string()) {
                parsed.rendering.antiAliasing = StringToAntiAliasingMode(rj["antiAliasing"].get<std::string>());
            }
            if (rj.contains("msaa") && rj["msaa"].is_object()) {
                const json& mj = rj["msaa"];
                parsed.rendering.msaaEnabled = mj.value("enabled", parsed.rendering.msaaEnabled);
                parsed.rendering.msaaSampleCount = SanitizeMsaaSamples(
                    mj.value("sampleCount", static_cast<int>(parsed.rendering.msaaSampleCount)));
            }
            if (rj.contains("dithering") && rj["dithering"].is_string()) {
                parsed.rendering.dithering = StringToDitheringMode(rj["dithering"].get<std::string>());
            }
            if (rj.contains("shadowType") && rj["shadowType"].is_string()) {
                parsed.rendering.shadowType = StringToShadowTypeMode(rj["shadowType"].get<std::string>());
            }
            if (rj.contains("toneMapper") && rj["toneMapper"].is_string()) {
                parsed.rendering.toneMapper = StringToToneMapperMode(rj["toneMapper"].get<std::string>());
            }
            parsed.rendering.postProcessingEnabled =
                rj.value("postProcessing", parsed.rendering.postProcessingEnabled);
            if (rj.contains("bloom") && rj["bloom"].is_object()) {
                const json& bj = rj["bloom"];
                parsed.rendering.bloomEnabled = bj.value("enabled", parsed.rendering.bloomEnabled);
                parsed.rendering.bloomStrength = bj.value("strength", parsed.rendering.bloomStrength);
            }
            if (rj.contains("ambientOcclusion") && rj["ambientOcclusion"].is_object()) {
                const json& aoj = rj["ambientOcclusion"];
                parsed.rendering.ambientOcclusionEnabled =
                    aoj.value("enabled", parsed.rendering.ambientOcclusionEnabled);
                if (aoj.contains("method") && aoj["method"].is_string()) {
                    parsed.rendering.ambientOcclusionMethod =
                        StringToAmbientOcclusionMethod(aoj["method"].get<std::string>());
                }
                if (aoj.contains("quality") && aoj["quality"].is_string()) {
                    parsed.rendering.ambientOcclusionQuality =
                        StringToAmbientOcclusionQuality(aoj["quality"].get<std::string>());
                }
                parsed.rendering.ambientOcclusionRadius =
                    aoj.value("radius", parsed.rendering.ambientOcclusionRadius);
                parsed.rendering.ambientOcclusionIntensity =
                    aoj.value("intensity", parsed.rendering.ambientOcclusionIntensity);
                parsed.rendering.ambientOcclusionPower =
                    aoj.value("power", parsed.rendering.ambientOcclusionPower);
                parsed.rendering.ambientOcclusionBentNormals =
                    aoj.value("bentNormals", parsed.rendering.ambientOcclusionBentNormals);
            }
            if (rj.contains("fog") && rj["fog"].is_object()) {
                const json& fj = rj["fog"];
                parsed.rendering.fogEnabled = fj.value("enabled", parsed.rendering.fogEnabled);
                parsed.rendering.fogDistance = fj.value("distance", parsed.rendering.fogDistance);
                parsed.rendering.fogDensity = fj.value("density", parsed.rendering.fogDensity);
                parsed.rendering.fogMaximumOpacity = fj.value("maximumOpacity", parsed.rendering.fogMaximumOpacity);
                parsed.rendering.fogHeightFalloff = fj.value("heightFalloff", parsed.rendering.fogHeightFalloff);
                parsed.rendering.fogColorFromIbl = fj.value("colorFromIbl", parsed.rendering.fogColorFromIbl);
                parsed.rendering.fogInScatteringSize = fj.value("inScatteringSize", parsed.rendering.fogInScatteringSize);
            }
            parsed.rendering.textureAnisotropy = SanitizeAnisotropy(
                rj.value("anisotropy", static_cast<int>(parsed.rendering.textureAnisotropy)));
            parsed.rendering.vsync = rj.value("vsync", parsed.rendering.vsync);
            parsed.rendering.maxFps = rj.value("maxFps", parsed.rendering.maxFps);
        }

        SanitizeManifest(parsed);
        outManifest = std::move(parsed);
        return true;
    } catch (const json::exception& ex) {
        if (outError) {
            *outError = std::string("Project manifest JSON error: ") + ex.what();
        }
        TUNGSTEN_LOG_ERROR("ProjectManifest", "Failed to parse manifest: {}", ex.what());
        return false;
    }
}

bool ProjectManifestSerializer::SaveToFile(
    const std::string& path,
    const ProjectManifest& manifest,
    VirtualFileSystem* vfs,
    std::string* outError) {
    const std::string text = SerializeToString(manifest);

    if (ShouldUseVfs(path, vfs)) {
        if (const auto parent = VirtualPathParent(path)) {
            if (*parent != "res://" && *parent != "user://") {
                vfs->CreateDirectories(*parent);
            }
        }
        if (!vfs->WriteAllText(path, text)) {
            if (outError) {
                *outError = "Failed to write project manifest: " + path;
            }
            return false;
        }
        return true;
    }

    std::error_code ec;
    const std::filesystem::path fsPath(path);
    if (fsPath.has_parent_path()) {
        std::filesystem::create_directories(fsPath.parent_path(), ec);
    }
    std::ofstream out(fsPath, std::ios::binary | std::ios::trunc);
    if (!out) {
        if (outError) {
            *outError = "Failed to open project manifest for writing: " + path;
        }
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out.good()) {
        if (outError) {
            *outError = "Failed to write project manifest: " + path;
        }
        return false;
    }
    return true;
}

bool ProjectManifestSerializer::LoadFromFile(
    const std::string& path,
    ProjectManifest& outManifest,
    VirtualFileSystem* vfs,
    std::string* outError) {
    std::string text;

    if (ShouldUseVfs(path, vfs)) {
        const auto content = vfs->ReadAllText(path);
        if (!content) {
            if (outError) {
                *outError = "Failed to read project manifest: " + path;
            }
            return false;
        }
        text = *content;
    } else {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            if (outError) {
                *outError = "Failed to open project manifest: " + path;
            }
            return false;
        }
        std::ostringstream ss;
        ss << in.rdbuf();
        text = ss.str();
    }

    return DeserializeFromString(text, outManifest, outError);
}

} // namespace tungsten
