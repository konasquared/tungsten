#pragma once

#include "editor/EditorState.h"
#include "engine/core/Math.h"
#include "engine/core/Types.h"

struct ImDrawList;

namespace tungsten {

class World;

class TransformGizmo {
public:
    enum class ActivePart {
        None = 0,
        AxisX,
        AxisY,
        AxisZ,
        PlaneXY,
        PlaneXZ,
        PlaneYZ,
        UniformScale
    };

    static Mat4 MakePerspectiveMatrix(float fovYDeg, float aspect, float nearPlane, float farPlane);

    static bool ProjectWorldToScreen(
        const Vec3& worldPos,
        const Mat4& view,
        const Mat4& proj,
        const EditorViewportRect& vp,
        Vec2& outScreen,
        float* outDepth = nullptr);

    static void ScreenToWorldRay(
        const Vec2& screenPos,
        const Mat4& view,
        const Mat4& proj,
        const EditorViewportRect& vp,
        Vec3& outOrigin,
        Vec3& outDir);

    static bool RayIntersectsOBB(
        const Vec3& rayOrigin,
        const Vec3& rayDir,
        const Mat4& worldMatrix,
        const Vec3& localMin,
        const Vec3& localMax,
        float& outDistance);

    static Entity PickEntity(
        const World& world,
        const Vec3& rayOrigin,
        const Vec3& rayDir);

    static float SnapValue(float value, float snapStep);

    static Vec3 ComputeAxisDragDelta(
        const Vec3& axisOrigin,
        const Vec3& axisDir,
        const Vec3& rayOriginStart,
        const Vec3& rayDirStart,
        const Vec3& rayOriginCurr,
        const Vec3& rayDirCurr,
        bool snapEnabled,
        float snapValue);

    static float ComputeRotationDragAngleRad(
        const Vec3& center,
        const Vec3& planeNormal,
        const Vec3& rayOriginStart,
        const Vec3& rayDirStart,
        const Vec3& rayOriginCurr,
        const Vec3& rayDirCurr,
        bool snapEnabled,
        float snapDeg);

    static float ComputeScaleDragFactor(
        const Vec3& axisOrigin,
        const Vec3& axisDir,
        const Vec3& rayOriginStart,
        const Vec3& rayDirStart,
        const Vec3& rayOriginCurr,
        const Vec3& rayDirCurr,
        bool snapEnabled,
        float snapStep);

    static bool ApplyWorldTransformToEntity(
        World& world,
        Entity entity,
        const Mat4& newWorldMatrix);

    bool Manipulate(
        World& world,
        Entity selected,
        const Mat4& view,
        const Mat4& proj,
        const EditorViewportRect& vp,
        GizmoOperation op,
        GizmoSpace space,
        bool snapEnabled,
        float snapValue,
        ImDrawList* drawList);

    bool IsOver() const { return m_hoveredPart != ActivePart::None || m_dragging; }
    bool IsUsing() const { return m_dragging; }

private:
    ActivePart m_hoveredPart = ActivePart::None;
    ActivePart m_activePart = ActivePart::None;
    bool m_dragging = false;

    Vec2 m_dragStartMouse{0.0f, 0.0f};
    Vec3 m_dragStartRayOrigin{0.0f, 0.0f, 0.0f};
    Vec3 m_dragStartRayDir{0.0f, 0.0f, -1.0f};

    Mat4 m_dragStartWorld{1.0f};
    Vec3 m_dragStartPos{0.0f, 0.0f, 0.0f};
    Quat m_dragStartRot = QuatIdentity();
    Vec3 m_dragStartScale{1.0f, 1.0f, 1.0f};
    Vec3 m_dragAxisDir{1.0f, 0.0f, 0.0f};
    Vec3 m_dragPlaneNormal{0.0f, 1.0f, 0.0f};
    Vec3 m_dragPlaneHitStart{0.0f, 0.0f, 0.0f};
};

} // namespace tungsten
