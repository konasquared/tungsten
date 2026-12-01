#pragma once

#include "engine/ecs/World.h"

namespace tungsten {

class TransformSystem {
public:
    static Mat4 ComputeWorldMatrix(const World& world, Entity entity);
    static void CapturePreviousTransforms(World& world);
    static void UpdateWorldTransforms(World& world);
    static void UpdateInterpolatedWorldTransforms(World& world, float alpha);
};

} // namespace tungsten
