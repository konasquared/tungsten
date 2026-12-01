#include "editor/EditorPanels.h"

#include "engine/core/Vfs.h"
#include "engine/audio/AudioEngine.h"
#include "engine/core/HotReloader.h"
#include "engine/core/Log.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/render/EnvironmentSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"
#include "engine/render/RenderContext.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace tungsten {

namespace {

std::string ToLowerStr(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

bool ContainsCaseInsensitive(const std::string& haystack, const char* needle) {
    if (!needle || needle[0] == '\0') {
        return true;
    }
    return ToLowerStr(haystack).find(ToLowerStr(needle)) != std::string::npos;
}

bool HasSuffix(const std::string& str, const std::string& suffix) {
    const std::string ls = ToLowerStr(str);
    const std::string lsf = ToLowerStr(suffix);
    return ls.size() >= lsf.size() &&
           ls.compare(ls.size() - lsf.size(), lsf.size(), lsf) == 0;
}

enum class BrowserAssetKind {
    Other = 0,
    Scene,
    Model,
    Material,
    Audio,
    Script
};

BrowserAssetKind ClassifyAsset(std::string_view path) {
    const std::string fn = VirtualPathFilename(path);
    const std::string ext = ToLowerStr(VirtualPathExtension(path));
    if (HasSuffix(fn, ".tungsten.json")) {
        return BrowserAssetKind::Other;
    }
    if (HasSuffix(fn, ".scene.json") || ext == ".json") {
        return BrowserAssetKind::Scene;
    }
    if (ext == ".glb" || ext == ".gltf") {
        return BrowserAssetKind::Model;
    }
    if (ext == ".mat" || ext == ".filamat") {
        return BrowserAssetKind::Material;
    }
    if (ext == ".wav" || ext == ".ogg" || ext == ".mp3" || ext == ".flac") {
        return BrowserAssetKind::Audio;
    }
    if (ext == ".luau" || ext == ".lua") {
        return BrowserAssetKind::Script;
    }
    return BrowserAssetKind::Other;
}

const char* KindBadge(BrowserAssetKind kind) {
    switch (kind) {
    case BrowserAssetKind::Scene: return "[SCN]";
    case BrowserAssetKind::Model: return "[GLTF]";
    case BrowserAssetKind::Material: return "[MAT]";
    case BrowserAssetKind::Audio: return "[AUD]";
    case BrowserAssetKind::Script: return "[LUAU]";
    case BrowserAssetKind::Other: return "[FILE]";
    }
    return "[FILE]";
}

void DrawEntityTreeNode(
    World& world,
    EditorSession& session,
    Entity entity,
    const char* filter,
    EditorUIActions& actions) {
    if (!world.IsValid(entity)) {
        return;
    }

    const auto* tag = world.TryGetComponent<TagComponent>(entity);
    const std::string label = (tag && !tag->name.empty()) ? tag->name : "Entity";
    const std::vector<Entity> children = world.GetChildren(entity);

    const bool matchesFilter = ContainsCaseInsensitive(label, filter);
    bool anyChildMatches = false;
    if (!matchesFilter && filter && filter[0] != '\0') {
        for (Entity c : children) {
            const auto* ctag = world.TryGetComponent<TagComponent>(c);
            if (ctag && ContainsCaseInsensitive(ctag->name, filter)) {
                anyChildMatches = true;
                break;
            }
        }
        if (!anyChildMatches) {
            return;
        }
    }

    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
    if (children.empty()) {
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }
    if (session.GetSelectedEntity() == entity) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }

    std::string nodeId = label + "##ent_" + std::to_string(static_cast<uint32_t>(entt::to_integral(entity)));
    const bool open = ImGui::TreeNodeEx(nodeId.c_str(), flags);

    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        session.SetSelectedEntity(entity);
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        session.SetSelectedEntity(entity);
        actions.requestFocusSelected = true;
    }

    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
        const uint32_t rawId = static_cast<uint32_t>(entt::to_integral(entity));
        ImGui::SetDragDropPayload("TUNGSTEN_ENTITY", &rawId, sizeof(rawId));
        ImGui::Text("Move %s", label.c_str());
        ImGui::EndDragDropSource();
    }

    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("TUNGSTEN_ENTITY")) {
            const uint32_t droppedRaw = *static_cast<const uint32_t*>(payload->Data);
            const Entity dropped = static_cast<Entity>(droppedRaw);
            if (dropped != entity && world.IsValid(dropped) && !world.IsDescendantOf(entity, dropped)) {
                world.SetParent(dropped, entity);
                TransformSystem::UpdateWorldTransforms(world);
                TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
                session.MarkDirty();
                actions.sceneMutated = true;
            }
        }
        ImGui::EndDragDropTarget();
    }

    if (ImGui::BeginPopupContextItem()) {
        if (ImGui::MenuItem("Create Child Empty")) {
            session.CreateEmptyEntity(world, "ChildEntity", entity);
            actions.sceneMutated = true;
        }
        if (world.GetParent(entity) != NullEntity && ImGui::MenuItem("Unparent")) {
            world.DetachFromParent(entity);
            TransformSystem::UpdateWorldTransforms(world);
            TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
            session.MarkDirty();
            actions.sceneMutated = true;
        }
        if (ImGui::MenuItem("Duplicate")) {
            session.DuplicateEntity(world, entity);
            actions.sceneMutated = true;
        }
        if (ImGui::MenuItem("Delete")) {
            session.DeleteEntity(world, entity);
            actions.sceneMutated = true;
        }
        ImGui::EndPopup();
    }

    if (!children.empty() && open) {
        for (Entity c : children) {
            DrawEntityTreeNode(world, session, c, filter, actions);
        }
        ImGui::TreePop();
    }
}

void DrawAddEntityMenuItems(
    EditorPanelContext& ctx,
    EditorUIActions& actions) {
    World& world = *ctx.world;
    EditorSession& session = *ctx.session;

    if (ImGui::MenuItem("Empty Entity")) {
        session.CreateEmptyEntity(world, "EmptyEntity");
        actions.sceneMutated = true;
    }
    if (ImGui::MenuItem("Box (Mesh + Physics)")) {
        session.CreatePrimitiveEntity(world, ctx.assetCtx, "Box", PrimitiveMeshType::Box, true);
        actions.sceneMutated = true;
    }
    if (ImGui::MenuItem("Sphere (Mesh + Physics)")) {
        session.CreatePrimitiveEntity(world, ctx.assetCtx, "Sphere", PrimitiveMeshType::Sphere, true);
        actions.sceneMutated = true;
    }
    if (ImGui::MenuItem("Cylinder (Mesh + Physics)")) {
        session.CreatePrimitiveEntity(world, ctx.assetCtx, "Cylinder", PrimitiveMeshType::Cylinder, true);
        actions.sceneMutated = true;
    }
    if (ImGui::MenuItem("Plane (Floor)")) {
        session.CreatePrimitiveEntity(world, ctx.assetCtx, "Plane", PrimitiveMeshType::Plane, true);
        actions.sceneMutated = true;
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Directional Light")) {
        session.CreateLightEntity(world, LightType::Directional);
        actions.sceneMutated = true;
    }
    if (ImGui::MenuItem("Point Light")) {
        session.CreateLightEntity(world, LightType::Point);
        actions.sceneMutated = true;
    }
    if (ImGui::MenuItem("Spot Light")) {
        session.CreateLightEntity(world, LightType::Spot);
        actions.sceneMutated = true;
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Camera")) {
        session.CreateCameraEntity(world);
        actions.sceneMutated = true;
    }
    if (ImGui::MenuItem("Player Character")) {
        session.CreatePlayerEntity(world, ctx.assetCtx);
        actions.sceneMutated = true;
    }
}

} // namespace

