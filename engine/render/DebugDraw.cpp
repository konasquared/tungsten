#include "engine/render/DebugDraw.h"

#include "engine/core/Log.h"

#include <filament/Box.h>
#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/Material.h>
#include <filament/MaterialInstance.h>
#include <filament/RenderableManager.h>
#include <filament/Scene.h>
#include <filament/VertexBuffer.h>
#include <utils/EntityManager.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace tungsten {

DebugDraw::~DebugDraw() {
    Shutdown(nullptr);
}

uint8_t DebugDraw::FloatToByte(float v) {
    return static_cast<uint8_t>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
}

bool DebugDraw::Initialize(filament::Engine* engine, filament::Material* debugLineMaterial) {
    if (!engine || !debugLineMaterial) {
        TUNGSTEN_LOG_ERROR("DebugDraw", "Initialize called with null engine or material");
        return false;
    }
    Shutdown(nullptr);

    m_engine = engine;
    m_boundMaterial = debugLineMaterial;
    m_matInstance = debugLineMaterial->createInstance("DebugDrawLine");
    if (!m_matInstance) {
        TUNGSTEN_LOG_ERROR("DebugDraw", "Failed to create MaterialInstance for DebugLine");
        m_engine = nullptr;
        return false;
    }

    m_vb = filament::VertexBuffer::Builder()
               .vertexCount(static_cast<uint32_t>(kMaxVertices))
               .bufferCount(1)
               .attribute(
                   filament::VertexAttribute::POSITION,
                   0,
                   filament::VertexBuffer::AttributeType::FLOAT3,
                   offsetof(DebugVertex, position),
                   sizeof(DebugVertex))
               .attribute(
                   filament::VertexAttribute::COLOR,
                   0,
                   filament::VertexBuffer::AttributeType::UBYTE4,
                   offsetof(DebugVertex, r),
                   sizeof(DebugVertex))
               .normalized(filament::VertexAttribute::COLOR)
               .build(*m_engine);

    const size_t ibBytes = kMaxVertices * sizeof(uint32_t);
    auto* ibMem = static_cast<uint32_t*>(std::malloc(ibBytes));
    if (!ibMem) {
        Shutdown(nullptr);
        return false;
    }
    for (uint32_t i = 0; i < static_cast<uint32_t>(kMaxVertices); ++i) {
        ibMem[i] = i;
    }

    m_ib = filament::IndexBuffer::Builder()
               .indexCount(static_cast<uint32_t>(kMaxVertices))
               .bufferType(filament::IndexBuffer::IndexType::UINT)
               .build(*m_engine);
    m_ib->setBuffer(
        *m_engine,
        filament::IndexBuffer::BufferDescriptor(
            ibMem,
            ibBytes,
            [](void* buf, size_t, void*) { std::free(buf); }));

    auto* initVbMem = static_cast<DebugVertex*>(std::calloc(2, sizeof(DebugVertex)));
    if (initVbMem) {
        m_vb->setBufferAt(
            *m_engine,
            0,
            filament::VertexBuffer::BufferDescriptor(
                initVbMem,
                2 * sizeof(DebugVertex),
                [](void* buf, size_t, void*) { std::free(buf); }));
    }

    m_renderable = utils::EntityManager::get().create();
    filament::RenderableManager::Builder(1)
        .boundingBox(filament::Box().set({-1000.0f, -1000.0f, -1000.0f}, {1000.0f, 1000.0f, 1000.0f}))
        .culling(false)
        .castShadows(false)
        .receiveShadows(false)
        .material(0, m_matInstance)
        .geometry(0, filament::RenderableManager::PrimitiveType::LINES, m_vb, m_ib, 0, 2)
        .build(*m_engine, m_renderable);

    m_renderableCreated = true;
    m_inScene = false;
    m_vertices.reserve(4096);
    return true;
}

void DebugDraw::Shutdown(filament::Scene* scene) {
    m_vertices.clear();
    if (!m_engine) {
        m_renderableCreated = false;
        m_inScene = false;
        return;
    }

    if (m_renderableCreated) {
        if (scene && m_inScene) {
            scene->remove(m_renderable);
        }
        m_engine->getRenderableManager().destroy(m_renderable);
        m_engine->destroy(m_renderable);
        utils::EntityManager::get().destroy(m_renderable);
        m_renderableCreated = false;
        m_inScene = false;
    }

    if (m_vb) {
        m_engine->destroy(m_vb);
        m_vb = nullptr;
    }
    if (m_ib) {
        m_engine->destroy(m_ib);
        m_ib = nullptr;
    }
    if (m_matInstance) {
        m_engine->destroy(m_matInstance);
        m_matInstance = nullptr;
    }
    m_boundMaterial = nullptr;
    m_engine = nullptr;
}

