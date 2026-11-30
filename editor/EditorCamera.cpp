#include "editor/EditorCamera.h"

#include "editor/TransformGizmo.h"
#include "engine/platform/Input.h"

#include <SDL3/SDL_scancode.h>
#include <filament/Camera.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace tungsten {

namespace {

constexpr float kMinPitchDeg = -89.0f;
constexpr float kMaxPitchDeg = 89.0f;

float WrapDeg(float deg) {
    float r = std::fmod(deg, 360.0f);
    if (r > 180.0f) {
        r -= 360.0f;
    } else if (r < -180.0f) {
        r += 360.0f;
    }
    return r;
}

} // namespace

void EditorCamera::SetPose(const Vec3& position, float yawDeg, float pitchDeg) {
    m_position = position;
    m_yawDeg = WrapDeg(yawDeg);
    m_pitchDeg = std::clamp(pitchDeg, kMinPitchDeg, kMaxPitchDeg);
    const float dist = std::max(2.0f, Length(m_focusPoint - m_position));
    m_focusPoint = m_position + GetForward() * dist;
}

void EditorCamera::SetFocusPoint(const Vec3& target, float distance) {
    m_focusPoint = target;
    const float clampedDist = std::clamp(distance, 0.5f, 200.0f);
    m_position = m_focusPoint - GetForward() * clampedDist;
}

void EditorCamera::FocusOn(const Vec3& center, float radius) {
    const float dist = std::clamp(radius * 3.0f, 2.5f, 60.0f);
    m_focusPoint = center;
    m_position = m_focusPoint - GetForward() * dist;
}

void EditorCamera::SetFovYDeg(float fovDeg) {
    m_fovYDeg = std::clamp(fovDeg, 20.0f, 120.0f);
}

void EditorCamera::SetFlySpeed(float speed) {
    m_flySpeed = std::clamp(speed, 0.5f, 100.0f);
}

Quat EditorCamera::GetOrientation() const {
    const Quat qYaw = QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, DegToRad(m_yawDeg));
    const Quat qPitch = QuatFromAxisAngle(Vec3{1.0f, 0.0f, 0.0f}, DegToRad(m_pitchDeg));
    return Normalize(qYaw * qPitch);
}

Vec3 EditorCamera::GetForward() const {
    return Forward(GetOrientation());
}

Vec3 EditorCamera::GetRight() const {
    return Right(GetOrientation());
}

Vec3 EditorCamera::GetUp() const {
    return Up(GetOrientation());
}

Mat4 EditorCamera::GetModelMatrix() const {
    return ComposeMatrix(m_position, GetOrientation(), Vec3{1.0f, 1.0f, 1.0f});
}

Mat4 EditorCamera::GetViewMatrix() const {
    return InverseMat4(GetModelMatrix());
}

Mat4 EditorCamera::GetProjectionMatrix(float aspect) const {
    return TransformGizmo::MakePerspectiveMatrix(m_fovYDeg, std::max(0.01f, aspect), m_nearPlane, m_farPlane);
}

void EditorCamera::Update(
    const Input& input,
    float dt,
    bool viewportHovered,
    bool allowInput) {
    m_isNavigating = false;
    if (!allowInput) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const bool rmb = io.MouseDown[ImGuiMouseButton_Right];
    const bool mmb = io.MouseDown[ImGuiMouseButton_Middle];
    const bool lmb = io.MouseDown[ImGuiMouseButton_Left];
    const bool alt = io.KeyAlt;

    const bool startOrHold = viewportHovered || m_isNavigating;
    const bool canNavigate = viewportHovered && !io.WantTextInput;
    if (!canNavigate) {
        return;
    }

    (void)startOrHold;
    const float dx = io.MouseDelta.x;
    const float dy = io.MouseDelta.y;
    const float wheel = io.MouseWheel;

    // 1. RMB Fly + Look
    if (rmb) {
        m_isNavigating = true;
        m_yawDeg = WrapDeg(m_yawDeg - dx * m_lookSensitivity);
        m_pitchDeg = std::clamp(m_pitchDeg - dy * m_lookSensitivity, kMinPitchDeg, kMaxPitchDeg);

        if (std::abs(wheel) > 1e-4f) {
            m_flySpeed = std::clamp(m_flySpeed * (1.0f + wheel * 0.15f), 0.5f, 100.0f);
        }

        const Vec3 fwd = GetForward();
        const Vec3 rgt = GetRight();
        Vec3 move{0.0f, 0.0f, 0.0f};
        if (ImGui::IsKeyDown(ImGuiKey_W)) move += fwd;
        if (ImGui::IsKeyDown(ImGuiKey_S)) move -= fwd;
        if (ImGui::IsKeyDown(ImGuiKey_D)) move += rgt;
        if (ImGui::IsKeyDown(ImGuiKey_A)) move -= rgt;
        if (ImGui::IsKeyDown(ImGuiKey_E) || ImGui::IsKeyDown(ImGuiKey_Space)) move.y += 1.0f;
        if (ImGui::IsKeyDown(ImGuiKey_Q)) move.y -= 1.0f;

        const float len = Length(move);
        if (len > 1e-5f) {
            move /= len;
            const float speed = m_flySpeed * (io.KeyShift ? m_sprintMultiplier : 1.0f);
            const Vec3 step = move * speed * std::max(0.0f, dt);
            m_position += step;
            m_focusPoint += step;
        }
        return;
    }

    // 2. Alt + LMB Orbit around focus point
    if (alt && lmb) {
        m_isNavigating = true;
        const float dist = std::max(0.5f, Length(m_position - m_focusPoint));
        m_yawDeg = WrapDeg(m_yawDeg - dx * m_lookSensitivity);
        m_pitchDeg = std::clamp(m_pitchDeg - dy * m_lookSensitivity, kMinPitchDeg, kMaxPitchDeg);
        m_position = m_focusPoint - GetForward() * dist;
        return;
    }

    // 3. MMB Pan
    if (mmb) {
        m_isNavigating = true;
        const float dist = std::max(1.0f, Length(m_position - m_focusPoint));
        const float scale = m_panSensitivity * std::clamp(dist * 0.15f, 0.4f, 4.0f);
        const Vec3 deltaWorld = (-GetRight() * dx + GetUp() * dy) * scale;
        m_position += deltaWorld;
        m_focusPoint += deltaWorld;
        return;
    }

    // 4. Scroll wheel dolly zoom
    if (std::abs(wheel) > 1e-4f) {
        const float dist = Length(m_focusPoint - m_position);
        const float step = std::max(0.4f, dist * 0.14f) * wheel;
        m_position += GetForward() * step;
        if (Length(m_focusPoint - m_position) < 0.75f) {
            m_focusPoint = m_position + GetForward() * 2.5f;
        }
    }
    (void)input;
}

void EditorCamera::SyncToFilamentCamera(
    filament::Camera* camera,
    uint32_t viewportWidth,
    uint32_t viewportHeight) const {
    if (!camera || viewportWidth == 0 || viewportHeight == 0) {
        return;
    }
    const double aspect = static_cast<double>(viewportWidth) / static_cast<double>(viewportHeight);
    camera->setProjection(
        m_fovYDeg,
        aspect,
        m_nearPlane,
        m_farPlane,
        filament::Camera::Fov::VERTICAL);
    camera->setModelMatrix(GetModelMatrix());
}

} // namespace tungsten
