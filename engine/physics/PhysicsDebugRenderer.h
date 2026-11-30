#pragma once

#ifndef JPH_DEBUG_RENDERER
#define JPH_DEBUG_RENDERER
#endif

#include <Jolt/Jolt.h>
#include <Jolt/Renderer/DebugRendererSimple.h>

namespace tungsten {

class DebugDraw;

class PhysicsDebugRenderer final : public JPH::DebugRendererSimple {
public:
    PhysicsDebugRenderer() = default;
    ~PhysicsDebugRenderer() override = default;

    void SetDebugDraw(DebugDraw* debugDraw) { m_debugDraw = debugDraw; }

    void DrawLine(JPH::RVec3Arg inFrom, JPH::RVec3Arg inTo, JPH::ColorArg inColor) override;
    void DrawText3D(
        JPH::RVec3Arg inPosition,
        const JPH::string_view& inString,
        JPH::ColorArg inColor,
        float inHeight) override;

private:
    DebugDraw* m_debugDraw = nullptr;
};

} // namespace tungsten
