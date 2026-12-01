#pragma once

#include "editor/EditorDockLayout.h"
#include "editor/EditorSession.h"
#include "editor/EditorState.h"
#include "engine/core/ProjectManifest.h"
#include "engine/core/Time.h"
#include "engine/core/Types.h"

#include <deque>
#include <string>
#include <vector>

namespace tungsten {

class AssetHotReloader;
class AudioEngine;
class GltfLoader;
class MaterialManager;
class MeshManager;
class PhysicsWorld;
class RenderContext;
class World;

struct EditorPanelContext {
    World* world = nullptr;
    EditorSession* session = nullptr;
    SceneAssetContext assetCtx{};
    AssetHotReloader* hotReloader = nullptr;
    RenderContext* render = nullptr;
    const FrameStats* frameStats = nullptr;

    EditorPrefs* prefs = nullptr;
    GizmoOperation* gizmoOp = nullptr;
    GizmoSpace* gizmoSpace = nullptr;

    const ProjectManifest* projectManifest = nullptr;
    std::string projectManifestPath;

    std::deque<EditorLogEntry>* logEntries = nullptr;
    std::string statusBanner;
    bool statusIsError = false;
};

struct EditorPanelState {
    char hierarchyFilter[128]{};
    char assetFilter[128]{};
    char consoleFilter[128]{};

    std::string currentAssetDir;
    int assetTypeFilter = 0; // 0=All, 1=Scenes, 2=Models, 3=Materials, 4=Audio
    int bottomTab = 0;       // 0=Assets, 1=Console & Hot-Reload

    bool showLogInfo = true;
    bool showLogWarn = true;
    bool showLogError = true;
    bool autoScrollConsole = true;

    // File modal
    bool showFileModal = false;
    bool fileModalSaveMode = false;
    bool fileModalUseUserRoot = false;
    char fileModalNameBuf[256] = "untitled.scene.json";

    // Project Settings modal
    bool showProjectSettingsModal = false;
    ProjectManifest projectSettingsDraft{};
    char projectNameBuf[128]{};
    char projectVersionBuf[64]{};
    char projectAuthorBuf[128]{};
    char projectDescBuf[256]{};
    char projectEntrySceneBuf[256]{};

    // Cached Euler degrees for smooth Inspector dragging
    Entity cachedEulerEntity = NullEntity;
    Quat cachedEulerQuat = QuatIdentity();
    Vec3 cachedEulerDeg{0.0f, 0.0f, 0.0f};
};

struct EditorUIActions {
    bool requestNewScene = false;
    bool requestOpenDialog = false;
    bool requestSaveScene = false;
    bool requestSaveAsDialog = false;
    bool requestProjectSettingsDialog = false;
    bool requestQuit = false;

    bool applyProjectManifest = false;
    bool saveProjectManifest = false;
    ProjectManifest updatedProjectManifest{};

    std::string openScenePath;
    std::string saveScenePath;

    bool requestPlay = false;
    bool requestPause = false;
    bool requestStep = false;
    bool requestStop = false;

    bool requestReloadAll = false;
    std::string reloadFilePath;

    bool requestFocusSelected = false;
    std::string spawnGltfPath;
    std::string previewAudioPath;
    std::string applyMaterialPath;
    bool sceneMutated = false;
};

class EditorPanels {
public:
    static void DrawMenuBar(
        EditorPanelContext& ctx,
        EditorPanelState& state,
        EditorUIActions& actions);

    static void DrawToolbar(
        EditorPanelContext& ctx,
        const EditorLayoutRects& layout,
        EditorUIActions& actions);

    static void DrawHierarchyPanel(
        EditorPanelContext& ctx,
        EditorPanelState& state,
        const EditorLayoutRects& layout,
        EditorUIActions& actions);

    static void DrawInspectorPanel(
        EditorPanelContext& ctx,
        EditorPanelState& state,
        const EditorLayoutRects& layout,
        EditorUIActions& actions);

    static void DrawBottomDockPanel(
        EditorPanelContext& ctx,
        EditorPanelState& state,
        const EditorLayoutRects& layout,
        EditorUIActions& actions);

    static void DrawFileDialogModal(
        EditorPanelContext& ctx,
        EditorPanelState& state,
        EditorUIActions& actions);

    static void DrawProjectSettingsModal(
        EditorPanelContext& ctx,
        EditorPanelState& state,
        EditorUIActions& actions);

    static void DrawViewportOverlay(
        EditorPanelContext& ctx,
        EditorViewportRect& viewportRect,
        EditorUIActions& actions);
};

} // namespace tungsten
