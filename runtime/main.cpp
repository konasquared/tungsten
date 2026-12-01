#include "engine/core/Application.h"
#include "engine/core/Log.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/SceneSerializer.h"

#include <SDL3/SDL_scancode.h>

#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

using namespace tungsten;

namespace {

std::string ResolveSceneArgument(const VirtualFileSystem& vfs, const std::string& argument) {
    if (const auto path = NormalizeVirtualPath(argument)) {
        return *path;
    }
    if (argument.find(':') != std::string::npos) {
        return {};
    }
    const std::string projectPath = ProjectAssetPath(argument);
    if (vfs.Exists(projectPath)) {
        return projectPath;
    }

    std::error_code ec;
    const auto absolute = std::filesystem::absolute(argument, ec).lexically_normal();
    if (!ec) {
        for (const std::string_view root : {"res://", "user://"}) {
            if (const auto physical = vfs.ResolvePhysicalPath(root)) {
                const auto relative = absolute.lexically_relative(*physical);
                const auto path = JoinVirtualPath(root, relative.generic_string());
                if (!relative.empty() && path && vfs.Exists(*path)) {
                    return *path;
                }
            }
        }
    }
    return projectPath;
}

class TungstenRuntimeApp final : public Application {
public:
    explicit TungstenRuntimeApp(std::string initialScenePath)
        : m_initialScenePath(std::move(initialScenePath)) {}

protected:
    bool OnInitialize() override {
        // Pre-seed standard primitive meshes so serialized scenes can resolve them by key.
        m_meshes.CreateBox(Vec3{1.0f, 1.0f, 1.0f}, "UnitBox");
        m_meshes.CreateSphere(1.0f, 20, 32, "UnitSphere");
        m_meshes.CreateCylinder(1.0f, 1.0f, 24, "UnitCylinder");
        m_meshes.CreateCapsule(0.35f, 0.55f, 16, 24, "PlayerCapsule");

        SetupInputBindings();

        const std::string fallbackScene = ResolveAssetPath("scenes/default_playground.scene.json");
        const std::string defaultScene = m_projectManifest.entryScene.empty()
            ? fallbackScene
            : ResolveSceneArgument(m_vfs, m_projectManifest.entryScene);
        const std::string targetScene = m_initialScenePath.empty()
            ? defaultScene
            : ResolveSceneArgument(m_vfs, m_initialScenePath);

        if (targetScene.empty()) {
            TUNGSTEN_LOG_ERROR("Runtime", "Invalid scene path '{}'", m_initialScenePath);
            return false;
        }

        const SceneAssetContext assetCtx = BuildAssetContext();
        std::string loadErr;
        if (!SceneSerializer::LoadFromFile(targetScene, m_world, m_sceneMetadata, assetCtx, &loadErr)) {
            TUNGSTEN_LOG_ERROR("Runtime", "Failed to load scene '{}': {}", targetScene, loadErr);
            return false;
        }

        m_render.SetClearColor(m_sceneMetadata.clearColor);
        BindSceneEntities();

        if (!IsHeadless()) {
            const std::string appTitle = m_projectManifest.name.empty()
                ? std::string("Tungsten Runtime")
                : m_projectManifest.name;
            if (!m_sceneMetadata.name.empty()) {
                m_window.SetTitle(appTitle + " - " + m_sceneMetadata.name);
            } else {
                m_window.SetTitle(appTitle);
            }
            SetCursorCaptured(true);
        }

        TUNGSTEN_LOG_INFO("Runtime", "Loaded scene '{}' (entities={}, bodies={}, chars={})",
                          targetScene,
                          m_world.EntityCount(),
                          m_physics.GetBodyCount(),
                          m_physics.GetCharacterCount());
        return true;
    }

    void OnUpdate(float frameDt) override {
        (void)frameDt;

        if (m_input.IsActionPressed("ToggleCapture") && !IsHeadless()) {
            SetCursorCaptured(!m_input.IsMouseCaptured());
        }

        if (m_input.IsActionPressed("ToggleDebug")) {
            SetPhysicsDebugDraw(!IsPhysicsDebugDrawEnabled());
        }

        DriveCharacterController();
    }

    void OnShutdown() override {
        m_playerEntity = NullEntity;
    }

private:
    SceneAssetContext BuildAssetContext() {
        SceneAssetContext ctx{};
        ctx.meshes = &m_meshes;
        ctx.materials = &m_materials;
        ctx.gltf = &m_gltf;
        ctx.audio = &m_audio;
        ctx.env = &m_env;
        ctx.filamentScene = m_render.GetScene();
        ctx.physics = &m_physics;
        ctx.vfs = &m_vfs;
        ctx.defaultPbrMaterial = m_pbrMaterial;
        return ctx;
    }

    void SetupInputBindings() {
        m_input.ClearBindings();
        m_input.BindAxis("MoveForward", SDL_SCANCODE_W, SDL_SCANCODE_S);
        m_input.BindAxis("MoveRight", SDL_SCANCODE_D, SDL_SCANCODE_A);
        m_input.BindAxis("MoveUp", SDL_SCANCODE_E, SDL_SCANCODE_Q);
        m_input.BindAction("Jump", SDL_SCANCODE_SPACE);
        m_input.BindAction("Sprint", SDL_SCANCODE_LSHIFT);
        m_input.BindMouseButton("Fire", Input::MouseLeft);
        m_input.BindAction("ToggleDebug", SDL_SCANCODE_F3);
        m_input.BindAction("ToggleCapture", SDL_SCANCODE_ESCAPE);
    }