bool DebugDraw::SetMaterial(filament::Material* debugLineMaterial) {
    if (!m_engine || !debugLineMaterial || !m_renderableCreated) {
        return false;
    }
    if (m_boundMaterial == debugLineMaterial && m_matInstance) {
        return true;
    }
    filament::MaterialInstance* newInst = debugLineMaterial->createInstance("DebugDrawLine");
    if (!newInst) {
        return false;
    }
    auto& rm = m_engine->getRenderableManager();
    const auto ri = rm.getInstance(m_renderable);
    if (ri) {
        rm.setMaterialInstanceAt(ri, 0, newInst);
    }
    if (m_matInstance) {
        m_engine->destroy(m_matInstance);
    }
    m_matInstance = newInst;
    m_boundMaterial = debugLineMaterial;
    return true;
}

void DebugDraw::DrawLine(const Vec3& a, const Vec3& b, const Vec4& color) {
    DrawLineRGBA(
        a,
        b,
        FloatToByte(color.x),
        FloatToByte(color.y),
        FloatToByte(color.z),
        FloatToByte(color.w));
}

void DebugDraw::DrawLineRGBA(const Vec3& a, const Vec3& b, uint8_t r, uint8_t g, uint8_t bByte, uint8_t aByte) {
    if (m_vertices.size() + 2 > kMaxVertices) {
        return;
    }
    m_vertices.push_back(DebugVertex{a, r, g, bByte, aByte});
    m_vertices.push_back(DebugVertex{b, r, g, bByte, aByte});
}

