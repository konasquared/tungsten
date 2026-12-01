#include "engine/core/Application.h"

#include "engine/core/Log.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"

#include <filament/Engine.h>
#include <SDL3/SDL_events.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <thread>
#include <vector>

namespace tungsten {

namespace {

std::filesystem::path FindAssetRoot(const std::string& explicitRoot) {
    namespace fs = std::filesystem;
    std::vector<fs::path> candidates;
    if (!explicitRoot.empty()) {
        candidates.emplace_back(explicitRoot);
    }
    candidates.emplace_back("assets");
    candidates.emplace_back("../assets");
#ifdef TUNGSTEN_SOURCE_DIR
    candidates.push_back(fs::path(TUNGSTEN_SOURCE_DIR) / "assets");
#endif
    for (const auto& candidate : candidates) {
        std::error_code ec;
        if (fs::exists(candidate, ec) && fs::is_directory(candidate, ec)) {
            return fs::weakly_canonical(candidate, ec).string();
        }
    }
    return explicitRoot.empty() ? "assets" : explicitRoot;
}

std::filesystem::path FindUserRoot() {
    if (const char* data = std::getenv("XDG_DATA_HOME"); data && std::filesystem::path(data).is_absolute()) {
        return std::filesystem::path(data) / "tungsten";
    }
    if (const char* home = std::getenv("HOME"); home && *home) {
        return std::filesystem::path(home) / ".local/share/tungsten";
    }
    return std::filesystem::path("user_data");
}

} // namespace

bool ParseCommandLine(
    int argc,
    char** argv,
    AppConfig& outConfig,
    bool& outShowHelp,
    std::string& outError) {
    outShowHelp = false;
    outError.clear();

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i] ? std::string(argv[i]) : std::string();
        auto requireValue = [&](const char* flag) -> const char* {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                outError = std::string("Missing value for argument ") + flag;
                return nullptr;
            }
            return argv[++i];
        };

        if (arg == "--help" || arg == "-h") {
            outShowHelp = true;
            return true;
        }
        if (arg == "--backend") {
            const char* val = requireValue("--backend");
            if (!val) {
                return false;
            }
            const std::string b(val);
            if (b == "vulkan") {
                outConfig.backend = filament::backend::Backend::VULKAN;
            } else if (b == "opengl") {
                outConfig.backend = filament::backend::Backend::OPENGL;
            } else {
                outError = "Invalid --backend value (expected 'vulkan' or 'opengl'): " + b;
                return false;
            }
        } else if (arg == "--headless-frames") {
            const char* val = requireValue("--headless-frames");
            if (!val) {
                return false;
            }
            const long parsed = std::strtol(val, nullptr, 10);
            if (parsed <= 0) {
                outError = "Invalid --headless-frames value (must be > 0): " + std::string(val);
                return false;
            }
            outConfig.headlessFrames = static_cast<uint32_t>(parsed);
        } else if (arg == "--width") {
            const char* val = requireValue("--width");
            if (!val) {
                return false;
            }
            const long parsed = std::strtol(val, nullptr, 10);
            if (parsed < 64) {
                outError = "Invalid --width value: " + std::string(val);
                return false;
            }
            outConfig.width = static_cast<uint32_t>(parsed);
            outConfig.widthOverridden = true;
        } else if (arg == "--height") {
            const char* val = requireValue("--height");
            if (!val) {
                return false;
            }
            const long parsed = std::strtol(val, nullptr, 10);
            if (parsed < 64) {
                outError = "Invalid --height value: " + std::string(val);
                return false;
            }
            outConfig.height = static_cast<uint32_t>(parsed);
            outConfig.heightOverridden = true;
        } else if (arg == "--materials") {
            const char* val = requireValue("--materials");
            if (!val) {
                return false;
            }
            const std::string m(val);
            if (m == "matc") {
                outConfig.materialSource = MaterialSourceMode::Matc;
            } else if (m == "filamat") {
                outConfig.materialSource = MaterialSourceMode::Filamat;
            } else {
                outError = "Invalid --materials value (expected 'matc' or 'filamat'): " + m;
                return false;
            }
        } else if (arg == "--video-driver") {
            const char* val = requireValue("--video-driver");
            if (!val) {
                return false;
            }
            const std::string d(val);
            if (d == "auto" || d == "wayland" || d == "x11") {
                outConfig.videoDriver = d;
            } else {
                outError = "Invalid --video-driver value (expected 'auto', 'wayland', or 'x11'): " + d;
                return false;
            }
        } else if (arg == "--asset-root") {
            const char* val = requireValue("--asset-root");
            if (!val) {
                return false;
            }
            outConfig.assetRoot = val;
        } else if (arg == "--project") {
            const char* val = requireValue("--project");
            if (!val) {
                return false;
            }
            outConfig.projectManifestPath = val;
        } else if (arg == "--no-vsync") {
            outConfig.vsync = false;
            outConfig.vsyncOverridden = true;
        } else if (arg == "--max-fps") {
            const char* val = requireValue("--max-fps");
            if (!val) {
                return false;
            }
            const long parsed = std::strtol(val, nullptr, 10);
            if (parsed < 0) {
                outError = "Invalid --max-fps value (must be >= 0): " + std::string(val);
                return false;
            }
            outConfig.maxFps = static_cast<uint32_t>(parsed);
            outConfig.maxFpsOverridden = true;
        } else {
            outError = "Unknown argument: " + arg;
            return false;
        }
    }
    return true;
}

