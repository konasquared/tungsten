# Tungsten — Engine Plan

A lightweight, modern 3D game engine built around **Google Filament**, gluing together focused, battle-tested C++ libraries rather than reinventing core subsystems.

---

## 1. Technology Stack

| Subsystem | Choice | Notes |
| :--- | :--- | :--- |
| **Rendering** | Google Filament | PBR, IBL, shadows, post-processing, Vulkan/OpenGL/Metal/WebGPU backends, `gltfio` (glTF 2.0 + skinning), `filamat` (dev hot-reload), `matc` (release precompiled materials). |
| **Windowing & Input** | SDL3 | Window creation, raw keyboard/mouse/gamepad input, native surface handles for Filament's `SwapChain`. |
| **ECS** | EnTT | Header-only C++ ECS; single source of truth for gameplay state and clean bridge to Luau scripts. |
| **Physics** | Jolt Physics | Modern C++, MIT, multi-threaded, built-in character controller, right-handed Y-up (matches Filament). |
| **Audio** | miniaudio | Single-header, zero external dependencies, 3D spatial audio and mixing. |
| **Scripting** | Luau | Fast, lightweight, gradual typing, sandboxed, easy hot-reload. |
| **Editor UI** | Dear ImGui + ImGuizmo | Rendered via Filament's built-in `filagui` library. |
| **Networking** | ENet / GameNetworkingSockets | Deferred to Phase 5; client/server transport layer. |
| **Build & Toolchain** | CMake + Ninja + Clang (`libc++`) | Linux-first; matches official prebuilt Filament Linux binaries to avoid `libstdc++`/`libc++` ABI mismatches. |

---

## 2. Core Architecture

```text
                    ┌─────────────────────────┐
                    │   ECS World (EnTT)      │  <-- Single source of truth
                    │  Transform, Mesh, Body, │
                    │  Light, Audio, Script   │
                    └────┬────────┬───────┬───┘
                         │        │       │
        Fixed Step (60Hz)│        │       │ Variable Step (Render)
                         ▼        │       ▼
                 ┌──────────────┐ │ ┌───────────────────┐
                 │ Jolt Physics │ │ │ Filament Managers │
                 │  (Bodies)    │ │ │ (Transform, Mesh, │
                 └──────────────┘ │ │  Light, Camera)   │
                                  ▼ └───────────────────┘
                          ┌───────────────┐
                          │ Luau / Audio  │
                          │ / Networking  │
                          └───────────────┘
```

### Architectural Principles
1. **ECS owns gameplay state**: Filament entities/components and Jolt body IDs are synchronized mirrors referenced via handle components in EnTT.
2. **Fixed-timestep simulation + interpolated rendering**: Jolt ticks at a fixed rate (e.g., 60Hz) using an accumulator; Filament renders at display refresh rate with interpolated transforms.
3. **Single-threaded Filament API**: All Filament calls run on the main thread (Filament drives its own internal backend thread); Jolt runs multi-threaded on worker threads.
4. **Asset handle system**: Reference-counted handles for meshes, materials, textures, audio clips, and scripts so assets can be hot-reloaded without dangling pointers.
5. **Dev vs. Release materials**: Compile `.mat` shaders at runtime via `filamat` during development for fast iteration; precompile `.filamat` blobs via `matc` for release builds.

---

## 3. Proposed Repository Layout

```text
tungsten/
├── CMakeLists.txt
├── cmake/                  # Prebuilt Filament fetch/find helpers, Clang/libc++ setup
├── engine/                 # tungsten-core static library
│   ├── core/               # App loop, timing, logging, asset handles
│   ├── platform/           # SDL3 windowing & input mapping
│   ├── ecs/                # EnTT world, components, transform hierarchy, serialization
│   ├── render/             # Filament wrapper, gltfio loader, IBL, cameras
│   ├── physics/            # Jolt world, rigid bodies, colliders, character controller
│   ├── audio/              # miniaudio engine, 2D/3D audio sources & listener
│   ├── scripting/          # Luau VM, C++ bindings, hot-reload
│   └── net/                # Transport & entity replication (Phase 5)
├── editor/                 # tungsten-editor (ImGui + ImGuizmo shell)
├── sandbox/                # Testbed app / demos
└── assets/                 # Default materials, IBLs, test glTF models, scripts
```

---

## 4. Phased Roadmap

Each phase targets a runnable milestone to validate the architecture early.

### Phase 0: Bootstrap & Hello Filament
- Configure CMake + Ninja + Clang (`libc++`) and pull/link prebuilt Filament SDK + SDL3.
- Create `tungsten-core` and `sandbox` targets.
- Wire SDL3 native window handle into Filament `Engine`, `SwapChain`, `Renderer`, `View`, and `Scene`.
- Integrate `filagui` (Dear ImGui) for a basic debug/FPS overlay.
- **Milestone:** Lit PBR mesh spinning in an SDL3 window with an ImGui stats overlay.

### Phase 1: ECS, Scene Graph & glTF Rendering
- Integrate EnTT with a hierarchical `Transform` component (parent/child propagation) synced to Filament's `TransformManager`.
- Build an asset manager wrapping `gltfio` to load `.glb`/`.gltf` assets into ECS entities.
- Set up IBL environment maps, skybox, dynamic lights, and shadows.
- Add an action/axis input layer over SDL3 and fly/orbit cameras.
- **Milestone:** Load a complex glTF scene with dynamic lighting, shadows, and camera controls.

### Phase 2: Physics, Audio & Playable Slice
- Integrate Jolt Physics: `RigidBody`, `Collider`, `CharacterController` components, collision events, raycasts, and debug wireframe rendering.
- Integrate `miniaudio`: `AudioSource` (2D/3D spatial) and `AudioListener` components.
- Implement fixed-timestep physics loop with render transform interpolation.
- **Milestone:** Playable 3D physics playground (movable character, stackable rigid bodies, spatial audio).

### Phase 3: Serialization, Hot-Reload & In-Engine Editor
- Add scene serialization (JSON/YAML) for entity hierarchies and component data.
- Build `tungsten-editor` with ImGui docking + `ImGuizmo`:
  - Scene viewport (rendered to a Filament offscreen texture or sub-view)
  - Scene hierarchy & component inspector
  - Asset browser
  - Play / Pause / Stop simulation mode (world snapshot & restore)
- Support material & asset hot-reloading via `filamat`.
- **Milestone:** Create, edit, save, and play-test a scene entirely inside the Tungsten Editor.

### Phase 4: Luau Scripting & Animation
- Embed the Luau VM and expose clean bindings for ECS entities/components, Input, Physics (forces/raycasts), and Audio.
- Add script hot-reloading without restarting the editor.
- Wrap `gltfio::Animator` for skeletal animation playback and blending.
- **Milestone:** Mini-game whose gameplay logic is written entirely in Luau scripts.

### Phase 5: Networking & Distribution
- Add client/server networking (ENet or GameNetworkingSockets).
- Implement entity replication, snapshot interpolation, and client-side prediction / reconciliation.
- Build a standalone runtime export pipeline (strip editor, precompile `.filamat` shaders, package assets).
- **Milestone:** Two clients interacting in the same physics scene over localhost/LAN.