void EditorPanels::DrawMenuBar(
    EditorPanelContext& ctx,
    EditorPanelState& state,
    EditorUIActions& actions) {
    if (!ImGui::BeginMainMenuBar()) {
        return;
    }

    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("New Scene", "Ctrl+N")) {
            actions.requestNewScene = true;
        }
        if (ImGui::MenuItem("Open Scene...", "Ctrl+O")) {
            actions.requestOpenDialog = true;
        }
        if (ImGui::MenuItem("Save", "Ctrl+S")) {
            actions.requestSaveScene = true;
        }
        if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S")) {
            actions.requestSaveAsDialog = true;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Project Settings...")) {
            actions.requestProjectSettingsDialog = true;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", "Alt+F4")) {
            actions.requestQuit = true;
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Edit")) {
        const Entity sel = ctx.session->GetSelectedEntity();
        const bool hasSel = (sel != NullEntity && ctx.world->IsValid(sel));
        if (ImGui::MenuItem("Duplicate Selected", "Ctrl+D", false, hasSel)) {
            ctx.session->DuplicateEntity(*ctx.world, sel);
            actions.sceneMutated = true;
        }
        if (ImGui::MenuItem("Delete Selected", "Del", false, hasSel)) {
            ctx.session->DeleteEntity(*ctx.world, sel);
            actions.sceneMutated = true;
        }
        if (ImGui::MenuItem("Focus Selected", "F", false, hasSel)) {
            actions.requestFocusSelected = true;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Deselect", "Esc", false, hasSel)) {
            ctx.session->SetSelectedEntity(NullEntity);
        }
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Entity")) {
        DrawAddEntityMenuItems(ctx, actions);
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("View")) {
        ImGui::MenuItem("Scene Hierarchy", nullptr, &ctx.prefs->showHierarchy);
        ImGui::MenuItem("Inspector", nullptr, &ctx.prefs->showInspector);
        ImGui::MenuItem("Asset Browser & Console", nullptr, &ctx.prefs->showBottomDock);
        ImGui::Separator();
        ImGui::MenuItem("Viewport Grid", nullptr, &ctx.prefs->showGrid);
        ImGui::MenuItem("Physics Debug Wireframe", "F3", &ctx.prefs->showPhysicsDebug);
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Assets")) {
        if (ImGui::MenuItem("Reload All Watched Assets")) {
            actions.requestReloadAll = true;
        }
        if (ctx.hotReloader) {
            bool autoReload = ctx.hotReloader->IsEnabled();
            if (ImGui::MenuItem("Auto Hot-Reload", nullptr, &autoReload)) {
                ctx.hotReloader->SetEnabled(autoReload);
            }
        }
        if (ImGui::MenuItem("Open Console Tab")) {
            ctx.prefs->showBottomDock = true;
            state.bottomTab = 1;
        }
        ImGui::EndMenu();
    }

    ImGui::EndMainMenuBar();
}

