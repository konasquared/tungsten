#include "engine/ecs/SceneSerializer.h"

#include "engine/audio/AudioEngine.h"
#include "engine/audio/AudioTypes.h"
#include "engine/core/Log.h"
#include "engine/core/Vfs.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/render/EnvironmentSystem.h"
#include "engine/render/GltfLoader.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <unordered_map>
#include <vector>

namespace tungsten {

namespace {

using json = nlohmann::json;

json Vec3ToJson(const Vec3& v) {
    return json::array({v.x, v.y, v.z});
}

json Vec4ToJson(const Vec4& v) {
    return json::array({v.x, v.y, v.z, v.w});
}

json QuatToJson(const Quat& q) {
    // Store as [w, x, y, z] matching QuatFromWXYZ
    return json::array({q.w, q.x, q.y, q.z});
}

Vec3 JsonToVec3(const json& j, const Vec3& fallback = Vec3{0.0f, 0.0f, 0.0f}) {
    if (!j.is_array() || j.size() != 3) {
        return fallback;
    }
    return Vec3{j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
}

Vec4 JsonToVec4(const json& j, const Vec4& fallback = Vec4{1.0f, 1.0f, 1.0f, 1.0f}) {
    if (!j.is_array() || j.size() != 4) {
        return fallback;
    }
    return Vec4{j[0].get<float>(), j[1].get<float>(), j[2].get<float>(), j[3].get<float>()};
}

Quat JsonToQuat(const json& j, const Quat& fallback = QuatIdentity()) {
    if (!j.is_array() || j.size() != 4) {
        return fallback;
    }
    return Normalize(QuatFromWXYZ(j[0].get<float>(), j[1].get<float>(), j[2].get<float>(), j[3].get<float>()));
}

const char* PrimitiveTypeToString(PrimitiveMeshType t) {
    switch (t) {
    case PrimitiveMeshType::Box: return "Box";
    case PrimitiveMeshType::Sphere: return "Sphere";
    case PrimitiveMeshType::Capsule: return "Capsule";
    case PrimitiveMeshType::Cylinder: return "Cylinder";
    case PrimitiveMeshType::Plane: return "Plane";
    case PrimitiveMeshType::Custom: return "Custom";
    }
    return "Custom";
}

PrimitiveMeshType StringToPrimitiveType(const std::string& s) {
    if (s == "Box") return PrimitiveMeshType::Box;
    if (s == "Sphere") return PrimitiveMeshType::Sphere;
    if (s == "Capsule") return PrimitiveMeshType::Capsule;
    if (s == "Cylinder") return PrimitiveMeshType::Cylinder;
    if (s == "Plane") return PrimitiveMeshType::Plane;
    return PrimitiveMeshType::Custom;
}

const char* LightTypeToString(LightType t) {
    switch (t) {
    case LightType::Directional: return "Directional";
    case LightType::Point: return "Point";
    case LightType::Spot: return "Spot";
    }
    return "Directional";
}

LightType StringToLightType(const std::string& s) {
    if (s == "Point") return LightType::Point;
    if (s == "Spot") return LightType::Spot;
    return LightType::Directional;
}

const char* CameraModeToString(CameraMode m) {
    switch (m) {
    case CameraMode::ThirdPersonFollow: return "ThirdPersonFollow";
    case CameraMode::Fly: return "Fly";
    case CameraMode::Orbit: return "Orbit";
    }
    return "ThirdPersonFollow";
}

CameraMode StringToCameraMode(const std::string& s) {
    if (s == "Fly") return CameraMode::Fly;
    if (s == "Orbit") return CameraMode::Orbit;
    return CameraMode::ThirdPersonFollow;
}

const char* BodyTypeToString(BodyType t) {
    switch (t) {
    case BodyType::Static: return "Static";
    case BodyType::Kinematic: return "Kinematic";
    case BodyType::Dynamic: return "Dynamic";
    }
    return "Dynamic";
}

BodyType StringToBodyType(const std::string& s) {
    if (s == "Static") return BodyType::Static;
    if (s == "Kinematic") return BodyType::Kinematic;
    return BodyType::Dynamic;
}

const char* ColliderShapeToString(ColliderShapeType s) {
    switch (s) {
    case ColliderShapeType::Box: return "Box";
    case ColliderShapeType::Sphere: return "Sphere";
    case ColliderShapeType::Capsule: return "Capsule";
    case ColliderShapeType::Cylinder: return "Cylinder";
    }
    return "Box";
}

ColliderShapeType StringToColliderShape(const std::string& s) {
    if (s == "Sphere") return ColliderShapeType::Sphere;
    if (s == "Capsule") return ColliderShapeType::Capsule;
    if (s == "Cylinder") return ColliderShapeType::Cylinder;
    return ColliderShapeType::Box;
}

// Older callers without a VFS can still pass native scene filenames.
std::string MountLegacyScenePath(VirtualFileSystem& vfs, const std::string& path, bool readOnly) {
    if (path.empty() || path.find(':') != std::string::npos) {
        return {};
    }
    std::error_code ec;
    const auto absolute = std::filesystem::absolute(path, ec).lexically_normal();
    if (ec || !absolute.has_filename()) {
        return {};
    }
    vfs.Mount("user", "", 0, std::make_shared<PhysicalMount>(absolute.parent_path(), readOnly));
    return JoinVirtualPath("user://", absolute.filename().string()).value_or("");
}

void CollectEntitiesDFS(
    const World& world,
    Entity entity,
    std::vector<Entity>& outOrder) {
    outOrder.push_back(entity);
    const std::vector<Entity> children = world.GetChildren(entity);
    for (Entity child : children) {
        CollectEntitiesDFS(world, child, outOrder);
    }
}

} // namespace

std::string SceneSerializer::SerializeToString(
    const World& world,
    const SceneMetadata& metadata,
    const SceneAssetContext& ctx) {
    json root;
    root["schemaVersion"] = metadata.schemaVersion;
    root["scene"] = {
        {"name", metadata.name},
        {"iblDirectory", ProjectAssetPath(metadata.iblDirectory)},
        {"indirectIntensity", metadata.indirectIntensity},
        {"clearColor", Vec4ToJson(metadata.clearColor)},
        {"gravity", Vec3ToJson(metadata.gravity)}
    };

    // Collect roots and traverse DFS so parents precede children and sibling order is preserved.
    std::vector<Entity> roots;
    const auto& reg = world.Registry();
    auto view = reg.view<const TransformComponent>();
    for (Entity e : view) {
        if (world.GetParent(e) == NullEntity) {
            roots.push_back(e);
        }
    }
    std::reverse(roots.begin(), roots.end());

    std::vector<Entity> ordered;
    ordered.reserve(world.EntityCount());
    for (Entity r : roots) {
        CollectEntitiesDFS(world, r, ordered);
    }
    // Include any entity lacking TransformComponent if ever present.
    if (const auto* storage = reg.storage<Entity>()) {
        for (auto it = storage->rbegin(); it != storage->rend(); ++it) {
            const Entity e = *it;
            if (world.IsValid(e) &&
                std::find(ordered.begin(), ordered.end(), e) == ordered.end()) {
                ordered.push_back(e);
            }
        }
    }

    std::unordered_map<Entity, uint64_t> entityToId;
    uint64_t nextId = 1;
    for (Entity e : ordered) {
        entityToId[e] = nextId++;
    }

    json entitiesJson = json::array();
    for (Entity e : ordered) {
        json ej;
        ej["id"] = entityToId[e];
        const Entity parent = world.GetParent(e);
        ej["parentId"] = (parent != NullEntity && entityToId.count(parent)) ? entityToId[parent] : 0;

        if (const auto* tag = world.TryGetComponent<TagComponent>(e)) {
            ej["name"] = tag->name;
        } else {
            ej["name"] = "Entity";
        }

        if (const auto* tc = world.TryGetComponent<TransformComponent>(e)) {
            ej["transform"] = {
                {"position", Vec3ToJson(tc->position)},
                {"rotation", QuatToJson(tc->rotation)},
                {"scale", Vec3ToJson(tc->scale)},
                {"interpolate", tc->interpolate}
            };
        }

        if (const auto* mc = world.TryGetComponent<MeshComponent>(e)) {
            json mj;
            if (const MeshAsset* meshPtr = mc->mesh.Get()) {
                mj["meshKey"] = meshPtr->name;
                const auto& pd = meshPtr->primitiveDesc;
                mj["primitive"] = {
                    {"type", PrimitiveTypeToString(pd.type)},
                    {"halfExtents", Vec3ToJson(pd.halfExtents)},
                    {"radius", pd.radius},
                    {"halfHeight", pd.halfHeight},
                    {"width", pd.width},
                    {"depth", pd.depth},
                    {"uvTiling", pd.uvTiling},
                    {"rings", pd.rings},
                    {"sectors", pd.sectors}
                };
            }
            if (const MaterialAsset* matPtr = mc->material.Get()) {
                mj["materialKey"] = matPtr->name;
                if (!matPtr->sourcePath.empty()) {
                    mj["materialPath"] = ProjectAssetPath(matPtr->sourcePath);
                }
            }
            mj["baseColor"] = Vec4ToJson(mc->baseColor);
            mj["metallic"] = mc->metallic;
            mj["roughness"] = mc->roughness;
            mj["reflectance"] = mc->reflectance;
            mj["emissive"] = Vec4ToJson(mc->emissive);
            mj["castShadows"] = mc->castShadows;
            mj["receiveShadows"] = mc->receiveShadows;
            mj["visible"] = mc->visible;
            ej["mesh"] = std::move(mj);
        }

        if (const auto* gc = world.TryGetComponent<GltfInstanceComponent>(e)) {
            json gj;
            if (const GltfAsset* assetPtr = gc->asset.Get()) {
                gj["path"] = ProjectAssetPath(assetPtr->path);
            }
            gj["castShadows"] = gc->castShadows;
            gj["receiveShadows"] = gc->receiveShadows;
            gj["visible"] = gc->visible;
            ej["gltf"] = std::move(gj);
        }

        if (const auto* animation = world.TryGetComponent<AnimationComponent>(e)) {
            ej["animation"] = {
                {"clip", animation->clip},
                {"loop", animation->loop},
                {"speed", animation->speed},
                {"blendSeconds", animation->blendSeconds}
            };
        }
        if (const auto* script = world.TryGetComponent<ScriptComponent>(e)) {
            ej["script"] = {{"path", ProjectAssetPath(script->path)}, {"enabled", script->enabled}};
        }

        if (const auto* lc = world.TryGetComponent<LightComponent>(e)) {
            ej["light"] = {
                {"type", LightTypeToString(lc->type)},
                {"color", Vec3ToJson(lc->color)},
                {"intensity", lc->intensity},
                {"falloffRadius", lc->falloffRadius},
                {"innerConeRad", lc->innerConeRad},
                {"outerConeRad", lc->outerConeRad},
                {"castShadows", lc->castShadows}
            };
        }

        if (const auto* cc = world.TryGetComponent<CameraComponent>(e)) {
            ej["camera"] = {
                {"mode", CameraModeToString(cc->mode)},
                {"fovYDeg", cc->fovYDeg},
                {"nearPlane", cc->nearPlane},
                {"farPlane", cc->farPlane},
                {"primary", cc->primary}
            };
        }

        if (const auto* rb = world.TryGetComponent<RigidBodyComponent>(e)) {
            ej["rigidBody"] = {
                {"type", BodyTypeToString(rb->type)},
                {"mass", rb->mass},
                {"linearDamping", rb->linearDamping},
                {"angularDamping", rb->angularDamping},
                {"gravityFactor", rb->gravityFactor},
                {"friction", rb->friction},
                {"restitution", rb->restitution},
                {"lockRotationX", rb->lockRotationX},
                {"lockRotationY", rb->lockRotationY},
                {"lockRotationZ", rb->lockRotationZ},
                {"linearVelocity", Vec3ToJson(rb->linearVelocity)},
                {"angularVelocity", Vec3ToJson(rb->angularVelocity)}
            };
        }

        if (const auto* col = world.TryGetComponent<ColliderComponent>(e)) {
            ej["collider"] = {
                {"shape", ColliderShapeToString(col->shape)},
                {"halfExtents", Vec3ToJson(col->halfExtents)},
                {"radius", col->radius},
                {"halfHeight", col->halfHeight},
                {"offset", Vec3ToJson(col->offset)},
                {"isTrigger", col->isTrigger}
            };
        }

        if (const auto* ccc = world.TryGetComponent<CharacterControllerComponent>(e)) {
            ej["characterController"] = {
                {"height", ccc->height},
                {"radius", ccc->radius},
                {"mass", ccc->mass},
                {"maxSlopeDeg", ccc->maxSlopeDeg},
                {"stepUpHeight", ccc->stepUpHeight},
                {"moveSpeed", ccc->moveSpeed},
                {"sprintMultiplier", ccc->sprintMultiplier},
                {"jumpSpeed", ccc->jumpSpeed},
                {"velocity", Vec3ToJson(ccc->velocity)}
            };
        }

        if (const auto* asc = world.TryGetComponent<AudioSourceComponent>(e)) {
            json aj;
            if (const AudioClip* clipPtr = asc->clip.Get()) {
                aj["clipPath"] = ProjectAssetPath(clipPtr->path);
            }
            aj["spatial"] = asc->spatial;
            aj["loop"] = asc->loop;
            aj["playOnAwake"] = asc->playOnAwake;
            aj["volume"] = asc->volume;
            aj["pitch"] = asc->pitch;
            aj["minDistance"] = asc->minDistance;
            aj["maxDistance"] = asc->maxDistance;
            aj["rolloff"] = asc->rolloff;
            ej["audioSource"] = std::move(aj);
        }

        if (const auto* alc = world.TryGetComponent<AudioListenerComponent>(e)) {
            ej["audioListener"] = {
                {"active", alc->active},
                {"masterGain", alc->masterGain}
            };
        }

        entitiesJson.push_back(std::move(ej));
    }

    root["entities"] = std::move(entitiesJson);
    return root.dump(2);
}

bool SceneSerializer::SaveToFile(
    const std::string& path,
    const World& world,
    const SceneMetadata& metadata,
    const SceneAssetContext& ctx,
    std::string* outError) {
    VirtualFileSystem legacyVfs;
    auto& vfs = ctx.vfs ? *ctx.vfs : legacyVfs;
    const std::string target = ctx.vfs ? path : MountLegacyScenePath(vfs, path, false);
    const auto parent = VirtualPathParent(target);
    if (parent && vfs.CreateDirectories(*parent) &&
        vfs.WriteAllText(target, SerializeToString(world, metadata, ctx))) {
        return true;
    }
    if (outError) {
        *outError = "Failed to write scene file: " + path;
    }
    return false;
}

bool SceneSerializer::DeserializeFromString(
    const std::string& jsonText,
    World& outWorld,
    SceneMetadata& outMetadata,
    const SceneAssetContext& ctx,
    std::string* outError) {
    try {
        const json root = json::parse(jsonText);
        if (!root.is_object()) {
            if (outError) {
                *outError = "Scene JSON root must be an object";
            }
            return false;
        }

        SceneMetadata meta;
        meta.schemaVersion = root.value("schemaVersion", 1u);
        if (root.contains("scene") && root["scene"].is_object()) {
            const json& sj = root["scene"];
            meta.name = sj.value("name", std::string("Untitled Scene"));
            meta.iblDirectory = ProjectAssetPath(sj.value("iblDirectory", meta.iblDirectory));
            meta.indirectIntensity = sj.value("indirectIntensity", 30000.0f);
            if (sj.contains("clearColor")) {
                meta.clearColor = JsonToVec4(sj["clearColor"], meta.clearColor);
            }
            if (sj.contains("gravity")) {
                meta.gravity = JsonToVec3(sj["gravity"], meta.gravity);
            }
        }

        if (root.contains("entities") && !root["entities"].is_array()) {
            if (outError) {
                *outError = "'entities' must be a JSON array";
            }
            return false;
        }

        outWorld.Clear();

        struct PendingParentLink {
            Entity child = NullEntity;
            uint64_t parentId = 0;
        };
        std::unordered_map<uint64_t, Entity> idToEntity;
        std::vector<PendingParentLink> parentLinks;

        if (root.contains("entities")) {
            const json& arr = root["entities"];
            for (const auto& ej : arr) {
                if (!ej.is_object()) {
                    continue;
                }
                const std::string name = ej.value("name", std::string("Entity"));
                const Entity e = outWorld.CreateEntity(name);

                const uint64_t id = ej.value("id", static_cast<uint64_t>(0));
                const uint64_t parentId = ej.value("parentId", static_cast<uint64_t>(0));
                if (id != 0) {
                    idToEntity[id] = e;
                }
                if (parentId != 0) {
                    parentLinks.push_back({e, parentId});
                }

                if (ej.contains("transform") && ej["transform"].is_object()) {
                    const json& tj = ej["transform"];
                    auto& tc = outWorld.GetComponent<TransformComponent>(e);
                    const Vec3 pos = tj.contains("position") ? JsonToVec3(tj["position"], tc.position) : tc.position;
                    const Quat rot = tj.contains("rotation") ? JsonToQuat(tj["rotation"], tc.rotation) : tc.rotation;
                    const Vec3 scl = tj.contains("scale") ? JsonToVec3(tj["scale"], tc.scale) : tc.scale;
                    tc.Teleport(pos, rot, scl);
                    tc.interpolate = tj.value("interpolate", true);
                }

                if (ej.contains("mesh") && ej["mesh"].is_object()) {
                    const json& mj = ej["mesh"];
                    auto& mc = outWorld.AddComponent<MeshComponent>(e);
                    mc.baseColor = mj.contains("baseColor") ? JsonToVec4(mj["baseColor"], mc.baseColor) : mc.baseColor;
                    mc.metallic = mj.value("metallic", mc.metallic);
                    mc.roughness = mj.value("roughness", mc.roughness);
                    mc.reflectance = mj.value("reflectance", mc.reflectance);
                    mc.emissive = mj.contains("emissive") ? JsonToVec4(mj["emissive"], mc.emissive) : mc.emissive;
                    mc.castShadows = mj.value("castShadows", true);
                    mc.receiveShadows = mj.value("receiveShadows", true);
                    mc.visible = mj.value("visible", true);

                    if (ctx.meshes) {
                        const std::string meshKey = mj.value("meshKey", std::string());
                        if (!meshKey.empty()) {
                            mc.mesh = ctx.meshes->Registry().FindByKey(meshKey);
                        }
                        if (!mc.mesh.IsValid() && mj.contains("primitive") && mj["primitive"].is_object()) {
                            const json& pj = mj["primitive"];
                            PrimitiveMeshDesc desc;
                            desc.type = StringToPrimitiveType(pj.value("type", std::string("Box")));
                            if (pj.contains("halfExtents")) {
                                desc.halfExtents = JsonToVec3(pj["halfExtents"], desc.halfExtents);
                            }
                            desc.radius = pj.value("radius", desc.radius);
                            desc.halfHeight = pj.value("halfHeight", desc.halfHeight);
                            desc.width = pj.value("width", desc.width);
                            desc.depth = pj.value("depth", desc.depth);
                            desc.uvTiling = pj.value("uvTiling", desc.uvTiling);
                            desc.rings = pj.value("rings", desc.rings);
                            desc.sectors = pj.value("sectors", desc.sectors);
                            mc.mesh = ctx.meshes->CreatePrimitive(desc, meshKey);
                        }
                    }

                    if (ctx.materials) {
                        const std::string matKey = mj.value("materialKey", std::string());
                        const std::string matPath = mj.value("materialPath", std::string());
                        if (!matKey.empty()) {
                            mc.material = ctx.materials->Registry().FindByKey(matKey);
                        }
                        if (!mc.material.IsValid() && !matPath.empty()) {
                            const std::string resolved = ProjectAssetPath(matPath);
                            const std::string ext = VirtualPathExtension(resolved);
                            if (ext == ".mat") {
                                mc.material = ctx.materials->LoadFromMatFile(matKey, resolved, true);
                            } else if (ext == ".filamat") {
                                mc.material = ctx.materials->LoadPrecompiled(matKey, resolved, true);
                            }
                        }
                        if (!mc.material.IsValid() && ctx.defaultPbrMaterial.IsValid()) {
                            mc.material = ctx.defaultPbrMaterial;
                        }
                    } else if (ctx.defaultPbrMaterial.IsValid()) {
                        mc.material = ctx.defaultPbrMaterial;
                    }
                }

                if (ej.contains("gltf") && ej["gltf"].is_object()) {
                    const json& gj = ej["gltf"];
                    auto& gc = outWorld.AddComponent<GltfInstanceComponent>(e);
                    gc.castShadows = gj.value("castShadows", true);
                    gc.receiveShadows = gj.value("receiveShadows", true);
                    gc.visible = gj.value("visible", true);
                    const std::string gltfPath = gj.value("path", std::string());
                    if (ctx.gltf && !gltfPath.empty()) {
                        gc.asset = ctx.gltf->LoadModel(ProjectAssetPath(gltfPath));
                    }
                }

                if (ej.contains("animation") && ej["animation"].is_object()) {
                    const auto& value = ej["animation"];
                    auto& animation = outWorld.AddComponent<AnimationComponent>(e);
                    animation.clip = value.value("clip", std::string{});
                    animation.loop = value.value("loop", animation.loop);
                    animation.speed = std::max(0.0f, value.value("speed", animation.speed));
                    animation.blendSeconds = std::max(0.0f, value.value("blendSeconds", animation.blendSeconds));
                }
                if (ej.contains("script") && ej["script"].is_object()) {
                    const auto& value = ej["script"];
                    auto& script = outWorld.AddComponent<ScriptComponent>(e);
                    script.path = ProjectAssetPath(value.value("path", std::string{}));
                    script.enabled = value.value("enabled", script.enabled);
                }

                if (ej.contains("light") && ej["light"].is_object()) {
                    const json& lj = ej["light"];
                    auto& lc = outWorld.AddComponent<LightComponent>(e);
                    lc.type = StringToLightType(lj.value("type", std::string("Directional")));
                    if (lj.contains("color")) {
                        lc.color = JsonToVec3(lj["color"], lc.color);
                    }
                    lc.intensity = lj.value("intensity", lc.intensity);
                    lc.falloffRadius = lj.value("falloffRadius", lc.falloffRadius);
                    lc.innerConeRad = lj.value("innerConeRad", lc.innerConeRad);
                    lc.outerConeRad = lj.value("outerConeRad", lc.outerConeRad);
                    lc.castShadows = lj.value("castShadows", false);
                }

                if (ej.contains("camera") && ej["camera"].is_object()) {
                    const json& cj = ej["camera"];
                    auto& cc = outWorld.AddComponent<CameraComponent>(e);
                    cc.mode = StringToCameraMode(cj.value("mode", std::string("ThirdPersonFollow")));
                    cc.fovYDeg = cj.value("fovYDeg", cc.fovYDeg);
                    cc.nearPlane = cj.value("nearPlane", cc.nearPlane);
                    cc.farPlane = cj.value("farPlane", cc.farPlane);
                    cc.primary = cj.value("primary", true);
                }

                if (ej.contains("rigidBody") && ej["rigidBody"].is_object()) {
                    const json& rj = ej["rigidBody"];
                    auto& rb = outWorld.AddComponent<RigidBodyComponent>(e);
                    rb.type = StringToBodyType(rj.value("type", std::string("Dynamic")));
                    rb.mass = rj.value("mass", rb.mass);
                    rb.linearDamping = rj.value("linearDamping", rb.linearDamping);
                    rb.angularDamping = rj.value("angularDamping", rb.angularDamping);
                    rb.gravityFactor = rj.value("gravityFactor", rb.gravityFactor);
                    rb.friction = rj.value("friction", rb.friction);
                    rb.restitution = rj.value("restitution", rb.restitution);
                    rb.lockRotationX = rj.value("lockRotationX", false);
                    rb.lockRotationY = rj.value("lockRotationY", false);
                    rb.lockRotationZ = rj.value("lockRotationZ", false);
                    if (rj.contains("linearVelocity")) {
                        rb.linearVelocity = JsonToVec3(rj["linearVelocity"], rb.linearVelocity);
                    }
                    if (rj.contains("angularVelocity")) {
                        rb.angularVelocity = JsonToVec3(rj["angularVelocity"], rb.angularVelocity);
                    }
                    rb.joltBodyId = InvalidBodyId;
                }

                if (ej.contains("collider") && ej["collider"].is_object()) {
                    const json& colj = ej["collider"];
                    auto& col = outWorld.AddComponent<ColliderComponent>(e);
                    col.shape = StringToColliderShape(colj.value("shape", std::string("Box")));
                    if (colj.contains("halfExtents")) {
                        col.halfExtents = JsonToVec3(colj["halfExtents"], col.halfExtents);
                    }
                    col.radius = colj.value("radius", col.radius);
                    col.halfHeight = colj.value("halfHeight", col.halfHeight);
                    if (colj.contains("offset")) {
                        col.offset = JsonToVec3(colj["offset"], col.offset);
                    }
                    col.isTrigger = colj.value("isTrigger", false);
                }

                if (ej.contains("characterController") && ej["characterController"].is_object()) {
                    const json& ccj = ej["characterController"];
                    auto& ccc = outWorld.AddComponent<CharacterControllerComponent>(e);
                    ccc.height = ccj.value("height", ccc.height);
                    ccc.radius = ccj.value("radius", ccc.radius);
                    ccc.mass = ccj.value("mass", ccc.mass);
                    ccc.maxSlopeDeg = ccj.value("maxSlopeDeg", ccc.maxSlopeDeg);
                    ccc.stepUpHeight = ccj.value("stepUpHeight", ccc.stepUpHeight);
                    ccc.moveSpeed = ccj.value("moveSpeed", ccc.moveSpeed);
                    ccc.sprintMultiplier = ccj.value("sprintMultiplier", ccc.sprintMultiplier);
                    ccc.jumpSpeed = ccj.value("jumpSpeed", ccc.jumpSpeed);
                    if (ccj.contains("velocity")) {
                        ccc.velocity = JsonToVec3(ccj["velocity"], ccc.velocity);
                    }
                }

                if (ej.contains("audioSource") && ej["audioSource"].is_object()) {
                    const json& aj = ej["audioSource"];
                    auto& asc = outWorld.AddComponent<AudioSourceComponent>(e);
                    const std::string clipPath = aj.value("clipPath", std::string());
                    if (ctx.audio && !clipPath.empty()) {
                        asc.clip = ctx.audio->LoadClip(ProjectAssetPath(clipPath));
                    }
                    asc.spatial = aj.value("spatial", asc.spatial);
                    asc.loop = aj.value("loop", asc.loop);
                    asc.playOnAwake = aj.value("playOnAwake", asc.playOnAwake);
                    asc.volume = aj.value("volume", asc.volume);
                    asc.pitch = aj.value("pitch", asc.pitch);
                    asc.minDistance = aj.value("minDistance", asc.minDistance);
                    asc.maxDistance = aj.value("maxDistance", asc.maxDistance);
                    asc.rolloff = aj.value("rolloff", asc.rolloff);
                }

                if (ej.contains("audioListener") && ej["audioListener"].is_object()) {
                    const json& alj = ej["audioListener"];
                    auto& alc = outWorld.AddComponent<AudioListenerComponent>(e);
                    alc.active = alj.value("active", true);
                    alc.masterGain = alj.value("masterGain", 1.0f);
                }
            }
        }

        // Apply parent links in reverse order so SetParent's head-prepend preserves original child order.
        for (auto it = parentLinks.rbegin(); it != parentLinks.rend(); ++it) {
            const auto found = idToEntity.find(it->parentId);
            if (found != idToEntity.end()) {
                outWorld.SetParent(it->child, found->second);
            }
        }

        if (ctx.physics) {
            ctx.physics->SetGravity(meta.gravity);
        }
        if (ctx.env && ctx.filamentScene) {
            if (!meta.iblDirectory.empty()) {
                ctx.env->LoadKtxDirectory(meta.iblDirectory, ctx.filamentScene);
            }
            ctx.env->SetIndirectIntensity(meta.indirectIntensity);
        }

        TransformSystem::UpdateWorldTransforms(outWorld);
        TransformSystem::CapturePreviousTransforms(outWorld);
        TransformSystem::UpdateInterpolatedWorldTransforms(outWorld, 1.0f);

        outMetadata = std::move(meta);
        return true;
    } catch (const json::exception& ex) {
        if (outError) {
            *outError = std::string("JSON parse error: ") + ex.what();
        }
        TUNGSTEN_LOG_ERROR("SceneSerializer", "Failed to deserialize scene: {}", ex.what());
        return false;
    }
}

bool SceneSerializer::LoadFromFile(
    const std::string& path,
    World& outWorld,
    SceneMetadata& outMetadata,
    const SceneAssetContext& ctx,
    std::string* outError) {
    VirtualFileSystem legacyVfs;
    const auto& vfs = ctx.vfs ? *ctx.vfs : legacyVfs;
    const std::string target = ctx.vfs ? path : MountLegacyScenePath(legacyVfs, path, true);
    const auto scene = vfs.ReadAllText(target);
    if (!scene) {
        if (outError) {
            *outError = "Failed to open scene file: " + path;
        }
        return false;
    }
    return DeserializeFromString(*scene, outWorld, outMetadata, ctx, outError);
}

} // namespace tungsten
