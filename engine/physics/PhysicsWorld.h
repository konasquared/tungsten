#pragma once

#include "engine/core/Math.h"
#include "engine/core/Types.h"
#include "engine/physics/PhysicsTypes.h"

#include <functional>
#include <memory>
#include <vector>

namespace tungsten {

class DebugDraw;
class World;

class PhysicsWorld {
public:
    using CollisionCallback = std::function<void(const CollisionEvent&)>;

    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    bool Initialize(const PhysicsConfig& config = {});
    void Shutdown();
    bool IsInitialized() const;

    void SyncEntities(World& world, bool syncExistingTransforms = false);
    void Step(World& world, float fixedDt);
    void Reset();

    void TeleportBody(World& world, Entity entity, const Vec3& position, const Quat& rotation);
    void TeleportCharacter(World& world, Entity entity, const Vec3& position);

    void SetCollisionCallback(CollisionCallback callback);
    const std::vector<CollisionEvent>& GetLastEvents() const;

    RaycastHit Raycast(
        const Vec3& origin,
        const Vec3& direction,
        float maxDistance,
        Entity ignoreEntity = NullEntity,
        bool hitTriggers = false) const;

    void OverlapSphere(
        const Vec3& center,
        float radius,
        std::vector<Entity>& outEntities,
        bool includeTriggers = true) const;

    void DrawDebug(DebugDraw& debugDraw, const Vec3& cameraPos) const;

    void OptimizeBroadPhase();
    void SetGravity(const Vec3& gravity);
    Vec3 GetGravity() const;

    size_t GetBodyCount() const;
    size_t GetActiveBodyCount() const;
    size_t GetCharacterCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace tungsten
