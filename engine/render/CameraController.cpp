#include "engine/render/CameraController.h"

#include "engine/ecs/World.h"
#include "engine/platform/Input.h"

#include <filament/Camera.h>

#include <algorithm>
#include <cmath>

namespace tungsten {

namespace {

constexpr float kMinPitchDeg = -85.0f;
constexpr float kMaxPitchDeg = 85.0f;

float WrapAngleDeg(float deg) {
    float wrapped = std::fmod(deg, 360.0f);
    if (wrapped > 180.0f) {
        wrapped -= 360.0f;
    } else if (wrapped < -180.0f) {
        wrapped += 360.0f;
    }
    return wrapped;
}

} // namespace

void CameraController::SetYawPitch(float yawDeg, float pitchDeg) {
    m_yawDeg = WrapAngleDeg(yawDeg);
    m_pitchDeg = std::clamp(pitchDeg, kMinPitchDeg, kMaxPitchDeg);
}

void CameraController::SetFollowDistance(float distance) {
    m_followDistance = std::clamp(distance, m_minFollowDistance, m_maxFollowDistance);
}

void CameraController::SetFollowOffsets(float heightOffset, float shoulderOffset) {
    m_followHeightOffset = heightOffset;
    m_followShoulderOffset = shoulderOffset;
}

void CameraController::SetOrbitTarget(const Vec3& target, float distance) {
    m_orbitTarget = target;
    m_orbitDistance = std::clamp(distance, m_minFollowDistance, 60.0f);
}

void CameraController::SetOrbitAutoRotate(bool enabled, float speedDegPerSec) {
    m_orbitAutoRotate = enabled;
    m_orbitAutoRotateSpeedDeg = speedDegPerSec;
}

void CameraController::SetFlyPosition(const Vec3& pos) {
    m_flyPosition = pos;
}

void CameraController::SetFlySpeed(float speed, float sprintMultiplier) {
    m_flySpeed = std::max(0.1f, speed);
    m_flySprintMultiplier = std::max(1.0f, sprintMultiplier);
}

Quat CameraController::GetOrientation() const {
    const Quat qYaw = QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, DegToRad(m_yawDeg));
    const Quat qPitch = QuatFromAxisAngle(Vec3{1.0f, 0.0f, 0.0f}, DegToRad(m_pitchDeg));
    return Normalize(qYaw * qPitch);
}

Vec3 CameraController::ForwardXZ() const {
    const Quat qYaw = QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, DegToRad(m_yawDeg));
    Vec3 fwd = Forward(qYaw);
    fwd.y = 0.0f;
    const float len = Length(fwd);
    return (len > 1e-6f) ? (fwd / len) : Vec3{0.0f, 0.0f, -1.0f};
}

Vec3 CameraController::RightXZ() const {
    const Quat qYaw = QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, DegToRad(m_yawDeg));
    Vec3 rgt = Right(qYaw);
    rgt.y = 0.0f;
    const float len = Length(rgt);
    return (len > 1e-6f) ? (rgt / len) : Vec3{1.0f, 0.0f, 0.0f};
}

