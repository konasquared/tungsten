#include "engine/core/Application.h"
#include "engine/core/Log.h"
#include "engine/core/Math.h"
#include "engine/ecs/Components.h"

#include <imgui.h>
#include <SDL3/SDL_scancode.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

using namespace tungsten;

namespace {

class TungstenSandboxApp final : public Application {
protected:
    bool OnInitialize() override {
        m_env.LoadKtxDirectory(ResolveAssetPath("ibl"), m_render.GetScene());

        // Load glTF 2.0 assets and audio clips
        m_crateModel = m_gltf.LoadModel(ResolveAssetPath("models/wooden_crate.glb"));
        m_beaconModel = m_gltf.LoadModel(ResolveAssetPath("models/beacon_monument.glb"));

        m_clipAmbientBeacon = m_audio.LoadClip(ResolveAssetPath("audio/ambient_beacon.wav"));
        m_clipImpactMetal = m_audio.LoadClip(ResolveAssetPath("audio/impact_metal.wav"));
        m_clipImpactWood = m_audio.LoadClip(ResolveAssetPath("audio/impact_wood.wav"));
        m_clipJump = m_audio.LoadClip(ResolveAssetPath("audio/jump.wav"));
        m_clipPickup = m_audio.LoadClip(ResolveAssetPath("audio/pickup.wav"));
        m_clipShoot = m_audio.LoadClip(ResolveAssetPath("audio/shoot.wav"));

        // Create shared procedural meshes
        m_boxMesh = m_meshes.CreateBox(Vec3{1.0f, 1.0f, 1.0f}, "UnitBox");
        m_sphereMesh = m_meshes.CreateSphere(1.0f, 20, 32, "UnitSphere");
        m_cylinderMesh = m_meshes.CreateCylinder(1.0f, 1.0f, 24, "UnitCylinder");
        m_playerCapsuleMesh = m_meshes.CreateCapsule(0.35f, 0.55f, 16, 24, "PlayerCapsule");

        SetupBindings();
        BuildPlaygroundScene();

        if (!IsHeadless()) {
            SetCursorCaptured(true);
        }

        m_physics.SetCollisionCallback([this](const CollisionEvent& evt) {
            HandleCollisionEvent(evt);
        });

        TUNGSTEN_LOG_INFO("Sandbox", "3D Physics Playground ready (entities={}, bodies={}, chars={})",
                          m_world.EntityCount(), m_physics.GetBodyCount(), m_physics.GetCharacterCount());
        return true;
    }

    void OnFixedUpdate(float fixedDt) override {
        m_elapsedSimTime += fixedDt;

        // Rotate moving kinematic beam smoothly
        if (m_kinematicPlatform != NullEntity && m_world.IsValid(m_kinematicPlatform)) {
            auto& tc = m_world.GetComponent<TransformComponent>(m_kinematicPlatform);
            const float xOff = std::sin(m_elapsedSimTime * 1.1f) * 3.0f;
            tc.SetPosition(Vec3{xOff, 2.2f, -6.5f});
        }

        // Pull grabbed dynamic body smoothly toward hold point
        if (m_grabbedEntity != NullEntity) {
            if (!m_world.IsValid(m_grabbedEntity) ||
                !m_world.HasComponent<RigidBodyComponent>(m_grabbedEntity)) {
                m_grabbedEntity = NullEntity;
            } else {
                const Vec3 camPos = m_cameraController.GetPosition();
                const Vec3 camFwd = Forward(m_cameraController.GetOrientation());
                const Vec3 holdTarget = camPos + camFwd * 3.6f;
                const auto& objTc = m_world.GetComponent<TransformComponent>(m_grabbedEntity);
                auto& objRb = m_world.GetComponent<RigidBodyComponent>(m_grabbedEntity);
                Vec3 toTarget = holdTarget - objTc.position;
                const float dist = Length(toTarget);
                if (dist > 8.0f) {
                    m_grabbedEntity = NullEntity;
                } else {
                    objRb.linearVelocity = toTarget * 12.0f;
                    objRb.angularVelocity *= 0.85f;
                }
            }
        }
    }

