#pragma once

#include <math/mat3.h>
#include <math/mat4.h>
#include <math/quat.h>
#include <math/scalar.h>
#include <math/vec2.h>
#include <math/vec3.h>
#include <math/vec4.h>

#include <algorithm>
#include <cmath>

namespace tungsten {

using Vec2 = filament::math::float2;
using Vec3 = filament::math::float3;
using Vec4 = filament::math::float4;
using Quat = filament::math::quatf;
using Mat3 = filament::math::mat3f;
using Mat4 = filament::math::mat4f;

template <typename T>
inline auto Length(const T& v) {
    return length(v);
}

template <typename T>
inline auto Length2(const T& v) {
    return length2(v);
}

template <typename T>
inline auto Normalize(const T& v) {
    return normalize(v);
}

template <typename T>
inline auto Cross(const T& a, const T& b) {
    return cross(a, b);
}

template <typename T>
inline auto Dot(const T& a, const T& b) {
    return dot(a, b);
}

template <typename T>
inline auto VecMin(const T& a, const T& b) {
    return min(a, b);
}

template <typename T>
inline auto VecMax(const T& a, const T& b) {
    return max(a, b);
}

inline constexpr float kPi = 3.14159265358979323846f;

inline constexpr float DegToRad(float deg) {
    return deg * (kPi / 180.0f);
}

inline constexpr float RadToDeg(float rad) {
    return rad * (180.0f / kPi);
}

inline constexpr Quat QuatIdentity() {
    return Quat(1.0f, 0.0f, 0.0f, 0.0f); // (w, x, y, z)
}

inline constexpr Quat QuatFromWXYZ(float w, float x, float y, float z) {
    return Quat(w, x, y, z);
}

inline constexpr Quat QuatFromXYZW(float x, float y, float z, float w) {
    return Quat(w, x, y, z);
}

inline Quat QuatFromAxisAngle(const Vec3& axis, float radians) {
    const float len2 = Length2(axis);
    if (len2 < 1e-12f) {
        return QuatIdentity();
    }
    return Normalize(Quat::fromAxisAngle(axis, radians));
}

// Constructs quaternion from Euler angles in radians (pitch around X, yaw around Y, roll around Z).
inline Quat QuatFromEuler(float pitchRad, float yawRad, float rollRad) {
    const Quat qYaw = QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, yawRad);
    const Quat qPitch = QuatFromAxisAngle(Vec3{1.0f, 0.0f, 0.0f}, pitchRad);
    const Quat qRoll = QuatFromAxisAngle(Vec3{0.0f, 0.0f, 1.0f}, rollRad);
    return Normalize(qYaw * qPitch * qRoll);
}

inline Vec3 Lerp(const Vec3& a, const Vec3& b, float t) {
    return a + (b - a) * t;
}

inline float Lerp(float a, float b, float t) {
    return a + (b - a) * t;
}

inline Quat Slerp(const Quat& a, const Quat& b, float t) {
    return Normalize(slerp(
        Normalize(a),
        Normalize(b),
        std::clamp(t, 0.0f, 1.0f)));
}

inline Mat4 ComposeMatrix(const Vec3& position, const Quat& rotation, const Vec3& scale) {
    const Mat4 t = Mat4::translation(position);
    const Mat4 r = Mat4(Normalize(rotation));
    const Mat4 s = Mat4::scaling(scale);
    return t * r * s;
}

inline Vec3 Forward(const Quat& rotation) {
    return Normalize(rotation * Vec3{0.0f, 0.0f, -1.0f});
}

inline Vec3 Right(const Quat& rotation) {
    return Normalize(rotation * Vec3{1.0f, 0.0f, 0.0f});
}

inline Vec3 Up(const Quat& rotation) {
    return Normalize(rotation * Vec3{0.0f, 1.0f, 0.0f});
}

// Right-handed Y-up rotation looking along `forward` (-Z local axis maps to `forward`).
inline Quat LookRotation(const Vec3& forward, const Vec3& upHint = Vec3{0.0f, 1.0f, 0.0f}) {
    const float len2 = Length2(forward);
    if (len2 < 1e-12f) {
        return QuatIdentity();
    }
    const Vec3 fwd = Normalize(forward);
    const Mat4 m = Mat4::lookTo(fwd, Vec3{0.0f, 0.0f, 0.0f}, upHint);
    return Normalize(m.toQuaternion());
}

inline Vec3 ExtractPosition(const Mat4& m) {
    return Vec3{m[3].x, m[3].y, m[3].z};
}

inline Mat4 InverseMat4(const Mat4& m) {
    return inverse(m);
}

// Converts quaternion to Euler angles in degrees {pitch, yaw, roll} matching QuatFromEuler (Y-X-Z intrinsic).
inline Vec3 QuatToEulerDeg(const Quat& q) {
    const Mat3 rot(Normalize(q));
    // Rotation matrix R = R_y(yaw) * R_x(pitch) * R_z(roll):
    // R[2][1] = -sin(pitch) (column-major: rot[col][row], so rot[2].y = -sin(pitch))
    const float sinPitch = std::clamp(-rot[2].y, -1.0f, 1.0f);
    const float pitch = std::asin(sinPitch);
    float yaw = 0.0f;
    float roll = 0.0f;
    if (std::abs(std::cos(pitch)) > 1e-4f) {
        yaw = std::atan2(rot[2].x, rot[2].z);
        roll = std::atan2(rot[0].y, rot[1].y);
    } else {
        yaw = std::atan2(-rot[0].z, rot[0].x);
        roll = 0.0f;
    }
    return Vec3{RadToDeg(pitch), RadToDeg(yaw), RadToDeg(roll)};
}

inline Quat QuatFromEulerDeg(const Vec3& eulerDeg) {
    return QuatFromEuler(
        DegToRad(eulerDeg.x),
        DegToRad(eulerDeg.y),
        DegToRad(eulerDeg.z));
}

inline bool DecomposeMatrix(const Mat4& m, Vec3& outPos, Quat& outRot, Vec3& outScale) {
    outPos = ExtractPosition(m);
    Vec3 c0 = m[0].xyz;
    Vec3 c1 = m[1].xyz;
    Vec3 c2 = m[2].xyz;

    float sx = Length(c0);
    float sy = Length(c1);
    float sz = Length(c2);
    if (sx < 1e-6f || sy < 1e-6f || sz < 1e-6f) {
        outScale = Vec3{1.0f, 1.0f, 1.0f};
        outRot = QuatIdentity();
        return false;
    }

    c0 /= sx;
    c1 /= sy;
    c2 /= sz;

    // Handle reflection (negative determinant) by flipping X scale and axis.
    if (Dot(Cross(c0, c1), c2) < 0.0f) {
        sx = -sx;
        c0 = -c0;
    }

    outScale = Vec3{sx, sy, sz};
    const Mat3 rotMat(c0, c1, c2);
    outRot = Normalize(rotMat.toQuaternion());
    return true;
}

} // namespace tungsten
