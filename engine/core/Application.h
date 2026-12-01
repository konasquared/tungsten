#pragma once

#include "engine/audio/AudioEngine.h"
#include "engine/core/AssetHandle.h"
#include "engine/core/ProjectManifest.h"
#include "engine/core/Time.h"
#include "engine/core/Types.h"
#include "engine/core/Vfs.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/platform/Input.h"
#include "engine/platform/Window.h"
#include "engine/render/CameraController.h"
#include "engine/render/DebugDraw.h"
#include "engine/render/EnvironmentSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"
#include "engine/render/RenderContext.h"
#include "engine/render/RenderSystem.h"
#include "engine/scripting/ScriptSystem.h"

#include <backend/DriverEnums.h>

#include <cstdint>
#include <string>

namespace filament {
class View;
} // namespace filament

union SDL_Event;

namespace tungsten {

enum class MaterialSourceMode {
    Matc,
    Filamat
};

struct AppConfig {
    std::string title = "Tungsten Runtime";
    uint32_t width = 1280;
    uint32_t height = 720;
    filament::backend::Backend backend = filament::backend::Backend::VULKAN;
    std::string videoDriver = "x11";
    uint32_t headlessFrames = 0;
    MaterialSourceMode materialSource = MaterialSourceMode::Matc;
    std::string assetRoot;
    std::string projectManifestPath;
    bool vsync = true;
    uint32_t maxFps = 0;
    bool useManifestWindowSize = true;
    bool widthOverridden = false;
    bool heightOverridden = false;
    bool vsyncOverridden = false;
    bool maxFpsOverridden = false;
};

bool ParseCommandLine(
    int argc,
    char** argv,
    AppConfig& outConfig,
    bool& outShowHelp,
    std::string& outError);

void PrintCommandLineUsage(const char* argv0);

class Application {
public:
    Application() = default;
    virtual ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    bool Initialize(const AppConfig& config);
    int Run();
    void Shutdown();
    void RequestQuit() { m_quitRequested = true; }

    std::string ResolveAssetPath(const std::string& relativePath) const;
    std::string ResolveCompiledMaterialPath(const std::string& filename) const;

    const AppConfig& GetConfig() const { return m_config; }
    bool IsHeadless() const { return m_config.headlessFrames > 0; }

    const ProjectManifest& GetProjectManifest() const { return m_projectManifest; }
    const std::string& GetProjectManifestPath() const { return m_projectManifestPath; }
    void ApplyProjectManifest(const ProjectManifest& manifest);
    bool SaveProjectManifest(std::string* outError = nullptr);

    void SetFixedTickRate(uint32_t hz);
    uint32_t GetFixedTickRate() const { return m_fixedTickHz; }
    void SetInterpolationEnabled(bool enabled) { m_interpolationEnabled = enabled; }
    bool IsInterpolationEnabled() const { return m_interpolationEnabled; }
    void SetPhysicsDebugDraw(bool enabled) { m_physicsDebugDraw = enabled; }
    bool IsPhysicsDebugDrawEnabled() const { return m_physicsDebugDraw; }

    void SetSimulationPaused(bool paused) { m_simulationPaused = paused; }
    bool IsSimulationPaused() const { return m_simulationPaused; }
    void RequestSingleFixedStep() { m_singleStepRequested = true; }
    void SetAutoCameraUpdate(bool enabled) { m_autoCameraUpdate = enabled; }
    bool IsAutoCameraUpdateEnabled() const { return m_autoCameraUpdate; }

protected:
    virtual bool OnInitialize() { return true; }
    virtual void OnSDLEvent(const SDL_Event& event) { (void)event; }
    virtual void OnWindowResized(uint32_t width, uint32_t height, float contentScale) {
        (void)width;
        (void)height;
        (void)contentScale;
    }
    virtual bool WantsCaptureKeyboard() const { return false; }
    virtual bool WantsCaptureMouse() const { return false; }
    virtual void OnFixedUpdate(float fixedDt) { (void)fixedDt; }
    virtual void OnUpdate(float frameDt) { (void)frameDt; }
    virtual void OnDrawDebug(DebugDraw& debugDraw) { (void)debugDraw; }
    virtual void OnRenderOverlay(float frameDt) { (void)frameDt; }
    virtual filament::View* GetOverlayView() const { return nullptr; }
    virtual void OnShutdown() {}

    bool LoadDefaultMaterials();
    void ResetScenePlayback();

    AppConfig m_config;
    ProjectManifest m_projectManifest;
    std::string m_projectManifestPath = std::string(ProjectManifest::kDefaultVirtualPath);
    VirtualFileSystem m_vfs;
    Window m_window;
    Input m_input;
    RenderContext m_render;
    MaterialManager m_materials;
    MeshManager m_meshes;
    GltfLoader m_gltf;
    EnvironmentSystem m_env;
    DebugDraw m_debugDraw;
    PhysicsWorld m_physics;
    AudioEngine m_audio;
    RenderSystem m_renderSystem;
    World m_world;
    CameraController m_cameraController;
    ScriptSystem m_scripts;

    Clock m_clock;
    FrameStats m_frameStats;
    FixedTimestepAccumulator m_accumulator{1.0 / 60.0, 0.25};

    Entity m_cameraEntity = NullEntity;
    AssetHandle<MaterialAsset> m_pbrMaterial;
    AssetHandle<MaterialAsset> m_debugLineMaterial;

    uint32_t m_fixedTickHz = 60;
    bool m_interpolationEnabled = true;
    bool m_physicsDebugDraw = false;
    bool m_simulationPaused = false;
    bool m_singleStepRequested = false;
    bool m_autoCameraUpdate = true;
    bool m_initialized = false;
    bool m_quitRequested = false;
};

} // namespace tungsten
