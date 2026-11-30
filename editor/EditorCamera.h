#pragma once

#include "engine/core/Math.h"

#include <cstdint>

namespace filament {
class Camera;
} // namespace filament

namespace tungsten {

class Input;

class EditorCamera {
public:
    EditorCamera() = default;

    void SetPose(const Vec3& position, float yawDeg, float pitchDeg);
    void SetFocusPoint(const Vec3& target, float distance = 10.0f);
    void FocusOn(const Vec3& center, float radius = 1.5f);

    void Update(
        const Input& input,
        float dt,
        bool viewportHovered,
        bool allowInput);

    Quat GetOrientation() const;
    Vec3 GetForward() const;
    Vec3 GetRight() const;
    Vec3 GetUp() const;

    Mat4 GetModelMatrix() const;
    Mat4 GetViewMatrix() const;
    Mat4 GetProjectionMatrix(float aspect) const;

    void SyncToFilamentCamera(
        filament::Camera* camera,
        uint32_t viewportWidth,
        uint32_t viewportHeight) const;

    const Vec3& GetPosition() const { return m_position; }
    const Vec3& GetFocusPoint() const { return m_focusPoint; }
    float GetYawDeg() const { return m_yawDeg; }
    float GetPitchDeg() const { return m_pitchDeg; }
    float GetFovYDeg() const { return m_fovYDeg; }
    void SetFovYDeg(float fovDeg);
    float GetNearPlane() const { return m_nearPlane; }
    float GetFarPlane() const { return m_farPlane; }
    float GetFlySpeed() const { return m_flySpeed; }
    void SetFlySpeed(float speed);
    bool IsNavigating() const { return m_isNavigating; }

private:
    Vec3 m_position{0.0f, 5.5f, 13.5f};
    Vec3 m_focusPoint{0.0f, 1.0f, 0.0f};
    float m_yawDeg = 0.0f;
    float m_pitchDeg = -20.0f;
    float m_fovYDeg = 60.0f;
    float m_nearPlane = 0.1f;
    float m_farPlane = 500.0f;
    float m_flySpeed = 9.0f;
    float m_sprintMultiplier = 2.5f;
    float m_lookSensitivity = 0.16f;
    float m_panSensitivity = 0.014f;
    bool m_isNavigating = false;
};

} // namespace tungsten
