#include "editor/EditorCamera.h"
#include "editor/EditorDockLayout.h"
#include "editor/EditorSession.h"
#include "editor/TransformGizmo.h"

#include "engine/core/Vfs.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"
#include "engine/ecs/TransformSystem.h"
#include "engine/ecs/World.h"
#include "engine/physics/PhysicsWorld.h"
#include "engine/render/MaterialManager.h"
#include "engine/render/MeshManager.h"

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

namespace {

bool Near(float a, float b, float eps = 1e-2f) {
    return std::abs(a - b) <= eps;
}

bool NearVec3(const Vec3& a, const Vec3& b, float eps = 1e-2f) {
    return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
}

void TestMathAndPicking() {
    // 1. Euler round-trip & DecomposeMatrix
    const Vec3 eulerIn{22.5f, -40.0f, 12.0f};
    const Quat q = QuatFromEulerDeg(eulerIn);
    const Vec3 eulerOut = QuatToEulerDeg(q);
    CHECK(NearVec3(eulerIn, eulerOut, 0.05f));

    const Vec3 posIn{3.5f, -2.0f, 7.25f};
    const Vec3 sclIn{1.5f, 2.25f, 0.75f};
    const Mat4 mat = ComposeMatrix(posIn, q, sclIn);
    Vec3 posOut{};
    Quat rotOut = QuatIdentity();
    Vec3 sclOut{};
    CHECK(DecomposeMatrix(mat, posOut, rotOut, sclOut));
    CHECK(NearVec3(posIn, posOut, 1e-3f));
    CHECK(NearVec3(sclIn, sclOut, 1e-3f));
    CHECK(std::abs(Dot(Normalize(q), Normalize(rotOut))) > 0.999f);

    // 2. Projection, ScreenToWorldRay, ProjectWorldToScreen, PickEntity
    EditorCamera cam;
    cam.SetPose(Vec3{0.0f, 0.0f, 10.0f}, 0.0f, 0.0f);
    const EditorViewportRect vp{100.0f, 50.0f, 800.0f, 600.0f, true, true};
    const Mat4 view = cam.GetViewMatrix();
    const Mat4 proj = cam.GetProjectionMatrix(vp.w / vp.h);

    Vec2 centerScreen{};
    CHECK(TransformGizmo::ProjectWorldToScreen(Vec3{0.0f, 0.0f, 0.0f}, view, proj, vp, centerScreen));
    CHECK(Near(centerScreen.x, vp.x + vp.w * 0.5f, 1.0f));
    CHECK(Near(centerScreen.y, vp.y + vp.h * 0.5f, 1.0f));

    Vec3 rayOrig{};
    Vec3 rayDir{};
    TransformGizmo::ScreenToWorldRay(centerScreen, view, proj, vp, rayOrig, rayDir);
    CHECK(NearVec3(rayDir, Vec3{0.0f, 0.0f, -1.0f}, 1e-2f));

    World world;
    Entity frontBox = world.CreateEntity("FrontBox");
    world.GetComponent<TransformComponent>(frontBox).Teleport(Vec3{0.0f, 0.0f, 2.0f}, QuatIdentity());
    world.AddComponent<MeshComponent>(frontBox);

    Entity backBox = world.CreateEntity("BackBox");
    world.GetComponent<TransformComponent>(backBox).Teleport(Vec3{0.0f, 0.0f, -3.0f}, QuatIdentity());
    world.AddComponent<MeshComponent>(backBox);

    TransformSystem::UpdateWorldTransforms(world);

    const Entity picked = TransformGizmo::PickEntity(world, rayOrig, rayDir);
    CHECK(picked == frontBox);

    // 3. Axis drag delta + snapping
    Vec2 pStart{};
    Vec2 pEnd{};
    CHECK(TransformGizmo::ProjectWorldToScreen(Vec3{0.0f, 0.0f, 0.0f}, view, proj, vp, pStart));
    CHECK(TransformGizmo::ProjectWorldToScreen(Vec3{1.7f, 0.0f, 0.0f}, view, proj, vp, pEnd));
    Vec3 r0O{}, r0D{}, r1O{}, r1D{};
    TransformGizmo::ScreenToWorldRay(pStart, view, proj, vp, r0O, r0D);
    TransformGizmo::ScreenToWorldRay(pEnd, view, proj, vp, r1O, r1D);

    const Vec3 unsnapped = TransformGizmo::ComputeAxisDragDelta(
        Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f},
        r0O, r0D, r1O, r1D, false, 0.5f);
    CHECK(Near(unsnapped.x, 1.7f, 0.05f));

    const Vec3 snapped = TransformGizmo::ComputeAxisDragDelta(
        Vec3{0.0f, 0.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f},
        r0O, r0D, r1O, r1D, true, 0.5f);
    CHECK(Near(snapped.x, 1.5f, 0.01f));

    // 4. Parent-child local write-back via ApplyWorldTransformToEntity
    Entity parent = world.CreateEntity("Parent");
    world.GetComponent<TransformComponent>(parent).Teleport(Vec3{10.0f, 0.0f, 0.0f}, QuatIdentity());
    Entity child = world.CreateEntity("Child");
    world.GetComponent<TransformComponent>(child).Teleport(Vec3{1.0f, 0.0f, 0.0f}, QuatIdentity());
    world.SetParent(child, parent);
    TransformSystem::UpdateWorldTransforms(world);

