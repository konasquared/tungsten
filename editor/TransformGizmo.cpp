#include "editor/TransformGizmo.h"

#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MeshManager.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace tungsten {

namespace {

float DistancePointToSegment2D(const Vec2& p, const Vec2& a, const Vec2& b) {
    const Vec2 ab = b - a;
    const float len2 = Length2(ab);
    if (len2 < 1e-6f) {
        return Length(p - a);
    }
    const float t = std::clamp(Dot(p - a, ab) / len2, 0.0f, 1.0f);
    return Length(p - (a + ab * t));
}

bool ClosestParameterOnAxis(
    const Vec3& axisOrigin,
    const Vec3& axisDir,
    const Vec3& rayOrigin,
    const Vec3& rayDir,
    float& outT) {
    const Vec3 u = Normalize(axisDir);
    const Vec3 v = Normalize(rayDir);
    const Vec3 w0 = axisOrigin - rayOrigin;

    const float a = Dot(u, u);
    const float b = Dot(u, v);
    const float c = Dot(v, v);
    const float d = Dot(u, w0);
    const float e = Dot(v, w0);
    const float denom = a * c - b * b;
    if (std::abs(denom) < 1e-5f) {
        return false;
    }
    outT = (b * e - c * d) / denom;
    return true;
}

bool IntersectRayPlane(
    const Vec3& rayOrigin,
    const Vec3& rayDir,
    const Vec3& planePoint,
    const Vec3& planeNormal,
    Vec3& outHit) {
    const float denom = Dot(planeNormal, rayDir);
    if (std::abs(denom) < 1e-5f) {
        return false;
    }
    const float t = Dot(planePoint - rayOrigin, planeNormal) / denom;
    if (t < 0.0f) {
        return false;
    }
    outHit = rayOrigin + rayDir * t;
    return true;
}

bool PointInQuad2D(const Vec2& p, const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) {
    auto cross2 = [](const Vec2& u, const Vec2& v) { return u.x * v.y - u.y * v.x; };
    const float c0 = cross2(b - a, p - a);
    const float c1 = cross2(c - b, p - b);
    const float c2 = cross2(d - c, p - c);
    const float c3 = cross2(a - d, p - d);
    const bool allPos = (c0 >= 0 && c1 >= 0 && c2 >= 0 && c3 >= 0);
    const bool allNeg = (c0 <= 0 && c1 <= 0 && c2 <= 0 && c3 <= 0);
    return allPos || allNeg;
}

ImU32 PartColor(TransformGizmo::ActivePart part, bool highlighted) {
    if (highlighted) {
        return IM_COL32(255, 225, 70, 255);
    }
    switch (part) {
    case TransformGizmo::ActivePart::AxisX:
    case TransformGizmo::ActivePart::PlaneYZ:
        return IM_COL32(235, 72, 72, 255);
    case TransformGizmo::ActivePart::AxisY:
    case TransformGizmo::ActivePart::PlaneXZ:
        return IM_COL32(82, 220, 95, 255);
    case TransformGizmo::ActivePart::AxisZ:
    case TransformGizmo::ActivePart::PlaneXY:
        return IM_COL32(75, 145, 245, 255);
    case TransformGizmo::ActivePart::UniformScale:
        return IM_COL32(225, 225, 235, 255);
    case TransformGizmo::ActivePart::None:
        break;
    }
    return IM_COL32(255, 255, 255, 255);
}

ImU32 PartFillColor(TransformGizmo::ActivePart part, bool highlighted) {
    const ImU32 base = PartColor(part, highlighted);
    return (base & 0x00FFFFFFu) | (highlighted ? 0x99000000u : 0x55000000u);
}

} // namespace

Mat4 TransformGizmo::MakePerspectiveMatrix(float fovYDeg, float aspect, float nearPlane, float farPlane) {
    const float clampedAspect = std::max(0.01f, aspect);
    const float clampedNear = std::max(0.001f, nearPlane);
    const float clampedFar = std::max(clampedNear + 0.1f, farPlane);
    const float f = 1.0f / std::tan(DegToRad(fovYDeg) * 0.5f);

    Mat4 p(0.0f);
    p[0][0] = f / clampedAspect;
    p[1][1] = f;
    p[2][2] = -(clampedFar + clampedNear) / (clampedFar - clampedNear);
    p[2][3] = -1.0f;
    p[3][2] = -(2.0f * clampedFar * clampedNear) / (clampedFar - clampedNear);
    return p;
}

