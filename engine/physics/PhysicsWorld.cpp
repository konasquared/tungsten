#ifndef JPH_DEBUG_RENDERER
#define JPH_DEBUG_RENDERER
#endif

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/AllowedDOFs.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/EstimateCollisionResponse.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>

#include "engine/physics/PhysicsWorld.h"

#include "engine/core/Log.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsDebugRenderer.h"
#include "engine/render/DebugDraw.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace tungsten {

namespace {

namespace Layers {
static constexpr JPH::ObjectLayer NON_MOVING = 0;
static constexpr JPH::ObjectLayer MOVING = 1;
static constexpr JPH::ObjectLayer TRIGGER = 2;
static constexpr JPH::ObjectLayer NUM_LAYERS = 3;
} // namespace Layers

namespace BroadPhaseLayers {
static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
static constexpr JPH::BroadPhaseLayer MOVING(1);
static constexpr uint32_t NUM_LAYERS = 2;
} // namespace BroadPhaseLayers

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        switch (inObject1) {
        case Layers::NON_MOVING:
            return inObject2 == Layers::MOVING;
        case Layers::MOVING:
            return true;
        case Layers::TRIGGER:
            return inObject2 == Layers::MOVING;
        default:
            return false;
        }
    }
};

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        m_objectToBroadPhase[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
        m_objectToBroadPhase[Layers::MOVING] = BroadPhaseLayers::MOVING;
        m_objectToBroadPhase[Layers::TRIGGER] = BroadPhaseLayers::MOVING;
    }

    uint32_t GetNumBroadPhaseLayers() const override {
        return BroadPhaseLayers::NUM_LAYERS;
    }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return m_objectToBroadPhase[inLayer];
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch (static_cast<JPH::BroadPhaseLayer::Type>(inLayer)) {
        case static_cast<JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::NON_MOVING):
            return "NON_MOVING";
        case static_cast<JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::MOVING):
            return "MOVING";
        default:
            return "INVALID";
        }
    }
#endif

private:
    JPH::BroadPhaseLayer m_objectToBroadPhase[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        switch (inLayer1) {
        case Layers::NON_MOVING:
            return inLayer2 == BroadPhaseLayers::MOVING;
        case Layers::MOVING:
            return true;
        case Layers::TRIGGER:
            return inLayer2 == BroadPhaseLayers::MOVING;
        default:
            return false;
        }
    }
};

class TriggerFilterImpl final : public JPH::ObjectLayerFilter {
public:
    explicit TriggerFilterImpl(bool includeTriggers)
        : m_includeTriggers(includeTriggers) {}

    bool ShouldCollide(JPH::ObjectLayer inLayer) const override {
        if (!m_includeTriggers && inLayer == Layers::TRIGGER) {
            return false;
        }
        return true;
    }

private:
    bool m_includeTriggers;
};

class IgnoreBodyIdsFilter final : public JPH::BodyFilter {
public:
    explicit IgnoreBodyIdsFilter(const std::vector<JPH::BodyID>& ignored)
        : m_ignored(ignored) {}

    bool ShouldCollide(const JPH::BodyID& inBodyID) const override {
        for (const auto& id : m_ignored) {
            if (id == inBodyID) {
                return false;
            }
        }
        return true;
    }

private:
    std::vector<JPH::BodyID> m_ignored;
};

std::mutex g_joltGlobalMutex;
uint32_t g_joltRefCount = 0;

void RetainJoltGlobals() {
    std::lock_guard<std::mutex> lock(g_joltGlobalMutex);
    if (g_joltRefCount == 0) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }
    ++g_joltRefCount;
}