void DebugDraw::DrawBox(
    const Vec3& center,
    const Vec3& halfExtents,
    const Quat& rotation,
    const Vec4& color) {
    const Quat q = Normalize(rotation);
    const Vec3 corners[8] = {
        center + q * Vec3{-halfExtents.x, -halfExtents.y, -halfExtents.z},
        center + q * Vec3{ halfExtents.x, -halfExtents.y, -halfExtents.z},
        center + q * Vec3{ halfExtents.x,  halfExtents.y, -halfExtents.z},
        center + q * Vec3{-halfExtents.x,  halfExtents.y, -halfExtents.z},
        center + q * Vec3{-halfExtents.x, -halfExtents.y,  halfExtents.z},
        center + q * Vec3{ halfExtents.x, -halfExtents.y,  halfExtents.z},
        center + q * Vec3{ halfExtents.x,  halfExtents.y,  halfExtents.z},
        center + q * Vec3{-halfExtents.x,  halfExtents.y,  halfExtents.z},
    };
    constexpr int edges[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    for (const auto& e : edges) {
        DrawLine(corners[e[0]], corners[e[1]], color);
    }
}

void DebugDraw::DrawSphere(
    const Vec3& center,
    float radius,
    const Vec4& color,
    int segments) {
    const int segs = std::max(6, segments);
    const float step = (2.0f * kPi) / static_cast<float>(segs);
    for (int i = 0; i < segs; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const float c0 = std::cos(a0) * radius;
        const float s0 = std::sin(a0) * radius;
        const float c1 = std::cos(a1) * radius;
        const float s1 = std::sin(a1) * radius;

        DrawLine(center + Vec3{c0, s0, 0.0f}, center + Vec3{c1, s1, 0.0f}, color);
        DrawLine(center + Vec3{c0, 0.0f, s0}, center + Vec3{c1, 0.0f, s1}, color);
        DrawLine(center + Vec3{0.0f, c0, s0}, center + Vec3{0.0f, c1, s1}, color);
    }
}

void DebugDraw::DrawCapsule(
    const Vec3& center,
    float halfHeight,
    float radius,
    const Quat& rotation,
    const Vec4& color,
    int segments) {
    const Quat q = Normalize(rotation);
    const int segs = std::max(8, segments);
    const float step = (2.0f * kPi) / static_cast<float>(segs);
    const Vec3 topCenter = center + q * Vec3{0.0f, halfHeight, 0.0f};
    const Vec3 botCenter = center + q * Vec3{0.0f, -halfHeight, 0.0f};

    for (int i = 0; i < segs; ++i) {
        const float a0 = static_cast<float>(i) * step;
        const float a1 = static_cast<float>(i + 1) * step;
        const Vec3 o0 = q * Vec3{std::cos(a0) * radius, 0.0f, std::sin(a0) * radius};
        const Vec3 o1 = q * Vec3{std::cos(a1) * radius, 0.0f, std::sin(a1) * radius};
        DrawLine(topCenter + o0, topCenter + o1, color);
        DrawLine(botCenter + o0, botCenter + o1, color);
    }

    const Vec3 railDirs[4] = {
        Vec3{radius, 0.0f, 0.0f},
        Vec3{-radius, 0.0f, 0.0f},
        Vec3{0.0f, 0.0f, radius},
        Vec3{0.0f, 0.0f, -radius},
    };
    for (const Vec3& d : railDirs) {
        const Vec3 wd = q * d;
        DrawLine(botCenter + wd, topCenter + wd, color);
    }

    const int arcSegs = segs / 2;
    const float arcStep = kPi / static_cast<float>(arcSegs);
    for (int i = 0; i < arcSegs; ++i) {
        const float a0 = static_cast<float>(i) * arcStep;
        const float a1 = static_cast<float>(i + 1) * arcStep;

        // Top hemisphere XY & ZY arcs
        DrawLine(
            topCenter + q * Vec3{std::cos(a0) * radius, std::sin(a0) * radius, 0.0f},
            topCenter + q * Vec3{std::cos(a1) * radius, std::sin(a1) * radius, 0.0f},
            color);
        DrawLine(
            topCenter + q * Vec3{0.0f, std::sin(a0) * radius, std::cos(a0) * radius},
            topCenter + q * Vec3{0.0f, std::sin(a1) * radius, std::cos(a1) * radius},
            color);

        // Bottom hemisphere XY & ZY arcs
        DrawLine(
            botCenter + q * Vec3{std::cos(a0) * radius, -std::sin(a0) * radius, 0.0f},
            botCenter + q * Vec3{std::cos(a1) * radius, -std::sin(a1) * radius, 0.0f},
            color);
        DrawLine(
            botCenter + q * Vec3{0.0f, -std::sin(a0) * radius, std::cos(a0) * radius},
            botCenter + q * Vec3{0.0f, -std::sin(a1) * radius, std::cos(a1) * radius},
            color);
    }
}

void DebugDraw::DrawRay(
    const Vec3& origin,
    const Vec3& direction,
    float length,
    const Vec4& color) {
    const float dirLen = Length(direction);
    if (dirLen < 1e-6f || length <= 0.0f) {
        return;
    }
    const Vec3 dir = direction / dirLen;
    const Vec3 end = origin + dir * length;
    DrawLine(origin, end, color);

    const float tipSize = std::min(0.15f, length * 0.15f);
    Vec3 ortho = Cross(
        dir,
        std::abs(dir.y) < 0.9f ? Vec3{0.0f, 1.0f, 0.0f} : Vec3{1.0f, 0.0f, 0.0f});
    ortho = Normalize(ortho) * tipSize;
    const Vec3 back = end - dir * (tipSize * 1.5f);
    DrawLine(end, back + ortho, color);
    DrawLine(end, back - ortho, color);
}

void DebugDraw::DrawAxes(const Mat4& transform, float axisLength) {
    const Vec3 origin = ExtractPosition(transform);
    const Vec3 xAxis = Normalize(transform[0].xyz) * axisLength;
    const Vec3 yAxis = Normalize(transform[1].xyz) * axisLength;
    const Vec3 zAxis = Normalize(transform[2].xyz) * axisLength;
    DrawLine(origin, origin + xAxis, Vec4{1.0f, 0.15f, 0.15f, 1.0f});
    DrawLine(origin, origin + yAxis, Vec4{0.15f, 1.0f, 0.15f, 1.0f});
    DrawLine(origin, origin + zAxis, Vec4{0.2f, 0.45f, 1.0f, 1.0f});
}

void DebugDraw::Clear() {
    m_vertices.clear();
}

void DebugDraw::Flush(filament::Scene* scene) {
    if (!m_engine || !m_renderableCreated || !scene) {
        return;
    }

    const size_t usableCount = (m_vertices.size() / 2) * 2;
    if (usableCount < 2) {
        if (m_inScene) {
            scene->remove(m_renderable);
            m_inScene = false;
        }
        return;
    }

    const size_t count = std::min(usableCount, kMaxVertices);
    const size_t bytes = count * sizeof(DebugVertex);
    auto* mem = static_cast<DebugVertex*>(std::malloc(bytes));
    if (!mem) {
        return;
    }
    std::memcpy(mem, m_vertices.data(), bytes);

    m_vb->setBufferAt(
        *m_engine,
        0,
        filament::VertexBuffer::BufferDescriptor(
            mem,
            bytes,
            [](void* buf, size_t, void*) { std::free(buf); }));

    auto& rm = m_engine->getRenderableManager();
    const auto ri = rm.getInstance(m_renderable);
    if (ri) {
        rm.setGeometryAt(
            ri,
            0,
            filament::RenderableManager::PrimitiveType::LINES,
            m_vb,
            m_ib,
            0,
            count);
    }

    if (!m_inScene) {
        scene->addEntity(m_renderable);
        m_inScene = true;
    }
}

} // namespace tungsten