bool TransformGizmo::ProjectWorldToScreen(
    const Vec3& worldPos,
    const Mat4& view,
    const Mat4& proj,
    const EditorViewportRect& vp,
    Vec2& outScreen,
    float* outDepth) {
    if (vp.w <= 1.0f || vp.h <= 1.0f) {
        return false;
    }
    const Vec4 clip = proj * (view * Vec4{worldPos, 1.0f});
    if (clip.w <= 1e-5f) {
        return false;
    }
    const Vec3 ndc = clip.xyz / clip.w;
    outScreen.x = vp.x + (ndc.x * 0.5f + 0.5f) * vp.w;
    outScreen.y = vp.y + (1.0f - (ndc.y * 0.5f + 0.5f)) * vp.h;
    if (outDepth) {
        *outDepth = ndc.z;
    }
    return true;
}

void TransformGizmo::ScreenToWorldRay(
    const Vec2& screenPos,
    const Mat4& view,
    const Mat4& proj,
    const EditorViewportRect& vp,
    Vec3& outOrigin,
    Vec3& outDir) {
    const float w = std::max(1.0f, vp.w);
    const float h = std::max(1.0f, vp.h);
    const float ndcX = ((screenPos.x - vp.x) / w) * 2.0f - 1.0f;
    const float ndcY = 1.0f - ((screenPos.y - vp.y) / h) * 2.0f;

    const Mat4 invVP = InverseMat4(proj * view);
    Vec4 nearWorld = invVP * Vec4{ndcX, ndcY, -1.0f, 1.0f};
    Vec4 farWorld = invVP * Vec4{ndcX, ndcY, 1.0f, 1.0f};
    if (std::abs(nearWorld.w) > 1e-6f) {
        nearWorld /= nearWorld.w;
    }
    if (std::abs(farWorld.w) > 1e-6f) {
        farWorld /= farWorld.w;
    }
    outOrigin = nearWorld.xyz;
    const Vec3 delta = farWorld.xyz - nearWorld.xyz;
    outDir = (Length2(delta) > 1e-10f) ? Normalize(delta) : Vec3{0.0f, 0.0f, -1.0f};
}

bool TransformGizmo::RayIntersectsOBB(
    const Vec3& rayOrigin,
    const Vec3& rayDir,
    const Mat4& worldMatrix,
    const Vec3& localMin,
    const Vec3& localMax,
    float& outDistance) {
    const Mat4 invWorld = InverseMat4(worldMatrix);
    const Vec3 localOrigin = (invWorld * Vec4{rayOrigin, 1.0f}).xyz;
    const Vec3 localDir = (invWorld * Vec4{rayDir, 0.0f}).xyz;

    float tMin = 0.0f;
    float tMax = std::numeric_limits<float>::max();

    for (int i = 0; i < 3; ++i) {
        const float dir = localDir[i];
        const float ori = localOrigin[i];
        if (std::abs(dir) < 1e-7f) {
            if (ori < localMin[i] || ori > localMax[i]) {
                return false;
            }
        } else {
            float t1 = (localMin[i] - ori) / dir;
            float t2 = (localMax[i] - ori) / dir;
            if (t1 > t2) {
                std::swap(t1, t2);
            }
            tMin = std::max(tMin, t1);
            tMax = std::min(tMax, t2);
            if (tMin > tMax) {
                return false;
            }
        }
    }

    const Vec3 localHit = localOrigin + localDir * tMin;
    const Vec3 worldHit = (worldMatrix * Vec4{localHit, 1.0f}).xyz;
    outDistance = Length(worldHit - rayOrigin);
    return true;
}

