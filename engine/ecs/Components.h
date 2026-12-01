#pragma once

#include "engine/core/AssetHandle.h"
#include "engine/core/Math.h"
#include "engine/core/Types.h"

#include <string>

namespace tungsten {

struct MeshAsset;
struct MaterialAsset;
struct GltfAsset;
struct AudioClip;

struct TagComponent {
    std::string name;
};

struct TransformComponent {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation = QuatIdentity();
    Vec3 scale{1.0f, 1.0f, 1.0f};

    Vec3 prevPosition{0.0f, 0.0f, 0.0f};
    Quat prevRotation = QuatIdentity();
    Vec3 prevScale{1.0f, 1.0f, 1.0f};

    Mat4 localMatrix{1.0f};
    Mat4 worldMatrix{1.0f};
    Mat4 interpolatedWorldMatrix{1.0f};

    bool dirty = true;
    bool interpolate = true;

    void SetPosition(const Vec3& p) {
        position = p;
        dirty = true;
    }

    void SetRotation(const Quat& r) {
        rotation = r;
        dirty = true;
    }

    void SetScale(const Vec3& s) {
        scale = s;
        dirty = true;
    }

    void Teleport(const Vec3& p, const Quat& r) {
        position = p;
        prevPosition = p;
        rotation = r;
        prevRotation = r;
        dirty = true;
    }

    void Teleport(const Vec3& p, const Quat& r, const Vec3& s) {
        position = p;
        prevPosition = p;
        rotation = r;
        prevRotation = r;
        scale = s;
        prevScale = s;
        dirty = true;
    }
};

struct HierarchyComponent {
    Entity parent = NullEntity;
    Entity firstChild = NullEntity;
    Entity nextSibling = NullEntity;
    Entity prevSibling = NullEntity;
};

struct MeshComponent {
    AssetHandle<MeshAsset> mesh;
    AssetHandle<MaterialAsset> material;
    Vec4 baseColor{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 0.5f;
    float reflectance = 0.5f;
    Vec4 emissive{0.0f, 0.0f, 0.0f, 0.0f};
    bool castShadows = true;
    bool receiveShadows = true;
    bool visible = true;
};

struct GltfInstanceComponent {
    AssetHandle<GltfAsset> asset;
    bool castShadows = true;
    bool receiveShadows = true;
    bool visible = true;
};

struct AnimationComponent {
    std::string clip;
    bool loop = true;
    float speed = 1.0f;
    float blendSeconds = 0.2f;
    uint32_t restart = 0;
};

struct ScriptComponent {
    std::string path;
    bool enabled = true;

    bool IsActive() const { return enabled && !path.empty(); }
};

enum class LightType {
    Directional,
    Point,
    Spot
};

struct LightComponent {
    LightType type = LightType::Directional;
    Vec3 color{1.0f, 1.0f, 1.0f};
    float intensity = 100000.0f;
    float falloffRadius = 12.0f;
    float innerConeRad = 0.4f;
    float outerConeRad = 0.7f;
    bool castShadows = false;
};

enum class CameraMode {
    ThirdPersonFollow,
    Fly,
    Orbit
};

struct CameraComponent {
    CameraMode mode = CameraMode::ThirdPersonFollow;
    float fovYDeg = 60.0f;
    float nearPlane = 0.1f;
    float farPlane = 500.0f;
    bool primary = true;
};

enum class BodyType {
    Static,
    Kinematic,
    Dynamic
};

struct RigidBodyComponent {
    BodyType type = BodyType::Dynamic;
    float mass = 1.0f;
    float linearDamping = 0.05f;
    float angularDamping = 0.05f;
    float gravityFactor = 1.0f;
    float friction = 0.5f;
    float restitution = 0.2f;
    bool lockRotationX = false;
    bool lockRotationY = false;
    bool lockRotationZ = false;

    Vec3 linearVelocity{0.0f, 0.0f, 0.0f};
    Vec3 angularVelocity{0.0f, 0.0f, 0.0f};
    Vec3 pendingForce{0.0f, 0.0f, 0.0f};
    Vec3 pendingImpulse{0.0f, 0.0f, 0.0f};

    uint32_t joltBodyId = InvalidBodyId;
};

enum class ColliderShapeType {
    Box,
    Sphere,
    Capsule,
    Cylinder
};

struct ColliderComponent {
    ColliderShapeType shape = ColliderShapeType::Box;
    Vec3 halfExtents{0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    float halfHeight = 0.5f;
    Vec3 offset{0.0f, 0.0f, 0.0f};
    bool isTrigger = false;
};

struct CharacterControllerComponent {
    float height = 1.8f;
    float radius = 0.35f;
    float mass = 75.0f;
    float maxSlopeDeg = 45.0f;
    float stepUpHeight = 0.4f;
    float moveSpeed = 6.0f;
    float sprintMultiplier = 1.6f;
    float jumpSpeed = 6.5f;

    Vec3 desiredMoveDir{0.0f, 0.0f, 0.0f};
    bool jumpRequested = false;
    bool sprint = false;
    bool grounded = false;
    Vec3 velocity{0.0f, 0.0f, 0.0f};
};

struct AudioSourceComponent {
    AssetHandle<AudioClip> clip;
    bool spatial = true;
    bool loop = false;
    bool playOnAwake = false;
    float volume = 1.0f;
    float pitch = 1.0f;
    float minDistance = 1.5f;
    float maxDistance = 40.0f;
    float rolloff = 1.0f;

    bool playRequested = false;
    bool stopRequested = false;
    bool pauseRequested = false;
    bool isPlaying = false;
};

struct AudioListenerComponent {
    bool active = true;
    float masterGain = 1.0f;
};

} // namespace tungsten