    void SetCursorCaptured(bool captured) {
        m_window.SetMouseCaptured(captured);
        m_input.SetMouseCaptured(captured);
    }

    void BindSceneEntities() {
        m_cameraEntity = NullEntity;
        m_playerEntity = NullEntity;

        auto camView = m_world.Registry().view<CameraComponent>();
        for (Entity e : camView) {
            if (camView.get<CameraComponent>(e).primary) {
                m_cameraEntity = e;
                break;
            }
            if (m_cameraEntity == NullEntity) {
                m_cameraEntity = e;
            }
        }

        if (m_cameraEntity == NullEntity) {
            m_cameraEntity = m_world.CreateEntity("RuntimeCamera");
            auto& camTc = m_world.AddComponent<TransformComponent>(m_cameraEntity);
            camTc.Teleport(Vec3{0.0f, 4.0f, 10.0f}, QuatIdentity());
            camTc.interpolate = false;
            m_world.AddComponent<CameraComponent>(m_cameraEntity);
            m_world.AddComponent<AudioListenerComponent>(m_cameraEntity);
        }

        auto charView = m_world.Registry().view<CharacterControllerComponent>();
        for (Entity e : charView) {
            m_playerEntity = e;
            break;
        }

        if (m_playerEntity != NullEntity) {
            m_cameraController.SetMode(CameraMode::ThirdPersonFollow);
            m_cameraController.SetTargetEntity(m_playerEntity);
            m_cameraController.SetFollowDistance(6.5f);
            m_cameraController.SetFollowOffsets(1.35f, 0.35f);
        } else {
            const auto& cc = m_world.GetComponent<CameraComponent>(m_cameraEntity);
            m_cameraController.SetMode(cc.mode);
            m_cameraController.SetTargetEntity(NullEntity);
            if (const auto* tc = m_world.TryGetComponent<TransformComponent>(m_cameraEntity)) {
                m_cameraController.SetFlyPosition(tc->position);
            }
        }
    }

    void DriveCharacterController() {
        if (m_playerEntity == NullEntity || !m_world.IsValid(m_playerEntity)) {
            return;
        }
        if (const auto* script = m_world.TryGetComponent<ScriptComponent>(m_playerEntity);
            script && script->IsActive()) {
            return;
        }

        auto& ccc = m_world.GetComponent<CharacterControllerComponent>(m_playerEntity);
        auto& ptc = m_world.GetComponent<TransformComponent>(m_playerEntity);

        const float moveF = m_input.GetAxis("MoveForward");
        const float moveR = m_input.GetAxis("MoveRight");
        const Vec3 camFwd = m_cameraController.ForwardXZ();
        const Vec3 camRight = m_cameraController.RightXZ();
        Vec3 moveVec = camFwd * moveF + camRight * moveR;
        const float len = Length(moveVec);
        if (len > 1e-4f) {
            moveVec /= len;
            ptc.SetRotation(LookRotation(moveVec));
        } else {
            moveVec = Vec3{0.0f, 0.0f, 0.0f};
        }

        ccc.desiredMoveDir = moveVec;
        ccc.sprint = m_input.IsActionDown("Sprint");
        if (m_input.IsActionPressed("Jump") && ccc.grounded) {
            ccc.jumpRequested = true;
        }
    }

    std::string m_initialScenePath;
    SceneMetadata m_sceneMetadata{};
    Entity m_playerEntity = NullEntity;
};

} // namespace

int main(int argc, char** argv) {
    std::string scenePath;
    std::vector<char*> filteredArgs;
    filteredArgs.reserve(static_cast<size_t>(argc));
    if (argc > 0) {
        filteredArgs.push_back(argv[0]);
    }
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i] ? std::string(argv[i]) : std::string();
        if (arg == "--scene") {
            if (i + 1 >= argc || argv[i + 1] == nullptr) {
                std::cerr << "Argument error: Missing value for argument --scene\n";
                return 1;
            }
            scenePath = argv[++i];
        } else {
            filteredArgs.push_back(argv[i]);
        }
    }

    AppConfig config;
    config.title = "Tungsten Runtime";

    bool showHelp = false;
    std::string parseError;
    if (!ParseCommandLine(static_cast<int>(filteredArgs.size()), filteredArgs.data(), config, showHelp, parseError)) {
        std::cerr << "Argument error: " << parseError << "\n";
        PrintCommandLineUsage(argc > 0 ? argv[0] : "runtime");
        std::cerr << "  --scene <path>                Load a res:// or user:// scene on startup\n";
        return 1;
    }
    if (showHelp) {
        PrintCommandLineUsage(argc > 0 ? argv[0] : "runtime");
        std::cout << "  --scene <path>                Load a res:// or user:// scene on startup\n";
        return 0;
    }

    TungstenRuntimeApp app(std::move(scenePath));
    if (!app.Initialize(config)) {
        return 1;
    }
    return app.Run();
}
