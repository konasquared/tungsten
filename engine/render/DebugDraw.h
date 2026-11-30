#pragma once

#include "engine/core/Math.h"

#include <utils/Entity.h>

#include <cstdint>
#include <vector>

namespace filament {
class Engine;
class IndexBuffer;
class Material;
class MaterialInstance;
class Scene;
class VertexBuffer;
} // namespace filament

namespace tungsten {

class DebugDraw {
public:
    static constexpr size_t kMaxVertices = 131072;

    DebugDraw() = default;
    ~DebugDraw();

    DebugDraw(const DebugDraw&) = delete;
    DebugDraw& operator=(const DebugDraw&) = delete;

    bool Initialize(filament::Engine* engine, filament::Material* debugLineMaterial);
    void Shutdown(filament::Scene* scene = nullptr);

    bool SetMaterial(filament::Material* debugLineMaterial);
    filament::Material* GetBoundMaterial() const { return m_boundMaterial; }

    void DrawLine(const Vec3& a, const Vec3& b, const Vec4& color = Vec4{1.0f, 1.0f, 1.0f, 1.0f});
    void DrawLineRGBA(const Vec3& a, const Vec3& b, uint8_t r, uint8_t g, uint8_t bByte, uint8_t aByte = 255);

    void DrawBox(
        const Vec3& center,
        const Vec3& halfExtents,
        const Quat& rotation = QuatIdentity(),
        const Vec4& color = Vec4{0.2f, 1.0f, 0.35f, 1.0f});

    void DrawSphere(
        const Vec3& center,
        float radius,
        const Vec4& color = Vec4{0.3f, 0.85f, 1.0f, 1.0f},
        int segments = 16);

    void DrawCapsule(
        const Vec3& center,
        float halfHeight,
        float radius,
        const Quat& rotation = QuatIdentity(),
        const Vec4& color = Vec4{1.0f, 0.8f, 0.2f, 1.0f},
        int segments = 16);

    void DrawRay(
        const Vec3& origin,
        const Vec3& direction,
        float length,
        const Vec4& color = Vec4{1.0f, 0.25f, 0.25f, 1.0f});

    void DrawAxes(const Mat4& transform, float axisLength = 1.0f);

    void Clear();
    void Flush(filament::Scene* scene);

    size_t GetVertexCount() const { return m_vertices.size(); }
    size_t GetLineCount() const { return m_vertices.size() / 2; }
    bool IsInitialized() const { return m_engine != nullptr && m_renderableCreated; }

private:
    struct DebugVertex {
        Vec3 position{0.0f, 0.0f, 0.0f};
        uint8_t r = 255;
        uint8_t g = 255;
        uint8_t b = 255;
        uint8_t a = 255;
    };

    static uint8_t FloatToByte(float v);

    filament::Engine* m_engine = nullptr;
    filament::VertexBuffer* m_vb = nullptr;
    filament::IndexBuffer* m_ib = nullptr;
    filament::Material* m_boundMaterial = nullptr;
    filament::MaterialInstance* m_matInstance = nullptr;
    utils::Entity m_renderable;
    bool m_renderableCreated = false;
    bool m_inScene = false;

    std::vector<DebugVertex> m_vertices;
};

} // namespace tungsten