void EditorPanels::DrawToolbar(
    EditorPanelContext& ctx,
    const EditorLayoutRects& layout,
    EditorUIActions& actions) {
    ImGui::SetNextWindowPos(ImVec2(layout.toolbar.x, layout.toolbar.y));
    ImGui::SetNextWindowSize(ImVec2(layout.toolbar.w, layout.toolbar.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 5.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;

    if (ImGui::Begin("##EditorToolbar", nullptr, flags)) {
        // Gizmo operation buttons
        auto gizmoBtn = [&](const char* label, GizmoOperation op) {
            const bool active = (*ctx.gizmoOp == op);
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.55f, 0.85f, 1.0f));
            }
            if (ImGui::Button(label)) {
                *ctx.gizmoOp = op;
            }
            if (active) {
                ImGui::PopStyleColor();
            }
        };

        gizmoBtn("Move (W)", GizmoOperation::Translate);
        ImGui::SameLine();
        gizmoBtn("Rotate (E)", GizmoOperation::Rotate);
        ImGui::SameLine();
        gizmoBtn("Scale (R)", GizmoOperation::Scale);
        ImGui::SameLine();

        const char* spaceLabel = (*ctx.gizmoSpace == GizmoSpace::Local) ? "Local" : "World";
        if (ImGui::Button(spaceLabel)) {
            *ctx.gizmoSpace = (*ctx.gizmoSpace == GizmoSpace::Local) ? GizmoSpace::World : GizmoSpace::Local;
        }
        ImGui::SameLine();
        ImGui::Checkbox("Snap", &ctx.prefs->snapEnabled);
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();

        // Play / Pause / Step / Stop transport
        const EditorPlayMode mode = ctx.session->GetPlayMode();
        if (mode == EditorPlayMode::Edit) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.30f, 1.0f));
            if (ImGui::Button("Play (F5)")) {
                actions.requestPlay = true;
            }
            ImGui::PopStyleColor();
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.24f, 0.24f, 1.0f));
            if (ImGui::Button("Stop (F5)")) {
                actions.requestStop = true;
            }
            ImGui::PopStyleColor();

            ImGui::SameLine();
            const bool paused = (mode == EditorPlayMode::Paused);
            if (paused) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.55f, 0.18f, 1.0f));
            }
            if (ImGui::Button(paused ? "Resume (F6)" : "Pause (F6)")) {
                actions.requestPause = true;
            }
            if (paused) {
                ImGui::PopStyleColor();
            }

            ImGui::SameLine();
            if (ImGui::Button("Step (F10)")) {
                actions.requestStep = true;
            }
        }

        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::SameLine();
        ImGui::Checkbox("Grid", &ctx.prefs->showGrid);
        ImGui::SameLine();
        ImGui::Checkbox("Physics Wire", &ctx.prefs->showPhysicsDebug);

        if (!ctx.statusBanner.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(
                ctx.statusIsError ? ImVec4(1.0f, 0.45f, 0.45f, 1.0f) : ImVec4(0.55f, 0.92f, 0.65f, 1.0f),
                "  %s",
                ctx.statusBanner.c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
}

void EditorPanels::DrawHierarchyPanel(
    EditorPanelContext& ctx,
    EditorPanelState& state,
    const EditorLayoutRects& layout,
    EditorUIActions& actions) {
    if (!ctx.prefs->showHierarchy) {
        return;
    }

    ImGui::SetNextWindowPos(ImVec2(layout.hierarchy.x, layout.hierarchy.y));
    ImGui::SetNextWindowSize(ImVec2(layout.hierarchy.w, layout.hierarchy.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;

    if (ImGui::Begin("Scene Hierarchy", nullptr, flags)) {
        if (ImGui::Button("+ Add")) {
            ImGui::OpenPopup("AddEntityPopup");
        }
        if (ImGui::BeginPopup("AddEntityPopup")) {
            DrawAddEntityMenuItems(ctx, actions);
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##HierFilter", "Search entities...", state.hierarchyFilter, sizeof(state.hierarchyFilter));

        ImGui::Separator();

        // Root-level unparent drop area
        ImGui::BeginChild("##HierarchyTree", ImVec2(0, 0), false);
        std::vector<Entity> roots;
        auto view = ctx.world->Registry().view<const TransformComponent>();
        for (Entity e : view) {
            if (ctx.world->GetParent(e) == NullEntity) {
                roots.push_back(e);
            }
        }
        std::reverse(roots.begin(), roots.end());

        for (Entity r : roots) {
            DrawEntityTreeNode(*ctx.world, *ctx.session, r, state.hierarchyFilter, actions);
        }

        // Invisible space at bottom to allow unparenting by dropping onto empty area
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        if (avail.y > 24.0f) {
            ImGui::Dummy(ImVec2(std::max(1.0f, avail.x), avail.y));
            if (ImGui::BeginDragDropTarget()) {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("TUNGSTEN_ENTITY")) {
                    const uint32_t droppedRaw = *static_cast<const uint32_t*>(payload->Data);
                    const Entity dropped = static_cast<Entity>(droppedRaw);
                    if (ctx.world->IsValid(dropped)) {
                        ctx.world->DetachFromParent(dropped);
                        TransformSystem::UpdateWorldTransforms(*ctx.world);
                        TransformSystem::UpdateInterpolatedWorldTransforms(*ctx.world, 1.0f);
                        ctx.session->MarkDirty();
                        actions.sceneMutated = true;
                    }
                }
                ImGui::EndDragDropTarget();
            }
        }
        ImGui::EndChild();
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void EditorPanels::DrawInspectorPanel(
    EditorPanelContext& ctx,
    EditorPanelState& state,
    const EditorLayoutRects& layout,
    EditorUIActions& actions) {
    if (!ctx.prefs->showInspector) {
        return;
    }

    ImGui::SetNextWindowPos(ImVec2(layout.inspector.x, layout.inspector.y));
    ImGui::SetNextWindowSize(ImVec2(layout.inspector.w, layout.inspector.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;

    if (ImGui::Begin("Inspector", nullptr, flags)) {
        const Entity sel = ctx.session->GetSelectedEntity();
        World& world = *ctx.world;

        if (sel == NullEntity || !world.IsValid(sel)) {
            SceneMetadata& meta = ctx.session->GetMetadata();
            ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.0f, 1.0f), "Scene Settings");
            ImGui::Separator();

            char sceneName[128]{};
            std::snprintf(sceneName, sizeof(sceneName), "%s", meta.name.c_str());
            if (ImGui::InputText("Scene Name", sceneName, sizeof(sceneName))) {
                meta.name = sceneName;
                ctx.session->MarkDirty();
            }

            char iblBuf[256]{};
            std::snprintf(iblBuf, sizeof(iblBuf), "%s", meta.iblDirectory.c_str());
            if (ImGui::InputText("IBL Directory", iblBuf, sizeof(iblBuf))) {
                meta.iblDirectory = iblBuf;
                ctx.session->MarkDirty();
            }
            if (ImGui::DragFloat("Indirect Intensity", &meta.indirectIntensity, 250.0f, 0.0f, 200000.0f)) {
                if (ctx.assetCtx.env) {
                    ctx.assetCtx.env->SetIndirectIntensity(meta.indirectIntensity);
                }
                ctx.session->MarkDirty();
            }
            if (ImGui::ColorEdit4("Clear Color", &meta.clearColor.x)) {
                if (ctx.render) {
                    ctx.render->SetClearColor(meta.clearColor);
                }
                ctx.session->MarkDirty();
            }
            if (ImGui::DragFloat3("Gravity", &meta.gravity.x, 0.1f, -50.0f, 50.0f)) {
                if (ctx.assetCtx.physics) {
                    ctx.assetCtx.physics->SetGravity(meta.gravity);
                }
                ctx.session->MarkDirty();
            }

            ImGui::Separator();
            ImGui::Text("Entities: %zu", world.EntityCount());
            if (ctx.assetCtx.physics) {
                ImGui::Text("Physics Bodies: %zu (Active: %zu)",
                            ctx.assetCtx.physics->GetBodyCount(),
                            ctx.assetCtx.physics->GetActiveBodyCount());
            }
            if (ctx.frameStats) {
                ImGui::Text("Frame: %.1f FPS (%.2f ms)",
                            ctx.frameStats->GetFps(),
                            ctx.frameStats->GetAverageFrameMs());
            }
            ImGui::End();
            ImGui::PopStyleVar();
            return;
        }

        // Tag / Name
        if (auto* tag = world.TryGetComponent<TagComponent>(sel)) {
            char nameBuf[128]{};
            std::snprintf(nameBuf, sizeof(nameBuf), "%s", tag->name.c_str());
            if (ImGui::InputText("Name", nameBuf, sizeof(nameBuf))) {
                tag->name = nameBuf;
                ctx.session->MarkDirty();
            }
        }

        const Entity parent = world.GetParent(sel);
        if (parent != NullEntity && world.IsValid(parent)) {
            const auto* pTag = world.TryGetComponent<TagComponent>(parent);
            ImGui::Text("Parent: %s", pTag ? pTag->name.c_str() : "Entity");
            ImGui::SameLine();
            if (ImGui::SmallButton("Unparent")) {
                world.DetachFromParent(sel);
                TransformSystem::UpdateWorldTransforms(world);
                TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        // TransformComponent
        if (auto* tc = world.TryGetComponent<TransformComponent>(sel)) {
            if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
                bool changed = false;
                Vec3 pos = tc->position;
                if (ImGui::DragFloat3("Position", &pos.x, 0.05f)) {
                    changed = true;
                }

                // Sync cached Euler angles when entity or external quaternion changed
                const float qDot = std::abs(Dot(Normalize(state.cachedEulerQuat), Normalize(tc->rotation)));
                if (state.cachedEulerEntity != sel || qDot < 0.9995f) {
                    state.cachedEulerEntity = sel;
                    state.cachedEulerQuat = tc->rotation;
                    state.cachedEulerDeg = QuatToEulerDeg(tc->rotation);
                }
                Vec3 euler = state.cachedEulerDeg;
                Quat rot = tc->rotation;
                if (ImGui::DragFloat3("Rotation", &euler.x, 0.5f)) {
                    state.cachedEulerDeg = euler;
                    rot = QuatFromEulerDeg(euler);
                    state.cachedEulerQuat = rot;
                    changed = true;
                }

                Vec3 scl = tc->scale;
                if (ImGui::DragFloat3("Scale", &scl.x, 0.02f, 0.01f, 200.0f)) {
                    scl = VecMax(scl, Vec3{0.01f, 0.01f, 0.01f});
                    changed = true;
                }
                ImGui::Checkbox("Interpolate", &tc->interpolate);

                if (changed) {
                    tc->Teleport(pos, rot, scl);
                    TransformSystem::UpdateWorldTransforms(world);
                    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
            }
        }

        // MeshComponent
        if (auto* mc = world.TryGetComponent<MeshComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Mesh Renderer", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Visible##Mesh", &mc->visible);
                ImGui::Checkbox("Cast Shadows##Mesh", &mc->castShadows);
                ImGui::Checkbox("Receive Shadows##Mesh", &mc->receiveShadows);

                if (ctx.assetCtx.materials) {
                    const std::string curMatName = mc->material.IsValid() ? mc->material->name : "<None>";
                    if (ImGui::BeginCombo("Material", curMatName.c_str())) {
                        for (const auto& matHandle : ctx.assetCtx.materials->GetAllMaterials()) {
                            if (!matHandle.IsValid()) continue;
                            const bool isSelected = (mc->material == matHandle);
                            if (ImGui::Selectable(matHandle->name.c_str(), isSelected)) {
                                mc->material = matHandle;
                                ctx.session->MarkDirty();
                                actions.sceneMutated = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    if (ImGui::BeginDragDropTarget()) {
                        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("TUNGSTEN_ASSET_PATH")) {
                            const char* droppedPath = static_cast<const char*>(payload->Data);
                            const auto kind = ClassifyAsset(droppedPath);
                            if (kind == BrowserAssetKind::Material) {
                                actions.applyMaterialPath = droppedPath;
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }
                }

                if (ImGui::ColorEdit4("Base Color", &mc->baseColor.x)) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                if (ImGui::SliderFloat("Metallic", &mc->metallic, 0.0f, 1.0f)) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                if (ImGui::SliderFloat("Roughness", &mc->roughness, 0.045f, 1.0f)) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                if (ImGui::SliderFloat("Reflectance", &mc->reflectance, 0.0f, 1.0f)) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                if (ImGui::ColorEdit4("Emissive", &mc->emissive.x)) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
            }
            if (!keep) {
                world.RemoveComponent<MeshComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        // GltfInstanceComponent
        if (auto* gc = world.TryGetComponent<GltfInstanceComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("glTF Instance", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Text("Model: %s", gc->asset.IsValid() ? gc->asset->name.c_str() : "<None>");
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("TUNGSTEN_ASSET_PATH")) {
                        const char* droppedPath = static_cast<const char*>(payload->Data);
                        if (ClassifyAsset(droppedPath) == BrowserAssetKind::Model && ctx.assetCtx.gltf) {
                            gc->asset = ctx.assetCtx.gltf->LoadModel(droppedPath);
                            ctx.session->MarkDirty();
                            actions.sceneMutated = true;
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::Checkbox("Visible##Gltf", &gc->visible);
                ImGui::Checkbox("Cast Shadows##Gltf", &gc->castShadows);
                ImGui::Checkbox("Receive Shadows##Gltf", &gc->receiveShadows);
            }
            if (!keep) {
                world.RemoveComponent<GltfInstanceComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        if (auto* animation = world.TryGetComponent<AnimationComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Animation", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                bool changed = false;
                const auto* model = world.TryGetComponent<GltfInstanceComponent>(sel);
                const auto* asset = model ? model->asset.Get() : nullptr;
                if (ImGui::BeginCombo("Clip", animation->clip.empty() ? "Bind pose" : animation->clip.c_str())) {
                    if (ImGui::Selectable("Bind pose", animation->clip.empty())) {
                        animation->clip.clear();
                        changed = true;
                    }
                    if (asset) {
                        for (const auto& clip : asset->animationClips) {
                            if (ImGui::Selectable(clip.c_str(), animation->clip == clip)) {
                                animation->clip = clip;
                                changed = true;
                            }
                        }
                    }
                    ImGui::EndCombo();
                }
                changed |= ImGui::Checkbox("Loop##Animation", &animation->loop);
                changed |= ImGui::DragFloat("Speed##Animation", &animation->speed, 0.05f, 0.0f, 10.0f,
                                            "%.2f", ImGuiSliderFlags_AlwaysClamp);
                changed |= ImGui::DragFloat("Cross-fade (s)", &animation->blendSeconds, 0.01f, 0.0f, 10.0f,
                                            "%.2f", ImGuiSliderFlags_AlwaysClamp);
                if (changed) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
            }
            if (!keep) {
                world.RemoveComponent<AnimationComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        if (auto* script = world.TryGetComponent<ScriptComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Script", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                char path[512]{};
                std::snprintf(path, sizeof(path), "%s", script->path.c_str());
                bool changed = ImGui::InputTextWithHint("Path##Script", "res://scripts/example.luau", path, sizeof(path));
                if (changed) {
                    script->path = path;
                }
                if (ImGui::BeginDragDropTarget()) {
                    if (const auto* payload = ImGui::AcceptDragDropPayload("TUNGSTEN_ASSET_PATH")) {
                        const char* droppedPath = static_cast<const char*>(payload->Data);
                        if (ClassifyAsset(droppedPath) == BrowserAssetKind::Script) {
                            script->path = droppedPath;
                            changed = true;
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                changed |= ImGui::Checkbox("Enabled##Script", &script->enabled);
                if (changed) {
                    ctx.session->MarkDirty();
                }
            }
            if (!keep) {
                world.RemoveComponent<ScriptComponent>(sel);
                ctx.session->MarkDirty();
            }
        }

        // LightComponent
        if (auto* lc = world.TryGetComponent<LightComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Light", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                const char* types[] = {"Directional", "Point", "Spot"};
                int typeIdx = static_cast<int>(lc->type);
                if (ImGui::Combo("Type##Light", &typeIdx, types, 3)) {
                    lc->type = static_cast<LightType>(typeIdx);
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                if (ImGui::ColorEdit3("Color##Light", &lc->color.x)) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                const char* intensityLabel =
                    (lc->type == LightType::Directional) ? "Intensity (lux)" : "Intensity (lm)";
                const float intensityMax =
                    (lc->type == LightType::Directional) ? 500000.0f : 50000000.0f;
                const float intensitySpeed =
                    (lc->type == LightType::Directional) ? 500.0f : std::max(2500.0f, lc->intensity * 0.025f);
                if (ImGui::DragFloat(intensityLabel, &lc->intensity, intensitySpeed, 0.0f, intensityMax, "%.0f")) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                if (lc->type != LightType::Directional) {
                    if (ImGui::DragFloat("Falloff Radius", &lc->falloffRadius, 0.25f, 0.5f, 200.0f)) {
                        ctx.session->MarkDirty();
                        actions.sceneMutated = true;
                    }
                }
                if (lc->type == LightType::Spot) {
                    ImGui::SliderFloat("Inner Cone (rad)", &lc->innerConeRad, 0.05f, 1.4f);
                    ImGui::SliderFloat("Outer Cone (rad)", &lc->outerConeRad, 0.05f, 1.5f);
                }
                if (ImGui::Checkbox("Cast Shadows##Light", &lc->castShadows)) {
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
            }
            if (!keep) {
                world.RemoveComponent<LightComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        // CameraComponent
        if (auto* cc = world.TryGetComponent<CameraComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Camera", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                const char* modes[] = {"ThirdPersonFollow", "Fly", "Orbit"};
                int modeIdx = static_cast<int>(cc->mode);
                if (ImGui::Combo("Mode##Cam", &modeIdx, modes, 3)) {
                    cc->mode = static_cast<CameraMode>(modeIdx);
                    ctx.session->MarkDirty();
                }
                ImGui::DragFloat("FOV Y (deg)", &cc->fovYDeg, 0.5f, 20.0f, 120.0f);
                ImGui::DragFloat("Near Plane", &cc->nearPlane, 0.01f, 0.01f, 10.0f);
                ImGui::DragFloat("Far Plane", &cc->farPlane, 1.0f, 10.0f, 5000.0f);
                ImGui::Checkbox("Primary Camera", &cc->primary);
            }
            if (!keep) {
                world.RemoveComponent<CameraComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        // RigidBodyComponent
        if (auto* rb = world.TryGetComponent<RigidBodyComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("RigidBody", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                const char* bodyTypes[] = {"Static", "Kinematic", "Dynamic"};
                int bt = static_cast<int>(rb->type);
                if (ImGui::Combo("Body Type", &bt, bodyTypes, 3)) {
                    rb->type = static_cast<BodyType>(bt);
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                ImGui::DragFloat("Mass", &rb->mass, 0.25f, 0.01f, 5000.0f);
                ImGui::SliderFloat("Friction", &rb->friction, 0.0f, 1.0f);
                ImGui::SliderFloat("Restitution", &rb->restitution, 0.0f, 1.0f);
                ImGui::DragFloat("Gravity Factor", &rb->gravityFactor, 0.05f, 0.0f, 5.0f);
                ImGui::Checkbox("Lock Rot X", &rb->lockRotationX);
                ImGui::SameLine();
                ImGui::Checkbox("Y##LockY", &rb->lockRotationY);
                ImGui::SameLine();
                ImGui::Checkbox("Z##LockZ", &rb->lockRotationZ);
            }
            if (!keep) {
                world.RemoveComponent<RigidBodyComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        // ColliderComponent
        if (auto* col = world.TryGetComponent<ColliderComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Collider", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                const char* shapes[] = {"Box", "Sphere", "Capsule", "Cylinder"};
                int sh = static_cast<int>(col->shape);
                if (ImGui::Combo("Shape", &sh, shapes, 4)) {
                    col->shape = static_cast<ColliderShapeType>(sh);
                    ctx.session->MarkDirty();
                    actions.sceneMutated = true;
                }
                if (col->shape == ColliderShapeType::Box) {
                    ImGui::DragFloat3("Half Extents", &col->halfExtents.x, 0.05f, 0.02f, 200.0f);
                } else if (col->shape == ColliderShapeType::Sphere) {
                    ImGui::DragFloat("Radius", &col->radius, 0.05f, 0.05f, 100.0f);
                } else {
                    ImGui::DragFloat("Radius", &col->radius, 0.05f, 0.05f, 100.0f);
                    ImGui::DragFloat("Half Height", &col->halfHeight, 0.05f, 0.05f, 100.0f);
                }
                ImGui::DragFloat3("Offset", &col->offset.x, 0.05f);
                ImGui::Checkbox("Is Trigger", &col->isTrigger);
            }
            if (!keep) {
                world.RemoveComponent<ColliderComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        // CharacterControllerComponent
        if (auto* ccc = world.TryGetComponent<CharacterControllerComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Character Controller", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::DragFloat("Height", &ccc->height, 0.05f, 0.5f, 5.0f);
                ImGui::DragFloat("Radius##Char", &ccc->radius, 0.02f, 0.1f, 2.0f);
                ImGui::DragFloat("Move Speed", &ccc->moveSpeed, 0.1f, 0.5f, 30.0f);
                ImGui::DragFloat("Jump Speed", &ccc->jumpSpeed, 0.1f, 0.5f, 30.0f);
                ImGui::Text("Grounded: %s", ccc->grounded ? "YES" : "NO");
            }
            if (!keep) {
                world.RemoveComponent<CharacterControllerComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
        }

        // AudioSourceComponent
        if (auto* asc = world.TryGetComponent<AudioSourceComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Audio Source", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Text("Clip: %s", asc->clip.IsValid() ? asc->clip->name.c_str() : "<None>");
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("TUNGSTEN_ASSET_PATH")) {
                        const char* droppedPath = static_cast<const char*>(payload->Data);
                        if (ClassifyAsset(droppedPath) == BrowserAssetKind::Audio && ctx.assetCtx.audio) {
                            asc->clip = ctx.assetCtx.audio->LoadClip(droppedPath);
                            ctx.session->MarkDirty();
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::Checkbox("Spatial (3D)", &asc->spatial);
                ImGui::Checkbox("Loop", &asc->loop);
                ImGui::Checkbox("Play On Awake", &asc->playOnAwake);
                ImGui::SliderFloat("Volume", &asc->volume, 0.0f, 2.0f);
                ImGui::SliderFloat("Pitch", &asc->pitch, 0.25f, 3.0f);
                ImGui::DragFloat("Min Distance", &asc->minDistance, 0.1f, 0.1f, 50.0f);
                ImGui::DragFloat("Max Distance", &asc->maxDistance, 0.5f, 1.0f, 200.0f);

                if (ImGui::Button("Play Test")) {
                    asc->playRequested = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Stop Test")) {
                    asc->stopRequested = true;
                }
            }
            if (!keep) {
                world.RemoveComponent<AudioSourceComponent>(sel);
                ctx.session->MarkDirty();
            }
        }

        // AudioListenerComponent
        if (auto* alc = world.TryGetComponent<AudioListenerComponent>(sel)) {
            bool keep = true;
            if (ImGui::CollapsingHeader("Audio Listener", &keep, ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Checkbox("Active", &alc->active);
                ImGui::SliderFloat("Master Gain", &alc->masterGain, 0.0f, 2.0f);
            }
            if (!keep) {
                world.RemoveComponent<AudioListenerComponent>(sel);
                ctx.session->MarkDirty();
            }
        }

        ImGui::Separator();
        if (ImGui::Button("+ Add Component", ImVec2(-1.0f, 0.0f))) {
            ImGui::OpenPopup("AddComponentPopup");
        }
        if (ImGui::BeginPopup("AddComponentPopup")) {
            if (!world.HasComponent<MeshComponent>(sel) && ImGui::MenuItem("Mesh Renderer")) {
                auto& mc = world.AddComponent<MeshComponent>(sel);
                if (ctx.assetCtx.meshes) {
                    mc.mesh = ctx.assetCtx.meshes->CreateBox(Vec3{1.0f, 1.0f, 1.0f}, "UnitBox");
                }
                mc.material = ctx.assetCtx.defaultPbrMaterial;
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
            if (!world.HasComponent<GltfInstanceComponent>(sel) && ImGui::MenuItem("glTF Instance")) {
                world.AddComponent<GltfInstanceComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
            if (world.HasComponent<GltfInstanceComponent>(sel) &&
                !world.HasComponent<AnimationComponent>(sel) && ImGui::MenuItem("Animation")) {
                world.AddComponent<AnimationComponent>(sel);
                ctx.session->MarkDirty();
            }
            if (!world.HasComponent<ScriptComponent>(sel) && ImGui::MenuItem("Script")) {
                world.AddComponent<ScriptComponent>(sel);
                ctx.session->MarkDirty();
            }
            if (!world.HasComponent<LightComponent>(sel) && ImGui::MenuItem("Light")) {
                auto& lc = world.AddComponent<LightComponent>(sel);
                lc.type = LightType::Point;
                lc.intensity = 4000000.0f;
                lc.falloffRadius = 16.0f;
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
            if (!world.HasComponent<CameraComponent>(sel) && ImGui::MenuItem("Camera")) {
                world.AddComponent<CameraComponent>(sel).primary = false;
                ctx.session->MarkDirty();
            }
            if (!world.HasComponent<RigidBodyComponent>(sel) && ImGui::MenuItem("RigidBody")) {
                world.AddComponent<RigidBodyComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
            if (!world.HasComponent<ColliderComponent>(sel) && ImGui::MenuItem("Collider")) {
                world.AddComponent<ColliderComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
            if (!world.HasComponent<CharacterControllerComponent>(sel) && ImGui::MenuItem("Character Controller")) {
                world.AddComponent<CharacterControllerComponent>(sel);
                ctx.session->MarkDirty();
                actions.sceneMutated = true;
            }
            if (!world.HasComponent<AudioSourceComponent>(sel) && ImGui::MenuItem("Audio Source")) {
                world.AddComponent<AudioSourceComponent>(sel);
                ctx.session->MarkDirty();
            }
            if (!world.HasComponent<AudioListenerComponent>(sel) && ImGui::MenuItem("Audio Listener")) {
                world.AddComponent<AudioListenerComponent>(sel);
                ctx.session->MarkDirty();
            }
            ImGui::EndPopup();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void EditorPanels::DrawBottomDockPanel(
    EditorPanelContext& ctx,
    EditorPanelState& state,
    const EditorLayoutRects& layout,
    EditorUIActions& actions) {
    if (!ctx.prefs->showBottomDock) {
        return;
    }

    ImGui::SetNextWindowPos(ImVec2(layout.bottomDock.x, layout.bottomDock.y));
    ImGui::SetNextWindowSize(ImVec2(layout.bottomDock.w, layout.bottomDock.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;

    if (ImGui::Begin("Workspace Dock", nullptr, flags)) {
        if (ImGui::BeginTabBar("##BottomDockTabs")) {
            const bool assetsOpen = ImGui::BeginTabItem("Asset Browser");
            if (assetsOpen) {
                state.bottomTab = 0;
                const auto* vfs = ctx.assetCtx.vfs;
                const std::string rootDir = state.currentAssetDir.starts_with("user://") ? "user://" : "res://";
                if (state.currentAssetDir.empty()) {
                    state.currentAssetDir = rootDir;
                }

                // Navigation + filter bar
                if (ImGui::Button("Root")) {
                    state.currentAssetDir = rootDir;
                }
                ImGui::SameLine();
                if (state.currentAssetDir != rootDir) {
                    if (ImGui::Button("Up")) {
                        state.currentAssetDir = VirtualPathParent(state.currentAssetDir).value_or(rootDir);
                    }
                    ImGui::SameLine();
                }
                ImGui::Text("Dir: %s", state.currentAssetDir.c_str());
                ImGui::SameLine();
                ImGui::SetNextItemWidth(130.0f);
                const char* typeOpts[] = {"All Types", "Scenes", "Models", "Materials", "Audio", "Scripts"};
                ImGui::Combo("##AssetTypeFilter", &state.assetTypeFilter, typeOpts, IM_ARRAYSIZE(typeOpts));
                ImGui::SameLine();
                ImGui::SetNextItemWidth(180.0f);
                ImGui::InputTextWithHint("##AssetSearch", "Filter files...", state.assetFilter, sizeof(state.assetFilter));

                ImGui::Separator();

                // Left directory tree + Right file list
                ImGui::BeginChild("##AssetFolders", ImVec2(190.0f, 0.0f), true);
                for (const char* root : {"res://", "user://"}) {
                    if (ImGui::Selectable(root, state.currentAssetDir == root)) {
                        state.currentAssetDir = root;
                    }
                }
                if (vfs) {
                    for (const auto& entry : vfs->ListDir(rootDir)) {
                        if (entry.isDirectory) {
                            const std::string label = "  " + entry.name + "/";
                            if (ImGui::Selectable(label.c_str(), state.currentAssetDir == entry.virtualPath)) {
                                state.currentAssetDir = entry.virtualPath;
                            }
                        }
                    }
                }
                ImGui::EndChild();

                ImGui::SameLine();

                ImGui::BeginChild("##AssetFiles", ImVec2(0.0f, 0.0f), true);
                auto entries = vfs ? vfs->ListDir(state.currentAssetDir) : std::vector<VfsDirEntry>{};
                std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
                    if (a.isDirectory != b.isDirectory) return a.isDirectory > b.isDirectory;
                    return a.name < b.name;
                });

                for (const auto& entry : entries) {
                    const std::string& fullPath = entry.virtualPath;
                    const std::string& filename = entry.name;
                    if (!ContainsCaseInsensitive(filename, state.assetFilter)) {
                        continue;
                    }

                    if (entry.isDirectory) {
                        const std::string dirLabel = "[DIR] " + filename;
                        if (ImGui::Selectable(dirLabel.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick)) {
                            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                                state.currentAssetDir = fullPath;
                            }
                        }
                        continue;
                    }

                    const BrowserAssetKind kind = ClassifyAsset(fullPath);
                    if (state.assetTypeFilter == 1 && kind != BrowserAssetKind::Scene) continue;
                    if (state.assetTypeFilter == 2 && kind != BrowserAssetKind::Model) continue;
                    if (state.assetTypeFilter == 3 && kind != BrowserAssetKind::Material) continue;
                    if (state.assetTypeFilter == 4 && kind != BrowserAssetKind::Audio) continue;
                    if (state.assetTypeFilter == 5 && kind != BrowserAssetKind::Script) continue;

                    const std::string itemLabel = std::string(KindBadge(kind)) + " " + filename;
                    if (ImGui::Selectable(itemLabel.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick)) {
                        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                            if (kind == BrowserAssetKind::Scene) {
                                actions.openScenePath = fullPath;
                            } else if (kind == BrowserAssetKind::Model) {
                                actions.spawnGltfPath = fullPath;
                            } else if (kind == BrowserAssetKind::Audio) {
                                actions.previewAudioPath = fullPath;
                            } else if (kind == BrowserAssetKind::Material) {
                                actions.applyMaterialPath = fullPath;
                            }
                        }
                    }

                    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                        ImGui::SetDragDropPayload("TUNGSTEN_ASSET_PATH", fullPath.c_str(), fullPath.size() + 1);
                        ImGui::Text("%s", filename.c_str());
                        ImGui::EndDragDropSource();
                    }

                    if (ImGui::BeginPopupContextItem()) {
                        if (kind == BrowserAssetKind::Scene && ImGui::MenuItem("Open Scene")) {
                            actions.openScenePath = fullPath;
                        }
                        if (kind == BrowserAssetKind::Model && ImGui::MenuItem("Spawn in Scene")) {
                            actions.spawnGltfPath = fullPath;
                        }
                        if (kind == BrowserAssetKind::Audio && ImGui::MenuItem("Preview Sound")) {
                            actions.previewAudioPath = fullPath;
                        }
                        if (kind == BrowserAssetKind::Material && ImGui::MenuItem("Apply to Selected")) {
                            actions.applyMaterialPath = fullPath;
                        }
                        if (AssetHotReloader::InferAssetType(fullPath) != HotReloadAssetType::Unknown &&
                            ImGui::MenuItem("Hot-Reload Now")) {
                            actions.reloadFilePath = fullPath;
                        }
                        ImGui::EndPopup();
                    }
                }
                ImGui::EndChild();
                ImGui::EndTabItem();
            }

            const bool consoleOpen = ImGui::BeginTabItem("Console & Hot-Reload");
            if (consoleOpen) {
                state.bottomTab = 1;
                if (ImGui::Button("Reload All")) {
                    actions.requestReloadAll = true;
                }
                ImGui::SameLine();
                if (ImGui::Button("Clear Log") && ctx.logEntries) {
                    ctx.logEntries->clear();
                }
                ImGui::SameLine();
                ImGui::Checkbox("Info", &state.showLogInfo);
                ImGui::SameLine();
                ImGui::Checkbox("Warn", &state.showLogWarn);
                ImGui::SameLine();
                ImGui::Checkbox("Error", &state.showLogError);
                ImGui::SameLine();
                ImGui::Checkbox("Auto-scroll", &state.autoScrollConsole);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(160.0f);
                ImGui::InputTextWithHint("##ConsoleFilter", "Filter logs...", state.consoleFilter, sizeof(state.consoleFilter));

                ImGui::Separator();

                const float splitW = ImGui::GetContentRegionAvail().x;
                ImGui::BeginChild("##ConsoleLogScroll", ImVec2(splitW * 0.62f, 0.0f), true);
                if (ctx.logEntries) {
                    for (const auto& entry : *ctx.logEntries) {
                        if (entry.level <= LogLevel::Info && !state.showLogInfo) continue;
                        if (entry.level == LogLevel::Warn && !state.showLogWarn) continue;
                        if (entry.level == LogLevel::Error && !state.showLogError) continue;
                        if (!ContainsCaseInsensitive(entry.category, state.consoleFilter) &&
                            !ContainsCaseInsensitive(entry.message, state.consoleFilter)) {
                            continue;
                        }

                        ImVec4 col(0.86f, 0.90f, 0.94f, 1.0f);
                        if (entry.level == LogLevel::Warn) col = ImVec4(1.0f, 0.84f, 0.38f, 1.0f);
                        if (entry.level == LogLevel::Error) col = ImVec4(1.0f, 0.44f, 0.44f, 1.0f);
                        ImGui::TextColored(col, "[%6.2f] [%s] %s",
                                           entry.timestampSec,
                                           entry.category.c_str(),
                                           entry.message.c_str());
                    }
                }
                if (state.autoScrollConsole && ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
                    ImGui::SetScrollHereY(1.0f);
                }
                ImGui::EndChild();

                ImGui::SameLine();

                ImGui::BeginChild("##HotReloadHistory", ImVec2(0.0f, 0.0f), true);
                if (ctx.hotReloader) {
                    ImGui::Text("Hot-Reload Watches (%zu files)", ctx.hotReloader->GetWatchedFileCount());
                    ImGui::Separator();
                    const auto& evts = ctx.hotReloader->GetRecentEvents();
                    for (auto it = evts.rbegin(); it != evts.rend(); ++it) {
                        const ImVec4 col = it->success
                                               ? ImVec4(0.45f, 0.92f, 0.58f, 1.0f)
                                               : ImVec4(1.0f, 0.42f, 0.42f, 1.0f);
                        ImGui::TextColored(col, "[%s] %s",
                                           it->success ? "OK" : "FAIL",
                                           it->message.c_str());
                    }
                }
                ImGui::EndChild();

                ImGui::EndTabItem();
            }

            ImGui::EndTabBar();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void EditorPanels::DrawFileDialogModal(
    EditorPanelContext& ctx,
    EditorPanelState& state,
    EditorUIActions& actions) {
    if (state.showFileModal) {
        ImGui::OpenPopup("Scene File Dialog");
        state.showFileModal = false;
    }

    ImGui::SetNextWindowSize(ImVec2(480.0f, 360.0f), ImGuiCond_FirstUseEver);
    if (ImGui::BeginPopupModal("Scene File Dialog", nullptr, ImGuiWindowFlags_NoCollapse)) {
        ImGui::Text(state.fileModalSaveMode ? "Save Scene As" : "Open Scene");
        ImGui::Separator();

        ImGui::Checkbox("User scenes", &state.fileModalUseUserRoot);
        const std::string_view scenesDir = state.fileModalUseUserRoot ? "user://scenes" : "res://scenes";
        const auto submit = [&](const std::string& path) {
            if (state.fileModalSaveMode) {
                actions.saveScenePath = path;
            } else {
                actions.openScenePath = path;
            }
            ImGui::CloseCurrentPopup();
        };

        ImGui::BeginChild("##SceneFilesList", ImVec2(0.0f, 200.0f), true);
        if (ctx.assetCtx.vfs) {
            for (const auto& entry : ctx.assetCtx.vfs->ListDir(scenesDir)) {
                if (entry.isDirectory || ClassifyAsset(entry.virtualPath) != BrowserAssetKind::Scene) {
                    continue;
                }
                const auto& fn = entry.name;
                const bool selected = (fn == state.fileModalNameBuf);
                if (ImGui::Selectable(fn.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick)) {
                    std::snprintf(state.fileModalNameBuf, sizeof(state.fileModalNameBuf), "%s", fn.c_str());
                    if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                        submit(entry.virtualPath);
                    }
                }
            }
        }
        ImGui::EndChild();

        ImGui::InputText("Filename", state.fileModalNameBuf, sizeof(state.fileModalNameBuf));
        std::string fn(state.fileModalNameBuf);
        std::optional<std::string> target;
        if (!fn.empty() && fn.find_first_of("/\\:") == fn.npos && fn != "." && fn != "..") {
            if (state.fileModalSaveMode && !HasSuffix(fn, ".scene.json")) {
                fn += ".scene.json";
            }
            target = JoinVirtualPath(scenesDir, fn);
        }
        ImGui::BeginDisabled(!target);
        if (ImGui::Button(state.fileModalSaveMode ? "Save" : "Open", ImVec2(110.0f, 0.0f)) && target) {
            submit(*target);
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(110.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void EditorPanels::DrawProjectSettingsModal(
    EditorPanelContext& ctx,
    EditorPanelState& state,
    EditorUIActions& actions) {
    const char* popupId = "Project Settings";
    if (state.showProjectSettingsModal) {
        if (ctx.projectManifest) {
            state.projectSettingsDraft = *ctx.projectManifest;
        } else {
            state.projectSettingsDraft = ProjectManifest{};
        }
        std::snprintf(state.projectNameBuf, sizeof(state.projectNameBuf), "%s",
                      state.projectSettingsDraft.name.c_str());
        std::snprintf(state.projectVersionBuf, sizeof(state.projectVersionBuf), "%s",
                      state.projectSettingsDraft.version.c_str());
        std::snprintf(state.projectAuthorBuf, sizeof(state.projectAuthorBuf), "%s",
                      state.projectSettingsDraft.author.c_str());
        std::snprintf(state.projectDescBuf, sizeof(state.projectDescBuf), "%s",
                      state.projectSettingsDraft.description.c_str());
        std::snprintf(state.projectEntrySceneBuf, sizeof(state.projectEntrySceneBuf), "%s",
                      state.projectSettingsDraft.entryScene.c_str());
        ImGui::OpenPopup(popupId);
        state.showProjectSettingsModal = false;
    }

    ImGui::SetNextWindowSize(ImVec2(560.0f, 540.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::BeginPopupModal(popupId, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }

    ProjectManifest& draft = state.projectSettingsDraft;
    if (!ctx.projectManifestPath.empty()) {
        ImGui::TextDisabled("Manifest: %s", ctx.projectManifestPath.c_str());
    }

    if (ImGui::BeginTabBar("##ProjectSettingsTabs")) {
        if (ImGui::BeginTabItem("Project")) {
            ImGui::Spacing();
            if (ImGui::InputText("Name", state.projectNameBuf, sizeof(state.projectNameBuf))) {
                draft.name = state.projectNameBuf;
            }
            if (ImGui::InputText("Version", state.projectVersionBuf, sizeof(state.projectVersionBuf))) {
                draft.version = state.projectVersionBuf;
            }
            if (ImGui::InputText("Author", state.projectAuthorBuf, sizeof(state.projectAuthorBuf))) {
                draft.author = state.projectAuthorBuf;
            }
            if (ImGui::InputTextMultiline("Description", state.projectDescBuf, sizeof(state.projectDescBuf),
                                          ImVec2(0.0f, 60.0f))) {
                draft.description = state.projectDescBuf;
            }

            ImGui::Separator();
            ImGui::TextUnformatted("Startup & Runtime");
            if (ImGui::InputText("Entry Scene", state.projectEntrySceneBuf, sizeof(state.projectEntrySceneBuf))) {
                draft.entryScene = state.projectEntrySceneBuf;
            }

            if (ctx.session && !ctx.session->GetCurrentScenePath().empty()) {
                if (ImGui::Button("Use Current Scene")) {
                    draft.entryScene = ctx.session->GetCurrentScenePath();
                    std::snprintf(state.projectEntrySceneBuf, sizeof(state.projectEntrySceneBuf), "%s",
                                  draft.entryScene.c_str());
                }
            }

            if (ctx.assetCtx.vfs) {
                const auto scenes = ctx.assetCtx.vfs->ListDir("res://scenes", false);
                if (!scenes.empty()) {
                    if (ImGui::BeginCombo("Pick Scene", draft.entryScene.c_str())) {
                        for (const auto& entry : scenes) {
                            if (entry.isDirectory || !HasSuffix(entry.name, ".scene.json")) {
                                continue;
                            }
                            const bool selected = (entry.virtualPath == draft.entryScene);
                            if (ImGui::Selectable(entry.virtualPath.c_str(), selected)) {
                                draft.entryScene = entry.virtualPath;
                                std::snprintf(state.projectEntrySceneBuf, sizeof(state.projectEntrySceneBuf), "%s",
                                              draft.entryScene.c_str());
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
            }

            ImGui::Spacing();
            int winW = static_cast<int>(draft.defaultWidth);
            int winH = static_cast<int>(draft.defaultHeight);
            if (ImGui::DragInt("Default Width", &winW, 8.0f, 320, 7680)) {
                draft.defaultWidth = static_cast<uint32_t>(std::max(64, winW));
            }
            if (ImGui::DragInt("Default Height", &winH, 8.0f, 240, 4320)) {
                draft.defaultHeight = static_cast<uint32_t>(std::max(64, winH));
            }
            int tickHz = static_cast<int>(draft.fixedTickHz);
            if (ImGui::SliderInt("Fixed Tick Rate (Hz)", &tickHz, 15, 240)) {
                draft.fixedTickHz = static_cast<uint32_t>(std::clamp(tickHz, 5, 240));
            }

            ImGui::EndTabItem();
        }

        if (ImGui::BeginTabItem("Rendering")) {
            ImGui::Spacing();
            RenderSettings& rs = draft.rendering;

            ImGui::Checkbox("Post-Processing", &rs.postProcessingEnabled);

            const char* aaItems[] = {"None", "FXAA"};
            int aaIdx = (rs.antiAliasing == AntiAliasingMode::FXAA) ? 1 : 0;
            if (ImGui::Combo("Anti-Aliasing", &aaIdx, aaItems, 2)) {
                rs.antiAliasing = (aaIdx == 1) ? AntiAliasingMode::FXAA : AntiAliasingMode::None;
            }

            ImGui::Checkbox("MSAA", &rs.msaaEnabled);
            if (rs.msaaEnabled) {
                const char* msaaItems[] = {"2x", "4x", "8x"};
                int msaaIdx = (rs.msaaSampleCount <= 2) ? 0 : (rs.msaaSampleCount <= 4 ? 1 : 2);
                if (ImGui::Combo("MSAA Samples", &msaaIdx, msaaItems, 3)) {
                    rs.msaaSampleCount = (msaaIdx == 0) ? 2 : (msaaIdx == 1 ? 4 : 8);
                }
            }

            const char* ditherItems[] = {"None", "Temporal"};
            int ditherIdx = (rs.dithering == DitheringMode::Temporal) ? 1 : 0;
            if (ImGui::Combo("Dithering", &ditherIdx, ditherItems, 2)) {
                rs.dithering = (ditherIdx == 1) ? DitheringMode::Temporal : DitheringMode::None;
            }

            const char* shadowItems[] = {"PCF", "VSM", "DPCF", "PCSS"};
            int shadowIdx = static_cast<int>(rs.shadowType);
            if (ImGui::Combo("Shadow Type", &shadowIdx, shadowItems, 4)) {
                rs.shadowType = static_cast<ShadowTypeMode>(std::clamp(shadowIdx, 0, 3));
            }

            const char* tmItems[] = {"ACES", "AgX", "Filmic", "PBRNeutral", "Linear"};
            int tmIdx = static_cast<int>(rs.toneMapper);
            if (ImGui::Combo("Tone Mapper", &tmIdx, tmItems, 5)) {
                rs.toneMapper = static_cast<ToneMapperMode>(std::clamp(tmIdx, 0, 4));
            }

            const char* anisoItems[] = {"Off (1x)", "2x", "4x", "8x", "16x"};
            int anisoIdx = (rs.textureAnisotropy <= 1) ? 0
                         : (rs.textureAnisotropy <= 2) ? 1
                         : (rs.textureAnisotropy <= 4) ? 2
                         : (rs.textureAnisotropy <= 8) ? 3 : 4;
            if (ImGui::Combo("Anisotropic Filtering", &anisoIdx, anisoItems, 5)) {
                static constexpr uint8_t kAnisoValues[] = {1, 2, 4, 8, 16};
                rs.textureAnisotropy = kAnisoValues[std::clamp(anisoIdx, 0, 4)];
            }

            ImGui::Separator();
            ImGui::Checkbox("Bloom", &rs.bloomEnabled);
            if (rs.bloomEnabled) {
                ImGui::SliderFloat("Bloom Strength", &rs.bloomStrength, 0.0f, 1.0f, "%.2f");
            }

            ImGui::Checkbox("Ambient Occlusion (SSAO)", &rs.ambientOcclusionEnabled);
            if (rs.ambientOcclusionEnabled) {
                const char* aoMethodItems[] = {"SAO", "GTAO"};
                int aoMethodIdx = (rs.ambientOcclusionMethod == AmbientOcclusionMethod::GTAO) ? 1 : 0;
                if (ImGui::Combo("AO Method", &aoMethodIdx, aoMethodItems, 2)) {
                    rs.ambientOcclusionMethod = (aoMethodIdx == 1)
                        ? AmbientOcclusionMethod::GTAO
                        : AmbientOcclusionMethod::SAO;
                }

                const char* aoQualityItems[] = {"Low", "Medium", "High", "Ultra"};
                int aoQualityIdx = static_cast<int>(rs.ambientOcclusionQuality);
                if (ImGui::Combo("AO Quality", &aoQualityIdx, aoQualityItems, 4)) {
                    rs.ambientOcclusionQuality = static_cast<AmbientOcclusionQuality>(std::clamp(aoQualityIdx, 0, 3));
                }

                ImGui::SliderFloat("AO Radius (m)", &rs.ambientOcclusionRadius, 0.05f, 5.0f, "%.2f");
                ImGui::SliderFloat("AO Intensity", &rs.ambientOcclusionIntensity, 0.0f, 3.0f, "%.2f");
                ImGui::SliderFloat("AO Power", &rs.ambientOcclusionPower, 0.25f, 3.0f, "%.2f");
                ImGui::Checkbox("AO Bent Normals", &rs.ambientOcclusionBentNormals);
            }

            ImGui::Separator();
            ImGui::Checkbox("Atmospheric Fog", &rs.fogEnabled);
            if (rs.fogEnabled) {
                ImGui::SliderFloat("Fog Start (m)", &rs.fogDistance, 0.0f, 100.0f, "%.1f");
                ImGui::SliderFloat("Fog Density", &rs.fogDensity, 0.0f, 0.1f, "%.4f");
                ImGui::SliderFloat("Fog Max Opacity", &rs.fogMaximumOpacity, 0.0f, 1.0f, "%.2f");
                ImGui::SliderFloat("Fog Height Falloff", &rs.fogHeightFalloff, 0.0f, 2.0f, "%.2f");
                ImGui::Checkbox("Fog Color From IBL", &rs.fogColorFromIbl);
                ImGui::SliderFloat("Sun In-Scattering", &rs.fogInScatteringSize, 0.0f, 100.0f, "%.1f");
            }

            ImGui::Separator();
            ImGui::Checkbox("VSync", &rs.vsync);
            int maxFps = static_cast<int>(rs.maxFps);
            if (ImGui::DragInt("Max FPS (0 = auto)", &maxFps, 1.0f, 0, 1000)) {
                rs.maxFps = static_cast<uint32_t>(std::max(0, maxFps));
            }

            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

    ImGui::Separator();
    if (ImGui::Button("Apply", ImVec2(100.0f, 0.0f))) {
        actions.applyProjectManifest = true;
        actions.updatedProjectManifest = draft;
    }
    ImGui::SameLine();
    if (ImGui::Button("Save", ImVec2(100.0f, 0.0f))) {
        actions.applyProjectManifest = true;
        actions.saveProjectManifest = true;
        actions.updatedProjectManifest = draft;
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Close", ImVec2(100.0f, 0.0f))) {
        ImGui::CloseCurrentPopup();
    }

    ImGui::EndPopup();
}

void EditorPanels::DrawViewportOverlay(
    EditorPanelContext& ctx,
    EditorViewportRect& viewportRect,
    EditorUIActions& actions) {
    ImDrawList* drawList = ImGui::GetBackgroundDrawList();
    const EditorPlayMode mode = ctx.session->GetPlayMode();
    ImU32 borderCol = IM_COL32(68, 78, 96, 220);
    float borderThickness = 1.5f;
    if (mode == EditorPlayMode::Playing) {
        borderCol = IM_COL32(55, 200, 110, 240);
        borderThickness = 2.5f;
    } else if (mode == EditorPlayMode::Paused) {
        borderCol = IM_COL32(240, 185, 50, 240);
        borderThickness = 2.5f;
    }

    drawList->AddRect(
        ImVec2(viewportRect.x, viewportRect.y),
        ImVec2(viewportRect.x + viewportRect.w, viewportRect.y + viewportRect.h),
        borderCol,
        0.0f,
        0,
        borderThickness);

    // Floating compact viewport HUD badge
    ImGui::SetNextWindowPos(ImVec2(viewportRect.x + 10.0f, viewportRect.y + 10.0f));
    ImGui::SetNextWindowBgAlpha(0.62f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
    const ImGuiWindowFlags badgeFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;

    if (ImGui::Begin("##ViewportBadge", nullptr, badgeFlags)) {
        const char* modeText = (mode == EditorPlayMode::Edit)
                                   ? "EDIT"
                                   : (mode == EditorPlayMode::Playing ? "PLAYING" : "PAUSED");
        ImGui::Text("[%s] %s%s | %.0f FPS",
                    modeText,
                    ctx.session->GetMetadata().name.c_str(),
                    ctx.session->IsDirty() ? "*" : "",
                    ctx.frameStats ? ctx.frameStats->GetFps() : 0.0f);
        if (mode == EditorPlayMode::Edit) {
            ImGui::TextDisabled("RMB+WASD: Fly | Alt+LMB: Orbit | MMB: Pan | LMB: Select | F: Focus");
        } else {
            ImGui::TextDisabled("WASD: Move | Space: Jump | Esc/F5: Stop Play");
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();

    // Invisible drop target covering the viewport for spawning dragged glTF / scene assets
    ImGui::SetNextWindowPos(ImVec2(viewportRect.x, viewportRect.y));
    ImGui::SetNextWindowSize(ImVec2(viewportRect.w, viewportRect.h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("##ViewportInteractionLayer", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                         ImGuiWindowFlags_NoBringToFrontOnFocus)) {
        ImGui::InvisibleButton("##ViewportSurface", ImVec2(viewportRect.w, viewportRect.h));
        viewportRect.hovered = ImGui::IsItemHovered();
        viewportRect.focused = ImGui::IsItemActive() || viewportRect.hovered;

        if (ImGui::BeginDragDropTarget()) {
            if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("TUNGSTEN_ASSET_PATH")) {
                const char* droppedPath = static_cast<const char*>(payload->Data);
                const BrowserAssetKind kind = ClassifyAsset(droppedPath);
                if (kind == BrowserAssetKind::Model) {
                    actions.spawnGltfPath = droppedPath;
                } else if (kind == BrowserAssetKind::Scene) {
                    actions.openScenePath = droppedPath;
                } else if (kind == BrowserAssetKind::Material) {
                    actions.applyMaterialPath = droppedPath;
                }
            }
            ImGui::EndDragDropTarget();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

} // namespace tungsten