void PrintCommandLineUsage(const char* argv0) {
    std::cout
        << "Usage: " << (argv0 ? argv0 : "runtime") << " [options]\n"
        << "  --backend <vulkan|opengl>     Select Filament backend (default: vulkan)\n"
        << "  --video-driver <auto|wayland|x11> Select SDL3 video driver (default: x11)\n"
        << "  --headless-frames <N>         Run N offscreen frames and exit 0\n"
        << "  --width <W>                   Viewport width in pixels (default: 1280)\n"
        << "  --height <H>                  Viewport height in pixels (default: 720)\n"
        << "  --materials <matc|filamat>    Material pipeline mode (default: matc)\n"
        << "  --asset-root <dir>            Override assets directory path\n"
        << "  --project <path>              Load a project manifest (res://, user://, or file path)\n"
        << "  --no-vsync                    Disable presentation sync\n"
        << "  --max-fps <N>                 Cap frame rate (0 = match display refresh when vsync is on)\n"
        << "  --help                        Print this help message\n";
}

Application::~Application() {
    Shutdown();
}

std::string Application::ResolveAssetPath(const std::string& relativePath) const {
    return JoinVirtualPath("res://", relativePath).value_or("");
}

std::string Application::ResolveCompiledMaterialPath(const std::string& filename) const {
    return JoinVirtualPath("res://compiled_materials", filename).value_or("");
}

bool Application::LoadDefaultMaterials() {
    const std::string pbrMatPath = ResolveAssetPath("materials/standard_pbr.mat");
    const std::string dbgMatPath = ResolveAssetPath("materials/debug_line.mat");

    if (m_config.materialSource == MaterialSourceMode::Matc) {
        const std::string pbrPath = ResolveCompiledMaterialPath("standard_pbr.filamat");
        const std::string dbgPath = ResolveCompiledMaterialPath("debug_line.filamat");
        m_pbrMaterial = m_materials.LoadPrecompiled("StandardPBR", pbrPath, true);
        m_debugLineMaterial = m_materials.LoadPrecompiled("DebugLine", dbgPath, false);
        if (!m_pbrMaterial.IsValid()) {
            TUNGSTEN_LOG_WARN("App", "Precompiled '{}' unavailable; falling back to runtime filamat", pbrPath);
            m_pbrMaterial = m_materials.BuildStandardPBRRuntime("StandardPBR");
        }
        if (!m_debugLineMaterial.IsValid()) {
            TUNGSTEN_LOG_WARN("App", "Precompiled '{}' unavailable; falling back to runtime filamat", dbgPath);
            m_debugLineMaterial = m_materials.BuildDebugLineRuntime("DebugLine");
        }
    } else {
        std::string err;
        m_pbrMaterial = m_materials.LoadFromMatFile("StandardPBR", pbrMatPath, true, &err);
        if (!m_pbrMaterial.IsValid()) {
            TUNGSTEN_LOG_WARN("App", "LoadFromMatFile '{}' failed ({}); falling back to built-in StandardPBR",
                              pbrMatPath, err);
            m_pbrMaterial = m_materials.BuildStandardPBRRuntime("StandardPBR");
        }
        err.clear();
        m_debugLineMaterial = m_materials.LoadFromMatFile("DebugLine", dbgMatPath, false, &err);
        if (!m_debugLineMaterial.IsValid()) {
            TUNGSTEN_LOG_WARN("App", "LoadFromMatFile '{}' failed ({}); falling back to built-in DebugLine",
                              dbgMatPath, err);
            m_debugLineMaterial = m_materials.BuildDebugLineRuntime("DebugLine");
        }
    }

    if (m_pbrMaterial.IsValid()) {
        m_materials.SetSourcePath(m_pbrMaterial, pbrMatPath, true);
    }
    if (m_debugLineMaterial.IsValid()) {
        m_materials.SetSourcePath(m_debugLineMaterial, dbgMatPath, true);
    }

    return m_pbrMaterial.IsValid() && m_debugLineMaterial.IsValid();
}

