#include "engine/render/MeshManager.h"

#include "engine/core/Log.h"

#include <filament/Engine.h>
#include <filament/IndexBuffer.h>
#include <filament/VertexBuffer.h>
#include <geometry/SurfaceOrientation.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace tungsten {

MeshManager::~MeshManager() {
    Shutdown();
}

bool MeshManager::Initialize(filament::Engine* engine) {
    if (!engine) {
        return false;
    }
    m_engine = engine;
    m_registry.SetUnloadCallback([this](MeshAsset& asset) {
        if (m_engine) {
            if (asset.vertexBuffer) {
                m_engine->destroy(asset.vertexBuffer);
                asset.vertexBuffer = nullptr;
            }
            if (asset.indexBuffer) {
                m_engine->destroy(asset.indexBuffer);
                asset.indexBuffer = nullptr;
            }
        }
    });
    return true;
}

void MeshManager::Shutdown() {
    m_registry.Clear();
    m_engine = nullptr;
}

AssetHandle<MeshAsset> MeshManager::UploadGeometry(std::string_view key,
                                                   const std::vector<Vec3>& positions,
                                                   const std::vector<Vec3>& normals,
                                                   const std::vector<Vec2>& uvs,
                                                   const std::vector<uint32_t>& indices,
                                                   const PrimitiveMeshDesc& primitiveDesc) {
    if (!m_engine || positions.empty() || indices.empty() ||
        positions.size() != normals.size() || positions.size() != uvs.size() ||
        indices.size() % 3 != 0) {
        return {};
    }

    auto createFunc = [&](std::string_view resolvedKey) -> std::unique_ptr<MeshAsset> {
        const size_t vCount = positions.size();
        const size_t triCount = indices.size() / 3;

        std::vector<filament::math::uint3> tris(triCount);
        for (size_t i = 0; i < triCount; ++i) {
            tris[i] = {indices[i * 3], indices[i * 3 + 1], indices[i * 3 + 2]};
        }

        auto* orientation = filament::geometry::SurfaceOrientation::Builder()
                                .vertexCount(vCount)
                                .normals(normals.data())
                                .uvs(uvs.data())
                                .positions(positions.data())
                                .triangleCount(triCount)
                                .triangles(tris.data())
                                .build();

        std::vector<filament::math::short4> quats(vCount);
        if (orientation) {
            orientation->getQuats(quats.data(), vCount);
            delete orientation;
        } else {
            auto* fallback = filament::geometry::SurfaceOrientation::Builder()
                                 .vertexCount(vCount)
                                 .normals(normals.data())
                                 .build();
            if (fallback) {
                fallback->getQuats(quats.data(), vCount);
                delete fallback;
            }
        }

        const size_t vbBytes = vCount * sizeof(Vertex);
        auto* vbMem = static_cast<Vertex*>(std::malloc(vbBytes));
        if (!vbMem) {
            return nullptr;
        }

        Vec3 minP = positions[0];
        Vec3 maxP = positions[0];
        for (size_t i = 0; i < vCount; ++i) {
            vbMem[i].position = positions[i];
            vbMem[i].tangentQuat = quats[i];
            vbMem[i].uv = uvs[i];
            minP = VecMin(minP, positions[i]);
            maxP = VecMax(maxP, positions[i]);
        }

        const size_t ibBytes = indices.size() * sizeof(uint32_t);
        auto* ibMem = static_cast<uint32_t*>(std::malloc(ibBytes));
        if (!ibMem) {
            std::free(vbMem);
            return nullptr;
        }
        std::memcpy(ibMem, indices.data(), ibBytes);

        filament::VertexBuffer* vb =
            filament::VertexBuffer::Builder()
                .vertexCount(static_cast<uint32_t>(vCount))
                .bufferCount(1)
                .attribute(filament::VertexAttribute::POSITION, 0,
                           filament::VertexBuffer::AttributeType::FLOAT3,
                           offsetof(Vertex, position), sizeof(Vertex))
                .attribute(filament::VertexAttribute::TANGENTS, 0,
                           filament::VertexBuffer::AttributeType::SHORT4,
                           offsetof(Vertex, tangentQuat), sizeof(Vertex))
                .normalized(filament::VertexAttribute::TANGENTS)
                .attribute(filament::VertexAttribute::UV0, 0,
                           filament::VertexBuffer::AttributeType::FLOAT2,
                           offsetof(Vertex, uv), sizeof(Vertex))
                .build(*m_engine);

        vb->setBufferAt(*m_engine, 0,
                        filament::VertexBuffer::BufferDescriptor(
                            vbMem, vbBytes,
                            [](void* buf, size_t, void*) { std::free(buf); }));

        filament::IndexBuffer* ib =
            filament::IndexBuffer::Builder()
                .indexCount(static_cast<uint32_t>(indices.size()))
                .bufferType(filament::IndexBuffer::IndexType::UINT)
                .build(*m_engine);

        ib->setBuffer(*m_engine,
                      filament::IndexBuffer::BufferDescriptor(
                          ibMem, ibBytes,
                          [](void* buf, size_t, void*) { std::free(buf); }));

        auto asset = std::make_unique<MeshAsset>();
        asset->name = resolvedKey.empty() ? "procedural_mesh" : std::string(resolvedKey);
        asset->vertexBuffer = vb;
        asset->indexBuffer = ib;
        asset->boundingBox.set(minP, maxP);
        asset->vertexCount = static_cast<uint32_t>(vCount);
        asset->indexCount = static_cast<uint32_t>(indices.size());
        asset->primitiveDesc = primitiveDesc;
        return asset;
    };

    return m_registry.Load(key, createFunc);
}