    void OnUpdate(float frameDt) override {
        (void)frameDt;
        m_lastContactCount = m_physics.GetLastEvents().size();

        if (m_input.IsActionPressed("ToggleCapture") && !IsHeadless()) {
            SetCursorCaptured(!m_input.IsMouseCaptured());
        }

        if (m_input.IsActionPressed("ToggleDebug")) {
            SetPhysicsDebugDraw(!IsPhysicsDebugDrawEnabled());
        }

        if (m_input.IsActionPressed("Reset")) {
            ResetPlayground();
        }

        // Camera mode switching
        CameraMode mode = m_cameraController.GetMode();
        if (m_input.IsActionPressed("Cam1")) {
            mode = CameraMode::ThirdPersonFollow;
        } else if (m_input.IsActionPressed("Cam2")) {
            mode = CameraMode::Fly;
        } else if (m_input.IsActionPressed("Cam3")) {
            mode = CameraMode::Orbit;
        } else if (m_input.IsActionPressed("CamCycle")) {
            if (mode == CameraMode::ThirdPersonFollow) {
                mode = CameraMode::Fly;
            } else if (mode == CameraMode::Fly) {
                mode = CameraMode::Orbit;
            } else {
                mode = CameraMode::ThirdPersonFollow;
            }
        }
        SetCameraMode(mode);

        // Character movement (only driven while in ThirdPersonFollow or Orbit)
        if (m_playerEntity != NullEntity && m_world.IsValid(m_playerEntity)) {
            auto& ccc = m_world.GetComponent<CharacterControllerComponent>(m_playerEntity);
            auto& ptc = m_world.GetComponent<TransformComponent>(m_playerEntity);

            if (mode != CameraMode::Fly) {
                const float moveF = m_input.GetAxis("MoveForward");
                const float moveR = m_input.GetAxis("MoveRight");
                const Vec3 camFwd = m_cameraController.ForwardXZ();
                const Vec3 camRight = m_cameraController.RightXZ();
                Vec3 moveVec = camFwd * moveF + camRight * moveR;
                const float len = Length(moveVec);
                if (len > 1e-4f) {
                    moveVec /= len;
                    ptc.SetRotation(LookRotation(moveVec));
                } else {
                    moveVec = Vec3{0.0f, 0.0f, 0.0f};
                }
                ccc.desiredMoveDir = moveVec;
                ccc.sprint = m_input.IsActionDown("Sprint");

                if (m_input.IsActionPressed("Jump") && ccc.grounded) {
                    ccc.jumpRequested = true;
                    m_audio.PlayOneShot3D(m_clipJump, ptc.position, 0.85f);
                }
            } else {
                ccc.desiredMoveDir = Vec3{0.0f, 0.0f, 0.0f};
                ccc.sprint = false;
            }
        }

        // Shooting & Grabbing
        if (!IsHeadless()) {
            if (m_input.IsActionPressed("Fire")) {
                SpawnProjectile();
            }
            if (m_input.IsActionPressed("Grab")) {
                HandleGrabOrThrow();
            }
        }

        // Pulse trigger beacon color gently
        if (m_triggerEntity != NullEntity && m_world.IsValid(m_triggerEntity)) {
            auto& mc = m_world.GetComponent<MeshComponent>(m_triggerEntity);
            const float pulse = 0.55f + 0.45f * std::sin(m_elapsedSimTime * 3.0f);
            mc.emissive = Vec4{0.1f * pulse, 0.85f * pulse, 0.55f * pulse, 1.0f};
        }
    }

