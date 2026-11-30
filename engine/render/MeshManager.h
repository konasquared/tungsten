#pragma once

#include "engine/core/AssetHandle.h"
#include "engine/core/AssetRegistry.h"
#include "engine/core/Math.h"

#include <filament/Box.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace filament {
class Engine;
class IndexBuffer;
class VertexBuffer;
} // namespace filament

namespace tungsten {

enum class PrimitiveMeshType {
    Custom = 0,
    Box,
    Sphere,
    Capsule,
    Cylinder,
    Plane
};

struct PrimitiveMeshDesc {
    PrimitiveMeshType type = PrimitiveMeshType::Custom;
    Vec3 halfExtents{0.5f, 0.5f, 0.5f};
    float radius = 0.5f;
    float halfHeight = 0.5f;
    float width = 10.0f;
    float depth = 10.0f;
    float uvTiling = 1.0f;
    uint32_t rings = 16;
    uint32_t sectors = 24;
};

struct MeshAsset {
    std::string name;
    filament::VertexBuffer* vertexBuffer = nullptr;
    filament::IndexBuffer* indexBuffer = nullptr;
    filament::Box boundingBox{};
    uint32_t vertexCount = 0;
    uint32_t indexCount = 0;
    PrimitiveMeshDesc primitiveDesc{};
};

class MeshManager {
public:
    MeshManager() = default;
    ~MeshManager();

    MeshManager(const MeshManager&) = delete;
    MeshManager& operator=(const MeshManager&) = delete;

    bool Initialize(filament::Engine* engine);
    void Shutdown();

    AssetHandle<MeshAsset> CreateBox(const Vec3& halfExtents = Vec3{0.5f, 0.5f, 0.5f},
                                     std::string_view key = "");
    AssetHandle<MeshAsset> CreateSphere(float radius = 0.5f,
                                        uint32_t rings = 18,
                                        uint32_t sectors = 32,
                                        std::string_view key = "");
    AssetHandle<MeshAsset> CreateCapsule(float radius = 0.35f,
                                         float halfHeight = 0.55f,
                                         uint32_t rings = 12,
                                         uint32_t sectors = 24,
                                         std::string_view key = "");
    AssetHandle<MeshAsset> CreateCylinder(float radius = 0.5f,
                                          float halfHeight = 0.5f,
                                          uint32_t sectors = 24,
                                          std::string_view key = "");
    AssetHandle<MeshAsset> CreatePlane(float width = 10.0f,
                                       float depth = 10.0f,
                                       float uvTiling = 1.0f,
                                       std::string_view key = "");
    AssetHandle<MeshAsset> CreatePrimitive(const PrimitiveMeshDesc& desc,
                                           std::string_view key = "");

    AssetRegistry<MeshAsset>& Registry() { return m_registry; }
    const AssetRegistry<MeshAsset>& Registry() const { return m_registry; }

private:
    struct Vertex {
        Vec3 position;
        filament::math::short4 tangentQuat;
        Vec2 uv;
    };

    AssetHandle<MeshAsset> UploadGeometry(std::string_view key,
                                          const std::vector<Vec3>& positions,
                                          const std::vector<Vec3>& normals,
                                          const std::vector<Vec2>& uvs,
                                          const std::vector<uint32_t>& indices,
                                          const PrimitiveMeshDesc& primitiveDesc = {});

    filament::Engine* m_engine = nullptr;
    AssetRegistry<MeshAsset> m_registry;
};

} // namespace tungsten
