#pragma once

#include "engine/core/Math.h"
#include "engine/core/Types.h"
#include "engine/ecs/Components.h"

namespace filament {
class Camera;
} // namespace filament

namespace tungsten {

class Input;
class World;

class CameraController {
public:
    CameraController() = default;

    void SetTargetEntity(Entity target) { m_targetEntity = target; }
    Entity GetTargetEntity() const { return m_targetEntity; }

    void SetMode(CameraMode mode) { m_mode = mode; }
    CameraMode GetMode() const { return m_mode; }

    void SetYawPitch(float yawDeg, float pitchDeg);
    float GetYawDeg() const { return m_yawDeg; }
    float GetPitchDeg() const { return m_pitchDeg; }

    void SetFollowDistance(float distance);
    float GetFollowDistance() const { return m_followDistance; }

    void SetFollowOffsets(float heightOffset, float shoulderOffset = 0.0f);

    void SetOrbitTarget(const Vec3& target, float distance = 10.0f);
    void SetOrbitAutoRotate(bool enabled, float speedDegPerSec = 18.0f);

    void SetFlyPosition(const Vec3& pos);
    const Vec3& GetFlyPosition() const { return m_flyPosition; }
    void SetFlySpeed(float speed, float sprintMultiplier = 2.2f);

    void SetMouseSensitivity(float degPerPixel) { m_mouseSensitivity = degPerPixel; }
    void SetRequireCaptureForLook(bool require) { m_requireCaptureForLook = require; }

    Quat GetOrientation() const;
    Vec3 ForwardXZ() const;
    Vec3 RightXZ() const;
    Vec3 GetPosition() const { return m_position; }

    void Update(
        World& world,
        const Input& input,
        float dt,
        Entity cameraEntity,
        bool allowInput = true);

    void SyncToFilamentCamera(
        const World& world,
        Entity cameraEntity,
        filament::Camera* camera,
        uint32_t viewportWidth,
        uint32_t viewportHeight) const;

private:
    Entity m_targetEntity = NullEntity;
    CameraMode m_mode = CameraMode::ThirdPersonFollow;

    float m_yawDeg = 0.0f;
    float m_pitchDeg = -18.0f;
    float m_mouseSensitivity = 0.14f;
    bool m_requireCaptureForLook = true;

    float m_followDistance = 6.5f;
    float m_minFollowDistance = 2.0f;
    float m_maxFollowDistance = 22.0f;
    float m_followHeightOffset = 1.35f;
    float m_followShoulderOffset = 0.0f;

    Vec3 m_orbitTarget{0.0f, 1.0f, 0.0f};
    float m_orbitDistance = 11.0f;
    bool m_orbitAutoRotate = false;
    float m_orbitAutoRotateSpeedDeg = 18.0f;

    Vec3 m_flyPosition{0.0f, 4.0f, 10.0f};
    float m_flySpeed = 8.0f;
    float m_flySprintMultiplier = 2.2f;

    Vec3 m_position{0.0f, 3.0f, 7.0f};
};

} // namespace tungsten
