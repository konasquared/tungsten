#include "editor/EditorDockLayout.h"

#include <imgui.h>

#include <algorithm>

namespace tungsten {

void EditorDockLayout::SetPanelSizes(float leftW, float rightW, float bottomH) {
    m_leftWidth = std::max(160.0f, leftW);
    m_rightWidth = std::max(200.0f, rightW);
    m_bottomHeight = std::max(120.0f, bottomH);
}

EditorLayoutRects EditorDockLayout::ComputeLayout(
    float displayW,
    float displayH,
    const EditorPrefs& prefs) const {
    const float w = std::max(320.0f, displayW);
    const float h = std::max(240.0f, displayH);

    EditorLayoutRects r{};
    r.menuBar = {0.0f, 0.0f, w, kMenuBarHeight, false, false};
    r.toolbar = {0.0f, kMenuBarHeight, w, kToolbarHeight, false, false};

    const float bodyTop = kMenuBarHeight + kToolbarHeight;
    const float bodyH = std::max(kMinViewportH, h - bodyTop);

    float bottomH = prefs.showBottomDock ? std::clamp(m_bottomHeight, 120.0f, std::max(120.0f, bodyH - kMinViewportH)) : 0.0f;
    const float upperH = std::max(kMinViewportH, bodyH - bottomH);

    float leftW = prefs.showHierarchy ? std::clamp(m_leftWidth, 160.0f, std::max(160.0f, w - kMinViewportW)) : 0.0f;
    float rightW = prefs.showInspector ? std::clamp(m_rightWidth, 200.0f, std::max(200.0f, w - leftW - kMinViewportW)) : 0.0f;

    // Ensure center viewport always preserves minimum size
    if (w - leftW - rightW < kMinViewportW) {
        const float excess = kMinViewportW - (w - leftW - rightW);
        if (prefs.showInspector) {
            const float cut = std::min(excess, std::max(0.0f, rightW - 140.0f));
            rightW -= cut;
        }
        if (w - leftW - rightW < kMinViewportW && prefs.showHierarchy) {
            leftW = std::max(120.0f, w - rightW - kMinViewportW);
        }
    }

    if (prefs.showHierarchy) {
        r.hierarchy = {0.0f, bodyTop, leftW, upperH, false, false};
    }
    if (prefs.showInspector) {
        r.inspector = {w - rightW, bodyTop, rightW, upperH, false, false};
    }
    if (prefs.showBottomDock) {
        r.bottomDock = {0.0f, bodyTop + upperH, w, bottomH, false, false};
    }

    r.viewport = {
        leftW,
        bodyTop,
        std::max(kMinViewportW, w - leftW - rightW),
        upperH,
        false,
        false
    };
    return r;
}

void EditorDockLayout::DrawSplitters(
    float displayW,
    float displayH,
    const EditorPrefs& prefs) {
    const EditorLayoutRects r = ComputeLayout(displayW, displayH, prefs);
    ImDrawList* bg = ImGui::GetForegroundDrawList();
    const ImU32 lineCol = IM_COL32(60, 68, 84, 200);
    const ImU32 activeCol = IM_COL32(105, 165, 255, 230);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));

    // Left vertical splitter
    if (prefs.showHierarchy) {
        const float sx = r.hierarchy.w - kSplitterThickness * 0.5f;
        ImGui::SetNextWindowPos(ImVec2(sx, r.hierarchy.y));
        ImGui::SetNextWindowSize(ImVec2(kSplitterThickness, r.hierarchy.h));
        if (ImGui::Begin("##SplitterLeft", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground)) {
            ImGui::InvisibleButton("##LeftSplitBtn", ImVec2(kSplitterThickness, r.hierarchy.h));
            const bool hovered = ImGui::IsItemHovered();
            const bool active = ImGui::IsItemActive();
            if (hovered || active) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            }
            if (active) {
                m_leftWidth = std::clamp(
                    m_leftWidth + ImGui::GetIO().MouseDelta.x,
                    160.0f,
                    std::max(160.0f, displayW - r.inspector.w - kMinViewportW));
            }
            bg->AddLine(
                ImVec2(r.hierarchy.w, r.hierarchy.y),
                ImVec2(r.hierarchy.w, r.hierarchy.y + r.hierarchy.h),
                (hovered || active) ? activeCol : lineCol,
                (hovered || active) ? 2.0f : 1.0f);
        }
        ImGui::End();
    }

    // Right vertical splitter
    if (prefs.showInspector) {
        const float sx = r.inspector.x - kSplitterThickness * 0.5f;
        ImGui::SetNextWindowPos(ImVec2(sx, r.inspector.y));
        ImGui::SetNextWindowSize(ImVec2(kSplitterThickness, r.inspector.h));
        if (ImGui::Begin("##SplitterRight", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground)) {
            ImGui::InvisibleButton("##RightSplitBtn", ImVec2(kSplitterThickness, r.inspector.h));
            const bool hovered = ImGui::IsItemHovered();
            const bool active = ImGui::IsItemActive();
            if (hovered || active) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            }
            if (active) {
                m_rightWidth = std::clamp(
                    m_rightWidth - ImGui::GetIO().MouseDelta.x,
                    200.0f,
                    std::max(200.0f, displayW - r.hierarchy.w - kMinViewportW));
            }
            bg->AddLine(
                ImVec2(r.inspector.x, r.inspector.y),
                ImVec2(r.inspector.x, r.inspector.y + r.inspector.h),
                (hovered || active) ? activeCol : lineCol,
                (hovered || active) ? 2.0f : 1.0f);
        }
        ImGui::End();
    }

    // Bottom horizontal splitter
    if (prefs.showBottomDock) {
        const float sy = r.bottomDock.y - kSplitterThickness * 0.5f;
        ImGui::SetNextWindowPos(ImVec2(0.0f, sy));
        ImGui::SetNextWindowSize(ImVec2(displayW, kSplitterThickness));
        if (ImGui::Begin("##SplitterBottom", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground)) {
            ImGui::InvisibleButton("##BottomSplitBtn", ImVec2(displayW, kSplitterThickness));
            const bool hovered = ImGui::IsItemHovered();
            const bool active = ImGui::IsItemActive();
            if (hovered || active) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
            }
            if (active) {
                const float maxBottom = std::max(120.0f, displayH - kMenuBarHeight - kToolbarHeight - kMinViewportH);
                m_bottomHeight = std::clamp(m_bottomHeight - ImGui::GetIO().MouseDelta.y, 120.0f, maxBottom);
            }
            bg->AddLine(
                ImVec2(0.0f, r.bottomDock.y),
                ImVec2(displayW, r.bottomDock.y),
                (hovered || active) ? activeCol : lineCol,
                (hovered || active) ? 2.0f : 1.0f);
        }
        ImGui::End();
    }

    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace tungsten
