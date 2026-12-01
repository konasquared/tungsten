#include "engine/core/Application.h"
#include "engine/core/ProjectManifest.h"
#include "engine/core/Vfs.h"
#include "engine/render/RenderContext.h"

#include <filament/View.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#define CHECK(cond)                                                                          \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                                    \
        }                                                                                    \
    } while (0)

using namespace tungsten;

namespace {

bool Near(float a, float b, float eps = 1e-4f) {
    return std::abs(a - b) <= eps;
}

void TestRoundTripString() {
    ProjectManifest src{};
    src.name = "Starlight Outpost";
    src.version = "1.2.3";
    src.author = "Tungsten Team";
    src.description = "Sci-fi sandbox test project";
    src.entryScene = "res://scenes/outpost.scene.json";
    src.defaultWidth = 1920;
    src.defaultHeight = 1080;
    src.fixedTickHz = 120;
    src.rendering.antiAliasing = AntiAliasingMode::None;
    src.rendering.msaaEnabled = true;
    src.rendering.msaaSampleCount = 8;
    src.rendering.dithering = DitheringMode::None;
    src.rendering.shadowType = ShadowTypeMode::PCSS;
    src.rendering.toneMapper = ToneMapperMode::AgX;
    src.rendering.postProcessingEnabled = true;
    src.rendering.bloomEnabled = true;
    src.rendering.bloomStrength = 0.35f;
    src.rendering.ambientOcclusionEnabled = true;
    src.rendering.ambientOcclusionMethod = AmbientOcclusionMethod::GTAO;
    src.rendering.ambientOcclusionQuality = AmbientOcclusionQuality::High;
    src.rendering.ambientOcclusionRadius = 1.75f;
    src.rendering.ambientOcclusionIntensity = 1.5f;
    src.rendering.ambientOcclusionPower = 1.4f;
    src.rendering.ambientOcclusionBentNormals = false;
    src.rendering.fogEnabled = true;
    src.rendering.fogDistance = 18.0f;
    src.rendering.fogDensity = 0.02f;
    src.rendering.fogMaximumOpacity = 0.7f;
    src.rendering.fogHeightFalloff = 0.25f;
    src.rendering.fogColorFromIbl = false;
    src.rendering.fogInScatteringSize = 30.0f;
    src.rendering.textureAnisotropy = 16;
    src.rendering.vsync = false;
    src.rendering.maxFps = 144;

    const std::string serialized = ProjectManifestSerializer::SerializeToString(src);
    CHECK(!serialized.empty());

    ProjectManifest dst{};
    std::string err;
    CHECK(ProjectManifestSerializer::DeserializeFromString(serialized, dst, &err));
    CHECK(err.empty());
    CHECK(dst.schemaVersion == src.schemaVersion);
    CHECK(dst.name == src.name);
    CHECK(dst.version == src.version);
    CHECK(dst.author == src.author);
    CHECK(dst.description == src.description);
    CHECK(dst.entryScene == src.entryScene);
    CHECK(dst.defaultWidth == src.defaultWidth);
    CHECK(dst.defaultHeight == src.defaultHeight);
    CHECK(dst.fixedTickHz == src.fixedTickHz);
    CHECK(dst.rendering.antiAliasing == src.rendering.antiAliasing);
    CHECK(dst.rendering.msaaEnabled == src.rendering.msaaEnabled);
    CHECK(dst.rendering.msaaSampleCount == src.rendering.msaaSampleCount);
    CHECK(dst.rendering.dithering == src.rendering.dithering);
    CHECK(dst.rendering.shadowType == src.rendering.shadowType);
    CHECK(dst.rendering.toneMapper == src.rendering.toneMapper);
    CHECK(dst.rendering.postProcessingEnabled == src.rendering.postProcessingEnabled);
    CHECK(dst.rendering.bloomEnabled == src.rendering.bloomEnabled);
    CHECK(Near(dst.rendering.bloomStrength, src.rendering.bloomStrength));
    CHECK(dst.rendering.ambientOcclusionEnabled == src.rendering.ambientOcclusionEnabled);
    CHECK(dst.rendering.ambientOcclusionMethod == src.rendering.ambientOcclusionMethod);
    CHECK(dst.rendering.ambientOcclusionQuality == src.rendering.ambientOcclusionQuality);
    CHECK(Near(dst.rendering.ambientOcclusionRadius, src.rendering.ambientOcclusionRadius));
    CHECK(Near(dst.rendering.ambientOcclusionIntensity, src.rendering.ambientOcclusionIntensity));
    CHECK(Near(dst.rendering.ambientOcclusionPower, src.rendering.ambientOcclusionPower));
    CHECK(dst.rendering.ambientOcclusionBentNormals == src.rendering.ambientOcclusionBentNormals);
    CHECK(dst.rendering.fogEnabled == src.rendering.fogEnabled);
    CHECK(Near(dst.rendering.fogDistance, src.rendering.fogDistance));
    CHECK(Near(dst.rendering.fogDensity, src.rendering.fogDensity));
    CHECK(Near(dst.rendering.fogMaximumOpacity, src.rendering.fogMaximumOpacity));
    CHECK(Near(dst.rendering.fogHeightFalloff, src.rendering.fogHeightFalloff));
    CHECK(dst.rendering.fogColorFromIbl == src.rendering.fogColorFromIbl);
    CHECK(Near(dst.rendering.fogInScatteringSize, src.rendering.fogInScatteringSize));
    CHECK(dst.rendering.textureAnisotropy == src.rendering.textureAnisotropy);
    CHECK(dst.rendering.vsync == src.rendering.vsync);
    CHECK(dst.rendering.maxFps == src.rendering.maxFps);
}

void TestPartialAndSanitization() {
    ProjectManifest m{};
    std::string err;

    // Minimal empty JSON object yields defaults
    CHECK(ProjectManifestSerializer::DeserializeFromString("{}", m, &err));
    CHECK(m.entryScene == "res://scenes/default_playground.scene.json");
    CHECK(m.rendering.antiAliasing == AntiAliasingMode::FXAA);
    CHECK(m.rendering.dithering == DitheringMode::Temporal);
    CHECK(m.rendering.shadowType == ShadowTypeMode::PCF);
    CHECK(m.rendering.toneMapper == ToneMapperMode::ACES);
    CHECK(m.rendering.ambientOcclusionMethod == AmbientOcclusionMethod::SAO);
    CHECK(m.rendering.ambientOcclusionQuality == AmbientOcclusionQuality::Medium);

    // Relative entryScene normalization and clamping
    const std::string dirtyJson = R"({
        "schemaVersion": 1,
        "project": {
            "name": "Clamped",
            "entryScene": "scenes/level1.scene.json"
        },
        "window": { "width": 10, "height": 20 },
        "simulation": { "fixedTickHz": 999 },
        "rendering": {
            "antiAliasing": "none",
            "msaa": { "enabled": true, "sampleCount": 16 },
            "dithering": "temporal",
            "shadowType": "vsm",
            "toneMapper": "pbr_neutral",
            "bloom": { "enabled": true, "strength": 5.0 }
        }
    })";
    CHECK(ProjectManifestSerializer::DeserializeFromString(dirtyJson, m, &err));
    CHECK(m.entryScene == "res://scenes/level1.scene.json");
    CHECK(m.defaultWidth == 64);
    CHECK(m.defaultHeight == 64);
    CHECK(m.fixedTickHz == 240);
    CHECK(m.rendering.antiAliasing == AntiAliasingMode::None);
    CHECK(m.rendering.msaaEnabled == true);
    CHECK(m.rendering.msaaSampleCount == 8);
    CHECK(m.rendering.shadowType == ShadowTypeMode::VSM);
    CHECK(m.rendering.toneMapper == ToneMapperMode::PBRNeutral);
    CHECK(Near(m.rendering.bloomStrength, 1.0f));

    // Invalid schema version & invalid JSON
    CHECK(!ProjectManifestSerializer::DeserializeFromString(R"({"schemaVersion": 99})", m, &err));
    CHECK(!err.empty());
    CHECK(!ProjectManifestSerializer::DeserializeFromString("not-json", m, &err));
    CHECK(!err.empty());
    CHECK(!ProjectManifestSerializer::DeserializeFromString("[]", m, &err));
    CHECK(!err.empty());
}

