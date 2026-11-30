#include "engine/ecs/Components.h"
#include "engine/ecs/World.h"
#include "engine/platform/Input.h"
#include "engine/render/CameraController.h"

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_scancode.h>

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

int main() {
    Input input;
    input.BindAction("Jump", SDL_SCANCODE_SPACE);
    input.BindMouseButton("Fire", Input::MouseLeft);
    input.BindAxis("MoveForward", SDL_SCANCODE_W, SDL_SCANCODE_S);
    input.BindAxis("MoveRight", SDL_SCANCODE_D, SDL_SCANCODE_A);
    input.BindAxis("MoveUp", SDL_SCANCODE_E, SDL_SCANCODE_Q);
    input.BindGamepadAxis("MoveForward", SDL_GAMEPAD_AXIS_LEFTY, 0.15f, true);

    // Frame 1: press Space + W
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_SPACE, true);
    input.InjectKey(SDL_SCANCODE_W, true);
    input.InjectMouseButton(Input::MouseLeft, true);
    input.Update();

    CHECK(input.IsActionPressed("Jump"));
    CHECK(input.IsActionDown("Jump"));
    CHECK(!input.IsActionReleased("Jump"));
    CHECK(input.IsActionPressed("Fire"));
    CHECK(std::abs(input.GetAxis("MoveForward") - 1.0f) < 1e-4f);

    // Frame 2: hold Space, also hold S (cancels W -> 0)
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_S, true);
    input.Update();

    CHECK(!input.IsActionPressed("Jump"));
    CHECK(input.IsActionDown("Jump"));
    CHECK(std::abs(input.GetAxis("MoveForward")) < 1e-4f);

    // Frame 3: release Space
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_SPACE, false);
    input.InjectKey(SDL_SCANCODE_W, false);
    input.InjectKey(SDL_SCANCODE_S, false);
    input.InjectMouseButton(Input::MouseLeft, false);
    input.Update();

    CHECK(input.IsActionReleased("Jump"));
    CHECK(!input.IsActionDown("Jump"));
    CHECK(input.IsActionReleased("Fire"));

    // Gamepad deadzone
    input.BeginFrame();
    input.InjectGamepadAxis(SDL_GAMEPAD_AXIS_LEFTY, 0.08f);
    input.Update();
    CHECK(std::abs(input.GetAxis("MoveForward")) < 1e-4f);

    input.BeginFrame();
    input.InjectGamepadAxis(SDL_GAMEPAD_AXIS_LEFTY, -0.9f);
    input.Update();
    CHECK(input.GetAxis("MoveForward") > 0.8f);

    // UI blocking masks uncaptured queries
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_SPACE, true);
    input.InjectMouseDelta(25.0f, -15.0f);
    input.SetMouseCaptured(false);
    input.SetInputBlocked(true, true);
    input.Update();
    CHECK(!input.IsActionDown("Jump"));
    CHECK(Length(input.GetMouseDelta()) < 1e-5f);

    // CameraController tests
    World world;
    Entity target = world.CreateEntity("Target");
    auto& targetTc = world.AddComponent<TransformComponent>(target);
    targetTc.Teleport(Vec3{4.0f, 0.0f, -2.0f}, QuatIdentity());
    targetTc.interpolatedWorldMatrix = ComposeMatrix(Vec3{4.0f, 0.0f, -2.0f}, QuatIdentity(), Vec3{1.0f, 1.0f, 1.0f});

    Entity cam = world.CreateEntity("Cam");
    world.AddComponent<TransformComponent>(cam);
    world.AddComponent<CameraComponent>(cam);

    CameraController cc;
    cc.SetTargetEntity(target);
    cc.SetMode(CameraMode::ThirdPersonFollow);
    cc.SetFollowDistance(6.0f);
    cc.SetYawPitch(0.0f, 0.0f);

    input.SetInputBlocked(false, false);
    input.SetMouseCaptured(true);
    input.BeginFrame();
    input.InjectMouseDelta(0.0f, -5000.0f); // Should clamp pitch to +85 deg
    input.Update();

    cc.Update(world, input, 1.0f / 60.0f, cam, true);
    CHECK(std::abs(cc.GetPitchDeg() - 85.0f) < 1e-3f);

    input.BeginFrame();
    input.InjectMouseDelta(0.0f, 10000.0f); // Should clamp pitch to -85 deg
    input.Update();
    cc.Update(world, input, 1.0f / 60.0f, cam, true);
    CHECK(std::abs(cc.GetPitchDeg() + 85.0f) < 1e-3f);

    // Horizontal basis vectors have y == 0 and unit length
    CHECK(std::abs(cc.ForwardXZ().y) < 1e-5f);
    CHECK(std::abs(cc.RightXZ().y) < 1e-5f);
    CHECK(std::abs(Length(cc.ForwardXZ()) - 1.0f) < 1e-4f);
    CHECK(std::abs(Length(cc.RightXZ()) - 1.0f) < 1e-4f);

    // ThirdPersonFollow sits at followDistance from pivot
    const Vec3 pivot = Vec3{4.0f, 1.35f, -2.0f};
    CHECK(std::abs(Length(cc.GetPosition() - pivot) - 6.0f) < 1e-3f);

    // Fly mode moves forward cleanly
    cc.SetMode(CameraMode::Fly);
    cc.SetYawPitch(0.0f, 0.0f);
    cc.SetFlyPosition(Vec3{0.0f, 2.0f, 0.0f});
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_W, true);
    input.Update();
    cc.Update(world, input, 1.0f, cam, true);
    CHECK(cc.GetPosition().z < -5.0f);

    // Orbit mode stays at orbitDistance from target
    cc.SetMode(CameraMode::Orbit);
    cc.SetOrbitTarget(Vec3{1.0f, 2.0f, 3.0f}, 12.0f);
    input.BeginFrame();
    input.InjectKey(SDL_SCANCODE_W, false);
    input.Update();
    cc.Update(world, input, 0.5f, cam, true);
    CHECK(std::abs(Length(cc.GetPosition() - Vec3{1.0f, 2.0f, 3.0f}) - 12.0f) < 1e-3f);

    std::printf("test_input_camera: ALL CHECKS PASSED\n");
    return 0;
}
