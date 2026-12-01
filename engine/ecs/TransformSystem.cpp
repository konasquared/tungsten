#include "engine/ecs/TransformSystem.h"

#include <algorithm>

namespace tungsten {

namespace {

Mat4 ComputeWorldMatrixAtDepth(const World& world, Entity entity, int depth) {
    const auto* transform = world.TryGetComponent<TransformComponent>(entity);
    if (!transform || depth > 64) {
        return Mat4{1.0f};
    }
    const Mat4 local = ComposeMatrix(transform->position, transform->rotation, transform->scale);
    return ComputeWorldMatrixAtDepth(world, world.GetParent(entity), depth + 1) * local;
}

void PropagateExactSubtree(entt::registry& reg, Entity entity, const Mat4& parentWorld) {
    auto* xf = reg.try_get<TransformComponent>(entity);
    if (!xf) {
        return;
    }

    xf->localMatrix = ComposeMatrix(xf->position, xf->rotation, xf->scale);
    xf->worldMatrix = parentWorld * xf->localMatrix;
    xf->dirty = false;

    if (const auto* hier = reg.try_get<HierarchyComponent>(entity)) {
        Entity child = hier->firstChild;
        while (child != NullEntity && reg.valid(child)) {
            PropagateExactSubtree(reg, child, xf->worldMatrix);
            const auto* childHier = reg.try_get<HierarchyComponent>(child);
            child = childHier ? childHier->nextSibling : NullEntity;
        }
    }
}

void PropagateInterpolatedSubtree(entt::registry& reg,
                                  Entity entity,
                                  const Mat4& parentWorld,
                                  const Mat4& parentInterpWorld,
                                  float alpha) {
    auto* xf = reg.try_get<TransformComponent>(entity);
    if (!xf) {
        return;
    }

    xf->localMatrix = ComposeMatrix(xf->position, xf->rotation, xf->scale);
    xf->worldMatrix = parentWorld * xf->localMatrix;
    xf->dirty = false;

    if (xf->interpolate) {
        const Vec3 interpPos = Lerp(xf->prevPosition, xf->position, alpha);
        const Quat interpRot = Slerp(xf->prevRotation, xf->rotation, alpha);
        const Vec3 interpScale = Lerp(xf->prevScale, xf->scale, alpha);
        const Mat4 interpLocal = ComposeMatrix(interpPos, interpRot, interpScale);
        xf->interpolatedWorldMatrix = parentInterpWorld * interpLocal;
    } else {
        xf->interpolatedWorldMatrix = parentInterpWorld * xf->localMatrix;
    }

    if (const auto* hier = reg.try_get<HierarchyComponent>(entity)) {
        Entity child = hier->firstChild;
        while (child != NullEntity && reg.valid(child)) {
            PropagateInterpolatedSubtree(
                reg, child, xf->worldMatrix, xf->interpolatedWorldMatrix, alpha);
            const auto* childHier = reg.try_get<HierarchyComponent>(child);
            child = childHier ? childHier->nextSibling : NullEntity;
        }
    }
}

} // namespace

Mat4 TransformSystem::ComputeWorldMatrix(const World& world, Entity entity) {
    return ComputeWorldMatrixAtDepth(world, entity, 0);
}

void TransformSystem::CapturePreviousTransforms(World& world) {
    auto view = world.Registry().view<TransformComponent>();
    for (Entity entity : view) {
        auto& xf = view.get<TransformComponent>(entity);
        xf.prevPosition = xf.position;
        xf.prevRotation = xf.rotation;
        xf.prevScale = xf.scale;
    }
}

void TransformSystem::UpdateWorldTransforms(World& world) {
    auto& reg = world.Registry();
    const Mat4 identity(1.0f);

    auto view = reg.view<TransformComponent>();
    for (Entity entity : view) {
        const auto* hier = reg.try_get<HierarchyComponent>(entity);
        if (!hier || hier->parent == NullEntity || !reg.valid(hier->parent)) {
            PropagateExactSubtree(reg, entity, identity);
        }
    }
}

void TransformSystem::UpdateInterpolatedWorldTransforms(World& world, float alpha) {
    auto& reg = world.Registry();
    const float clampedAlpha = std::clamp(alpha, 0.0f, 1.0f);
    const Mat4 identity(1.0f);

    auto view = reg.view<TransformComponent>();
    for (Entity entity : view) {
        const auto* hier = reg.try_get<HierarchyComponent>(entity);
        if (!hier || hier->parent == NullEntity || !reg.valid(hier->parent)) {
            PropagateInterpolatedSubtree(reg, entity, identity, identity, clampedAlpha);
        }
    }
}

} // namespace tungsten