void TestVfsSaveAndLoad() {
    VirtualFileSystem vfs;
    vfs.Mount("res", "", 0, std::make_shared<MemoryMount>());

    ProjectManifest src{};
    src.name = "VFS Project";
    src.entryScene = "res://scenes/main.scene.json";
    src.rendering.antiAliasing = AntiAliasingMode::None;
    src.rendering.msaaEnabled = true;
    src.rendering.msaaSampleCount = 4;

    std::string err;
    const std::string path(ProjectManifest::kDefaultVirtualPath);
    CHECK(ProjectManifestSerializer::SaveToFile(path, src, &vfs, &err));
    CHECK(vfs.Exists(path));

    ProjectManifest dst{};
    CHECK(ProjectManifestSerializer::LoadFromFile(path, dst, &vfs, &err));
    CHECK(dst == src);
}

void TestDefaultAssetManifest() {
    VirtualFileSystem vfs;
    const std::filesystem::path assetDir = std::filesystem::path(TUNGSTEN_SOURCE_DIR) / "assets";
    vfs.Mount("res", "", 0, std::make_shared<PhysicalMount>(assetDir, true));

    const std::string manifestPath(ProjectManifest::kDefaultVirtualPath);
    CHECK(vfs.Exists(manifestPath));

    ProjectManifest manifest{};
    std::string err;
    CHECK(ProjectManifestSerializer::LoadFromFile(manifestPath, manifest, &vfs, &err));
    CHECK(!manifest.name.empty());
    CHECK(!manifest.entryScene.empty());
    CHECK(vfs.Exists(manifest.entryScene));
}

