#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            std::abort();                                                        \
        }                                                                        \
    } while (0)

using namespace tungsten;

int main() {
    World world;

    Entity gp = world.CreateEntity("Grandparent");
    Entity parent = world.CreateEntity("Parent");
    Entity child = world.CreateEntity("Child");
    Entity unrelated = world.CreateEntity("Unrelated");

    auto& gpTc = world.AddComponent<TransformComponent>(gp);
    auto& pTc = world.AddComponent<TransformComponent>(parent);
    auto& cTc = world.AddComponent<TransformComponent>(child);
    world.AddComponent<TransformComponent>(unrelated).Teleport(Vec3{-5.0f, 0.0f, 0.0f}, QuatIdentity());

    // Build hierarchy: gp -> parent -> child
    CHECK(world.SetParent(parent, gp));
    CHECK(world.SetParent(child, parent));
    CHECK(world.GetParent(parent) == gp);
    CHECK(world.GetParent(child) == parent);
    CHECK(world.IsDescendantOf(child, gp));

    // Reject cycles
    CHECK(!world.SetParent(gp, child));
    CHECK(!world.SetParent(gp, gp));

    // Multi-level world matrix propagation:
    // gp at (10, 0, 0), rotated +90 deg around Y -> local +X points toward world -Z
    gpTc.Teleport(Vec3{10.0f, 0.0f, 0.0f}, QuatFromAxisAngle(Vec3{0.0f, 1.0f, 0.0f}, DegToRad(90.0f)));
    pTc.Teleport(Vec3{2.0f, 0.0f, 0.0f}, QuatIdentity());
    cTc.Teleport(Vec3{0.0f, 3.0f, 0.0f}, QuatIdentity());

    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);

    const Vec3 pWorld = ExtractPosition(pTc.worldMatrix);
    const Vec3 cWorld = ExtractPosition(cTc.worldMatrix);
    CHECK(Length(pWorld - Vec3{10.0f, 0.0f, -2.0f}) < 1e-4f);
    CHECK(Length(cWorld - Vec3{10.0f, 3.0f, -2.0f}) < 1e-4f);

    // Test interpolation at alpha = 0.0, 0.5, 1.0
    TransformSystem::CapturePreviousTransforms(world);
    cTc.SetPosition(Vec3{0.0f, 7.0f, 0.0f});
    TransformSystem::UpdateWorldTransforms(world);

    TransformSystem::UpdateInterpolatedWorldTransforms(world, 0.0f);
    CHECK(Length(ExtractPosition(cTc.interpolatedWorldMatrix) - Vec3{10.0f, 3.0f, -2.0f}) < 1e-4f);

    TransformSystem::UpdateInterpolatedWorldTransforms(world, 0.5f);
    CHECK(Length(ExtractPosition(cTc.interpolatedWorldMatrix) - Vec3{10.0f, 5.0f, -2.0f}) < 1e-4f);

    TransformSystem::UpdateInterpolatedWorldTransforms(world, 1.0f);
    CHECK(Length(ExtractPosition(cTc.interpolatedWorldMatrix) - Vec3{10.0f, 7.0f, -2.0f}) < 1e-4f);

    // Teleport snaps prev pose immediately even at alpha = 0.0
    cTc.Teleport(Vec3{0.0f, 11.0f, 0.0f}, QuatIdentity());
    TransformSystem::UpdateWorldTransforms(world);
    TransformSystem::UpdateInterpolatedWorldTransforms(world, 0.0f);
    CHECK(Length(ExtractPosition(cTc.interpolatedWorldMatrix) - Vec3{10.0f, 11.0f, -2.0f}) < 1e-4f);

    // Recursive destroy removes parent & child, keeping gp and unrelated
    CHECK(world.EntityCount() == 4);
    world.DestroyEntity(parent);
    CHECK(!world.IsValid(parent));
    CHECK(!world.IsValid(child));
    CHECK(world.IsValid(gp));
    CHECK(world.IsValid(unrelated));
    CHECK(world.GetChildren(gp).empty());
    CHECK(world.EntityCount() == 2);

    std::printf("test_ecs_transform: ALL CHECKS PASSED\n");
    return 0;
}
