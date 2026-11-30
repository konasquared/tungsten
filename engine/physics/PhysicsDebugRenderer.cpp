#include "engine/physics/PhysicsDebugRenderer.h"

#include "engine/render/DebugDraw.h"

namespace tungsten {

void PhysicsDebugRenderer::DrawLine(
    JPH::RVec3Arg inFrom,
    JPH::RVec3Arg inTo,
    JPH::ColorArg inColor) {
    if (!m_debugDraw) {
        return;
    }
    m_debugDraw->DrawLineRGBA(
        Vec3{static_cast<float>(inFrom.GetX()), static_cast<float>(inFrom.GetY()), static_cast<float>(inFrom.GetZ())},
        Vec3{static_cast<float>(inTo.GetX()), static_cast<float>(inTo.GetY()), static_cast<float>(inTo.GetZ())},
        inColor.r,
        inColor.g,
        inColor.b,
        inColor.a);
}

void PhysicsDebugRenderer::DrawText3D(
    JPH::RVec3Arg,
    const JPH::string_view&,
    JPH::ColorArg,
    float) {
    // 3D text overlay intentionally omitted in wireframe debug mode.
}

} // namespace tungsten
