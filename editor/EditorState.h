#pragma once

#include "engine/core/Log.h"

#include <string>

namespace tungsten {

enum class EditorPlayMode {
    Edit = 0,
    Playing,
    Paused
};

enum class GizmoOperation {
    Translate = 0,
    Rotate,
    Scale
};

enum class GizmoSpace {
    Local = 0,
    World
};

struct EditorViewportRect {
    float x = 0.0f;
    float y = 0.0f;
    float w = 800.0f;
    float h = 600.0f;
    bool hovered = false;
    bool focused = false;
};

struct EditorLogEntry {
    LogLevel level = LogLevel::Info;
    double timestampSec = 0.0;
    std::string category;
    std::string message;
};

struct EditorPrefs {
    bool showHierarchy = true;
    bool showInspector = true;
    bool showBottomDock = true;
    bool showGrid = true;
    bool showPhysicsDebug = false;
    bool snapEnabled = false;
    float translateSnap = 0.5f;
    float rotateSnapDeg = 15.0f;
    float scaleSnap = 0.1f;
};

} // namespace tungsten