void TestCommandLineProjectArg() {
    std::vector<std::string> argStrings = {
        "runtime",
        "--project", "res://custom.tungsten.json",
        "--width", "1600",
        "--no-vsync",
        "--max-fps", "90"
    };
    std::vector<char*> argv;
    argv.reserve(argStrings.size());
    for (auto& s : argStrings) {
        argv.push_back(s.data());
    }

    AppConfig cfg{};
    bool showHelp = false;
    std::string err;
    CHECK(ParseCommandLine(static_cast<int>(argv.size()), argv.data(), cfg, showHelp, err));
    CHECK(!showHelp);
    CHECK(cfg.projectManifestPath == "res://custom.tungsten.json");
    CHECK(cfg.width == 1600);
    CHECK(cfg.widthOverridden);
    CHECK(!cfg.heightOverridden);
    CHECK(!cfg.vsync);
    CHECK(cfg.vsyncOverridden);
    CHECK(cfg.maxFps == 90);
    CHECK(cfg.maxFpsOverridden);
}

void TestRenderContextApplySettingsHeadless() {
    RenderContext rc;
    RenderConfig cfg{};
    cfg.headless = true;
    cfg.width = 160;
    cfg.height = 120;
    cfg.settings.antiAliasing = AntiAliasingMode::None;
    cfg.settings.msaaEnabled = true;
    cfg.settings.msaaSampleCount = 4;
    cfg.settings.dithering = DitheringMode::None;
    cfg.settings.shadowType = ShadowTypeMode::VSM;
    cfg.settings.toneMapper = ToneMapperMode::Filmic;
    cfg.settings.bloomEnabled = true;
    cfg.settings.bloomStrength = 0.25f;
    cfg.settings.ambientOcclusionEnabled = true;
    cfg.settings.ambientOcclusionMethod = AmbientOcclusionMethod::GTAO;
    cfg.settings.ambientOcclusionQuality = AmbientOcclusionQuality::High;
    cfg.settings.ambientOcclusionRadius = 1.6f;
    cfg.settings.ambientOcclusionIntensity = 1.4f;
    cfg.settings.ambientOcclusionPower = 1.3f;
    cfg.settings.ambientOcclusionBentNormals = true;
    cfg.settings.fogEnabled = true;
    cfg.settings.fogDistance = 15.0f;
    cfg.settings.fogDensity = 0.015f;
    cfg.settings.fogMaximumOpacity = 0.6f;
    cfg.settings.fogHeightFalloff = 0.1f;
    cfg.settings.fogColorFromIbl = true;
    cfg.settings.fogInScatteringSize = 24.0f;

    CHECK(rc.Initialize(cfg));
    filament::View* view = rc.GetView();
    CHECK(view != nullptr);
    CHECK(view->getAntiAliasing() == filament::View::AntiAliasing::NONE);
    CHECK(view->getMultiSampleAntiAliasingOptions().enabled == true);
    CHECK(view->getMultiSampleAntiAliasingOptions().sampleCount == 4);
    CHECK(view->getDithering() == filament::View::Dithering::NONE);
    CHECK(view->getShadowType() == filament::View::ShadowType::VSM);
    CHECK(view->getBloomOptions().enabled == true);
    CHECK(Near(view->getBloomOptions().strength, 0.25f));
    const auto aoInit = view->getAmbientOcclusionOptions();
    CHECK(aoInit.enabled == true);
    CHECK(aoInit.aoType == filament::View::AmbientOcclusionOptions::AmbientOcclusionType::GTAO);
    CHECK(aoInit.quality == filament::QualityLevel::HIGH);
    CHECK(aoInit.lowPassFilter == filament::QualityLevel::HIGH);
    CHECK(Near(aoInit.bias, 0.008f));
    CHECK(Near(aoInit.minHorizonAngleRad, 0.2f));
    CHECK(Near(aoInit.bilateralThreshold, 0.20f));
    CHECK(Near(aoInit.resolution, 1.0f));
    CHECK(Near(aoInit.radius, 1.6f));
    CHECK(Near(aoInit.intensity, 1.4f));
    CHECK(Near(aoInit.power, 1.3f));
    CHECK(aoInit.bentNormals == true);
    CHECK(aoInit.gtao.linearThickness == true);
    const auto fogInit = view->getFogOptions();
    CHECK(fogInit.enabled == true);
    CHECK(Near(fogInit.distance, 15.0f));
    CHECK(Near(fogInit.density, 0.015f));
    CHECK(Near(fogInit.maximumOpacity, 0.6f));
    CHECK(Near(fogInit.heightFalloff, 0.1f));
    CHECK(fogInit.fogColorFromIbl == true);
    CHECK(Near(fogInit.inScatteringSize, 24.0f));

    // Live reconfiguration
    RenderSettings updated{};
    updated.antiAliasing = AntiAliasingMode::FXAA;
    updated.msaaEnabled = false;
    updated.msaaSampleCount = 2;
    updated.dithering = DitheringMode::Temporal;
    updated.shadowType = ShadowTypeMode::PCSS;
    updated.toneMapper = ToneMapperMode::PBRNeutral;
    updated.postProcessingEnabled = false;
    updated.bloomEnabled = false;
    updated.ambientOcclusionEnabled = false;
    updated.ambientOcclusionMethod = AmbientOcclusionMethod::SAO;
    updated.ambientOcclusionQuality = AmbientOcclusionQuality::Low;

    rc.ApplyRenderSettings(updated);
    CHECK(rc.GetRenderSettings() == updated);
    CHECK(view->getAntiAliasing() == filament::View::AntiAliasing::FXAA);
    CHECK(view->getMultiSampleAntiAliasingOptions().enabled == false);
    CHECK(view->getDithering() == filament::View::Dithering::TEMPORAL);
    CHECK(view->getShadowType() == filament::View::ShadowType::PCSS);
    CHECK(view->isPostProcessingEnabled() == false);
    CHECK(view->getBloomOptions().enabled == false);
    const auto aoUpdated = view->getAmbientOcclusionOptions();
    CHECK(aoUpdated.enabled == false);
    CHECK(aoUpdated.aoType == filament::View::AmbientOcclusionOptions::AmbientOcclusionType::SAO);
    CHECK(aoUpdated.quality == filament::QualityLevel::LOW);
    CHECK(aoUpdated.lowPassFilter == filament::QualityLevel::HIGH);
    CHECK(Near(aoUpdated.resolution, 0.5f));

    // Exercise remaining tone mappers
    for (ToneMapperMode tm : {ToneMapperMode::ACES, ToneMapperMode::AgX, ToneMapperMode::Linear}) {
        updated.toneMapper = tm;
        rc.ApplyRenderSettings(updated);
        CHECK(rc.GetRenderSettings().toneMapper == tm);
    }

    rc.Shutdown();
}

} // namespace

int main() {
    TestRoundTripString();
    TestPartialAndSanitization();
    TestVfsSaveAndLoad();
    TestDefaultAssetManifest();
    TestCommandLineProjectArg();
    TestRenderContextApplySettingsHeadless();
    std::printf("test_project_manifest: ALL PASSED\n");
    return 0;
}