    const Mat4 desiredChildWorld = ComposeMatrix(Vec3{13.0f, 2.0f, -1.0f}, QuatIdentity(), Vec3{1.0f, 1.0f, 1.0f});
    CHECK(TransformGizmo::ApplyWorldTransformToEntity(world, child, desiredChildWorld));
    const auto& childTc = world.GetComponent<TransformComponent>(child);
    CHECK(NearVec3(childTc.position, Vec3{3.0f, 2.0f, -1.0f}, 1e-3f));
    CHECK(NearVec3(ExtractPosition(childTc.worldMatrix), Vec3{13.0f, 2.0f, -1.0f}, 1e-3f));
}

void TestDockLayout() {
    EditorDockLayout layout;
    EditorPrefs prefs;
    const EditorLayoutRects r = layout.ComputeLayout(1600.0f, 900.0f, prefs);
    CHECK(r.viewport.x >= 200.0f);
    CHECK(r.viewport.w >= EditorDockLayout::kMinViewportW);
    CHECK(r.viewport.h >= EditorDockLayout::kMinViewportH);

    // Small window clamping
    const EditorLayoutRects small = layout.ComputeLayout(400.0f, 300.0f, prefs);
    CHECK(small.viewport.w >= EditorDockLayout::kMinViewportW);
    CHECK(small.viewport.h >= EditorDockLayout::kMinViewportH);
}

void TestPlayPauseStepStopSnapshot() {
    PhysicsWorld physics;
    CHECK(physics.Initialize());

    World world;
    VirtualFileSystem vfs;
    vfs.Mount("user", "", 0, std::make_shared<MemoryMount>());
    SceneAssetContext ctx{};
    ctx.vfs = &vfs;
    ctx.physics = &physics;

    EditorSession session;
    session.NewScene(world, ctx);

    // Add a dynamic box high enough to fall under gravity
    Entity ball = session.CreatePrimitiveEntity(world, ctx, "FallingBox", PrimitiveMeshType::Box, true);
    world.GetComponent<TransformComponent>(ball).Teleport(Vec3{0.0f, 10.0f, 0.0f}, QuatIdentity());
    TransformSystem::UpdateWorldTransforms(world);
    session.SetSelectedEntity(ball);

    CHECK(session.GetPlayMode() == EditorPlayMode::Edit);
    CHECK(session.EnterPlayMode(world, ctx));
    CHECK(session.GetPlayMode() == EditorPlayMode::Playing);

    // Step simulation 30 ticks (0.5s) -> body falls
    for (int i = 0; i < 30; ++i) {
        physics.Step(world, 1.0f / 60.0f);
    }
    TransformSystem::UpdateWorldTransforms(world);
    const float fallenY = world.GetComponent<TransformComponent>(ball).position.y;
    CHECK(fallenY < 9.2f);

    // Pause -> Step 1 tick
    CHECK(session.TogglePausePlayMode(nullptr));
    CHECK(session.IsPaused());
    physics.Step(world, 1.0f / 60.0f);
    const float steppedY = world.GetComponent<TransformComponent>(ball).position.y;
    CHECK(steppedY < fallenY);

    // Stop -> exact initial state restored & selection preserved
    CHECK(session.StopPlayMode(world, ctx));
    CHECK(session.GetPlayMode() == EditorPlayMode::Edit);
    Entity restoredBall = session.GetSelectedEntity();
    CHECK(world.IsValid(restoredBall));
    CHECK(world.GetComponent<TagComponent>(restoredBall).name == "FallingBox");
    CHECK(NearVec3(world.GetComponent<TransformComponent>(restoredBall).position, Vec3{0.0f, 10.0f, 0.0f}, 1e-3f));
    CHECK(NearVec3(world.GetComponent<RigidBodyComponent>(restoredBall).linearVelocity, Vec3{0.0f, 0.0f, 0.0f}, 1e-3f));

    // Duplicate & Delete
    const size_t beforeDup = world.EntityCount();
    Entity dup = session.DuplicateEntity(world, restoredBall);
    CHECK(world.IsValid(dup));
    CHECK(world.EntityCount() == beforeDup + 1);
    session.DeleteEntity(world, dup);
    CHECK(world.EntityCount() == beforeDup);

    constexpr auto scenePath = "user://scenes/editor.scene.json";
    CHECK(session.SaveScene(scenePath, world, ctx));
    CHECK(vfs.Exists(scenePath));
    session.NewScene(world, ctx);
    CHECK(session.OpenScene("user://scenes/./editor.scene.json", world, ctx));
    CHECK(session.GetCurrentScenePath() == scenePath);
    CHECK(world.IsValid(world.FindByName("FallingBox")));

    world.Clear();
    physics.Shutdown();
}

} // namespace

int main() {
    TestMathAndPicking();
    TestDockLayout();
    TestPlayPauseStepStopSnapshot();
    std::printf("test_editor: ALL CHECKS PASSED\n");
    return 0;
}