    void OnRenderUI() override {
        if (IsHeadless()) {
            return;
        }

        ImGui::SetNextWindowPos(ImVec2(14.0f, 14.0f), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowBgAlpha(0.78f);
        if (ImGui::Begin("Tungsten Engine - Phase 2 Sandbox", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextColored(
                ImVec4(0.45f, 0.90f, 1.0f, 1.0f),
                m_input.IsMouseCaptured()
                    ? "Mouse CAPTURED (Press ESC to unlock cursor)"
                    : "Mouse UNLOCKED (Press ESC to capture mouse)");
            ImGui::Separator();

            ImGui::Text("FPS: %.1f (%.2f ms)", m_frameStats.GetFps(), m_frameStats.GetAverageFrameMs());
            ImGui::Text("Backend: %s | Materials: %s",
                        m_render.GetBackendName(),
                        GetConfig().materialSource == MaterialSourceMode::Matc ? "matc" : "filamat");
            ImGui::Text("Entities: %zu | Bodies: %zu (Active: %zu) | Contacts: %zu",
                        m_world.EntityCount(),
                        m_physics.GetBodyCount(),
                        m_physics.GetActiveBodyCount(),
                        m_lastContactCount);
            ImGui::Text("Audio: %s | Voices: %zu sources, %zu one-shots",
                        m_audio.IsNoDevice() ? "noDevice" : "hardware",
                        m_audio.GetActiveSourceCount(),
                        m_audio.GetActiveOneShotCount());
            ImGui::Text("Trigger Score: %u | Grabbing: %s",
                        m_triggerScore,
                        m_grabbedEntity != NullEntity ? "YES" : "NO");

            if (m_playerEntity != NullEntity && m_world.IsValid(m_playerEntity)) {
                const auto& tc = m_world.GetComponent<TransformComponent>(m_playerEntity);
                const auto& ccc = m_world.GetComponent<CharacterControllerComponent>(m_playerEntity);
                ImGui::Text("Player: (%.2f, %.2f, %.2f) [%s]",
                            tc.position.x, tc.position.y, tc.position.z,
                            ccc.grounded ? "GROUNDED" : "AIRBORNE");
            }

            ImGui::Separator();
            ImGui::Text("Camera Mode:");
            const CameraMode curMode = m_cameraController.GetMode();
            if (ImGui::RadioButton("Follow (1)", curMode == CameraMode::ThirdPersonFollow)) {
                SetCameraMode(CameraMode::ThirdPersonFollow);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("Fly (2)", curMode == CameraMode::Fly)) {
                SetCameraMode(CameraMode::Fly);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("Orbit (3)", curMode == CameraMode::Orbit)) {
                SetCameraMode(CameraMode::Orbit);
            }

            bool dbg = IsPhysicsDebugDrawEnabled();
            if (ImGui::Checkbox("Physics Wireframe (F3)", &dbg)) {
                SetPhysicsDebugDraw(dbg);
            }

            bool interp = IsInterpolationEnabled();
            if (ImGui::Checkbox("Transform Interpolation", &interp)) {
                SetInterpolationEnabled(interp);
            }

            int hz = static_cast<int>(GetFixedTickRate());
            ImGui::Text("Physics Tick Rate:");
            ImGui::SameLine();
            if (ImGui::RadioButton("60 Hz", hz == 60)) {
                SetFixedTickRate(60);
            }
            ImGui::SameLine();
            if (ImGui::RadioButton("15 Hz (Test Interp)", hz == 15)) {
                SetFixedTickRate(15);
            }

            float masterVol = m_audio.GetMasterVolume();
            if (ImGui::SliderFloat("Audio Volume", &masterVol, 0.0f, 1.5f)) {
                m_audio.SetMasterVolume(masterVol);
            }
            bool muted = m_audio.IsMuted();
            if (ImGui::Checkbox("Mute Audio", &muted)) {
                m_audio.SetMuted(muted);
            }

            if (ImGui::Button("Reset Playground (R)")) {
                ResetPlayground();
            }
            ImGui::SameLine();
            if (ImGui::Button("Quit")) {
                RequestQuit();
            }

            ImGui::Separator();
            ImGui::TextWrapped("WASD: Move | Shift: Sprint | Space: Jump | LMB: Shoot | RMB/E: Grab & Throw | Tab/1-3: Camera | F3: Debug | R: Reset | ESC: Cursor");
        }
        ImGui::End();
    }

    void OnShutdown() override {
        m_projectiles.clear();
        m_crateProps.clear();
        m_metalProps.clear();
        m_impactCooldowns.clear();
        m_crateModel.Reset();
        m_beaconModel.Reset();
        m_boxMesh.Reset();
        m_sphereMesh.Reset();
        m_cylinderMesh.Reset();
        m_playerCapsuleMesh.Reset();
        m_clipAmbientBeacon.Reset();
        m_clipImpactMetal.Reset();
        m_clipImpactWood.Reset();
        m_clipJump.Reset();
        m_clipPickup.Reset();
        m_clipShoot.Reset();
    }

private:
    void SetCursorCaptured(bool captured) {
        m_window.SetMouseCaptured(captured);
        m_input.SetMouseCaptured(captured);
    }

    void SetCameraMode(CameraMode mode) {
        if (m_cameraController.GetMode() == mode) {
            return;
        }
        if (mode == CameraMode::Fly) {
            m_cameraController.SetFlyPosition(m_cameraController.GetPosition());
        } else if (mode == CameraMode::Orbit) {
            m_cameraController.SetOrbitTarget(Vec3{0.0f, 1.5f, -2.0f}, 14.0f);
        }
        m_cameraController.SetMode(mode);
        m_cameraController.SetOrbitAutoRotate(mode == CameraMode::Orbit, 16.0f);
    }

    void SetupBindings() {
        m_input.BindAxis("MoveForward", SDL_SCANCODE_W, SDL_SCANCODE_S);
        m_input.BindAxis("MoveRight", SDL_SCANCODE_D, SDL_SCANCODE_A);
        m_input.BindAxis("MoveUp", SDL_SCANCODE_E, SDL_SCANCODE_Q);

        m_input.BindAction("Jump", SDL_SCANCODE_SPACE);
        m_input.BindAction("Sprint", SDL_SCANCODE_LSHIFT);
        m_input.BindMouseButton("Fire", Input::MouseLeft);
        m_input.BindMouseButton("Grab", Input::MouseRight);
        m_input.BindAction("Grab", SDL_SCANCODE_E);
        m_input.BindAction("Reset", SDL_SCANCODE_R);
        m_input.BindAction("CamCycle", SDL_SCANCODE_TAB);
        m_input.BindAction("Cam1", SDL_SCANCODE_1);
        m_input.BindAction("Cam2", SDL_SCANCODE_2);
        m_input.BindAction("Cam3", SDL_SCANCODE_3);
        m_input.BindAction("ToggleDebug", SDL_SCANCODE_F3);
        m_input.BindAction("ToggleCapture", SDL_SCANCODE_ESCAPE);
    }

    Entity CreateStaticBox(
        const char* name,
        const Vec3& pos,
        const Vec3& halfExtents,
        const Vec4& color,
        float metallic = 0.0f,
        float roughness = 0.7f,
        const Quat& rot = QuatIdentity()) {
        Entity e = m_world.CreateEntity(name);
        auto& tc = m_world.AddComponent<TransformComponent>(e);
        tc.Teleport(pos, rot, halfExtents * 2.0f);

        auto& mc = m_world.AddComponent<MeshComponent>(e);
        mc.mesh = m_boxMesh;
        mc.material = m_pbrMaterial;
        mc.baseColor = color;
        mc.metallic = metallic;
        mc.roughness = roughness;

        auto& rb = m_world.AddComponent<RigidBodyComponent>(e);
        rb.type = BodyType::Static;
        rb.friction = 0.7f;
        rb.restitution = 0.1f;

        auto& cc = m_world.AddComponent<ColliderComponent>(e);
        cc.shape = ColliderShapeType::Box;
        cc.halfExtents = halfExtents;
        return e;
    }

    Entity SpawnDynamicCrate(const char* name, const Vec3& pos) {
        Entity e = m_world.CreateEntity(name);
        auto& tc = m_world.AddComponent<TransformComponent>(e);
        tc.Teleport(pos, QuatIdentity());

        if (m_crateModel.IsValid()) {
            auto& gc = m_world.AddComponent<GltfInstanceComponent>(e);
            gc.asset = m_crateModel;
        } else {
            auto& mc = m_world.AddComponent<MeshComponent>(e);
            mc.mesh = m_boxMesh;
            mc.material = m_pbrMaterial;
            mc.baseColor = Vec4{0.62f, 0.42f, 0.22f, 1.0f};
            mc.roughness = 0.8f;
        }

        auto& rb = m_world.AddComponent<RigidBodyComponent>(e);
        rb.type = BodyType::Dynamic;
        rb.mass = 12.0f;
        rb.friction = 0.65f;
        rb.restitution = 0.15f;

        auto& cc = m_world.AddComponent<ColliderComponent>(e);
        cc.shape = ColliderShapeType::Box;
        cc.halfExtents = Vec3{0.5f, 0.5f, 0.5f};

        m_crateProps.push_back({e, pos});
        return e;
    }

    Entity SpawnDynamicMetalProp(
        const char* name,
        const Vec3& pos,
        bool isSphere,
        float radius,
        float halfHeight,
        const Vec4& color,
        float metallic,
        float roughness) {
        Entity e = m_world.CreateEntity(name);
        auto& tc = m_world.AddComponent<TransformComponent>(e);
        tc.Teleport(
            pos,
            QuatIdentity(),
            isSphere ? Vec3{radius, radius, radius} : Vec3{radius, halfHeight, radius});

        auto& mc = m_world.AddComponent<MeshComponent>(e);
        mc.mesh = isSphere ? m_sphereMesh : m_cylinderMesh;
        mc.material = m_pbrMaterial;
        mc.baseColor = color;
        mc.metallic = metallic;
        mc.roughness = roughness;

        auto& rb = m_world.AddComponent<RigidBodyComponent>(e);
        rb.type = BodyType::Dynamic;
        rb.mass = 18.0f;
        rb.friction = 0.45f;
        rb.restitution = 0.45f;

        auto& cc = m_world.AddComponent<ColliderComponent>(e);
        cc.shape = isSphere ? ColliderShapeType::Sphere : ColliderShapeType::Cylinder;
        cc.radius = radius;
        cc.halfHeight = halfHeight;

        m_metalProps.push_back({e, pos});
        return e;
    }

    void BuildPlaygroundScene() {
        // Sunlight & Sky Fill
        Entity sun = m_world.CreateEntity("SunLight");
        auto& sunTc = m_world.AddComponent<TransformComponent>(sun);
        sunTc.Teleport(
            Vec3{0.0f, 18.0f, 0.0f},
            LookRotation(Vec3{-0.45f, -0.82f, -0.35f}));
        sunTc.interpolate = false;
        auto& sunLight = m_world.AddComponent<LightComponent>(sun);
        sunLight.type = LightType::Directional;
        sunLight.color = Vec3{1.0f, 0.96f, 0.90f};
        sunLight.intensity = 95000.0f;
        sunLight.castShadows = true;

        // Ground & Perimeter Walls
        CreateStaticBox("GroundFloor", Vec3{0.0f, -0.5f, 0.0f}, Vec3{22.0f, 0.5f, 22.0f}, Vec4{0.22f, 0.24f, 0.27f, 1.0f}, 0.0f, 0.85f);
        CreateStaticBox("WallNorth", Vec3{0.0f, 1.5f, -21.5f}, Vec3{22.0f, 1.5f, 0.5f}, Vec4{0.32f, 0.34f, 0.38f, 1.0f}, 0.05f, 0.8f);
        CreateStaticBox("WallSouth", Vec3{0.0f, 1.5f, 21.5f}, Vec3{22.0f, 1.5f, 0.5f}, Vec4{0.32f, 0.34f, 0.38f, 1.0f}, 0.05f, 0.8f);
        CreateStaticBox("WallWest", Vec3{-21.5f, 1.5f, 0.0f}, Vec3{0.5f, 1.5f, 21.0f}, Vec4{0.32f, 0.34f, 0.38f, 1.0f}, 0.05f, 0.8f);
        CreateStaticBox("WallEast", Vec3{21.5f, 1.5f, 0.0f}, Vec3{0.5f, 1.5f, 21.0f}, Vec4{0.32f, 0.34f, 0.38f, 1.0f}, 0.05f, 0.8f);

        // 6-step staircase on the left side leading up to the elevated platform
        for (int s = 0; s < 6; ++s) {
            const float stepTop = (s + 1) * 0.25f;
            const float zPos = 1.5f - s * 0.65f;
            const std::string name = "StairStep_" + std::to_string(s + 1);
            CreateStaticBox(
                name.c_str(),
                Vec3{-5.0f, stepTop * 0.5f, zPos},
                Vec3{1.5f, stepTop * 0.5f, 0.35f},
                Vec4{0.42f, 0.48f, 0.56f, 1.0f},
                0.1f,
                0.65f);
        }

        // Raised upper platform at y = 1.5m
        CreateStaticBox(
            "UpperPlatform",
            Vec3{-5.0f, 1.25f, -4.5f},
            Vec3{3.0f, 0.25f, 2.5f},
            Vec4{0.36f, 0.42f, 0.50f, 1.0f},
            0.15f,
            0.6f);

        // Sloped ramp leading up to the elevated platform from the right side
        const Quat rampRot = QuatFromAxisAngle(Vec3{0.0f, 0.0f, 1.0f}, DegToRad(20.0f));
        CreateStaticBox(
            "Ramp",
            Vec3{-0.2f, 0.72f, -4.5f},
            Vec3{2.4f, 0.12f, 1.4f},
            Vec4{0.55f, 0.45f, 0.32f, 1.0f},
            0.05f,
            0.75f,
            rampRot);

        // Moving kinematic bridge beam
        m_kinematicPlatform = m_world.CreateEntity("KinematicPlatform");
        {
            auto& tc = m_world.AddComponent<TransformComponent>(m_kinematicPlatform);
            tc.Teleport(Vec3{0.0f, 2.2f, -6.5f}, QuatIdentity(), Vec3{3.2f, 0.35f, 1.2f});
            auto& mc = m_world.AddComponent<MeshComponent>(m_kinematicPlatform);
            mc.mesh = m_boxMesh;
            mc.material = m_pbrMaterial;
            mc.baseColor = Vec4{0.25f, 0.65f, 0.85f, 1.0f};
            mc.metallic = 0.7f;
            mc.roughness = 0.28f;
            auto& rb = m_world.AddComponent<RigidBodyComponent>(m_kinematicPlatform);
            rb.type = BodyType::Kinematic;
            auto& cc = m_world.AddComponent<ColliderComponent>(m_kinematicPlatform);
            cc.shape = ColliderShapeType::Box;
            cc.halfExtents = Vec3{1.6f, 0.175f, 0.6f};
        }

        // Beacon monument (glTF) + looping 3D spatial audio + cyan point light
        Entity beacon = m_world.CreateEntity("BeaconMonument");
        {
            auto& tc = m_world.AddComponent<TransformComponent>(beacon);
            tc.Teleport(Vec3{6.5f, 0.0f, -6.0f}, QuatIdentity());
            if (m_beaconModel.IsValid()) {
                auto& gc = m_world.AddComponent<GltfInstanceComponent>(beacon);
                gc.asset = m_beaconModel;
            }
            auto& rb = m_world.AddComponent<RigidBodyComponent>(beacon);
            rb.type = BodyType::Static;
            auto& cc = m_world.AddComponent<ColliderComponent>(beacon);
            cc.shape = ColliderShapeType::Box;
            cc.halfExtents = Vec3{0.95f, 1.45f, 0.95f};
            cc.offset = Vec3{0.0f, 1.45f, 0.0f};

            if (m_clipAmbientBeacon.IsValid()) {
                auto& src = m_world.AddComponent<AudioSourceComponent>(beacon);
                src.clip = m_clipAmbientBeacon;
                src.spatial = true;
                src.loop = true;
                src.playOnAwake = true;
                src.volume = 0.65f;
                src.minDistance = 2.0f;
                src.maxDistance = 30.0f;
            }
        }
        Entity beaconLight = m_world.CreateEntity("BeaconPointLight");
        {
            auto& tc = m_world.AddComponent<TransformComponent>(beaconLight);
            tc.Teleport(Vec3{6.5f, 3.2f, -6.0f}, QuatIdentity());
            auto& lc = m_world.AddComponent<LightComponent>(beaconLight);
            lc.type = LightType::Point;
            lc.color = Vec3{0.35f, 0.88f, 1.0f};
            lc.intensity = 45000.0f;
            lc.falloffRadius = 18.0f;
        }

        // Trigger zone
        m_triggerEntity = m_world.CreateEntity("PickupTriggerZone");
        {
            auto& tc = m_world.AddComponent<TransformComponent>(m_triggerEntity);
            tc.Teleport(Vec3{-5.0f, 2.3f, -4.5f}, QuatIdentity(), Vec3{1.5f, 1.5f, 1.5f});
            auto& mc = m_world.AddComponent<MeshComponent>(m_triggerEntity);
            mc.mesh = m_boxMesh;
            mc.material = m_pbrMaterial;
            mc.baseColor = Vec4{0.2f, 0.95f, 0.55f, 1.0f};
            mc.roughness = 0.25f;
            mc.emissive = Vec4{0.1f, 0.85f, 0.55f, 1.0f};
            mc.castShadows = false;
            auto& rb = m_world.AddComponent<RigidBodyComponent>(m_triggerEntity);
            rb.type = BodyType::Static;
            auto& cc = m_world.AddComponent<ColliderComponent>(m_triggerEntity);
            cc.shape = ColliderShapeType::Box;
            cc.halfExtents = Vec3{0.75f, 0.75f, 0.75f};
            cc.isTrigger = true;
        }

        // Stacked pyramid of wooden crates (3-2-1)
        const float crateBaseZ = -1.5f;
        const float crateBaseX = 4.0f;
        for (int row = 0; row < 3; ++row) {
            const int count = 3 - row;
            for (int i = 0; i < count; ++i) {
                const float x = crateBaseX + (static_cast<float>(i) - 0.5f * static_cast<float>(count - 1)) * 1.06f;
                const float y = 0.52f + static_cast<float>(row) * 1.02f;
                const std::string name = "WoodenCrate_" + std::to_string(row) + "_" + std::to_string(i);
                SpawnDynamicCrate(name.c_str(), Vec3{x, y, crateBaseZ});
            }
        }

        // Metallic / Roughness PBR showcase props
        SpawnDynamicMetalProp("MetalSphere_Mirror", Vec3{-1.0f, 1.0f, 1.5f}, true, 0.5f, 0.5f, Vec4{0.92f, 0.78f, 0.42f, 1.0f}, 1.0f, 0.12f);
        SpawnDynamicMetalProp("MetalSphere_Satin", Vec3{0.8f, 1.0f, 1.5f}, true, 0.45f, 0.45f, Vec4{0.85f, 0.22f, 0.22f, 1.0f}, 0.85f, 0.35f);
        SpawnDynamicMetalProp("MetalCylinder", Vec3{2.4f, 1.2f, 2.2f}, false, 0.45f, 0.65f, Vec4{0.75f, 0.82f, 0.90f, 1.0f}, 0.95f, 0.22f);

        // Playable character with child visor entity (verifying scene-graph parenting on character)
        m_playerSpawnPos = Vec3{0.0f, 1.2f, 6.0f};
        m_playerEntity = m_world.CreateEntity("PlayerCharacter");
        {
            auto& tc = m_world.AddComponent<TransformComponent>(m_playerEntity);
            tc.Teleport(m_playerSpawnPos, QuatIdentity());
            auto& mc = m_world.AddComponent<MeshComponent>(m_playerEntity);
            mc.mesh = m_playerCapsuleMesh;
            mc.material = m_pbrMaterial;
            mc.baseColor = Vec4{0.25f, 0.58f, 0.95f, 1.0f};
            mc.metallic = 0.2f;
            mc.roughness = 0.35f;

            auto& ccc = m_world.AddComponent<CharacterControllerComponent>(m_playerEntity);
            ccc.height = 1.8f;
            ccc.radius = 0.35f;
            ccc.moveSpeed = 6.5f;
            ccc.sprintMultiplier = 1.6f;
            ccc.jumpSpeed = 6.8f;
            ccc.stepUpHeight = 0.4f;
        }

        Entity visor = m_world.CreateEntity("PlayerVisor");
        {
            auto& tc = m_world.AddComponent<TransformComponent>(visor);
            tc.Teleport(Vec3{0.0f, 0.45f, -0.32f}, QuatIdentity(), Vec3{0.46f, 0.16f, 0.18f});
            auto& mc = m_world.AddComponent<MeshComponent>(visor);
            mc.mesh = m_boxMesh;
            mc.material = m_pbrMaterial;
            mc.baseColor = Vec4{0.95f, 0.82f, 0.2f, 1.0f};
            mc.metallic = 0.9f;
            mc.roughness = 0.15f;
            mc.emissive = Vec4{0.2f, 0.65f, 0.85f, 1.0f};
            m_world.SetParent(visor, m_playerEntity);
        }

        m_cameraController.SetTargetEntity(m_playerEntity);
        m_cameraController.SetMode(CameraMode::ThirdPersonFollow);
        m_cameraController.SetFollowDistance(6.5f);
        m_cameraController.SetYawPitch(0.0f, -18.0f);
    }

    void SpawnProjectile() {
        const Vec3 camPos = m_cameraController.GetPosition();
        const Vec3 camFwd = Forward(m_cameraController.GetOrientation());

        Vec3 spawnPos = camPos + camFwd * 1.6f;
        if (m_cameraController.GetMode() == CameraMode::ThirdPersonFollow &&
            m_playerEntity != NullEntity && m_world.IsValid(m_playerEntity)) {
            const Vec3 playerPos = m_world.GetComponent<TransformComponent>(m_playerEntity).position;
            spawnPos = playerPos + Vec3{0.0f, 0.65f, 0.0f} + camFwd * 0.9f;
        }

        while (m_projectiles.size() >= kMaxProjectiles) {
            Entity oldest = m_projectiles.front();
            m_projectiles.pop_front();
            if (m_grabbedEntity == oldest) {
                m_grabbedEntity = NullEntity;
            }
            if (m_world.IsValid(oldest)) {
                m_world.DestroyEntity(oldest);
            }
        }

        Entity proj = m_world.CreateEntity("MetalProjectile");
        auto& tc = m_world.AddComponent<TransformComponent>(proj);
        tc.Teleport(spawnPos, QuatIdentity(), Vec3{0.25f, 0.25f, 0.25f});

        auto& mc = m_world.AddComponent<MeshComponent>(proj);
        mc.mesh = m_sphereMesh;
        mc.material = m_pbrMaterial;
        mc.baseColor = Vec4{0.92f, 0.35f, 0.18f, 1.0f};
        mc.metallic = 0.92f;
        mc.roughness = 0.18f;

        auto& rb = m_world.AddComponent<RigidBodyComponent>(proj);
        rb.type = BodyType::Dynamic;
        rb.mass = 6.0f;
        rb.restitution = 0.55f;
        rb.linearVelocity = camFwd * 22.0f;

        auto& cc = m_world.AddComponent<ColliderComponent>(proj);
        cc.shape = ColliderShapeType::Sphere;
        cc.radius = 0.25f;

        m_projectiles.push_back(proj);
        m_audio.PlayOneShot3D(m_clipShoot, spawnPos, 0.75f);
    }

    void HandleGrabOrThrow() {
        const Vec3 camFwd = Forward(m_cameraController.GetOrientation());
        if (m_grabbedEntity != NullEntity && m_world.IsValid(m_grabbedEntity)) {
            if (auto* rb = m_world.TryGetComponent<RigidBodyComponent>(m_grabbedEntity)) {
                rb->linearVelocity = camFwd * 15.0f;
            }
            m_grabbedEntity = NullEntity;
            return;
        }

        const Vec3 camPos = m_cameraController.GetPosition();
        const RaycastHit hit = m_physics.Raycast(camPos, camFwd, 16.0f, m_playerEntity, false);
        if (!hit.hit || !m_world.IsValid(hit.entity)) {
            return;
        }
        const auto* rb = m_world.TryGetComponent<RigidBodyComponent>(hit.entity);
        if (rb && rb->type == BodyType::Dynamic) {
            m_grabbedEntity = hit.entity;
        }
    }

    void ResetPlayground() {
        m_grabbedEntity = NullEntity;
        m_triggerScore = 0;

        for (Entity e : m_projectiles) {
            if (m_world.IsValid(e)) {
                m_world.DestroyEntity(e);
            }
        }
        m_projectiles.clear();

        if (m_playerEntity != NullEntity && m_world.IsValid(m_playerEntity)) {
            m_physics.TeleportCharacter(m_world, m_playerEntity, m_playerSpawnPos);
        }
        for (const auto& prop : m_crateProps) {
            if (m_world.IsValid(prop.entity)) {
                m_physics.TeleportBody(m_world, prop.entity, prop.spawnPos, QuatIdentity());
            }
        }
        for (const auto& prop : m_metalProps) {
            if (m_world.IsValid(prop.entity)) {
                m_physics.TeleportBody(m_world, prop.entity, prop.spawnPos, QuatIdentity());
            }
        }
        TUNGSTEN_LOG_INFO("Sandbox", "Playground reset");
    }

    void HandleCollisionEvent(const CollisionEvent& evt) {
        if (evt.type != CollisionEventType::Enter) {
            return;
        }
        if (evt.isTrigger) {
            ++m_triggerScore;
            m_audio.PlayOneShot3D(m_clipPickup, evt.contactPoint, 0.85f);
            return;
        }
        if (evt.impulse < 2.2f) {
            return;
        }

        const uint32_t pairKey =
            static_cast<uint32_t>(entt::to_integral(evt.entityA)) ^
            (static_cast<uint32_t>(entt::to_integral(evt.entityB)) * 2654435761u);
        auto cdIt = m_impactCooldowns.find(pairKey);
        if (cdIt != m_impactCooldowns.end() && (m_elapsedSimTime - cdIt->second) < 0.12f) {
            return;
        }
        m_impactCooldowns[pairKey] = m_elapsedSimTime;

        bool isMetal = false;
        if (m_world.IsValid(evt.entityA)) {
            if (const auto* tc = m_world.TryGetComponent<TagComponent>(evt.entityA)) {
                isMetal = isMetal || (tc->name.find("Metal") != std::string::npos);
            }
        }
        if (m_world.IsValid(evt.entityB)) {
            if (const auto* tc = m_world.TryGetComponent<TagComponent>(evt.entityB)) {
                isMetal = isMetal || (tc->name.find("Metal") != std::string::npos);
            }
        }

        const float vol = std::clamp(evt.impulse / 24.0f, 0.12f, 0.95f);
        m_audio.PlayOneShot3D(
            isMetal ? m_clipImpactMetal : m_clipImpactWood,
            evt.contactPoint,
            vol);
    }

    struct SpawnRecord {
        Entity entity = NullEntity;
        Vec3 spawnPos{0.0f, 0.0f, 0.0f};
    };

    static constexpr size_t kMaxProjectiles = 24;

    AssetHandle<GltfAsset> m_crateModel;
    AssetHandle<GltfAsset> m_beaconModel;
    AssetHandle<MeshAsset> m_boxMesh;
    AssetHandle<MeshAsset> m_sphereMesh;
    AssetHandle<MeshAsset> m_cylinderMesh;
    AssetHandle<MeshAsset> m_playerCapsuleMesh;

    AssetHandle<AudioClip> m_clipAmbientBeacon;
    AssetHandle<AudioClip> m_clipImpactMetal;
    AssetHandle<AudioClip> m_clipImpactWood;
    AssetHandle<AudioClip> m_clipJump;
    AssetHandle<AudioClip> m_clipPickup;
    AssetHandle<AudioClip> m_clipShoot;

    Entity m_playerEntity = NullEntity;
    Entity m_kinematicPlatform = NullEntity;
    Entity m_triggerEntity = NullEntity;
    Entity m_grabbedEntity = NullEntity;
    Vec3 m_playerSpawnPos{0.0f, 1.2f, 6.0f};

    std::vector<SpawnRecord> m_crateProps;
    std::vector<SpawnRecord> m_metalProps;
    std::deque<Entity> m_projectiles;
    std::unordered_map<uint32_t, float> m_impactCooldowns;

    float m_elapsedSimTime = 0.0f;
    uint32_t m_triggerScore = 0;
    size_t m_lastContactCount = 0;
};

} // namespace

int main(int argc, char** argv) {
    AppConfig cfg;
    bool showHelp = false;
    std::string parseError;
    if (!ParseCommandLine(argc, argv, cfg, showHelp, parseError)) {
        std::cerr << "Argument error: " << parseError << "\n";
        PrintCommandLineUsage(argc > 0 ? argv[0] : "tungsten-sandbox");
        return 1;
    }
    if (showHelp) {
        PrintCommandLineUsage(argc > 0 ? argv[0] : "tungsten-sandbox");
        return 0;
    }

    TungstenSandboxApp app;
    if (!app.Initialize(cfg)) {
        return 1;
    }
    return app.Run();
}