Entity TransformGizmo::PickEntity(
    const World& world,
    const Vec3& rayOrigin,
    const Vec3& rayDir) {
    Entity bestEntity = NullEntity;
    float bestDist = std::numeric_limits<float>::max();

    auto view = world.Registry().view<const TransformComponent>();
    for (Entity e : view) {
        const auto& tc = view.get<const TransformComponent>(e);
        if (world.HasComponent<CameraComponent>(e) &&
            !world.HasComponent<MeshComponent>(e) &&
            !world.HasComponent<GltfInstanceComponent>(e)) {
            continue;
        }

        Vec3 bMin{-0.45f, -0.45f, -0.45f};
        Vec3 bMax{0.45f, 0.45f, 0.45f};
        bool pickable = false;

        if (const auto* mc = world.TryGetComponent<MeshComponent>(e)) {
            if (!mc->visible) {
                continue;
            }
            if (const MeshAsset* mesh = mc->mesh.Get()) {
                bMin = mesh->boundingBox.getMin();
                bMax = mesh->boundingBox.getMax();
            }
            pickable = true;
        } else if (const auto* gc = world.TryGetComponent<GltfInstanceComponent>(e)) {
            if (!gc->visible) {
                continue;
            }
            if (const GltfAsset* asset = gc->asset.Get()) {
                bMin = asset->boundingBox.getMin();
                bMax = asset->boundingBox.getMax();
            }
            pickable = true;
        } else if (world.HasComponent<LightComponent>(e)) {
            bMin = Vec3{-0.35f, -0.35f, -0.35f};
            bMax = Vec3{0.35f, 0.35f, 0.35f};
            pickable = true;
        }

        if (!pickable) {
            continue;
        }

        // Guard flat meshes (like Plane) so ray hits still register cleanly
        for (int i = 0; i < 3; ++i) {
            if (bMax[i] - bMin[i] < 0.04f) {
                const float mid = 0.5f * (bMin[i] + bMax[i]);
                bMin[i] = mid - 0.02f;
                bMax[i] = mid + 0.02f;
            }
        }

        float dist = 0.0f;
        if (RayIntersectsOBB(rayOrigin, rayDir, tc.worldMatrix, bMin, bMax, dist)) {
            if (dist < bestDist) {
                bestDist = dist;
                bestEntity = e;
            }
        }
    }
    return bestEntity;
}

float TransformGizmo::SnapValue(float value, float snapStep) {
    if (snapStep <= 1e-5f) {
        return value;
    }
    return std::round(value / snapStep) * snapStep;
}

Vec3 TransformGizmo::ComputeAxisDragDelta(
    const Vec3& axisOrigin,
    const Vec3& axisDir,
    const Vec3& rayOriginStart,
    const Vec3& rayDirStart,
    const Vec3& rayOriginCurr,
    const Vec3& rayDirCurr,
    bool snapEnabled,
    float snapValue) {
    float t0 = 0.0f;
    float t1 = 0.0f;
    if (!ClosestParameterOnAxis(axisOrigin, axisDir, rayOriginStart, rayDirStart, t0) ||
        !ClosestParameterOnAxis(axisOrigin, axisDir, rayOriginCurr, rayDirCurr, t1)) {
        return Vec3{0.0f, 0.0f, 0.0f};
    }
    float dt = t1 - t0;
    if (snapEnabled && snapValue > 1e-5f) {
        dt = SnapValue(dt, snapValue);
    }
    return Normalize(axisDir) * dt;
}

float TransformGizmo::ComputeRotationDragAngleRad(
    const Vec3& center,
    const Vec3& planeNormal,
    const Vec3& rayOriginStart,
    const Vec3& rayDirStart,
    const Vec3& rayOriginCurr,
    const Vec3& rayDirCurr,
    bool snapEnabled,
    float snapDeg) {
    const Vec3 n = Normalize(planeNormal);
    Vec3 hit0{};
    Vec3 hit1{};
    if (!IntersectRayPlane(rayOriginStart, rayDirStart, center, n, hit0) ||
        !IntersectRayPlane(rayOriginCurr, rayDirCurr, center, n, hit1)) {
        return 0.0f;
    }
    Vec3 v0 = hit0 - center;
    Vec3 v1 = hit1 - center;
    if (Length2(v0) < 1e-6f || Length2(v1) < 1e-6f) {
        return 0.0f;
    }
    v0 = Normalize(v0);
    v1 = Normalize(v1);
    const float cosA = std::clamp(Dot(v0, v1), -1.0f, 1.0f);
    const float sinA = Dot(Cross(v0, v1), n);
    float angleRad = std::atan2(sinA, cosA);
    if (snapEnabled && snapDeg > 1e-4f) {
        angleRad = DegToRad(SnapValue(RadToDeg(angleRad), snapDeg));
    }
    return angleRad;
}

