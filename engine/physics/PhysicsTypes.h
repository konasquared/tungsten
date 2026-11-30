#pragma once

#include "engine/core/Math.h"
#include "engine/core/Types.h"

#include <cstdint>

namespace tungsten {

enum class CollisionEventType : uint8_t {
    Enter = 0,
    Stay = 1,
    Exit = 2
};

struct CollisionEvent {
    CollisionEventType type = CollisionEventType::Enter;
    Entity entityA = NullEntity;
    Entity entityB = NullEntity;
    Vec3 contactPoint{0.0f, 0.0f, 0.0f};
    Vec3 contactNormal{0.0f, 1.0f, 0.0f};
    float impulse = 0.0f;
    bool isTrigger = false;
};

struct RaycastHit {
    Entity entity = NullEntity;
    Vec3 point{0.0f, 0.0f, 0.0f};
    Vec3 normal{0.0f, 1.0f, 0.0f};
    float distance = 0.0f;
    bool hit = false;
};

struct PhysicsConfig {
    Vec3 gravity{0.0f, -9.81f, 0.0f};
    uint32_t maxBodies = 4096;
    uint32_t maxBodyPairs = 4096;
    uint32_t maxContactConstraints = 2048;
    uint32_t tempAllocatorSizeBytes = 10u * 1024u * 1024u;
};

} // namespace tungsten