bool Application::Initialize(const AppConfig& config) {
    if (m_initialized) {
        return true;
    }

    m_config = config;
    m_quitRequested = false;
    const auto assetRoot = FindAssetRoot(m_config.assetRoot);
    m_vfs.ClearMounts();
    m_vfs.Mount("res", "", 0, std::make_shared<PhysicalMount>(assetRoot));
    m_vfs.Mount("res", "compiled_materials", 10,
                std::make_shared<PhysicalMount>(TUNGSTEN_COMPILED_MATERIALS_DIR, true));
    m_vfs.Mount("user", "", 0, std::make_shared<PhysicalMount>(FindUserRoot()));
    TUNGSTEN_LOG_INFO("App", "Asset root: '{}'", assetRoot.string());

    m_projectManifest = ProjectManifest{};
    m_projectManifestPath = std::string(ProjectManifest::kDefaultVirtualPath);
    if (!m_config.projectManifestPath.empty()) {
        std::string resolvedManifest = m_config.projectManifestPath;
        if (const auto normalized = NormalizeVirtualPath(m_config.projectManifestPath)) {
            resolvedManifest = *normalized;
        } else if (m_config.projectManifestPath.find(':') == std::string::npos) {
            const std::string resCandidate = ProjectAssetPath(m_config.projectManifestPath);
            if (m_vfs.Exists(resCandidate)) {
                resolvedManifest = resCandidate;
            }
        }
        std::string manifestErr;
        if (!ProjectManifestSerializer::LoadFromFile(resolvedManifest, m_projectManifest, &m_vfs, &manifestErr)) {
            TUNGSTEN_LOG_ERROR("App", "Failed to load project manifest '{}': {}", resolvedManifest, manifestErr);
            Shutdown();
            return false;
        }
        m_projectManifestPath = resolvedManifest;
        TUNGSTEN_LOG_INFO("App", "Loaded project manifest '{}' ({})", m_projectManifestPath, m_projectManifest.name);
    } else if (m_vfs.Exists(m_projectManifestPath)) {
        std::string manifestErr;
        if (ProjectManifestSerializer::LoadFromFile(m_projectManifestPath, m_projectManifest, &m_vfs, &manifestErr)) {
            TUNGSTEN_LOG_INFO("App", "Loaded project manifest '{}' ({})", m_projectManifestPath, m_projectManifest.name);
        } else {
            TUNGSTEN_LOG_WARN("App", "Failed to parse default project manifest '{}': {}; using defaults",
                              m_projectManifestPath, manifestErr);
            m_projectManifest = ProjectManifest{};
        }
    }

    if (m_config.useManifestWindowSize) {
        if (!m_config.widthOverridden) {
            m_config.width = m_projectManifest.defaultWidth;
        }
        if (!m_config.heightOverridden) {
            m_config.height = m_projectManifest.defaultHeight;
        }
    }
    if (!m_config.vsyncOverridden) {
        m_config.vsync = m_projectManifest.rendering.vsync;
    }
    if (!m_config.maxFpsOverridden) {
        m_config.maxFps = m_projectManifest.rendering.maxFps;
    }
    SetFixedTickRate(m_projectManifest.fixedTickHz);

    const bool headless = m_config.headlessFrames > 0;
    WindowConfig winCfg;
    winCfg.title = m_config.title;
    winCfg.width = m_config.width;
    winCfg.height = m_config.height;
    winCfg.headless = headless;
    winCfg.videoDriver = m_config.videoDriver;
    if (!m_window.Initialize(winCfg)) {
        TUNGSTEN_LOG_ERROR("App", "Window initialization failed");
        Shutdown();
        return false;
    }

    RenderConfig renderCfg;
    renderCfg.backend = m_config.backend;
    renderCfg.headless = headless;
    renderCfg.width = headless ? m_config.width : m_window.GetPixelWidth();
    renderCfg.height = headless ? m_config.height : m_window.GetPixelHeight();
    renderCfg.nativeWindow = m_window.GetSDLWindow();
    renderCfg.vsync = m_config.vsync;
    renderCfg.refreshRate = headless ? 0.0f : m_window.GetDisplayRefreshRate();
    renderCfg.settings = m_projectManifest.rendering;
    renderCfg.settings.vsync = m_config.vsync;
    renderCfg.settings.maxFps = m_config.maxFps;
    if (!m_render.Initialize(renderCfg)) {
        TUNGSTEN_LOG_ERROR("App", "RenderContext initialization failed");
        Shutdown();
        return false;
    }

    if (!m_materials.Initialize(m_render.GetEngine(), &m_vfs) || !LoadDefaultMaterials()) {
        TUNGSTEN_LOG_ERROR("App", "Material initialization failed");
        Shutdown();
        return false;
    }

    if (!m_meshes.Initialize(m_render.GetEngine())) {
        TUNGSTEN_LOG_ERROR("App", "MeshManager initialization failed");
        Shutdown();
        return false;
    }

    if (!m_gltf.Initialize(m_render.GetEngine(), &m_vfs)) {
        TUNGSTEN_LOG_ERROR("App", "GltfLoader initialization failed");
        Shutdown();
        return false;
    }
    m_gltf.SetTextureAnisotropy(m_projectManifest.rendering.textureAnisotropy);

    if (!m_env.Initialize(m_render.GetEngine(), &m_vfs)) {
        TUNGSTEN_LOG_ERROR("App", "EnvironmentSystem initialization failed");
        Shutdown();
        return false;
    }

    if (!m_debugDraw.Initialize(m_render.GetEngine(), m_debugLineMaterial->material)) {
        TUNGSTEN_LOG_ERROR("App", "DebugDraw initialization failed");
        Shutdown();
        return false;
    }

    if (!m_physics.Initialize()) {
        TUNGSTEN_LOG_ERROR("App", "PhysicsWorld initialization failed");
        Shutdown();
        return false;
    }

    AudioConfig audioCfg;
    audioCfg.preferNoDevice = headless;
    audioCfg.vfs = &m_vfs;
    if (!m_audio.Initialize(audioCfg)) {
        TUNGSTEN_LOG_ERROR("App", "AudioEngine initialization failed");
        Shutdown();
        return false;
    }

    if (!m_renderSystem.Initialize(m_render.GetEngine())) {
        TUNGSTEN_LOG_ERROR("App", "RenderSystem initialization failed");
        Shutdown();
        return false;
    }
    if (!m_scripts.Initialize(m_world, m_input, m_physics, m_audio, m_cameraController, m_vfs)) {
        TUNGSTEN_LOG_ERROR("App", "Luau VM initialization failed");
        Shutdown();
        return false;
    }

    // Create default primary camera entity
    m_cameraEntity = m_world.CreateEntity("MainCamera");
    auto& camTc = m_world.AddComponent<TransformComponent>(m_cameraEntity);
    camTc.Teleport(Vec3{0.0f, 4.0f, 10.0f}, QuatIdentity());
    camTc.interpolate = false;
    m_world.AddComponent<CameraComponent>(m_cameraEntity);
    m_world.AddComponent<AudioListenerComponent>(m_cameraEntity);

    m_initialized = true;
    return true;
}