float TransformGizmo::ComputeScaleDragFactor(
    const Vec3& axisOrigin,
    const Vec3& axisDir,
    const Vec3& rayOriginStart,
    const Vec3& rayDirStart,
    const Vec3& rayOriginCurr,
    const Vec3& rayDirCurr,
    bool snapEnabled,
    float snapStep) {
    float t0 = 0.0f;
    float t1 = 0.0f;
    if (!ClosestParameterOnAxis(axisOrigin, axisDir, rayOriginStart, rayDirStart, t0) ||
        !ClosestParameterOnAxis(axisOrigin, axisDir, rayOriginCurr, rayDirCurr, t1)) {
        return 1.0f;
    }
    const float denom = std::max(0.25f, std::abs(t0));
    float factor = 1.0f + (t1 - t0) / denom;
    if (snapEnabled && snapStep > 1e-4f) {
        factor = SnapValue(factor, snapStep);
    }
    return std::max(0.05f, factor);
}

bool TransformGizmo::ApplyWorldTransformToEntity(
    World& world,
    Entity entity,
    const Mat4& newWorldMatrix) {
    if (!world.IsValid(entity) || !world.HasComponent<TransformComponent>(entity)) {
        return false;
    }
    Mat4 localMatrix = newWorldMatrix;
    const Entity parent = world.GetParent(entity);
    if (parent != NullEntity && world.IsValid(parent)) {
        if (const auto* parentTc = world.TryGetComponent<TransformComponent>(parent)) {
            localMatrix = InverseMat4(parentTc->worldMatrix) * newWorldMatrix;
        }
    }
    Vec3 pos{};
    Quat rot = QuatIdentity();
    Vec3 scl{1.0f, 1.0f, 1.0f};
    if (!DecomposeMatrix(localMatrix, pos, rot, scl)) {
        return false;
    }
    auto& tc = world.GetComponent<TransformComponent>(entity);
    tc.Teleport(pos, rot, scl);
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    return true;
}