void CameraController::Update(
    World& world,
    const Input& input,
    float dt,
    Entity cameraEntity,
    bool allowInput) {
    CameraMode activeMode = m_mode;
    if (world.IsValid(cameraEntity)) {
        if (auto* camComp = world.TryGetComponent<CameraComponent>(cameraEntity)) {
            camComp->mode = m_mode;
            activeMode = camComp->mode;
        }
    }

    if (allowInput) {
        const bool canLook = !m_requireCaptureForLook || input.IsMouseCaptured();
        if (canLook) {
            const Vec2 delta = input.GetMouseDelta();
            m_yawDeg = WrapAngleDeg(m_yawDeg - delta.x * m_mouseSensitivity);
            m_pitchDeg = std::clamp(
                m_pitchDeg - delta.y * m_mouseSensitivity,
                kMinPitchDeg,
                kMaxPitchDeg);
        }

        const float wheel = input.GetMouseWheelDelta();
        if (std::abs(wheel) > 1e-5f) {
            if (activeMode == CameraMode::ThirdPersonFollow) {
                SetFollowDistance(m_followDistance - wheel * 0.75f);
            } else if (activeMode == CameraMode::Orbit) {
                m_orbitDistance = std::clamp(m_orbitDistance - wheel * 0.9f, m_minFollowDistance, 60.0f);
            }
        }
    }

    const Quat orientation = GetOrientation();
    const Vec3 forward = Forward(orientation);
    const Vec3 right = Right(orientation);
    const Vec3 up = Up(orientation);

    switch (activeMode) {
    case CameraMode::ThirdPersonFollow: {
        Vec3 targetPos = m_orbitTarget;
        if (m_targetEntity != NullEntity && world.IsValid(m_targetEntity)) {
            if (const auto* targetTc = world.TryGetComponent<TransformComponent>(m_targetEntity)) {
                targetPos = ExtractPosition(targetTc->interpolatedWorldMatrix);
            }
        }
        const Vec3 pivot = targetPos + Vec3{0.0f, m_followHeightOffset, 0.0f};
        m_position = pivot - forward * m_followDistance + RightXZ() * m_followShoulderOffset;
        break;
    }
    case CameraMode::Fly: {
        if (allowInput) {
            float moveForward = input.GetAxis("MoveForward");
            float moveRight = input.GetAxis("MoveRight");
            float moveUp = input.GetAxis("MoveUp");
            if (input.IsActionDown("Jump")) {
                moveUp += 1.0f;
            }
            Vec3 moveVec = forward * moveForward + right * moveRight + Vec3{0.0f, 1.0f, 0.0f} * moveUp;
            const float len = Length(moveVec);
            if (len > 1e-5f) {
                moveVec /= len;
                float speed = m_flySpeed * (input.IsActionDown("Sprint") ? m_flySprintMultiplier : 1.0f);
                m_flyPosition += moveVec * speed * std::max(0.0f, dt);
            }
        }
        (void)up;
        m_position = m_flyPosition;
        break;
    }
    case CameraMode::Orbit: {
        if (m_orbitAutoRotate && (!m_requireCaptureForLook || !input.IsMouseCaptured())) {
            m_yawDeg = WrapAngleDeg(m_yawDeg + m_orbitAutoRotateSpeedDeg * std::max(0.0f, dt));
        }
        const Quat updatedRot = GetOrientation();
        m_position = m_orbitTarget - Forward(updatedRot) * m_orbitDistance;
        break;
    }
    }

    const Quat finalRot = GetOrientation();
    if (world.IsValid(cameraEntity)) {
        if (auto* tc = world.TryGetComponent<TransformComponent>(cameraEntity)) {
            tc->Teleport(m_position, finalRot);
            const Mat4 m = ComposeMatrix(m_position, finalRot, tc->scale);
            tc->localMatrix = m;
            tc->worldMatrix = m;
            tc->interpolatedWorldMatrix = m;
            tc->dirty = false;
        }
    }
}

void CameraController::SyncToFilamentCamera(
    const World& world,
    Entity cameraEntity,
    filament::Camera* camera,
    uint32_t viewportWidth,
    uint32_t viewportHeight) const {
    if (!camera || viewportWidth == 0 || viewportHeight == 0) {
        return;
    }

    float fovY = 60.0f;
    float nearPlane = 0.1f;
    float farPlane = 500.0f;
    Mat4 modelMatrix = ComposeMatrix(m_position, GetOrientation(), Vec3{1.0f, 1.0f, 1.0f});

    if (cameraEntity != NullEntity && world.IsValid(cameraEntity)) {
        if (const auto* cc = world.TryGetComponent<CameraComponent>(cameraEntity)) {
            fovY = cc->fovYDeg;
            nearPlane = cc->nearPlane;
            farPlane = cc->farPlane;
        }
        if (const auto* tc = world.TryGetComponent<TransformComponent>(cameraEntity)) {
            const Vec3 pos = ExtractPosition(tc->interpolatedWorldMatrix);
            // Strip scaling while keeping orientation orthonormal.
            Vec3 col0 = tc->interpolatedWorldMatrix[0].xyz;
            Vec3 col1 = tc->interpolatedWorldMatrix[1].xyz;
            Vec3 col2 = tc->interpolatedWorldMatrix[2].xyz;
            const float l0 = Length(col0);
            const float l1 = Length(col1);
            const float l2 = Length(col2);
            if (l0 > 1e-6f && l1 > 1e-6f && l2 > 1e-6f) {
                col0 /= l0;
                col1 /= l1;
                col2 /= l2;
                modelMatrix = Mat4(
                    Vec4{col0, 0.0f},
                    Vec4{col1, 0.0f},
                    Vec4{col2, 0.0f},
                    Vec4{pos, 1.0f});
            }
        }
    }

    const double aspect = static_cast<double>(viewportWidth) / static_cast<double>(viewportHeight);
    camera->setProjection(
        fovY,
        aspect,
        std::max(0.01f, nearPlane),
        std::max(nearPlane + 1.0f, farPlane),
        filament::Camera::Fov::VERTICAL);
    camera->setModelMatrix(modelMatrix);
}

} // namespace tungsten