void Application::SetFixedTickRate(uint32_t hz) {
    m_fixedTickHz = std::clamp(hz, 5u, 240u);
    m_accumulator.SetFixedDt(1.0 / static_cast<double>(m_fixedTickHz));
}

void Application::ApplyProjectManifest(const ProjectManifest& manifest) {
    m_projectManifest = manifest;
    m_projectManifest.defaultWidth = std::max(64u, m_projectManifest.defaultWidth);
    m_projectManifest.defaultHeight = std::max(64u, m_projectManifest.defaultHeight);
    m_projectManifest.fixedTickHz = std::clamp(m_projectManifest.fixedTickHz, 5u, 240u);
    if (!m_projectManifest.entryScene.empty()) {
        const std::string normalized = ProjectAssetPath(m_projectManifest.entryScene);
        if (!normalized.empty()) {
            m_projectManifest.entryScene = normalized;
        }
    }

    SetFixedTickRate(m_projectManifest.fixedTickHz);
    m_config.vsync = m_projectManifest.rendering.vsync;
    m_config.maxFps = m_projectManifest.rendering.maxFps;
    if (m_render.IsInitialized()) {
        m_render.ApplyRenderSettings(m_projectManifest.rendering);
    }
    m_gltf.SetTextureAnisotropy(m_projectManifest.rendering.textureAnisotropy);
}