void ReleaseJoltGlobals() {
    std::lock_guard<std::mutex> lock(g_joltGlobalMutex);
    if (g_joltRefCount == 0) {
        return;
    }
    --g_joltRefCount;
    if (g_joltRefCount == 0) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

inline JPH::Vec3 ToJoltVec(const Vec3& v) {
    return JPH::Vec3(v.x, v.y, v.z);
}

inline JPH::RVec3 ToJoltRVec(const Vec3& v) {
    return JPH::RVec3(v.x, v.y, v.z);
}

inline JPH::Quat ToJoltQuat(const Quat& q) {
    const Quat nq = Normalize(q);
    return JPH::Quat(nq.x, nq.y, nq.z, nq.w);
}

inline Vec3 FromJoltVec(const JPH::Vec3& v) {
    return Vec3{v.GetX(), v.GetY(), v.GetZ()};
}

inline Vec3 FromJoltRVec(const JPH::RVec3& v) {
    return Vec3{static_cast<float>(v.GetX()), static_cast<float>(v.GetY()), static_cast<float>(v.GetZ())};
}

inline Quat FromJoltQuat(const JPH::Quat& q) {
    return Normalize(QuatFromXYZW(q.GetX(), q.GetY(), q.GetZ(), q.GetW()));
}

Mat4 ComputeEntityWorldMatrix(const World& world, Entity entity, int depth = 0) {
    if (depth > 64 || !world.IsValid(entity)) {
        return Mat4{1.0f};
    }
    const auto* tc = world.TryGetComponent<TransformComponent>(entity);
    if (!tc) {
        return Mat4{1.0f};
    }
    const Mat4 local = ComposeMatrix(tc->position, tc->rotation, tc->scale);
    const Entity parent = world.GetParent(entity);
    if (parent != NullEntity && world.IsValid(parent)) {
        return ComputeEntityWorldMatrix(world, parent, depth + 1) * local;
    }
    return local;
}

void GetEntityWorldPose(const World& world, Entity entity, Vec3& outPos, Quat& outRot) {
    const auto* tc = world.TryGetComponent<TransformComponent>(entity);
    if (!tc) {
        outPos = Vec3{0.0f, 0.0f, 0.0f};
        outRot = QuatIdentity();
        return;
    }
    const Entity parent = world.GetParent(entity);
    if (parent == NullEntity || !world.IsValid(parent)) {
        outPos = tc->position;
        outRot = Normalize(tc->rotation);
        return;
    }
    const Mat4 worldMat = ComputeEntityWorldMatrix(world, entity);
    Vec3 unusedScale{1.0f, 1.0f, 1.0f};
    if (!DecomposeMatrix(worldMat, outPos, outRot, unusedScale)) {
        outPos = ExtractPosition(worldMat);
        outRot = Normalize(tc->rotation);
    }
}

void SetEntityFromWorldPose(World& world, Entity entity, const Vec3& worldPos, const Quat& worldRot) {
    auto* tc = world.TryGetComponent<TransformComponent>(entity);
    if (!tc) {
        return;
    }
    const Entity parent = world.GetParent(entity);
    if (parent == NullEntity || !world.IsValid(parent)) {
        tc->position = worldPos;
        tc->rotation = Normalize(worldRot);
        tc->dirty = true;
        return;
    }
    const Mat4 parentWorld = ComputeEntityWorldMatrix(world, parent);
    const Mat4 desiredWorld = ComposeMatrix(worldPos, Normalize(worldRot), tc->scale);
    const Mat4 localMat = InverseMat4(parentWorld) * desiredWorld;
    Vec3 localPos{};
    Quat localRot = QuatIdentity();
    Vec3 localScale{1.0f, 1.0f, 1.0f};
    if (DecomposeMatrix(localMat, localPos, localRot, localScale)) {
        tc->position = localPos;
        tc->rotation = localRot;
    } else {
        tc->position = ExtractPosition(localMat);
        tc->rotation = Normalize(worldRot);
    }
    tc->dirty = true;
}

JPH::ShapeRefC BuildColliderShape(const ColliderComponent& cc) {
    JPH::ShapeRefC baseShape;
    switch (cc.shape) {
    case ColliderShapeType::Box: {
        const Vec3 h{
            std::max(0.01f, cc.halfExtents.x),
            std::max(0.01f, cc.halfExtents.y),
            std::max(0.01f, cc.halfExtents.z)};
        const float convexRadius = std::min(0.05f, std::min({h.x, h.y, h.z}) * 0.5f);
        baseShape = new JPH::BoxShape(ToJoltVec(h), convexRadius);
        break;
    }
    case ColliderShapeType::Sphere: {
        const float r = std::max(0.01f, cc.radius);
        baseShape = new JPH::SphereShape(r);
        break;
    }
    case ColliderShapeType::Capsule: {
        const float r = std::max(0.01f, cc.radius);
        const float hh = std::max(0.01f, cc.halfHeight);
        baseShape = new JPH::CapsuleShape(hh, r);
        break;
    }
    case ColliderShapeType::Cylinder: {
        const float r = std::max(0.01f, cc.radius);
        const float hh = std::max(0.01f, cc.halfHeight);
        const float convexRadius = std::min(0.05f, std::min(r, hh) * 0.5f);
        baseShape = new JPH::CylinderShape(hh, r, convexRadius);
        break;
    }
    }

    if (Length2(cc.offset) > 1e-8f) {
        return new JPH::RotatedTranslatedShape(ToJoltVec(cc.offset), JPH::Quat::sIdentity(), baseShape);
    }
    return baseShape;
}

JPH::EMotionType ToJoltMotionType(BodyType type) {
    switch (type) {
    case BodyType::Static:
        return JPH::EMotionType::Static;
    case BodyType::Kinematic:
        return JPH::EMotionType::Kinematic;
    case BodyType::Dynamic:
        return JPH::EMotionType::Dynamic;
    }
    return JPH::EMotionType::Static;
}

JPH::EAllowedDOFs ComputeAllowedDOFs(const RigidBodyComponent& rb) {
    JPH::EAllowedDOFs dofs = JPH::EAllowedDOFs::TranslationX |
                             JPH::EAllowedDOFs::TranslationY |
                             JPH::EAllowedDOFs::TranslationZ;
    if (!rb.lockRotationX) {
        dofs |= JPH::EAllowedDOFs::RotationX;
    }
    if (!rb.lockRotationY) {
        dofs |= JPH::EAllowedDOFs::RotationY;
    }
    if (!rb.lockRotationZ) {
        dofs |= JPH::EAllowedDOFs::RotationZ;
    }
    return dofs;
}

struct RawContactEvent {
    CollisionEventType type = CollisionEventType::Enter;
    JPH::BodyID bodyA;
    JPH::BodyID bodyB;
    Vec3 point{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    float impulse = 0.0f;
    bool isTrigger = false;
};

class TungstenContactListener final : public JPH::ContactListener {
public:
    void OnContactAdded(
        const JPH::Body& inBody1,
        const JPH::Body& inBody2,
        const JPH::ContactManifold& inManifold,
        JPH::ContactSettings& ioSettings) override {
        float impulse = 0.0f;
        const bool isTrigger = ioSettings.mIsSensor || inBody1.IsSensor() || inBody2.IsSensor();
        if (!isTrigger) {
            JPH::CollisionEstimationResult res;
            JPH::EstimateCollisionResponse(
                inBody1,
                inBody2,
                inManifold,
                res,
                ioSettings.mCombinedFriction,
                ioSettings.mCombinedRestitution,
                1.0f,
                4);
            for (const auto& imp : res.mImpulses) {
                impulse = std::max(impulse, imp.mContactImpulse);
            }
        }

        Vec3 pt = FromJoltRVec(inManifold.mBaseOffset);
        if (!inManifold.mRelativeContactPointsOn1.empty()) {
            pt = FromJoltRVec(inManifold.GetWorldSpaceContactPointOn1(0));
        }

        RawContactEvent evt;
        evt.type = CollisionEventType::Enter;
        evt.bodyA = inBody1.GetID();
        evt.bodyB = inBody2.GetID();
        evt.point = pt;
        evt.normal = FromJoltVec(inManifold.mWorldSpaceNormal);
        evt.impulse = impulse;
        evt.isTrigger = isTrigger;

        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.push_back(evt);
    }

    void OnContactPersisted(
        const JPH::Body& inBody1,
        const JPH::Body& inBody2,
        const JPH::ContactManifold& inManifold,
        JPH::ContactSettings& ioSettings) override {
        Vec3 pt = FromJoltRVec(inManifold.mBaseOffset);
        if (!inManifold.mRelativeContactPointsOn1.empty()) {
            pt = FromJoltRVec(inManifold.GetWorldSpaceContactPointOn1(0));
        }

        RawContactEvent evt;
        evt.type = CollisionEventType::Stay;
        evt.bodyA = inBody1.GetID();
        evt.bodyB = inBody2.GetID();
        evt.point = pt;
        evt.normal = FromJoltVec(inManifold.mWorldSpaceNormal);
        evt.impulse = 0.0f;
        evt.isTrigger = ioSettings.mIsSensor || inBody1.IsSensor() || inBody2.IsSensor();

        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.push_back(evt);
    }

    void OnContactRemoved(const JPH::SubShapeIDPair& inSubShapePair) override {
        RawContactEvent evt;
        evt.type = CollisionEventType::Exit;
        evt.bodyA = inSubShapePair.GetBody1ID();
        evt.bodyB = inSubShapePair.GetBody2ID();

        std::lock_guard<std::mutex> lock(m_mutex);
        m_queue.push_back(evt);
    }

    void Drain(std::vector<RawContactEvent>& out) {
        std::lock_guard<std::mutex> lock(m_mutex);
        out.swap(m_queue);
        m_queue.clear();
    }

private:
    std::mutex m_mutex;
    std::vector<RawContactEvent> m_queue;
};

struct BodyRecord {
    JPH::BodyID bodyId;
    BodyType type = BodyType::Static;
    ColliderShapeType shapeType = ColliderShapeType::Box;
    Vec3 halfExtents{0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    float halfHeight = 0.5f;
    Vec3 offset{0.0f, 0.0f, 0.0f};
    bool isTrigger = false;
    Vec3 lastLinVel{0.0f, 0.0f, 0.0f};
    Vec3 lastAngVel{0.0f, 0.0f, 0.0f};
};

struct CharacterRecord {
    JPH::Ref<JPH::CharacterVirtual> controller;
    JPH::BodyID innerBodyId;
    float radius = 0.35f;
    float cylHalfHeight = 0.55f;
    float height = 1.8f;
    float maxSlopeDeg = 45.0f;
    float stepUpHeight = 0.4f;
    float mass = 75.0f;
};

} // namespace

struct PhysicsWorld::Impl {
    PhysicsConfig config;
    bool initialized = false;
    bool joltRetained = false;

    BPLayerInterfaceImpl bpInterface;
    ObjectVsBroadPhaseLayerFilterImpl objVsBpFilter;
    ObjectLayerPairFilterImpl objVsObjFilter;
    TungstenContactListener contactListener;

    std::unique_ptr<JPH::TempAllocatorImpl> tempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool> jobSystem;
    std::unique_ptr<JPH::PhysicsSystem> physicsSystem;
    std::unique_ptr<PhysicsDebugRenderer> debugRenderer;

    std::unordered_map<Entity, BodyRecord> bodies;
    std::unordered_map<Entity, CharacterRecord> characters;
    std::unordered_map<uint32_t, Entity> bodyToEntity;
    std::unordered_set<uint32_t> triggerBodyIds;

    CollisionCallback collisionCallback;
    std::vector<CollisionEvent> lastEvents;
    uint32_t pendingBroadphaseInserts = 0;

    void DestroyBodyRecord(Entity entity, const BodyRecord& rec) {
        if (!rec.bodyId.IsInvalid() && physicsSystem) {
            auto& bi = physicsSystem->GetBodyInterface();
            if (bi.IsAdded(rec.bodyId)) {
                bi.RemoveBody(rec.bodyId);
            }
            bi.DestroyBody(rec.bodyId);
            bodyToEntity.erase(rec.bodyId.GetIndexAndSequenceNumber());
            triggerBodyIds.erase(rec.bodyId.GetIndexAndSequenceNumber());
        }
        (void)entity;
    }

    void DestroyCharacterRecord(CharacterRecord& rec) {
        if (!rec.innerBodyId.IsInvalid()) {
            bodyToEntity.erase(rec.innerBodyId.GetIndexAndSequenceNumber());
        }
        rec.controller = nullptr;
        rec.innerBodyId = JPH::BodyID();
    }
};

PhysicsWorld::PhysicsWorld()
    : m_impl(std::make_unique<Impl>()) {}

PhysicsWorld::~PhysicsWorld() {
    Shutdown();
}

bool PhysicsWorld::Initialize(const PhysicsConfig& config) {
    if (m_impl->initialized) {
        return true;
    }

    m_impl->config = config;
    RetainJoltGlobals();
    m_impl->joltRetained = true;

    m_impl->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(config.tempAllocatorSizeBytes);
    const uint32_t hwThreads = std::max(1u, std::thread::hardware_concurrency());
    const int workerThreads = static_cast<int>(std::clamp(hwThreads > 1 ? hwThreads - 1 : 1u, 1u, 4u));
    m_impl->jobSystem = std::make_unique<JPH::JobSystemThreadPool>(
        JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, workerThreads);

    m_impl->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
    m_impl->physicsSystem->Init(
        config.maxBodies,
        0,
        config.maxBodyPairs,
        config.maxContactConstraints,
        m_impl->bpInterface,
        m_impl->objVsBpFilter,
        m_impl->objVsObjFilter);
    m_impl->physicsSystem->SetGravity(ToJoltVec(config.gravity));
    m_impl->physicsSystem->SetContactListener(&m_impl->contactListener);

    m_impl->debugRenderer = std::make_unique<PhysicsDebugRenderer>();
    m_impl->initialized = true;

    TUNGSTEN_LOG_INFO(
        "Physics",
        "Initialized Jolt PhysicsWorld (maxBodies={}, workers={}, gravity=({:.2f}, {:.2f}, {:.2f}))",
        config.maxBodies, workerThreads, config.gravity.x, config.gravity.y, config.gravity.z);
    return true;
}

void PhysicsWorld::Shutdown() {
    if (!m_impl || !m_impl->initialized) {
        return;
    }

    m_impl->characters.clear();
    m_impl->bodyToEntity.clear();
    m_impl->triggerBodyIds.clear();

    for (const auto& [entity, rec] : m_impl->bodies) {
        m_impl->DestroyBodyRecord(entity, rec);
    }
    m_impl->bodies.clear();
    m_impl->lastEvents.clear();

    std::vector<RawContactEvent> leftover;
    m_impl->contactListener.Drain(leftover);

    m_impl->debugRenderer.reset();
    m_impl->physicsSystem.reset();
    m_impl->jobSystem.reset();
    m_impl->tempAllocator.reset();

    if (m_impl->joltRetained) {
        ReleaseJoltGlobals();
        m_impl->joltRetained = false;
    }

    m_impl->initialized = false;
}

bool PhysicsWorld::IsInitialized() const {
    return m_impl && m_impl->initialized;
}

void PhysicsWorld::Reset() {
    if (!m_impl || !m_impl->initialized) {
        return;
    }

    for (auto& [entity, rec] : m_impl->characters) {
        (void)entity;
        m_impl->DestroyCharacterRecord(rec);
    }
    m_impl->characters.clear();

    for (const auto& [entity, rec] : m_impl->bodies) {
        m_impl->DestroyBodyRecord(entity, rec);
    }
    m_impl->bodies.clear();
    m_impl->bodyToEntity.clear();
    m_impl->triggerBodyIds.clear();
    m_impl->lastEvents.clear();
    m_impl->pendingBroadphaseInserts = 0;

    std::vector<RawContactEvent> leftover;
    m_impl->contactListener.Drain(leftover);

    if (m_impl->physicsSystem) {
        m_impl->physicsSystem->OptimizeBroadPhase();
    }
}

void PhysicsWorld::SyncEntities(World& world, bool syncExistingTransforms) {
    if (!m_impl->initialized) {
        return;
    }

    auto& bi = m_impl->physicsSystem->GetBodyInterface();

    // 1. Prune removed/changed rigid bodies
    for (auto it = m_impl->bodies.begin(); it != m_impl->bodies.end();) {
        const Entity entity = it->first;
        const bool alive = world.IsValid(entity) &&
                           world.HasComponent<TransformComponent>(entity) &&
                           world.HasComponent<RigidBodyComponent>(entity) &&
                           world.HasComponent<ColliderComponent>(entity);
        bool shapeChanged = false;
        if (alive) {
            const auto& rb = world.GetComponent<RigidBodyComponent>(entity);
            const auto& cc = world.GetComponent<ColliderComponent>(entity);
            const auto& rec = it->second;
            shapeChanged =
                rec.type != rb.type ||
                rec.shapeType != cc.shape ||
                rec.isTrigger != cc.isTrigger ||
                Length2(rec.halfExtents - cc.halfExtents) > 1e-6f ||
                std::abs(rec.radius - cc.radius) > 1e-5f ||
                std::abs(rec.halfHeight - cc.halfHeight) > 1e-5f ||
                Length2(rec.offset - cc.offset) > 1e-6f;
        }
        if (!alive || shapeChanged) {
            if (world.IsValid(entity) && world.HasComponent<RigidBodyComponent>(entity)) {
                world.GetComponent<RigidBodyComponent>(entity).joltBodyId = InvalidBodyId;
            }
            m_impl->DestroyBodyRecord(entity, it->second);
            it = m_impl->bodies.erase(it);
        } else {
            if (syncExistingTransforms || it->second.type == BodyType::Static) {
                Vec3 worldPos{};
                Quat worldRot = QuatIdentity();
                GetEntityWorldPose(world, entity, worldPos, worldRot);
                bi.SetPositionAndRotationWhenChanged(
                    it->second.bodyId,
                    ToJoltRVec(worldPos),
                    ToJoltQuat(worldRot),
                    JPH::EActivation::DontActivate);
            }
            ++it;
        }
    }

    // 2. Create missing rigid bodies
    auto rbView = world.Registry().view<TransformComponent, RigidBodyComponent, ColliderComponent>();
    for (auto entity : rbView) {
        if (m_impl->bodies.find(entity) != m_impl->bodies.end()) {
            continue;
        }

        auto& rb = rbView.get<RigidBodyComponent>(entity);
        const auto& cc = rbView.get<ColliderComponent>(entity);

        Vec3 worldPos{};
        Quat worldRot = QuatIdentity();
        GetEntityWorldPose(world, entity, worldPos, worldRot);

        JPH::ShapeRefC shape = BuildColliderShape(cc);
        const JPH::EMotionType motionType = cc.isTrigger ? JPH::EMotionType::Static : ToJoltMotionType(rb.type);
        const JPH::ObjectLayer objLayer =
            cc.isTrigger ? Layers::TRIGGER : (motionType == JPH::EMotionType::Static ? Layers::NON_MOVING : Layers::MOVING);

        JPH::BodyCreationSettings settings(
            shape,
            ToJoltRVec(worldPos),
            ToJoltQuat(worldRot),
            motionType,
            objLayer);
        settings.mIsSensor = cc.isTrigger;
        settings.mFriction = rb.friction;
        settings.mRestitution = rb.restitution;
        settings.mLinearDamping = rb.linearDamping;
        settings.mAngularDamping = rb.angularDamping;
        settings.mGravityFactor = rb.gravityFactor;
        settings.mAllowedDOFs = ComputeAllowedDOFs(rb);
        settings.mUserData = static_cast<uint64_t>(entt::to_integral(entity));

        if (motionType == JPH::EMotionType::Dynamic) {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = std::max(0.01f, rb.mass);
            settings.mLinearVelocity = ToJoltVec(rb.linearVelocity);
            settings.mAngularVelocity = ToJoltVec(rb.angularVelocity);
        }

        const JPH::EActivation activation =
            (motionType == JPH::EMotionType::Static) ? JPH::EActivation::DontActivate : JPH::EActivation::Activate;
        JPH::BodyID id = bi.CreateAndAddBody(settings, activation);
        if (id.IsInvalid()) {
            TUNGSTEN_LOG_ERROR("Physics", "Failed to create Jolt body (maxBodies limit reached?)");
            continue;
        }

        rb.joltBodyId = id.GetIndexAndSequenceNumber();
        BodyRecord rec;
        rec.bodyId = id;
        rec.type = rb.type;
        rec.shapeType = cc.shape;
        rec.halfExtents = cc.halfExtents;
        rec.radius = cc.radius;
        rec.halfHeight = cc.halfHeight;
        rec.offset = cc.offset;
        rec.isTrigger = cc.isTrigger;
        rec.lastLinVel = rb.linearVelocity;
        rec.lastAngVel = rb.angularVelocity;

        m_impl->bodies.emplace(entity, rec);
        m_impl->bodyToEntity[rb.joltBodyId] = entity;
        if (cc.isTrigger) {
            m_impl->triggerBodyIds.insert(rb.joltBodyId);
        }
        ++m_impl->pendingBroadphaseInserts;
    }

    // 3. Prune removed/changed character controllers
    for (auto it = m_impl->characters.begin(); it != m_impl->characters.end();) {
        const Entity entity = it->first;
        const bool alive = world.IsValid(entity) &&
                           world.HasComponent<TransformComponent>(entity) &&
                           world.HasComponent<CharacterControllerComponent>(entity);
        bool shapeChanged = false;
        if (alive) {
            const auto& ccc = world.GetComponent<CharacterControllerComponent>(entity);
            shapeChanged =
                std::abs(it->second.height - ccc.height) > 1e-4f ||
                std::abs(it->second.radius - ccc.radius) > 1e-4f;
        }
        if (!alive || shapeChanged) {
            m_impl->DestroyCharacterRecord(it->second);
            it = m_impl->characters.erase(it);
        } else {
            if (syncExistingTransforms && it->second.controller) {
                Vec3 worldPos{};
                Quat worldRot = QuatIdentity();
                GetEntityWorldPose(world, entity, worldPos, worldRot);
                it->second.controller->SetPosition(ToJoltRVec(worldPos));
            }
            ++it;
        }
    }

    // 4. Create missing character controllers
    auto charView = world.Registry().view<TransformComponent, CharacterControllerComponent>();
    for (auto entity : charView) {
        if (m_impl->characters.find(entity) != m_impl->characters.end()) {
            continue;
        }

        const auto& ccc = charView.get<CharacterControllerComponent>(entity);

        Vec3 worldPos{};
        Quat worldRot = QuatIdentity();
        GetEntityWorldPose(world, entity, worldPos, worldRot);

        const float radius = std::max(0.1f, ccc.radius);
        const float cylHalfHeight = std::max(0.05f, (ccc.height - 2.0f * radius) * 0.5f);
        JPH::ShapeRefC capsule = new JPH::CapsuleShape(cylHalfHeight, radius);

        JPH::CharacterVirtualSettings settings;
        settings.mUp = JPH::Vec3::sAxisY();
        settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -cylHalfHeight);
        settings.mShape = capsule;
        settings.mMaxSlopeAngle = DegToRad(ccc.maxSlopeDeg);
        settings.mMass = std::max(1.0f, ccc.mass);
        settings.mMaxStrength = 120.0f;
        settings.mInnerBodyShape = capsule;
        settings.mInnerBodyLayer = Layers::MOVING;

        JPH::Ref<JPH::CharacterVirtual> cv = new JPH::CharacterVirtual(
            &settings,
            ToJoltRVec(worldPos),
            JPH::Quat::sIdentity(),
            static_cast<uint64_t>(entt::to_integral(entity)),
            m_impl->physicsSystem.get());

        CharacterRecord rec;
        rec.controller = cv;
        rec.innerBodyId = cv->GetInnerBodyID();
        rec.radius = radius;
        rec.cylHalfHeight = cylHalfHeight;
        rec.height = ccc.height;
        rec.maxSlopeDeg = ccc.maxSlopeDeg;
        rec.stepUpHeight = ccc.stepUpHeight;
        rec.mass = ccc.mass;

        if (!rec.innerBodyId.IsInvalid()) {
            m_impl->bodyToEntity[rec.innerBodyId.GetIndexAndSequenceNumber()] = entity;
        }
        m_impl->characters.emplace(entity, std::move(rec));
    }

    if (m_impl->pendingBroadphaseInserts >= 8) {
        m_impl->physicsSystem->OptimizeBroadPhase();
        m_impl->pendingBroadphaseInserts = 0;
    }
}

void PhysicsWorld::Step(World& world, float fixedDt) {
    if (!m_impl->initialized || fixedDt <= 0.0f) {
        return;
    }

    SyncEntities(world);

    auto& bi = m_impl->physicsSystem->GetBodyInterface();

    // Apply user forces, impulses, velocity edits, and kinematic targets
    for (auto& [entity, rec] : m_impl->bodies) {
        if (!world.IsValid(entity) || !world.HasComponent<RigidBodyComponent>(entity)) {
            continue;
        }
        auto& tc = world.GetComponent<TransformComponent>(entity);
        auto& rb = world.GetComponent<RigidBodyComponent>(entity);

        if (rec.type == BodyType::Dynamic && !rec.isTrigger) {
            if (Length2(rb.linearVelocity - rec.lastLinVel) > 1e-8f) {
                bi.SetLinearVelocity(rec.bodyId, ToJoltVec(rb.linearVelocity));
            }
            if (Length2(rb.angularVelocity - rec.lastAngVel) > 1e-8f) {
                bi.SetAngularVelocity(rec.bodyId, ToJoltVec(rb.angularVelocity));
            }
            if (Length2(rb.pendingForce) > 1e-8f) {
                bi.AddForce(rec.bodyId, ToJoltVec(rb.pendingForce));
                rb.pendingForce = Vec3{0.0f, 0.0f, 0.0f};
            }
            if (Length2(rb.pendingImpulse) > 1e-8f) {
                bi.AddImpulse(rec.bodyId, ToJoltVec(rb.pendingImpulse));
                rb.pendingImpulse = Vec3{0.0f, 0.0f, 0.0f};
            }
        } else if (rec.type == BodyType::Kinematic && !rec.isTrigger) {
            Vec3 worldPos{};
            Quat worldRot = QuatIdentity();
            GetEntityWorldPose(world, entity, worldPos, worldRot);
            bi.MoveKinematic(rec.bodyId, ToJoltRVec(worldPos), ToJoltQuat(worldRot), fixedDt);
        }
        (void)tc;
    }

    m_impl->physicsSystem->Update(
        fixedDt,
        1,
        m_impl->tempAllocator.get(),
        m_impl->jobSystem.get());

    // Step CharacterVirtual controllers
    const JPH::Vec3 gravityVec = ToJoltVec(m_impl->config.gravity);
    const auto& bpFilter = m_impl->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
    const auto& objFilter = m_impl->physicsSystem->GetDefaultLayerFilter(Layers::MOVING);

    for (auto& [entity, rec] : m_impl->characters) {
        if (!rec.controller || !world.IsValid(entity) ||
            !world.HasComponent<TransformComponent>(entity) ||
            !world.HasComponent<CharacterControllerComponent>(entity)) {
            continue;
        }

        auto& tc = world.GetComponent<TransformComponent>(entity);
        auto& ccc = world.GetComponent<CharacterControllerComponent>(entity);

        JPH::CharacterVirtual* cv = rec.controller.GetPtr();
        cv->UpdateGroundVelocity();

        const bool onGround =
            cv->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
        const bool movingAwayFromGround = false;

        Vec3 desiredDir = ccc.desiredMoveDir;
        desiredDir.y = 0.0f;
        const float dirLen = Length(desiredDir);
        if (dirLen > 1e-5f) {
            desiredDir /= dirLen;
        } else {
            desiredDir = Vec3{0.0f, 0.0f, 0.0f};
        }

        const float speed = ccc.moveSpeed * (ccc.sprint ? ccc.sprintMultiplier : 1.0f);
        const JPH::Vec3 desiredHorizontal = ToJoltVec(desiredDir * speed);

        JPH::Vec3 newVelocity;
        if (onGround && !movingAwayFromGround) {
            newVelocity = cv->GetGroundVelocity() + desiredHorizontal;
            if (ccc.jumpRequested) {
                newVelocity += JPH::Vec3(0.0f, ccc.jumpSpeed, 0.0f);
                ccc.jumpRequested = false;
            } else {
                newVelocity += JPH::Vec3(0.0f, gravityVec.GetY() * fixedDt, 0.0f);
            }
        } else {
            const float currentY = cv->GetLinearVelocity().GetY();
            newVelocity = JPH::Vec3(
                desiredHorizontal.GetX(),
                currentY + gravityVec.GetY() * fixedDt,
                desiredHorizontal.GetZ());
            ccc.jumpRequested = false;
        }

        cv->SetLinearVelocity(newVelocity);

        JPH::CharacterVirtual::ExtendedUpdateSettings extSettings;
        extSettings.mStickToFloorStepDown = JPH::Vec3(0.0f, -0.5f, 0.0f);
        extSettings.mWalkStairsStepUp = JPH::Vec3(0.0f, std::max(0.0f, ccc.stepUpHeight), 0.0f);
        extSettings.mWalkStairsMinStepForward = 0.02f;
        extSettings.mWalkStairsStepForwardTest = 0.2f;

        JPH::BodyFilter defaultBodyFilter;
        JPH::ShapeFilter defaultShapeFilter;
        cv->ExtendedUpdate(
            fixedDt,
            gravityVec,
            extSettings,
            bpFilter,
            objFilter,
            defaultBodyFilter,
            defaultShapeFilter,
            *m_impl->tempAllocator);

        Vec3 curWorldPos{};
        Quat curWorldRot = QuatIdentity();
        GetEntityWorldPose(world, entity, curWorldPos, curWorldRot);
        SetEntityFromWorldPose(world, entity, FromJoltRVec(cv->GetPosition()), curWorldRot);
        (void)tc;

        ccc.grounded = (cv->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround);
        ccc.velocity = FromJoltVec(cv->GetLinearVelocity());
    }

    // Write back Dynamic body transforms and velocities
    for (auto& [entity, rec] : m_impl->bodies) {
        if (rec.type != BodyType::Dynamic || rec.isTrigger ||
            !world.IsValid(entity) || !world.HasComponent<TransformComponent>(entity) ||
            !world.HasComponent<RigidBodyComponent>(entity)) {
            continue;
        }

        auto& rb = world.GetComponent<RigidBodyComponent>(entity);

        SetEntityFromWorldPose(
            world,
            entity,
            FromJoltRVec(bi.GetPosition(rec.bodyId)),
            FromJoltQuat(bi.GetRotation(rec.bodyId)));

        rb.linearVelocity = FromJoltVec(bi.GetLinearVelocity(rec.bodyId));
        rb.angularVelocity = FromJoltVec(bi.GetAngularVelocity(rec.bodyId));
        rec.lastLinVel = rb.linearVelocity;
        rec.lastAngVel = rb.angularVelocity;
    }

    // Drain contact events from worker callbacks and resolve to Entities on main thread
    std::vector<RawContactEvent> rawEvents;
    m_impl->contactListener.Drain(rawEvents);
    m_impl->lastEvents.clear();
    m_impl->lastEvents.reserve(rawEvents.size());

    for (const auto& raw : rawEvents) {
        if (raw.type == CollisionEventType::Exit &&
            m_impl->physicsSystem->WereBodiesInContact(raw.bodyA, raw.bodyB)) {
            continue;
        }

        const uint32_t idA = raw.bodyA.GetIndexAndSequenceNumber();
        const uint32_t idB = raw.bodyB.GetIndexAndSequenceNumber();
        auto itA = m_impl->bodyToEntity.find(idA);
        auto itB = m_impl->bodyToEntity.find(idB);
        if (itA == m_impl->bodyToEntity.end() || itB == m_impl->bodyToEntity.end()) {
            continue;
        }

        CollisionEvent evt;
        evt.type = raw.type;
        evt.entityA = itA->second;
        evt.entityB = itB->second;
        evt.contactPoint = raw.point;
        evt.contactNormal = raw.normal;
        evt.impulse = raw.impulse;
        evt.isTrigger = raw.isTrigger ||
                        (m_impl->triggerBodyIds.count(idA) > 0) ||
                        (m_impl->triggerBodyIds.count(idB) > 0);

        m_impl->lastEvents.push_back(evt);
        if (m_impl->collisionCallback) {
            m_impl->collisionCallback(evt);
        }
    }
}

void PhysicsWorld::TeleportBody(
    World& world,
    Entity entity,
    const Vec3& position,
    const Quat& rotation) {
    if (!m_impl->initialized || !world.IsValid(entity)) {
        return;
    }
    SetEntityFromWorldPose(world, entity, position, rotation);
    if (auto* tc = world.TryGetComponent<TransformComponent>(entity)) {
        tc->Teleport(tc->position, tc->rotation);
    }

    auto it = m_impl->bodies.find(entity);
    if (it != m_impl->bodies.end()) {
        auto& bi = m_impl->physicsSystem->GetBodyInterface();
        bi.SetPositionAndRotation(
            it->second.bodyId,
            ToJoltRVec(position),
            ToJoltQuat(rotation),
            JPH::EActivation::Activate);
        if (it->second.type == BodyType::Dynamic) {
            bi.SetLinearVelocity(it->second.bodyId, JPH::Vec3::sZero());
            bi.SetAngularVelocity(it->second.bodyId, JPH::Vec3::sZero());
            it->second.lastLinVel = Vec3{0.0f, 0.0f, 0.0f};
            it->second.lastAngVel = Vec3{0.0f, 0.0f, 0.0f};
            if (auto* rb = world.TryGetComponent<RigidBodyComponent>(entity)) {
                rb->linearVelocity = Vec3{0.0f, 0.0f, 0.0f};
                rb->angularVelocity = Vec3{0.0f, 0.0f, 0.0f};
                rb->pendingForce = Vec3{0.0f, 0.0f, 0.0f};
                rb->pendingImpulse = Vec3{0.0f, 0.0f, 0.0f};
            }
        }
    }
}

void PhysicsWorld::TeleportCharacter(World& world, Entity entity, const Vec3& position) {
    if (!m_impl->initialized || !world.IsValid(entity)) {
        return;
    }
    Vec3 curWorldPos{};
    Quat curWorldRot = QuatIdentity();
    GetEntityWorldPose(world, entity, curWorldPos, curWorldRot);
    SetEntityFromWorldPose(world, entity, position, curWorldRot);
    if (auto* tc = world.TryGetComponent<TransformComponent>(entity)) {
        tc->Teleport(tc->position, tc->rotation);
    }
    if (auto* ccc = world.TryGetComponent<CharacterControllerComponent>(entity)) {
        ccc->velocity = Vec3{0.0f, 0.0f, 0.0f};
        ccc->jumpRequested = false;
    }

    auto it = m_impl->characters.find(entity);
    if (it != m_impl->characters.end() && it->second.controller) {
        it->second.controller->SetPosition(ToJoltRVec(position));
        it->second.controller->SetLinearVelocity(JPH::Vec3::sZero());
        const auto& bpFilter = m_impl->physicsSystem->GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
        const auto& objFilter = m_impl->physicsSystem->GetDefaultLayerFilter(Layers::MOVING);
        JPH::BodyFilter bodyFilter;
        JPH::ShapeFilter shapeFilter;
        it->second.controller->RefreshContacts(
            bpFilter, objFilter, bodyFilter, shapeFilter, *m_impl->tempAllocator);
    }
}

void PhysicsWorld::SetCollisionCallback(CollisionCallback callback) {
    m_impl->collisionCallback = std::move(callback);
}

const std::vector<CollisionEvent>& PhysicsWorld::GetLastEvents() const {
    return m_impl->lastEvents;
}

RaycastHit PhysicsWorld::Raycast(
    const Vec3& origin,
    const Vec3& direction,
    float maxDistance,
    Entity ignoreEntity,
    bool hitTriggers) const {
    RaycastHit out;
    if (!m_impl->initialized || maxDistance <= 0.0f) {
        return out;
    }

    const float dirLen = Length(direction);
    if (dirLen < 1e-6f) {
        return out;
    }
    const Vec3 normDir = direction / dirLen;

    std::vector<JPH::BodyID> ignoredIds;
    if (ignoreEntity != NullEntity) {
        if (auto bIt = m_impl->bodies.find(ignoreEntity); bIt != m_impl->bodies.end()) {
            ignoredIds.push_back(bIt->second.bodyId);
        }
        if (auto cIt = m_impl->characters.find(ignoreEntity);
            cIt != m_impl->characters.end() && !cIt->second.innerBodyId.IsInvalid()) {
            ignoredIds.push_back(cIt->second.innerBodyId);
        }
    }

    const JPH::RRayCast ray(ToJoltRVec(origin), ToJoltVec(normDir * maxDistance));
    JPH::RayCastResult hitResult;

    const JPH::BroadPhaseLayerFilter defaultBpFilter;
    const TriggerFilterImpl objFilter(hitTriggers);
    const IgnoreBodyIdsFilter bodyFilter(ignoredIds);

    if (!m_impl->physicsSystem->GetNarrowPhaseQuery().CastRay(
            ray, hitResult, defaultBpFilter, objFilter, bodyFilter)) {
        return out;
    }

    const JPH::RVec3 hitPos = ray.GetPointOnRay(hitResult.mFraction);
    Vec3 hitNormal{0.0f, 1.0f, 0.0f};
    {
        JPH::BodyLockRead lock(m_impl->physicsSystem->GetBodyLockInterface(), hitResult.mBodyID);
        if (lock.Succeeded()) {
            const JPH::Body& body = lock.GetBody();
            hitNormal = FromJoltVec(body.GetWorldSpaceSurfaceNormal(hitResult.mSubShapeID2, hitPos));
        }
    }

    out.hit = true;
    out.point = FromJoltRVec(hitPos);
    out.normal = hitNormal;
    out.distance = hitResult.mFraction * maxDistance;

    const uint32_t rawId = hitResult.mBodyID.GetIndexAndSequenceNumber();
    if (auto eIt = m_impl->bodyToEntity.find(rawId); eIt != m_impl->bodyToEntity.end()) {
        out.entity = eIt->second;
    }
    return out;
}

void PhysicsWorld::OverlapSphere(
    const Vec3& center,
    float radius,
    std::vector<Entity>& outEntities,
    bool includeTriggers) const {
    outEntities.clear();
    if (!m_impl->initialized || radius <= 0.0f) {
        return;
    }

    JPH::SphereShape sphere(radius);
    sphere.SetEmbedded();

    JPH::CollideShapeSettings settings;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;

    const JPH::BroadPhaseLayerFilter defaultBpFilter;
    const TriggerFilterImpl objFilter(includeTriggers);

    m_impl->physicsSystem->GetNarrowPhaseQuery().CollideShape(
        &sphere,
        JPH::Vec3::sReplicate(1.0f),
        JPH::RMat44::sTranslation(ToJoltRVec(center)),
        settings,
        ToJoltRVec(center),
        collector,
        defaultBpFilter,
        objFilter);

    std::unordered_set<uint32_t> seenEntities;
    for (const auto& hit : collector.mHits) {
        const uint32_t rawId = hit.mBodyID2.GetIndexAndSequenceNumber();
        auto eIt = m_impl->bodyToEntity.find(rawId);
        if (eIt != m_impl->bodyToEntity.end()) {
            const uint32_t eKey = static_cast<uint32_t>(entt::to_integral(eIt->second));
            if (seenEntities.insert(eKey).second) {
                outEntities.push_back(eIt->second);
            }
        }
    }
}

void PhysicsWorld::DrawDebug(DebugDraw& debugDraw, const Vec3& cameraPos) const {
    if (!m_impl->initialized || !m_impl->debugRenderer) {
        return;
    }

    m_impl->debugRenderer->SetDebugDraw(&debugDraw);
    m_impl->debugRenderer->SetCameraPos(ToJoltRVec(cameraPos));

    JPH::BodyManager::DrawSettings drawSettings;
    drawSettings.mDrawShape = true;
    drawSettings.mDrawShapeWireframe = true;
    drawSettings.mDrawShapeColor = JPH::BodyManager::EShapeColor::MotionTypeColor;

    m_impl->physicsSystem->DrawBodies(drawSettings, m_impl->debugRenderer.get());
    m_impl->debugRenderer->NextFrame();
    m_impl->debugRenderer->SetDebugDraw(nullptr);

    for (const auto& [entity, rec] : m_impl->characters) {
        (void)entity;
        if (!rec.controller) {
            continue;
        }
        const Vec3 pos = FromJoltRVec(rec.controller->GetPosition());
        debugDraw.DrawCapsule(
            pos,
            rec.cylHalfHeight,
            rec.radius,
            QuatIdentity(),
            Vec4{0.15f, 1.0f, 0.85f, 1.0f},
            16);
    }
}

void PhysicsWorld::OptimizeBroadPhase() {
    if (m_impl->initialized && m_impl->physicsSystem) {
        m_impl->physicsSystem->OptimizeBroadPhase();
    }
}

void PhysicsWorld::SetGravity(const Vec3& gravity) {
    m_impl->config.gravity = gravity;
    if (m_impl->initialized && m_impl->physicsSystem) {
        m_impl->physicsSystem->SetGravity(ToJoltVec(gravity));
    }
}

Vec3 PhysicsWorld::GetGravity() const {
    return m_impl->config.gravity;
}

size_t PhysicsWorld::GetBodyCount() const {
    return m_impl->bodies.size();
}

size_t PhysicsWorld::GetActiveBodyCount() const {
    if (!m_impl->initialized || !m_impl->physicsSystem) {
        return 0;
    }
    return m_impl->physicsSystem->GetNumActiveBodies(JPH::EBodyType::RigidBody);
}

size_t PhysicsWorld::GetCharacterCount() const {
    return m_impl->characters.size();
}

} // namespace tungsten
