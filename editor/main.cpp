#include "editor/EditorCamera.h"
#include "editor/EditorDockLayout.h"
#include "editor/EditorPanels.h"
#include "editor/EditorSession.h"
#include "editor/EditorState.h"
#include "editor/ImGuiLayer.h"
#include "editor/TransformGizmo.h"

#include "engine/core/Application.h"
#include "engine/core/HotReloader.h"
#include "engine/core/Log.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MeshManager.h"

#include <SDL3/SDL_scancode.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

using namespace tungsten;

namespace {

constexpr size_t kMaxEditorLogEntries = 500;

std::string ResolveSceneArgument(const VirtualFileSystem& vfs, const std::string& argument) {
    if (const auto path = NormalizeVirtualPath(argument)) {
        return *path;
    }
    if (argument.find(':') != argument.npos) {
        return {};
    }
    const std::string projectPath = ProjectAssetPath(argument);
    if (vfs.Exists(projectPath)) {
        return projectPath;
    }

    // Accept native paths for existing callers when they refer to a mounted project or user file.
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

class TungstenEditorApp final : public Application {
public:
    explicit TungstenEditorApp(std::string initialScenePath)
        : m_initialScenePath(std::move(initialScenePath)) {}

protected:
    bool OnInitialize() override {
        const uint32_t uiW = IsHeadless() ? m_config.width : m_window.GetWidth();
        const uint32_t uiH = IsHeadless() ? m_config.height : m_window.GetHeight();
        const float uiScale = IsHeadless() ? 1.0f : m_window.GetContentScale();
        if (!m_imgui.Initialize(m_render.GetEngine(), uiW, uiH, uiScale, uiScale,
                                IsHeadless() ? nullptr : &m_vfs, "user://editor/imgui.ini")) {
            TUNGSTEN_LOG_ERROR("Editor", "ImGuiLayer initialization failed");
            return false;
        }

        SetAutoCameraUpdate(false);
        SetSimulationPaused(true);

        Log::SetSink([this](LogLevel level, double elapsedSec, std::string_view cat, std::string_view msg) {
            std::lock_guard<std::mutex> lock(m_logMutex);
            if (m_logEntries.size() >= kMaxEditorLogEntries) {
                m_logEntries.pop_front();
            }
            m_logEntries.push_back(EditorLogEntry{
                level,
                elapsedSec,
                std::string(cat),
                std::string(msg)
            });
        });

        SetupPlayInputBindings();

        m_hotReloader.BindSubsystems(&m_materials, &m_gltf, &m_audio, &m_vfs, &m_scripts);
        m_hotReloader.WatchDirectory(ResolveAssetPath("materials"), true);
        m_hotReloader.WatchDirectory("res://compiled_materials", true);
        m_hotReloader.WatchDirectory(ResolveAssetPath("models"), true);
        m_hotReloader.WatchDirectory(ResolveAssetPath("audio"), true);
        m_hotReloader.WatchDirectory(ResolveAssetPath("scripts"), true);
        m_hotReloader.SetEventCallback([this](const HotReloadEvent& evt) {
            m_statusBanner = evt.message;
            m_statusIsError = !evt.success;
            m_statusTimer = 4.0f;
        });

        // Pre-seed default primitive meshes so registry keys exist
        m_meshes.CreateBox(Vec3{1.0f, 1.0f, 1.0f}, "UnitBox");
        m_meshes.CreateSphere(1.0f, 20, 32, "UnitSphere");
        m_meshes.CreateCylinder(1.0f, 1.0f, 24, "UnitCylinder");
        m_meshes.CreateCapsule(0.35f, 0.55f, 16, 24, "PlayerCapsule");

        const SceneAssetContext assetCtx = BuildAssetContext();
        const std::string fallbackScene = ResolveAssetPath("scenes/default_playground.scene.json");
        const std::string defaultScene = m_projectManifest.entryScene.empty()
            ? fallbackScene
            : ResolveSceneArgument(m_vfs, m_projectManifest.entryScene);
        const std::string targetScene = m_initialScenePath.empty()
            ? defaultScene : ResolveSceneArgument(m_vfs, m_initialScenePath);

        std::string loadErr;
        if ((m_vfs.Exists(targetScene) || !m_initialScenePath.empty()) &&
            m_session.OpenScene(targetScene, m_world, assetCtx, &loadErr)) {
            m_statusBanner = "Loaded " + VirtualPathFilename(targetScene);
            m_statusIsError = false;
            m_statusTimer = 3.0f;
        } else {
            if (!m_initialScenePath.empty() && !loadErr.empty()) {
                TUNGSTEN_LOG_WARN("Editor", "Failed to load '{}': {}; creating default scene",
                                  m_initialScenePath, loadErr);
            }
            m_session.NewScene(m_world, assetCtx);
        }

        m_render.SetClearColor(m_session.GetMetadata().clearColor);
        SyncPlayBindingsFromWorld();
        m_editorCamera.SetPose(Vec3{0.0f, 6.5f, 14.5f}, 0.0f, -22.0f);
        m_editorCamera.SetFocusPoint(Vec3{0.0f, 1.0f, 0.0f}, 14.5f);

        const std::string editorTitle = m_projectManifest.name.empty()
            ? std::string("Tungsten Editor")
            : ("Tungsten Editor - " + m_projectManifest.name);
        m_window.SetTitle(editorTitle);
        TUNGSTEN_LOG_INFO("Editor", "Tungsten Editor ready (entities={}, watchedAssets={})",
                          m_world.EntityCount(), m_hotReloader.GetWatchedFileCount());
        return true;
    }

    void OnUpdate(float frameDt) override {
        m_lastFrameDt = frameDt;
        auto scripts = m_world.Registry().view<const ScriptComponent>();
        for (Entity entity : scripts) {
            m_hotReloader.WatchFile(ProjectAssetPath(scripts.get<const ScriptComponent>(entity).path));
        }
        m_hotReloader.Poll(frameDt);

        if (m_statusTimer > 0.0f) {
            m_statusTimer -= frameDt;
            if (m_statusTimer <= 0.0f) {
                m_statusBanner.clear();
                m_statusIsError = false;
            }
        }

        // Play-mode character & camera driving
        if (m_session.GetPlayMode() == EditorPlayMode::Playing) {
            DriveGameplayFrame();
        }
    }

    void OnDrawDebug(DebugDraw& dbg) override {
        if (m_session.GetPlayMode() != EditorPlayMode::Playing && m_prefs.showGrid) {
            DrawReferenceGrid(dbg);
        }

        const Entity sel = m_session.GetSelectedEntity();
        if (m_session.GetPlayMode() != EditorPlayMode::Playing &&
            sel != NullEntity && m_world.IsValid(sel)) {
            if (const auto* tc = m_world.TryGetComponent<TransformComponent>(sel)) {
                dbg.DrawAxes(tc->worldMatrix, 1.25f);
                if (const auto* mc = m_world.TryGetComponent<MeshComponent>(sel)) {
                    if (const MeshAsset* mesh = mc->mesh.Get()) {
                        const Vec3 he = mesh->boundingBox.halfExtent * tc->scale + Vec3{0.02f, 0.02f, 0.02f};
                        const Vec3 ctr = (tc->worldMatrix * Vec4{mesh->boundingBox.center, 1.0f}).xyz;
                        dbg.DrawBox(ctr, he, tc->rotation, Vec4{1.0f, 0.85f, 0.2f, 1.0f});
                    }
                } else if (const auto* gc = m_world.TryGetComponent<GltfInstanceComponent>(sel)) {
                    if (const GltfAsset* asset = gc->asset.Get()) {
                        const Vec3 he = asset->boundingBox.halfExtent * tc->scale + Vec3{0.02f, 0.02f, 0.02f};
                        const Vec3 ctr = (tc->worldMatrix * Vec4{asset->boundingBox.center, 1.0f}).xyz;
                        dbg.DrawBox(ctr, he, tc->rotation, Vec4{1.0f, 0.85f, 0.2f, 1.0f});
                    }
                }
            }
        }
    }

    void OnSDLEvent(const SDL_Event& event) override {
        m_imgui.ProcessSDLEvent(event);
    }

    void OnWindowResized(uint32_t width, uint32_t height, float contentScale) override {
        m_imgui.Resize(width, height, contentScale, contentScale);
    }

    bool WantsCaptureKeyboard() const override {
        return m_imgui.WantCaptureKeyboard();
    }

    bool WantsCaptureMouse() const override {
        return m_imgui.WantCaptureMouse();
    }

    void OnRenderOverlay(float frameDt) override {
        m_imgui.Render(frameDt, [this]() { RenderEditorUI(); });
        UpdateViewportAndCamera();
    }

    filament::View* GetOverlayView() const override {
        return m_imgui.GetOverlayView();
    }

    void RenderEditorUI() {
        if (IsHeadless()) {
            const float w = static_cast<float>(m_window.GetWidth());
            const float h = static_cast<float>(m_window.GetHeight());
            m_layoutRects = m_dockLayout.ComputeLayout(w, h, m_prefs);
            m_viewportRect = m_layoutRects.viewport;
            return;
        }

        const ImGuiIO& io = ImGui::GetIO();
        m_layoutRects = m_dockLayout.ComputeLayout(io.DisplaySize.x, io.DisplaySize.y, m_prefs);
        m_viewportRect = m_layoutRects.viewport;

        std::deque<EditorLogEntry> logSnapshot;
        {
            std::lock_guard<std::mutex> lock(m_logMutex);
            logSnapshot = m_logEntries;
        }

        EditorPanelContext panelCtx{};
        panelCtx.world = &m_world;
        panelCtx.session = &m_session;
        panelCtx.assetCtx = BuildAssetContext();
        panelCtx.hotReloader = &m_hotReloader;
        panelCtx.render = &m_render;
        panelCtx.frameStats = &m_frameStats;
        panelCtx.prefs = &m_prefs;
        panelCtx.gizmoOp = &m_gizmoOp;
        panelCtx.gizmoSpace = &m_gizmoSpace;
        panelCtx.projectManifest = &m_projectManifest;
        panelCtx.projectManifestPath = m_projectManifestPath;
        panelCtx.logEntries = &logSnapshot;
        panelCtx.statusBanner = m_statusBanner;
        panelCtx.statusIsError = m_statusIsError;

        EditorUIActions actions{};

        EditorPanels::DrawMenuBar(panelCtx, m_panelState, actions);
        EditorPanels::DrawToolbar(panelCtx, m_layoutRects, actions);
        EditorPanels::DrawHierarchyPanel(panelCtx, m_panelState, m_layoutRects, actions);
        EditorPanels::DrawInspectorPanel(panelCtx, m_panelState, m_layoutRects, actions);
        EditorPanels::DrawBottomDockPanel(panelCtx, m_panelState, m_layoutRects, actions);
        m_dockLayout.DrawSplitters(io.DisplaySize.x, io.DisplaySize.y, m_prefs);
        EditorPanels::DrawViewportOverlay(panelCtx, m_viewportRect, actions);
        EditorPanels::DrawFileDialogModal(panelCtx, m_panelState, actions);
        EditorPanels::DrawProjectSettingsModal(panelCtx, m_panelState, actions);

        // Gizmo & Viewport camera/picking (Edit or Paused mode)
        if (m_session.GetPlayMode() != EditorPlayMode::Playing) {
            const float aspect = m_viewportRect.w / std::max(1.0f, m_viewportRect.h);
            const Mat4 view = m_editorCamera.GetViewMatrix();
            const Mat4 proj = m_editorCamera.GetProjectionMatrix(aspect);

            float snapVal = 0.0f;
            if (m_gizmoOp == GizmoOperation::Translate) snapVal = m_prefs.translateSnap;
            else if (m_gizmoOp == GizmoOperation::Rotate) snapVal = m_prefs.rotateSnapDeg;
            else if (m_gizmoOp == GizmoOperation::Scale) snapVal = m_prefs.scaleSnap;

            const Entity sel = m_session.GetSelectedEntity();
            if (sel != NullEntity && m_world.IsValid(sel)) {
                if (m_gizmo.Manipulate(
                        m_world,
                        sel,
                        view,
                        proj,
                        m_viewportRect,
                        m_gizmoOp,
                        m_gizmoSpace,
                        m_prefs.snapEnabled,
                        snapVal,
                        ImGui::GetForegroundDrawList())) {
                    m_session.MarkDirty();
                    actions.sceneMutated = true;
                }
            }

            // Viewport navigation
            m_editorCamera.Update(
                m_input,
                m_lastFrameDt,
                m_viewportRect.hovered,
                !m_gizmo.IsUsing());

            // Left-click entity ray-picking in viewport
            if (m_viewportRect.hovered &&
                !m_gizmo.IsOver() &&
                !m_gizmo.IsUsing() &&
                !io.KeyAlt &&
                ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                Vec3 rayOrig{};
                Vec3 rayDir{};
                TransformGizmo::ScreenToWorldRay(
                    Vec2{io.MousePos.x, io.MousePos.y},
                    view,
                    proj,
                    m_viewportRect,
                    rayOrig,
                    rayDir);
                const Entity picked = TransformGizmo::PickEntity(m_world, rayOrig, rayDir);
                m_session.SetSelectedEntity(picked);
            }
        }

        HandleKeyboardShortcuts(actions);
        ProcessUIActions(actions);
    }

    void UpdateViewportAndCamera() {
        // 1. Update Filament main View viewport to match center editor pane
        const float scaleX = IsHeadless() ? 1.0f : m_window.GetContentScale();
        const float scaleY = scaleX;
        const uint32_t fbH = m_render.GetHeight();

        const int32_t vpLeft = static_cast<int32_t>(std::round(m_viewportRect.x * scaleX));
        const uint32_t vpW = static_cast<uint32_t>(std::max(1.0f, std::round(m_viewportRect.w * scaleX)));
        const uint32_t vpH = static_cast<uint32_t>(std::max(1.0f, std::round(m_viewportRect.h * scaleY)));
        const int32_t vpTop = static_cast<int32_t>(std::round(m_viewportRect.y * scaleY));
        const int32_t vpBottom = std::max(0, static_cast<int32_t>(fbH) - (vpTop + static_cast<int32_t>(vpH)));

        m_render.SetMainViewport(ViewportRect{vpLeft, vpBottom, vpW, vpH});

        // 2. Sync active camera to Filament Camera with sub-viewport aspect ratio
        if (m_session.GetPlayMode() == EditorPlayMode::Playing &&
            m_playCameraEntity != NullEntity &&
            m_world.IsValid(m_playCameraEntity)) {
            m_cameraController.Update(
                m_world,
                m_input,
                m_lastFrameDt,
                m_playCameraEntity,
                !IsHeadless());
            m_cameraController.SyncToFilamentCamera(
                m_world,
                m_playCameraEntity,
                m_render.GetCamera(),
                vpW,
                vpH);
        } else {
            m_editorCamera.SyncToFilamentCamera(m_render.GetCamera(), vpW, vpH);
        }

        // 3. Immediate sync for any gizmo / inspector / creation edits this frame
        if (m_sceneMutatedThisFrame) {
            TransformSystem::UpdateWorldTransforms(m_world);
            TransformSystem::UpdateInterpolatedWorldTransforms(m_world, 1.0f);
            m_physics.SyncEntities(m_world, true);
            m_env.SyncLights(m_world, m_render.GetScene());
            m_renderSystem.Sync(m_world, m_render.GetScene(), &m_gltf);
            m_materials.FlushRetiredMaterials();
            m_sceneMutatedThisFrame = false;
        }
    }

    void OnShutdown() override {
        m_imgui.Shutdown();
        Log::ClearSink();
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

    void SetupPlayInputBindings() {
        m_input.ClearBindings();
        m_input.BindAxis("MoveForward", SDL_SCANCODE_W, SDL_SCANCODE_S);
        m_input.BindAxis("MoveRight", SDL_SCANCODE_D, SDL_SCANCODE_A);
        m_input.BindAxis("MoveUp", SDL_SCANCODE_E, SDL_SCANCODE_Q);
        m_input.BindAction("Jump", SDL_SCANCODE_SPACE);
        m_input.BindAction("Sprint", SDL_SCANCODE_LSHIFT);
        m_input.BindMouseButton("Fire", Input::MouseLeft);
    }

    void SyncPlayBindingsFromWorld() {
        m_playCameraEntity = NullEntity;
        m_playPlayerEntity = NullEntity;

        auto camView = m_world.Registry().view<CameraComponent>();
        for (Entity e : camView) {
            if (camView.get<CameraComponent>(e).primary) {
                m_playCameraEntity = e;
                break;
            }
            if (m_playCameraEntity == NullEntity) {
                m_playCameraEntity = e;
            }
        }
        m_cameraEntity = m_playCameraEntity;

        auto charView = m_world.Registry().view<CharacterControllerComponent>();
        for (Entity e : charView) {
            m_playPlayerEntity = e;
            break;
        }

        if (m_playPlayerEntity != NullEntity) {
            m_cameraController.SetMode(CameraMode::ThirdPersonFollow);
            m_cameraController.SetTargetEntity(m_playPlayerEntity);
            m_cameraController.SetFollowDistance(6.5f);
            m_cameraController.SetFollowOffsets(1.35f, 0.35f);
        } else if (m_playCameraEntity != NullEntity) {
            const auto& cc = m_world.GetComponent<CameraComponent>(m_playCameraEntity);
            m_cameraController.SetMode(cc.mode);
            m_cameraController.SetTargetEntity(NullEntity);
            if (const auto* tc = m_world.TryGetComponent<TransformComponent>(m_playCameraEntity)) {
                m_cameraController.SetFlyPosition(tc->position);
            }
        }
        m_cameraController.SetRequireCaptureForLook(false);
    }

    void DriveGameplayFrame() {
        if (m_playPlayerEntity == NullEntity || !m_world.IsValid(m_playPlayerEntity)) {
            return;
        }
        if (const auto* script = m_world.TryGetComponent<ScriptComponent>(m_playPlayerEntity);
            script && script->IsActive()) {
            return;
        }
        auto& ccc = m_world.GetComponent<CharacterControllerComponent>(m_playPlayerEntity);
        auto& ptc = m_world.GetComponent<TransformComponent>(m_playPlayerEntity);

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

    void DrawReferenceGrid(DebugDraw& dbg) const {
        constexpr int kHalfExtent = 16;
        const Vec4 minorCol{0.22f, 0.25f, 0.30f, 1.0f};
        const Vec4 majorCol{0.34f, 0.38f, 0.46f, 1.0f};
        for (int i = -kHalfExtent; i <= kHalfExtent; ++i) {
            const float f = static_cast<float>(i);
            if (i == 0) {
                dbg.DrawLine(Vec3{-static_cast<float>(kHalfExtent), 0.002f, 0.0f},
                             Vec3{static_cast<float>(kHalfExtent), 0.002f, 0.0f},
                             Vec4{0.75f, 0.22f, 0.22f, 1.0f});
                dbg.DrawLine(Vec3{0.0f, 0.002f, -static_cast<float>(kHalfExtent)},
                             Vec3{0.0f, 0.002f, static_cast<float>(kHalfExtent)},
                             Vec4{0.22f, 0.45f, 0.85f, 1.0f});
            } else {
                const Vec4 col = (i % 4 == 0) ? majorCol : minorCol;
                dbg.DrawLine(Vec3{f, 0.001f, -static_cast<float>(kHalfExtent)},
                             Vec3{f, 0.001f, static_cast<float>(kHalfExtent)}, col);
                dbg.DrawLine(Vec3{-static_cast<float>(kHalfExtent), 0.001f, f},
                             Vec3{static_cast<float>(kHalfExtent), 0.001f, f}, col);
            }
        }
    }

    void HandleKeyboardShortcuts(EditorUIActions& actions) {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.WantTextInput) {
            return;
        }

        const bool ctrl = io.KeyCtrl;
        const bool shift = io.KeyShift;

        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_N, false)) actions.requestNewScene = true;
        if (ctrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) actions.requestOpenDialog = true;
        if (ctrl && !shift && ImGui::IsKeyPressed(ImGuiKey_S, false)) actions.requestSaveScene = true;
        if (ctrl && shift && ImGui::IsKeyPressed(ImGuiKey_S, false)) actions.requestSaveAsDialog = true;

        if (ImGui::IsKeyPressed(ImGuiKey_F5, false)) {
            if (m_session.GetPlayMode() == EditorPlayMode::Edit) {
                actions.requestPlay = true;
            } else {
                actions.requestStop = true;
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F6, false) && m_session.IsPlayingOrPaused()) {
            actions.requestPause = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F10, false) && m_session.IsPlayingOrPaused()) {
            actions.requestStep = true;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F3, false)) {
            m_prefs.showPhysicsDebug = !m_prefs.showPhysicsDebug;
        }