AssetHandle<MeshAsset> MeshManager::CreateBox(const Vec3& halfExtents, std::string_view key) {
    const float hx = halfExtents.x;
    const float hy = halfExtents.y;
    const float hz = halfExtents.z;

    struct Face {
        Vec3 normal;
        Vec3 corners[4];
    };
    const Face faces[6] = {
        {{0, 0, 1},  {{-hx, -hy, hz}, {hx, -hy, hz}, {hx, hy, hz}, {-hx, hy, hz}}},
        {{0, 0, -1}, {{hx, -hy, -hz}, {-hx, -hy, -hz}, {-hx, hy, -hz}, {hx, hy, -hz}}},
        {{1, 0, 0},  {{hx, -hy, hz}, {hx, -hy, -hz}, {hx, hy, -hz}, {hx, hy, hz}}},
        {{-1, 0, 0}, {{-hx, -hy, -hz}, {-hx, -hy, hz}, {-hx, hy, hz}, {-hx, hy, -hz}}},
        {{0, 1, 0},  {{-hx, hy, hz}, {hx, hy, hz}, {hx, hy, -hz}, {-hx, hy, -hz}}},
        {{0, -1, 0}, {{-hx, -hy, -hz}, {hx, -hy, -hz}, {hx, -hy, hz}, {-hx, -hy, hz}}},
    };
    const Vec2 faceUvs[4] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<uint32_t> indices;
    positions.reserve(24);
    normals.reserve(24);
    uvs.reserve(24);
    indices.reserve(36);

    for (const auto& f : faces) {
        const uint32_t base = static_cast<uint32_t>(positions.size());
        for (int i = 0; i < 4; ++i) {
            positions.push_back(f.corners[i]);
            normals.push_back(f.normal);
            uvs.push_back(faceUvs[i]);
        }
        indices.insert(indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }

    PrimitiveMeshDesc desc;
    desc.type = PrimitiveMeshType::Box;
    desc.halfExtents = halfExtents;
    return UploadGeometry(key, positions, normals, uvs, indices, desc);
}

AssetHandle<MeshAsset> MeshManager::CreateSphere(float radius,
                                                 uint32_t rings,
                                                 uint32_t sectors,
                                                 std::string_view key) {
    rings = std::max(4u, rings);
    sectors = std::max(8u, sectors);

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<uint32_t> indices;

    for (uint32_t r = 0; r <= rings; ++r) {
        const float v = static_cast<float>(r) / static_cast<float>(rings);
        const float phi = v * kPi;
        const float sinPhi = std::sin(phi);
        const float cosPhi = std::cos(phi);

        for (uint32_t s = 0; s <= sectors; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(sectors);
            const float theta = u * 2.0f * kPi;
            const Vec3 n{sinPhi * std::cos(theta), cosPhi, sinPhi * std::sin(theta)};
            positions.push_back(n * radius);
            normals.push_back(n);
            uvs.push_back({u, v});
        }
    }

    const uint32_t stride = sectors + 1;
    for (uint32_t r = 0; r < rings; ++r) {
        for (uint32_t s = 0; s < sectors; ++s) {
            const uint32_t a = r * stride + s;
            const uint32_t b = (r + 1) * stride + s;
            const uint32_t c = (r + 1) * stride + (s + 1);
            const uint32_t d = r * stride + (s + 1);
            indices.insert(indices.end(), {a, d, b, b, d, c});
        }
    }

    PrimitiveMeshDesc desc;
    desc.type = PrimitiveMeshType::Sphere;
    desc.radius = radius;
    desc.rings = rings;
    desc.sectors = sectors;
    return UploadGeometry(key, positions, normals, uvs, indices, desc);
}

AssetHandle<MeshAsset> MeshManager::CreateCapsule(float radius,
                                                  float halfHeight,
                                                  uint32_t rings,
                                                  uint32_t sectors,
                                                  std::string_view key) {
    const uint32_t hemiRings = std::max(3u, rings / 2);
    sectors = std::max(8u, sectors);

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<uint32_t> indices;

    auto emitRing = [&](float yCenter, float phi, float vCoord) {
        const float sinPhi = std::sin(phi);
        const float cosPhi = std::cos(phi);
        for (uint32_t s = 0; s <= sectors; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(sectors);
            const float theta = u * 2.0f * kPi;
            const Vec3 n{sinPhi * std::cos(theta), cosPhi, sinPhi * std::sin(theta)};
            positions.push_back(Vec3{n.x * radius, yCenter + n.y * radius, n.z * radius});
            normals.push_back(n);
            uvs.push_back({u, vCoord});
        }
    };

    // Top hemisphere: phi in [0, pi/2]
    for (uint32_t r = 0; r <= hemiRings; ++r) {
        const float t = static_cast<float>(r) / static_cast<float>(hemiRings);
        emitRing(+halfHeight, t * (0.5f * kPi), t * 0.35f);
    }
    // Bottom hemisphere: phi in [pi/2, pi]
    for (uint32_t r = 0; r <= hemiRings; ++r) {
        const float t = static_cast<float>(r) / static_cast<float>(hemiRings);
        emitRing(-halfHeight, 0.5f * kPi + t * (0.5f * kPi), 0.65f + t * 0.35f);
    }

    const uint32_t totalRings = (hemiRings + 1) * 2 - 1;
    const uint32_t stride = sectors + 1;
    for (uint32_t r = 0; r < totalRings; ++r) {
        for (uint32_t s = 0; s < sectors; ++s) {
            const uint32_t a = r * stride + s;
            const uint32_t b = (r + 1) * stride + s;
            const uint32_t c = (r + 1) * stride + (s + 1);
            const uint32_t d = r * stride + (s + 1);
            indices.insert(indices.end(), {a, d, b, b, d, c});
        }
    }

    PrimitiveMeshDesc desc;
    desc.type = PrimitiveMeshType::Capsule;
    desc.radius = radius;
    desc.halfHeight = halfHeight;
    desc.rings = rings;
    desc.sectors = sectors;
    return UploadGeometry(key, positions, normals, uvs, indices, desc);
}

AssetHandle<MeshAsset> MeshManager::CreateCylinder(float radius,
                                                   float halfHeight,
                                                   uint32_t sectors,
                                                   std::string_view key) {
    sectors = std::max(8u, sectors);

    std::vector<Vec3> positions;
    std::vector<Vec3> normals;
    std::vector<Vec2> uvs;
    std::vector<uint32_t> indices;

    // Side tube
    const uint32_t sideBase = 0;
    for (int row = 0; row < 2; ++row) {
        const float y = row == 0 ? halfHeight : -halfHeight;
        const float v = row == 0 ? 0.0f : 1.0f;
        for (uint32_t s = 0; s <= sectors; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(sectors);
            const float theta = u * 2.0f * kPi;
            const float cx = std::cos(theta);
            const float sz = std::sin(theta);
            positions.push_back({cx * radius, y, sz * radius});
            normals.push_back({cx, 0.0f, sz});
            uvs.push_back({u, v});
        }
    }

    const uint32_t stride = sectors + 1;
    for (uint32_t s = 0; s < sectors; ++s) {
        const uint32_t a = sideBase + s;
        const uint32_t b = sideBase + stride + s;
        const uint32_t c = sideBase + stride + (s + 1);
        const uint32_t d = sideBase + (s + 1);
        indices.insert(indices.end(), {a, d, b, b, d, c});
    }

    // Top cap (+Y)
    const uint32_t topCenter = static_cast<uint32_t>(positions.size());
    positions.push_back({0.0f, halfHeight, 0.0f});
    normals.push_back({0.0f, 1.0f, 0.0f});
    uvs.push_back({0.5f, 0.5f});
    for (uint32_t s = 0; s <= sectors; ++s) {
        const float theta = (static_cast<float>(s) / static_cast<float>(sectors)) * 2.0f * kPi;
        const float cx = std::cos(theta);
        const float sz = std::sin(theta);
        positions.push_back({cx * radius, halfHeight, sz * radius});
        normals.push_back({0.0f, 1.0f, 0.0f});
        uvs.push_back({0.5f + 0.5f * cx, 0.5f + 0.5f * sz});
    }
    for (uint32_t s = 0; s < sectors; ++s) {
        indices.insert(indices.end(), {topCenter, topCenter + 1 + s + 1, topCenter + 1 + s});
    }

    // Bottom cap (-Y)
    const uint32_t botCenter = static_cast<uint32_t>(positions.size());
    positions.push_back({0.0f, -halfHeight, 0.0f});
    normals.push_back({0.0f, -1.0f, 0.0f});
    uvs.push_back({0.5f, 0.5f});
    for (uint32_t s = 0; s <= sectors; ++s) {
        const float theta = (static_cast<float>(s) / static_cast<float>(sectors)) * 2.0f * kPi;
        const float cx = std::cos(theta);
        const float sz = std::sin(theta);
        positions.push_back({cx * radius, -halfHeight, sz * radius});
        normals.push_back({0.0f, -1.0f, 0.0f});
        uvs.push_back({0.5f + 0.5f * cx, 0.5f + 0.5f * sz});
    }
    for (uint32_t s = 0; s < sectors; ++s) {
        indices.insert(indices.end(), {botCenter, botCenter + 1 + s, botCenter + 1 + s + 1});
    }

    PrimitiveMeshDesc desc;
    desc.type = PrimitiveMeshType::Cylinder;
    desc.radius = radius;
    desc.halfHeight = halfHeight;
    desc.sectors = sectors;
    return UploadGeometry(key, positions, normals, uvs, indices, desc);
}

AssetHandle<MeshAsset> MeshManager::CreatePlane(float width,
                                                float depth,
                                                float uvTiling,
                                                std::string_view key) {
    const float hx = width * 0.5f;
    const float hz = depth * 0.5f;
    const std::vector<Vec3> positions = {
        {-hx, 0.0f,  hz},
        { hx, 0.0f,  hz},
        { hx, 0.0f, -hz},
        {-hx, 0.0f, -hz},
    };
    const std::vector<Vec3> normals(4, Vec3{0.0f, 1.0f, 0.0f});
    const std::vector<Vec2> uvs = {
        {0.0f, uvTiling},
        {uvTiling, uvTiling},
        {uvTiling, 0.0f},
        {0.0f, 0.0f},
    };
    const std::vector<uint32_t> indices = {0, 1, 2, 0, 2, 3};
    PrimitiveMeshDesc desc;
    desc.type = PrimitiveMeshType::Plane;
    desc.width = width;
    desc.depth = depth;
    desc.uvTiling = uvTiling;
    return UploadGeometry(key, positions, normals, uvs, indices, desc);
}

AssetHandle<MeshAsset> MeshManager::CreatePrimitive(const PrimitiveMeshDesc& desc,
                                                    std::string_view key) {
    switch (desc.type) {
    case PrimitiveMeshType::Box:
        return CreateBox(desc.halfExtents, key);
    case PrimitiveMeshType::Sphere:
        return CreateSphere(desc.radius, desc.rings, desc.sectors, key);
    case PrimitiveMeshType::Capsule:
        return CreateCapsule(desc.radius, desc.halfHeight, desc.rings, desc.sectors, key);
    case PrimitiveMeshType::Cylinder:
        return CreateCylinder(desc.radius, desc.halfHeight, desc.sectors, key);
    case PrimitiveMeshType::Plane:
        return CreatePlane(desc.width, desc.depth, desc.uvTiling, key);
    case PrimitiveMeshType::Custom:
        return CreateBox(Vec3{0.5f, 0.5f, 0.5f}, key);
    }
    return {};
}

} // namespace tungsten