bool TransformGizmo::Manipulate(
    World& world,
    Entity selected,
    const Mat4& view,
    const Mat4& proj,
    const EditorViewportRect& vp,
    GizmoOperation op,
    GizmoSpace space,
    bool snapEnabled,
    float snapValue,
    ImDrawList* drawList) {
    m_hoveredPart = ActivePart::None;
    if (!drawList || selected == NullEntity || !world.IsValid(selected) ||
        !world.HasComponent<TransformComponent>(selected)) {
        m_dragging = false;
        m_activePart = ActivePart::None;
        return false;
    }

    const auto& tc = world.GetComponent<TransformComponent>(selected);
    const Mat4 activeWorld = m_dragging ? m_dragStartWorld : tc.worldMatrix;

    Vec3 worldPos{};
    Quat worldRot = QuatIdentity();
    Vec3 worldScale{1.0f, 1.0f, 1.0f};
    if (!DecomposeMatrix(activeWorld, worldPos, worldRot, worldScale)) {
        worldPos = ExtractPosition(activeWorld);
    }

    const Quat gizmoRot = (space == GizmoSpace::Local || op == GizmoOperation::Scale)
                              ? worldRot
                              : QuatIdentity();
    const Vec3 axisX = Normalize(gizmoRot * Vec3{1.0f, 0.0f, 0.0f});
    const Vec3 axisY = Normalize(gizmoRot * Vec3{0.0f, 1.0f, 0.0f});
    const Vec3 axisZ = Normalize(gizmoRot * Vec3{0.0f, 0.0f, 1.0f});
    const Vec3 axes[3] = {axisX, axisY, axisZ};

    const Vec3 viewPos = (view * Vec4{worldPos, 1.0f}).xyz;
    const float distToCam = std::max(1.0f, -viewPos.z);
    const float gizmoWorldSize = distToCam * 0.16f;

    Vec2 center2D{};
    if (!ProjectWorldToScreen(worldPos, view, proj, vp, center2D)) {
        if (!ImGui::GetIO().MouseDown[ImGuiMouseButton_Left]) {
            m_dragging = false;
            m_activePart = ActivePart::None;
        }
        return false;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const Vec2 mousePos{io.MousePos.x, io.MousePos.y};

    Vec2 axisEnd2D[3]{};
    bool axisVisible[3]{};
    for (int i = 0; i < 3; ++i) {
        axisVisible[i] = ProjectWorldToScreen(worldPos + axes[i] * gizmoWorldSize, view, proj, vp, axisEnd2D[i]);
    }

    // Hit-test when not actively dragging
    if (!m_dragging && vp.hovered) {
        constexpr float kAxisHitRadius = 11.0f;
        float bestHit = kAxisHitRadius;

        if (op == GizmoOperation::Translate) {
            const ActivePart planeParts[3] = {ActivePart::PlaneYZ, ActivePart::PlaneXZ, ActivePart::PlaneXY};
            const int uIdx[3] = {1, 0, 0};
            const int vIdx[3] = {2, 2, 1};
            for (int p = 0; p < 3; ++p) {
                const float pMin = 0.25f * gizmoWorldSize;
                const float pMax = 0.50f * gizmoWorldSize;
                const Vec3 u = axes[uIdx[p]];
                const Vec3 v = axes[vIdx[p]];
                Vec2 q0{}, q1{}, q2{}, q3{};
                if (ProjectWorldToScreen(worldPos + u * pMin + v * pMin, view, proj, vp, q0) &&
                    ProjectWorldToScreen(worldPos + u * pMax + v * pMin, view, proj, vp, q1) &&
                    ProjectWorldToScreen(worldPos + u * pMax + v * pMax, view, proj, vp, q2) &&
                    ProjectWorldToScreen(worldPos + u * pMin + v * pMax, view, proj, vp, q3)) {
                    if (PointInQuad2D(mousePos, q0, q1, q2, q3)) {
                        m_hoveredPart = planeParts[p];
                        break;
                    }
                }
            }
        } else if (op == GizmoOperation::Scale) {
            if (Length(mousePos - center2D) <= 13.0f) {
                m_hoveredPart = ActivePart::UniformScale;
            }
        }

        if (m_hoveredPart == ActivePart::None) {
            if (op == GizmoOperation::Rotate) {
                const ActivePart rotParts[3] = {ActivePart::AxisX, ActivePart::AxisY, ActivePart::AxisZ};
                constexpr int kSegments = 36;
                for (int a = 0; a < 3; ++a) {
                    const Vec3 n = axes[a];
                    const Vec3 u = axes[(a + 1) % 3];
                    const Vec3 v = axes[(a + 2) % 3];
                    (void)n;
                    for (int s = 0; s < kSegments; ++s) {
                        const float a0 = (static_cast<float>(s) / kSegments) * 2.0f * kPi;
                        const float a1 = (static_cast<float>(s + 1) / kSegments) * 2.0f * kPi;
                        const Vec3 p0 = worldPos + (u * std::cos(a0) + v * std::sin(a0)) * (gizmoWorldSize * 0.85f);
                        const Vec3 p1 = worldPos + (u * std::cos(a1) + v * std::sin(a1)) * (gizmoWorldSize * 0.85f);
                        Vec2 s0{}, s1{};
                        if (ProjectWorldToScreen(p0, view, proj, vp, s0) &&
                            ProjectWorldToScreen(p1, view, proj, vp, s1)) {
                            const float d = DistancePointToSegment2D(mousePos, s0, s1);
                            if (d < bestHit) {
                                bestHit = d;
                                m_hoveredPart = rotParts[a];
                            }
                        }
                    }
                }
            } else {
                const ActivePart axisParts[3] = {ActivePart::AxisX, ActivePart::AxisY, ActivePart::AxisZ};
                for (int a = 0; a < 3; ++a) {
                    if (!axisVisible[a]) {
                        continue;
                    }
                    const float d = DistancePointToSegment2D(mousePos, center2D, axisEnd2D[a]);
                    if (d < bestHit) {
                        bestHit = d;
                        m_hoveredPart = axisParts[a];
                    }
                }
            }
        }
    }

    // Begin drag
    if (!m_dragging && m_hoveredPart != ActivePart::None &&
        ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt) {
        m_dragging = true;
        m_activePart = m_hoveredPart;
        m_dragStartMouse = mousePos;
        ScreenToWorldRay(mousePos, view, proj, vp, m_dragStartRayOrigin, m_dragStartRayDir);

        m_dragStartWorld = tc.worldMatrix;
        DecomposeMatrix(m_dragStartWorld, m_dragStartPos, m_dragStartRot, m_dragStartScale);

        if (m_activePart == ActivePart::AxisX) {
            m_dragAxisDir = axisX;
            m_dragPlaneNormal = axisX;
        } else if (m_activePart == ActivePart::AxisY) {
            m_dragAxisDir = axisY;
            m_dragPlaneNormal = axisY;
        } else if (m_activePart == ActivePart::AxisZ) {
            m_dragAxisDir = axisZ;
            m_dragPlaneNormal = axisZ;
        } else if (m_activePart == ActivePart::PlaneYZ) {
            m_dragPlaneNormal = axisX;
        } else if (m_activePart == ActivePart::PlaneXZ) {
            m_dragPlaneNormal = axisY;
        } else if (m_activePart == ActivePart::PlaneXY) {
            m_dragPlaneNormal = axisZ;
        }

        if (m_activePart == ActivePart::PlaneXY ||
            m_activePart == ActivePart::PlaneXZ ||
            m_activePart == ActivePart::PlaneYZ) {
            if (!IntersectRayPlane(m_dragStartRayOrigin, m_dragStartRayDir,
                                   m_dragStartPos, m_dragPlaneNormal, m_dragPlaneHitStart)) {
                m_dragPlaneHitStart = m_dragStartPos;
            }
        }
    }

    bool modified = false;
    std::string hudBadge;

    if (m_dragging) {
        if (!io.MouseDown[ImGuiMouseButton_Left]) {
            m_dragging = false;
            m_activePart = ActivePart::None;
        } else {
            Vec3 currOrigin{};
            Vec3 currDir{};
            ScreenToWorldRay(mousePos, view, proj, vp, currOrigin, currDir);

            Mat4 updatedWorld = m_dragStartWorld;

            if (op == GizmoOperation::Translate) {
                Vec3 delta{0.0f, 0.0f, 0.0f};
                if (m_activePart == ActivePart::AxisX ||
                    m_activePart == ActivePart::AxisY ||
                    m_activePart == ActivePart::AxisZ) {
                    delta = ComputeAxisDragDelta(
                        m_dragStartPos, m_dragAxisDir,
                        m_dragStartRayOrigin, m_dragStartRayDir,
                        currOrigin, currDir,
                        snapEnabled, snapValue);
                } else {
                    Vec3 hitCurr{};
                    if (IntersectRayPlane(currOrigin, currDir, m_dragStartPos, m_dragPlaneNormal, hitCurr)) {
                        delta = hitCurr - m_dragPlaneHitStart;
                        if (snapEnabled && snapValue > 1e-5f) {
                            delta.x = SnapValue(delta.x, snapValue);
                            delta.y = SnapValue(delta.y, snapValue);
                            delta.z = SnapValue(delta.z, snapValue);
                        }
                    }
                }
                updatedWorld = ComposeMatrix(m_dragStartPos + delta, m_dragStartRot, m_dragStartScale);
                char buf[96];
                std::snprintf(buf, sizeof(buf), "dPos (%.2f, %.2f, %.2f)", delta.x, delta.y, delta.z);
                hudBadge = buf;
            } else if (op == GizmoOperation::Rotate) {
                const float angleRad = ComputeRotationDragAngleRad(
                    m_dragStartPos, m_dragPlaneNormal,
                    m_dragStartRayOrigin, m_dragStartRayDir,
                    currOrigin, currDir,
                    snapEnabled, snapValue);
                const Quat deltaRot = QuatFromAxisAngle(m_dragPlaneNormal, angleRad);
                updatedWorld = ComposeMatrix(m_dragStartPos, Normalize(deltaRot * m_dragStartRot), m_dragStartScale);
                char buf[64];
                std::snprintf(buf, sizeof(buf), "dRot %.1f deg", RadToDeg(angleRad));
                hudBadge = buf;
            } else if (op == GizmoOperation::Scale) {
                Vec3 newScale = m_dragStartScale;
                if (m_activePart == ActivePart::UniformScale) {
                    const float dragPx = (mousePos.x - m_dragStartMouse.x) - (mousePos.y - m_dragStartMouse.y);
                    float factor = 1.0f + dragPx * 0.008f;
                    if (snapEnabled && snapValue > 1e-4f) {
                        factor = SnapValue(factor, snapValue);
                    }
                    factor = std::max(0.05f, factor);
                    newScale = m_dragStartScale * factor;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "Scale x%.2f", factor);
                    hudBadge = buf;
                } else {
                    const float factor = ComputeScaleDragFactor(
                        m_dragStartPos, m_dragAxisDir,
                        m_dragStartRayOrigin, m_dragStartRayDir,
                        currOrigin, currDir,
                        snapEnabled, snapValue);
                    if (m_activePart == ActivePart::AxisX) newScale.x *= factor;
                    if (m_activePart == ActivePart::AxisY) newScale.y *= factor;
                    if (m_activePart == ActivePart::AxisZ) newScale.z *= factor;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "Scale x%.2f", factor);
                    hudBadge = buf;
                }
                updatedWorld = ComposeMatrix(m_dragStartPos, m_dragStartRot, newScale);
            }

            modified = ApplyWorldTransformToEntity(world, selected, updatedWorld);
        }
    }

    // Render gizmo over the viewport
    drawList->PushClipRect(ImVec2(vp.x, vp.y), ImVec2(vp.x + vp.w, vp.y + vp.h), true);

    const ActivePart activeOrHover = m_dragging ? m_activePart : m_hoveredPart;
    const ActivePart axisParts[3] = {ActivePart::AxisX, ActivePart::AxisY, ActivePart::AxisZ};
    const char* axisLabels[3] = {"X", "Y", "Z"};

    if (op == GizmoOperation::Translate) {
        const ActivePart planeParts[3] = {ActivePart::PlaneYZ, ActivePart::PlaneXZ, ActivePart::PlaneXY};
        const int uIdx[3] = {1, 0, 0};
        const int vIdx[3] = {2, 2, 1};
        const float pMin = 0.25f * gizmoWorldSize;
        const float pMax = 0.50f * gizmoWorldSize;
        for (int p = 0; p < 3; ++p) {
            const Vec3 u = axes[uIdx[p]];
            const Vec3 v = axes[vIdx[p]];
            Vec2 q0{}, q1{}, q2{}, q3{};
            if (ProjectWorldToScreen(worldPos + u * pMin + v * pMin, view, proj, vp, q0) &&
                ProjectWorldToScreen(worldPos + u * pMax + v * pMin, view, proj, vp, q1) &&
                ProjectWorldToScreen(worldPos + u * pMax + v * pMax, view, proj, vp, q2) &&
                ProjectWorldToScreen(worldPos + u * pMin + v * pMax, view, proj, vp, q3)) {
                const bool hi = (activeOrHover == planeParts[p]);
                drawList->AddQuadFilled(
                    ImVec2(q0.x, q0.y), ImVec2(q1.x, q1.y),
                    ImVec2(q2.x, q2.y), ImVec2(q3.x, q3.y),
                    PartFillColor(planeParts[p], hi));
                drawList->AddQuad(
                    ImVec2(q0.x, q0.y), ImVec2(q1.x, q1.y),
                    ImVec2(q2.x, q2.y), ImVec2(q3.x, q3.y),
                    PartColor(planeParts[p], hi), 1.5f);
            }
        }
    }

    if (op == GizmoOperation::Rotate) {
        constexpr int kSegments = 48;
        for (int a = 0; a < 3; ++a) {
            const bool hi = (activeOrHover == axisParts[a]);
            const ImU32 col = PartColor(axisParts[a], hi);
            const float thickness = hi ? 3.5f : 2.2f;
            const Vec3 u = axes[(a + 1) % 3];
            const Vec3 v = axes[(a + 2) % 3];
            for (int s = 0; s < kSegments; ++s) {
                const float a0 = (static_cast<float>(s) / kSegments) * 2.0f * kPi;
                const float a1 = (static_cast<float>(s + 1) / kSegments) * 2.0f * kPi;
                const Vec3 p0 = worldPos + (u * std::cos(a0) + v * std::sin(a0)) * (gizmoWorldSize * 0.85f);
                const Vec3 p1 = worldPos + (u * std::cos(a1) + v * std::sin(a1)) * (gizmoWorldSize * 0.85f);
                Vec2 s0{}, s1{};
                if (ProjectWorldToScreen(p0, view, proj, vp, s0) &&
                    ProjectWorldToScreen(p1, view, proj, vp, s1)) {
                    drawList->AddLine(ImVec2(s0.x, s0.y), ImVec2(s1.x, s1.y), col, thickness);
                }
            }
        }
        drawList->AddCircleFilled(ImVec2(center2D.x, center2D.y), 4.0f, IM_COL32(240, 240, 245, 220));
    } else {
        for (int a = 0; a < 3; ++a) {
            if (!axisVisible[a]) {
                continue;
            }
            const bool hi = (activeOrHover == axisParts[a]);
            const ImU32 col = PartColor(axisParts[a], hi);
            const float thickness = hi ? 3.8f : 2.5f;
            drawList->AddLine(
                ImVec2(center2D.x, center2D.y),
                ImVec2(axisEnd2D[a].x, axisEnd2D[a].y),
                col,
                thickness);

            if (op == GizmoOperation::Translate) {
                const Vec2 dir2D = axisEnd2D[a] - center2D;
                const float len2D = Length(dir2D);
                if (len2D > 8.0f) {
                    const Vec2 n = dir2D / len2D;
                    const Vec2 perp{-n.y, n.x};
                    const Vec2 tip = axisEnd2D[a] + n * 6.0f;
                    const Vec2 b0 = axisEnd2D[a] - n * 6.0f + perp * 4.5f;
                    const Vec2 b1 = axisEnd2D[a] - n * 6.0f - perp * 4.5f;
                    drawList->AddTriangleFilled(
                        ImVec2(tip.x, tip.y), ImVec2(b0.x, b0.y), ImVec2(b1.x, b1.y), col);
                }
            } else {
                drawList->AddRectFilled(
                    ImVec2(axisEnd2D[a].x - 5.0f, axisEnd2D[a].y - 5.0f),
                    ImVec2(axisEnd2D[a].x + 5.0f, axisEnd2D[a].y + 5.0f),
                    col);
            }

            drawList->AddText(
                ImVec2(axisEnd2D[a].x + 7.0f, axisEnd2D[a].y - 7.0f),
                col,
                axisLabels[a]);
        }

        if (op == GizmoOperation::Scale) {
            const bool hi = (activeOrHover == ActivePart::UniformScale);
            const ImU32 col = PartColor(ActivePart::UniformScale, hi);
            drawList->AddRectFilled(
                ImVec2(center2D.x - 6.0f, center2D.y - 6.0f),
                ImVec2(center2D.x + 6.0f, center2D.y + 6.0f),
                col);
        } else {
            drawList->AddCircleFilled(ImVec2(center2D.x, center2D.y), 4.5f, IM_COL32(245, 245, 250, 240));
        }
    }

    if (!hudBadge.empty()) {
        const ImVec2 badgePos(mousePos.x + 16.0f, mousePos.y - 24.0f);
        drawList->AddRectFilled(
            ImVec2(badgePos.x - 6.0f, badgePos.y - 3.0f),
            ImVec2(badgePos.x + 190.0f, badgePos.y + 20.0f),
            IM_COL32(20, 24, 32, 220),
            4.0f);
        drawList->AddText(badgePos, IM_COL32(255, 230, 120, 255), hudBadge.c_str());
    }

    drawList->PopClipRect();
    return modified;
}

} // namespace tungsten
