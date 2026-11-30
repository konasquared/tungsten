#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/render/DebugDraw.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

using namespace tungsten;

int main() {
    PhysicsWorld physics;
    CHECK(physics.Initialize());

    World world;

    bool sawSolidContact = false;
    bool sawTriggerEnter = false;
    physics.SetCollisionCallback([&](const CollisionEvent& evt) {
        if (evt.type == CollisionEventType::Enter) {
            if (evt.isTrigger) {
                sawTriggerEnter = true;
            } else if (evt.impulse > 0.1f) {
                sawSolidContact = true;
            }
        }
    });

    // Static floor (top surface at y = 0.0)
    Entity floor = world.CreateEntity("Floor");
    world.AddComponent<TransformComponent>(floor).Teleport(Vec3{0.0f, -0.5f, 0.0f}, QuatIdentity());
    auto& floorRb = world.AddComponent<RigidBodyComponent>(floor);
    floorRb.type = BodyType::Static;
    auto& floorCc = world.AddComponent<ColliderComponent>(floor);
    floorCc.shape = ColliderShapeType::Box;
    floorCc.halfExtents = Vec3{25.0f, 0.5f, 25.0f};

    // Dynamic box dropped from y = 3.0 (halfHeight = 0.5 -> rests at y = 0.5)
    Entity box = world.CreateEntity("FallingBox");
    world.AddComponent<TransformComponent>(box).Teleport(Vec3{0.0f, 3.0f, 0.0f}, QuatIdentity());
    auto& boxRb = world.AddComponent<RigidBodyComponent>(box);
    boxRb.type = BodyType::Dynamic;
    boxRb.mass = 10.0f;
    boxRb.restitution = 0.0f;
    auto& boxCc = world.AddComponent<ColliderComponent>(box);
    boxCc.shape = ColliderShapeType::Box;
    boxCc.halfExtents = Vec3{0.5f, 0.5f, 0.5f};

    // Trigger zone floating at (5, 2.0, 0) with dynamic sphere falling straight through it
    Entity trigger = world.CreateEntity("TriggerZone");
    world.AddComponent<TransformComponent>(trigger).Teleport(Vec3{5.0f, 2.0f, 0.0f}, QuatIdentity());
    world.AddComponent<RigidBodyComponent>(trigger).type = BodyType::Static;
    auto& trigCc = world.AddComponent<ColliderComponent>(trigger);
    trigCc.shape = ColliderShapeType::Box;
    trigCc.halfExtents = Vec3{1.0f, 0.5f, 1.0f};
    trigCc.isTrigger = true;

    Entity sphere = world.CreateEntity("FallingSphere");
    world.AddComponent<TransformComponent>(sphere).Teleport(Vec3{5.0f, 4.0f, 0.0f}, QuatIdentity());
    auto& sphRb = world.AddComponent<RigidBodyComponent>(sphere);
    sphRb.type = BodyType::Dynamic;
    sphRb.mass = 5.0f;
    auto& sphCc = world.AddComponent<ColliderComponent>(sphere);
    sphCc.shape = ColliderShapeType::Sphere;
    sphCc.radius = 0.35f;

    // Step 2 seconds (120 steps @ 60Hz)
    constexpr float dt = 1.0f / 60.0f;
    for (int i = 0; i < 120; ++i) {
        physics.Step(world, dt);
    }

    const Vec3 boxPos = world.GetComponent<TransformComponent>(box).position;
    CHECK(boxPos.y > 0.44f && boxPos.y < 0.56f);
    CHECK(sawSolidContact);

    // Trigger sphere must fall ALL THE WAY past trigger zone down to floor (y ~ 0.35)
    const Vec3 sphPos = world.GetComponent<TransformComponent>(sphere).position;
    CHECK(sphPos.y < 0.55f);
    CHECK(sawTriggerEnter);

    // Raycast from above box
    const RaycastHit hitBox = physics.Raycast(Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}, 10.0f);
    CHECK(hitBox.hit);
    CHECK(hitBox.entity == box);
    CHECK(hitBox.normal.y > 0.9f);

    // Raycast ignoring box hits floor
    const RaycastHit hitFloor = physics.Raycast(Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}, 10.0f, box);
    CHECK(hitFloor.hit);
    CHECK(hitFloor.entity == floor);

    // Raycast ignoring triggers skips trigger box at (5, 2, 0) and hits floor/sphere
    const RaycastHit skipTrig = physics.Raycast(Vec3{5.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}, 10.0f, NullEntity, false);
    CHECK(skipTrig.hit);
    CHECK(skipTrig.entity != trigger);

    // OverlapSphere finds floor and box near origin
    std::vector<Entity> overlaps;
    physics.OverlapSphere(Vec3{0.0f, 0.5f, 0.0f}, 1.5f, overlaps, false);
    CHECK(overlaps.size() >= 2);

    // CharacterController test: gravity settle, jump, and stair climb
    Entity stair = world.CreateEntity("Step");
    world.AddComponent<TransformComponent>(stair).Teleport(Vec3{-4.0f, 0.125f, -2.5f}, QuatIdentity());
    world.AddComponent<RigidBodyComponent>(stair).type = BodyType::Static;
    auto& stairCc = world.AddComponent<ColliderComponent>(stair);
    stairCc.shape = ColliderShapeType::Box;
    stairCc.halfExtents = Vec3{2.0f, 0.125f, 2.0f}; // Top at y = 0.25m

    Entity player = world.CreateEntity("Player");
    world.AddComponent<TransformComponent>(player).Teleport(Vec3{-4.0f, 1.5f, 1.0f}, QuatIdentity());
    auto& ccc = world.AddComponent<CharacterControllerComponent>(player);
    ccc.height = 1.8f;
    ccc.radius = 0.35f;
    ccc.moveSpeed = 6.0f;
    ccc.jumpSpeed = 6.5f;
    ccc.stepUpHeight = 0.4f;

    // Land on floor (halfHeight + radius = 0.9m)
    for (int i = 0; i < 60; ++i) {
        physics.Step(world, dt);
    }
    CHECK(ccc.grounded);
    const float groundedY = world.GetComponent<TransformComponent>(player).position.y;
    CHECK(groundedY > 0.80f && groundedY < 1.05f);

    // Jump test
    ccc.jumpRequested = true;
    for (int i = 0; i < 12; ++i) {
        physics.Step(world, dt);
    }
    CHECK(world.GetComponent<TransformComponent>(player).position.y > groundedY + 0.4f);

    // Re-settle (hang time of jumpSpeed=6.5 under g=9.81 is ~1.33s), then walk forward onto the 0.25m stair step
    for (int i = 0; i < 100; ++i) {
        physics.Step(world, dt);
    }
    CHECK(ccc.grounded);

    ccc.desiredMoveDir = Vec3{0.0f, 0.0f, -1.0f};
    // Stair spans z in [-4.5, -0.5]. At 6.0 m/s from z=+1.0, 35 steps (~3.5m) lands at z~=-2.5 right on top of the step.
    for (int i = 0; i < 35; ++i) {
        physics.Step(world, dt);
    }
    ccc.desiredMoveDir = Vec3{0.0f, 0.0f, 0.0f};
    const Vec3 postStairPos = world.GetComponent<TransformComponent>(player).position;
    CHECK(postStairPos.z < -1.0f);
    CHECK(postStairPos.y > groundedY + 0.18f);

    // Physics debug wireframe line emission test
    DebugDraw dbg;
    physics.DrawDebug(dbg, Vec3{0.0f, 5.0f, 10.0f});
    CHECK(dbg.GetLineCount() > 10);

    // Parent/child hierarchy collider world-space alignment test
    Entity parentNode = world.CreateEntity("ColliderParent");
    world.GetComponent<TransformComponent>(parentNode).Teleport(Vec3{10.0f, 0.0f, -5.0f}, QuatIdentity());
    Entity childBox = world.CreateEntity("ColliderChild");
    world.GetComponent<TransformComponent>(childBox).Teleport(Vec3{0.0f, 3.0f, 0.0f}, QuatIdentity());
    world.SetParent(childBox, parentNode);
    auto& childRb = world.AddComponent<RigidBodyComponent>(childBox);
    childRb.type = BodyType::Dynamic;
    childRb.mass = 5.0f;
    childRb.restitution = 0.0f;
    auto& childCol = world.AddComponent<ColliderComponent>(childBox);
    childCol.shape = ColliderShapeType::Box;
    childCol.halfExtents = Vec3{0.5f, 0.5f, 0.5f};

    TransformSystem::UpdateWorldTransforms(world);
    physics.SyncEntities(world);

    // Raycast at world (10, 5, -5) must hit childBox; raycast at local (0, 5, 0) must NOT hit childBox
    const RaycastHit hitChildWorld = physics.Raycast(Vec3{10.0f, 5.0f, -5.0f}, Vec3{0.0f, -1.0f, 0.0f}, 4.0f);
    CHECK(hitChildWorld.hit && hitChildWorld.entity == childBox);
    const RaycastHit hitLocalMiss = physics.Raycast(Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}, 4.0f);
    CHECK(!hitLocalMiss.hit || hitLocalMiss.entity != childBox);

    // Stepping simulation drops childBox onto floor at world y=0.5 (local y=0.5)
    for (int i = 0; i < 120; ++i) {
        physics.Step(world, dt);
    }
    const Vec3 childLocalAfter = world.GetComponent<TransformComponent>(childBox).position;
    CHECK(childLocalAfter.y > 0.44f && childLocalAfter.y < 0.56f);
    CHECK(std::abs(childLocalAfter.x) < 0.05f && std::abs(childLocalAfter.z) < 0.05f);

    // Moving parentNode + SyncEntities(world, true) shifts childBox collider in Jolt
    world.GetComponent<TransformComponent>(parentNode).Teleport(Vec3{15.0f, 0.0f, -5.0f}, QuatIdentity());
    physics.SyncEntities(world, true);
    const RaycastHit hitMovedParent = physics.Raycast(Vec3{15.0f, 3.0f, -5.0f}, Vec3{0.0f, -1.0f, 0.0f}, 4.0f);
    CHECK(hitMovedParent.hit && hitMovedParent.entity == childBox);

    world.Clear();
    physics.Shutdown();

    std::printf("test_physics: ALL CHECKS PASSED\n");
    return 0;
}