bool Application::SaveProjectManifest(std::string* outError) {
    return ProjectManifestSerializer::SaveToFile(m_projectManifestPath, m_projectManifest, &m_vfs, outError);
}

void Application::ResetScenePlayback() {
    m_scripts.Reset();
    m_renderSystem.ResetAnimations();
}

int Application::Run() {
    if (!m_initialized) {
        return 1;
    }

    if (!OnInitialize()) {
        TUNGSTEN_LOG_ERROR("App", "Application::OnInitialize failed");
        Shutdown();
        return 1;
    }

    TransformSystem::UpdateWorldTransforms(m_world);
    TransformSystem::CapturePreviousTransforms(m_world);
    TransformSystem::UpdateInterpolatedWorldTransforms(m_world, 1.0f);
    m_physics.SyncEntities(m_world);
    m_physics.OptimizeBroadPhase();

    m_clock.Reset();
    const bool headless = IsHeadless();
    uint32_t renderedFrames = 0;
    const auto fixedStep = [this](float dt) {
        TransformSystem::CapturePreviousTransforms(m_world);
        OnFixedUpdate(dt);
        m_scripts.FixedUpdate(dt);
        m_physics.Step(m_world, dt);
        TransformSystem::UpdateWorldTransforms(m_world);
    };

    while (!m_quitRequested) {
        const auto frameStart = std::chrono::steady_clock::now();
        if (!headless && m_window.ShouldClose()) {
            break;
        }
        if (headless && renderedFrames >= m_config.headlessFrames) {
            break;
        }

        m_input.BeginFrame();
        if (!headless) {
            m_window.PollEvents([this](const SDL_Event& evt) {
                OnSDLEvent(evt);
                m_input.ProcessEvent(evt);
            });

            if (m_window.SwapChainNeedsRecreate()) {
                m_render.RecreateSwapChain(
                    m_window.GetSDLWindow(),
                    m_window.GetPixelWidth(),
                    m_window.GetPixelHeight());
                OnWindowResized(m_window.GetWidth(), m_window.GetHeight(), m_window.GetContentScale());
                m_window.ClearSwapChainRecreateFlag();
            } else if (m_window.WasResized()) {
                m_render.Resize(m_window.GetPixelWidth(), m_window.GetPixelHeight());
                OnWindowResized(m_window.GetWidth(), m_window.GetHeight(), m_window.GetContentScale());
            }

            if (m_input.IsMouseCaptured()) {
                m_input.SetInputBlocked(false, false);
            } else {
                m_input.SetInputBlocked(WantsCaptureKeyboard(), WantsCaptureMouse());
            }
        }
        m_input.Update();

        const double frameDt = headless ? (1.0 / 60.0) : m_clock.Tick();
        m_frameStats.RecordFrame(frameDt);

        float animationDt = 0.0f;
        if (!m_simulationPaused) {
            animationDt = static_cast<float>(frameDt);
            m_scripts.Update(animationDt);
            m_accumulator.Accumulate(frameDt);
            while (m_accumulator.Step()) {
                fixedStep(static_cast<float>(m_accumulator.GetFixedDt()));
            }
        } else {
            m_accumulator.Reset();
            if (m_singleStepRequested) {
                animationDt = static_cast<float>(m_accumulator.GetFixedDt());
                fixedStep(animationDt);
                m_singleStepRequested = false;
            } else {
                TransformSystem::UpdateWorldTransforms(m_world);
            }
        }

        const float alpha = (!m_simulationPaused && m_interpolationEnabled)
                                ? static_cast<float>(m_accumulator.Alpha())
                                : 1.0f;
        TransformSystem::UpdateInterpolatedWorldTransforms(m_world, alpha);

        OnUpdate(static_cast<float>(frameDt));

        if (m_autoCameraUpdate) {
            m_cameraController.Update(
                m_world,
                m_input,
                static_cast<float>(frameDt),
                m_cameraEntity,
                !headless);
            const ViewportRect vp = m_render.GetMainViewport();
            m_cameraController.SyncToFilamentCamera(
                m_world,
                m_cameraEntity,
                m_render.GetCamera(),
                vp.width,
                vp.height);
        }

        m_env.SyncLights(m_world, m_render.GetScene());
        m_renderSystem.Sync(m_world, m_render.GetScene(), &m_gltf, animationDt);
        if (m_debugLineMaterial.IsValid() &&
            m_debugDraw.GetBoundMaterial() != m_debugLineMaterial->material) {
            m_debugDraw.SetMaterial(m_debugLineMaterial->material);
        }
        m_materials.FlushRetiredMaterials();
        m_audio.Update(m_world);

        m_debugDraw.Clear();
        if (m_physicsDebugDraw) {
            m_physics.DrawDebug(m_debugDraw, m_cameraController.GetPosition());
        }
        OnDrawDebug(m_debugDraw);
        m_debugDraw.Flush(m_render.GetScene());

        OnRenderOverlay(static_cast<float>(frameDt));

        bool frameBegan = m_render.BeginFrame();
        if (!frameBegan && headless) {
            for (int retry = 0; retry < 8 && !frameBegan; ++retry) {
                if (m_render.GetEngine()) {
                    m_render.GetEngine()->flushAndWait();
                }
                frameBegan = m_render.BeginFrame();
            }
        }

        if (frameBegan) {
            m_render.RenderMainView();
            if (filament::View* overlayView = GetOverlayView()) {
                m_render.RenderOverlayView(overlayView);
            }
            m_render.EndFrame();
        }

        if (!headless) {
            double targetFps = 0.0;
            if (m_config.maxFps > 0) {
                targetFps = static_cast<double>(m_config.maxFps);
            } else if (m_config.vsync) {
                targetFps = std::clamp(static_cast<double>(m_window.GetDisplayRefreshRate()), 30.0, 360.0);
            }

            if (targetFps > 0.0) {
                const auto targetDuration = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(1.0 / targetFps));
                const auto frameDeadline = frameStart + targetDuration;
                if (std::chrono::steady_clock::now() < frameDeadline) {
                    std::this_thread::sleep_until(frameDeadline);
                }
            } else if (!frameBegan) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }

        ++renderedFrames;
    }

    Shutdown();
    return 0;
}

void Application::Shutdown() {
    if (!m_initialized && !m_render.IsInitialized()) {
        m_window.Shutdown();
        return;
    }

    OnShutdown();

    m_scripts.Shutdown();
    m_audio.Shutdown();
    m_physics.Shutdown();
    m_renderSystem.Shutdown(m_render.GetScene(), &m_gltf);
    m_debugDraw.Shutdown(m_render.GetScene());
    m_env.Shutdown(m_render.GetScene());
    m_world.Clear();
    m_cameraEntity = NullEntity;
    m_pbrMaterial.Reset();
    m_debugLineMaterial.Reset();
    m_gltf.Shutdown();
    m_meshes.Shutdown();
    m_materials.Shutdown();

    m_render.Shutdown();
    m_input.Shutdown();
    m_window.Shutdown();
    m_initialized = false;
}

} // namespace tungsten
