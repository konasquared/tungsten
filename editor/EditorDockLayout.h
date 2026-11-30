#pragma once

#include "editor/EditorState.h"

#include <cstdint>

namespace tungsten {

struct EditorLayoutRects {
    EditorViewportRect menuBar;
    EditorViewportRect toolbar;
    EditorViewportRect hierarchy;
    EditorViewportRect inspector;
    EditorViewportRect bottomDock;
    EditorViewportRect viewport;
};

class EditorDockLayout {
public:
    static constexpr float kMenuBarHeight = 24.0f;
    static constexpr float kToolbarHeight = 38.0f;
    static constexpr float kSplitterThickness = 5.0f;
    static constexpr float kMinViewportW = 160.0f;
    static constexpr float kMinViewportH = 120.0f;

    EditorLayoutRects ComputeLayout(
        float displayW,
        float displayH,
        const EditorPrefs& prefs) const;

    void DrawSplitters(
        float displayW,
        float displayH,
        const EditorPrefs& prefs);

    float GetLeftWidth() const { return m_leftWidth; }
    float GetRightWidth() const { return m_rightWidth; }
    float GetBottomHeight() const { return m_bottomHeight; }

    void SetPanelSizes(float leftW, float rightW, float bottomH);

private:
    float m_leftWidth = 260.0f;
    float m_rightWidth = 330.0f;
    float m_bottomHeight = 220.0f;
};

} // namespace tungsten
