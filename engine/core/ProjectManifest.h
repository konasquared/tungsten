#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace tungsten {

class VirtualFileSystem;

enum class AntiAliasingMode : uint8_t {
    None = 0,
    FXAA
};

enum class DitheringMode : uint8_t {
    None = 0,
    Temporal
};

enum class ShadowTypeMode : uint8_t {
    PCF = 0,
    VSM,
    DPCF,
    PCSS
};

enum class ToneMapperMode : uint8_t {
    ACES = 0,
    AgX,
    Filmic,
    PBRNeutral,
    Linear
};

enum class AmbientOcclusionMethod : uint8_t {
    SAO = 0,
    GTAO
};

enum class AmbientOcclusionQuality : uint8_t {
    Low = 0,
    Medium,
    High,
    Ultra
};

struct RenderSettings {
    AntiAliasingMode antiAliasing = AntiAliasingMode::FXAA;
    bool msaaEnabled = false;
    uint8_t msaaSampleCount = 4;
    DitheringMode dithering = DitheringMode::Temporal;
    ShadowTypeMode shadowType = ShadowTypeMode::PCF;
    ToneMapperMode toneMapper = ToneMapperMode::ACES;
    bool postProcessingEnabled = true;
    bool bloomEnabled = false;
    float bloomStrength = 0.10f;
    bool ambientOcclusionEnabled = false;
    AmbientOcclusionMethod ambientOcclusionMethod = AmbientOcclusionMethod::SAO;
    AmbientOcclusionQuality ambientOcclusionQuality = AmbientOcclusionQuality::Medium;
    float ambientOcclusionRadius = 1.2f;
    float ambientOcclusionIntensity = 1.25f;
    float ambientOcclusionPower = 1.2f;
    bool ambientOcclusionBentNormals = true;
    bool fogEnabled = false;
    float fogDistance = 12.0f;
    float fogDensity = 0.015f;
    float fogMaximumOpacity = 0.65f;
    float fogHeightFalloff = 0.12f;
    bool fogColorFromIbl = true;
    float fogInScatteringSize = 18.0f;
    uint8_t textureAnisotropy = 8;
    bool vsync = true;
    uint32_t maxFps = 0;

    bool operator==(const RenderSettings&) const = default;
};

struct ProjectManifest {
    static constexpr uint32_t kCurrentSchemaVersion = 1;
    static constexpr std::string_view kDefaultVirtualPath = "res://project.tungsten.json";

    uint32_t schemaVersion = kCurrentSchemaVersion;
    std::string name = "Tungsten Project";
    std::string version = "0.1.0";
    std::string author;
    std::string description;
    std::string entryScene = "res://scenes/default_playground.scene.json";

    uint32_t defaultWidth = 1280;
    uint32_t defaultHeight = 720;
    uint32_t fixedTickHz = 60;

    RenderSettings rendering{};

    bool operator==(const ProjectManifest&) const = default;
};

const char* AntiAliasingModeToString(AntiAliasingMode mode);
AntiAliasingMode StringToAntiAliasingMode(std::string_view value);

const char* DitheringModeToString(DitheringMode mode);
DitheringMode StringToDitheringMode(std::string_view value);

const char* ShadowTypeModeToString(ShadowTypeMode mode);
ShadowTypeMode StringToShadowTypeMode(std::string_view value);

const char* ToneMapperModeToString(ToneMapperMode mode);
ToneMapperMode StringToToneMapperMode(std::string_view value);

const char* AmbientOcclusionMethodToString(AmbientOcclusionMethod method);
AmbientOcclusionMethod StringToAmbientOcclusionMethod(std::string_view value);

const char* AmbientOcclusionQualityToString(AmbientOcclusionQuality quality);
AmbientOcclusionQuality StringToAmbientOcclusionQuality(std::string_view value);

class ProjectManifestSerializer {
public:
    static std::string SerializeToString(const ProjectManifest& manifest);

    static bool DeserializeFromString(
        const std::string& jsonText,
        ProjectManifest& outManifest,
        std::string* outError = nullptr);

    static bool SaveToFile(
        const std::string& path,
        const ProjectManifest& manifest,
        VirtualFileSystem* vfs = nullptr,
        std::string* outError = nullptr);

    static bool LoadFromFile(
        const std::string& path,
        ProjectManifest& outManifest,
        VirtualFileSystem* vfs = nullptr,
        std::string* outError = nullptr);
};

} // namespace tungsten