        if (m_session.GetPlayMode() == EditorPlayMode::Edit && !io.MouseDown[ImGuiMouseButton_Right]) {
            if (ImGui::IsKeyPressed(ImGuiKey_W, false)) m_gizmoOp = GizmoOperation::Translate;
            if (ImGui::IsKeyPressed(ImGuiKey_E, false)) m_gizmoOp = GizmoOperation::Rotate;
            if (ImGui::IsKeyPressed(ImGuiKey_R, false)) m_gizmoOp = GizmoOperation::Scale;
            if (ImGui::IsKeyPressed(ImGuiKey_F, false)) actions.requestFocusSelected = true;

            const Entity sel = m_session.GetSelectedEntity();
            if (sel != NullEntity && m_world.IsValid(sel)) {
                if (ctrl && ImGui::IsKeyPressed(ImGuiKey_D, false)) {
                    m_session.DuplicateEntity(m_world, sel);
                    actions.sceneMutated = true;
                }
                if (ImGui::IsKeyPressed(ImGuiKey_Delete, false)) {
                    m_session.DeleteEntity(m_world, sel);
                    actions.sceneMutated = true;
                }
            }
        }

        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            if (m_session.IsPlayingOrPaused()) {
                actions.requestStop = true;
            } else {
                m_session.SetSelectedEntity(NullEntity);
            }
        }
    }

    void ProcessUIActions(const EditorUIActions& actions) {
        const SceneAssetContext assetCtx = BuildAssetContext();
        std::string err;

        if (actions.sceneMutated) {
            m_sceneMutatedThisFrame = true;
        }

        if (actions.requestQuit) {
            RequestQuit();
        }

        if (actions.requestNewScene) {
            m_session.NewScene(m_world, assetCtx);
            ResetScenePlayback();
            m_render.SetClearColor(m_session.GetMetadata().clearColor);
            SyncPlayBindingsFromWorld();
            SetSimulationPaused(true);
            m_sceneMutatedThisFrame = true;
            SetStatus("Created new scene", false);
        }

        if (actions.requestOpenDialog) {
            m_panelState.fileModalSaveMode = false;
            m_panelState.showFileModal = true;
        }

        if (actions.requestSaveScene) {
            if (m_session.GetCurrentScenePath().empty()) {
                m_panelState.fileModalSaveMode = true;
                m_panelState.showFileModal = true;
            } else if (m_session.SaveScene("", m_world, assetCtx, &err)) {
                SetStatus("Saved " + VirtualPathFilename(m_session.GetCurrentScenePath()), false);
            } else {
                SetStatus(err, true);
            }
        }

        if (actions.requestSaveAsDialog) {
            m_panelState.fileModalSaveMode = true;
            if (!m_session.GetCurrentScenePath().empty()) {
                m_panelState.fileModalUseUserRoot = m_session.GetCurrentScenePath().starts_with("user://");
                std::snprintf(m_panelState.fileModalNameBuf, sizeof(m_panelState.fileModalNameBuf), "%s",
                              VirtualPathFilename(m_session.GetCurrentScenePath()).c_str());
            }
            m_panelState.showFileModal = true;
        }

        if (actions.requestProjectSettingsDialog) {
            m_panelState.showProjectSettingsModal = true;
        }

        if (actions.applyProjectManifest) {
            ApplyProjectManifest(actions.updatedProjectManifest);
            if (!IsHeadless()) {
                const std::string editorTitle = m_projectManifest.name.empty()
                    ? std::string("Tungsten Editor")
                    : ("Tungsten Editor - " + m_projectManifest.name);
                m_window.SetTitle(editorTitle);
            }
            if (actions.saveProjectManifest) {
                if (SaveProjectManifest(&err)) {
                    SetStatus("Saved project settings", false);
                } else {
                    SetStatus(err, true);
                }
            } else {
                SetStatus("Applied project settings", false);
            }
        }

        if (!actions.openScenePath.empty()) {
            if (m_session.OpenScene(actions.openScenePath, m_world, assetCtx, &err)) {
                ResetScenePlayback();
                m_render.SetClearColor(m_session.GetMetadata().clearColor);
                SyncPlayBindingsFromWorld();
                SetSimulationPaused(true);
                m_sceneMutatedThisFrame = true;
                SetStatus("Opened " + VirtualPathFilename(actions.openScenePath), false);
            } else {
                SetStatus(err, true);
            }
        }

        if (!actions.saveScenePath.empty()) {
            if (m_session.SaveScene(actions.saveScenePath, m_world, assetCtx, &err)) {
                SetStatus("Saved " + VirtualPathFilename(actions.saveScenePath), false);
            } else {
                SetStatus(err, true);
            }
        }

        if (actions.requestPlay) {
            if (m_session.EnterPlayMode(m_world, assetCtx)) {
                ResetScenePlayback();
                SyncPlayBindingsFromWorld();
                SetSimulationPaused(false);
                m_sceneMutatedThisFrame = true;
                SetStatus("Play mode active", false);
            }
        }

        if (actions.requestPause) {
            if (m_session.TogglePausePlayMode(&m_audio)) {
                SetSimulationPaused(m_session.IsPaused());
                SetStatus(m_session.IsPaused() ? "Simulation paused" : "Simulation resumed", false);
            }
        }

        if (actions.requestStep) {
            if (m_session.GetPlayMode() == EditorPlayMode::Playing) {
                m_session.TogglePausePlayMode(&m_audio);
                SetSimulationPaused(true);
            }
            if (m_session.GetPlayMode() == EditorPlayMode::Paused) {
                RequestSingleFixedStep();
                SetStatus("Stepped 1 fixed tick", false);
            }
        }

        if (actions.requestStop) {
            if (m_session.StopPlayMode(m_world, assetCtx)) {
                ResetScenePlayback();
                m_render.SetClearColor(m_session.GetMetadata().clearColor);
                SyncPlayBindingsFromWorld();
                SetSimulationPaused(true);
                m_sceneMutatedThisFrame = true;
                SetStatus("Stopped Play mode (scene restored)", false);
            }
        }

        if (actions.requestReloadAll) {
            const size_t count = m_hotReloader.ForceReloadAll();
            SetStatus("Reloaded " + std::to_string(count) + " watched assets", false);
            m_sceneMutatedThisFrame = true;
        }

        if (!actions.reloadFilePath.empty()) {
            if (m_hotReloader.ForceReloadFile(actions.reloadFilePath, &err)) {
                SetStatus("Reloaded " + VirtualPathFilename(actions.reloadFilePath), false);
                m_sceneMutatedThisFrame = true;
            } else {
                SetStatus(err, true);
            }
        }

        if (actions.requestFocusSelected) {
            const Entity sel = m_session.GetSelectedEntity();
            if (sel != NullEntity && m_world.IsValid(sel)) {
                if (const auto* tc = m_world.TryGetComponent<TransformComponent>(sel)) {
                    const float radius = std::max({tc->scale.x, tc->scale.y, tc->scale.z, 1.0f});
                    m_editorCamera.FocusOn(ExtractPosition(tc->worldMatrix), radius);
                }
            }
        }

        if (!actions.spawnGltfPath.empty()) {
            m_session.CreateGltfEntity(m_world, assetCtx, actions.spawnGltfPath, Vec3{0.0f, 1.0f, 0.0f});
            m_hotReloader.WatchFile(actions.spawnGltfPath, HotReloadAssetType::GltfModel);
            m_sceneMutatedThisFrame = true;
            SetStatus("Spawned " + VirtualPathFilename(actions.spawnGltfPath), false);
        }

        if (!actions.previewAudioPath.empty()) {
            auto clip = m_audio.LoadClip(actions.previewAudioPath);
            if (clip.IsValid()) {
                m_audio.PlayOneShot2D(clip, 0.8f);
                m_hotReloader.WatchFile(actions.previewAudioPath, HotReloadAssetType::AudioClip);
                SetStatus("Previewing " + clip->name, false);
            }
        }

        if (!actions.applyMaterialPath.empty()) {
            const Entity sel = m_session.GetSelectedEntity();
            if (sel != NullEntity && m_world.HasComponent<MeshComponent>(sel)) {
                const std::string ext = VirtualPathExtension(actions.applyMaterialPath);
                std::string key = VirtualPathFilename(actions.applyMaterialPath);
                key.resize(key.size() - ext.size());
                AssetHandle<MaterialAsset> mat;
                if (ext == ".mat") {
                    mat = m_materials.LoadFromMatFile(key, actions.applyMaterialPath, true, &err);
                } else {
                    mat = m_materials.LoadPrecompiled(key, actions.applyMaterialPath, true);
                }
                if (mat.IsValid()) {
                    m_world.GetComponent<MeshComponent>(sel).material = mat;
                    m_hotReloader.WatchFile(actions.applyMaterialPath, HotReloadAssetType::Material);
                    m_session.MarkDirty();
                    m_sceneMutatedThisFrame = true;
                    SetStatus("Applied material " + mat->name, false);
                } else {
                    SetStatus(err.empty() ? "Failed to load material" : err, true);
                }
            }
        }

        SetPhysicsDebugDraw(m_prefs.showPhysicsDebug);
    }

    void SetStatus(const std::string& msg, bool isError) {
        m_statusBanner = msg;
        m_statusIsError = isError;
        m_statusTimer = 4.5f;
    }

    std::string m_initialScenePath;

    ImGuiLayer m_imgui;
    EditorSession m_session;
    EditorCamera m_editorCamera;
    EditorDockLayout m_dockLayout;
    TransformGizmo m_gizmo;
    AssetHotReloader m_hotReloader;

    EditorPrefs m_prefs{};
    EditorPanelState m_panelState{};
    EditorLayoutRects m_layoutRects{};
    EditorViewportRect m_viewportRect{};

    GizmoOperation m_gizmoOp = GizmoOperation::Translate;
    GizmoSpace m_gizmoSpace = GizmoSpace::Local;

    Entity m_playCameraEntity = NullEntity;
    Entity m_playPlayerEntity = NullEntity;
    float m_lastFrameDt = 1.0f / 60.0f;
    bool m_sceneMutatedThisFrame = false;

    std::mutex m_logMutex;
    std::deque<EditorLogEntry> m_logEntries;
    std::string m_statusBanner;
    bool m_statusIsError = false;
    float m_statusTimer = 0.0f;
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
    config.title = "Tungsten Editor";
    config.width = 1600;
    config.height = 900;
    config.useManifestWindowSize = false;

    bool showHelp = false;
    std::string parseError;
    if (!ParseCommandLine(static_cast<int>(filteredArgs.size()), filteredArgs.data(), config, showHelp, parseError)) {
        std::cerr << "Argument error: " << parseError << "\n";
        PrintCommandLineUsage(argv[0]);
        std::cerr << "  --scene <path>                Open a res:// or user:// scene on startup\n";
        return 1;
    }
    if (showHelp) {
        PrintCommandLineUsage(argv[0]);
        std::cout << "  --scene <path>                Open a res:// or user:// scene on startup\n";
        return 0;
    }

    TungstenEditorApp app(std::move(scenePath));
    if (!app.Initialize(config)) {
        return 1;
    }
    return app.Run();
}
