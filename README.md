# Tungsten

A lightweight, modern 3D game engine and editor built in C++20 around **Google Filament**, **SDL3**, **EnTT**, **Jolt Physics**, **miniaudio**, and **Luau**.

See [PLAN.md](PLAN.md) for the full architecture and phased roadmap.

## Features & Stack

| Subsystem | Library |
| :--- | :--- |
| **Rendering** | Google Filament (Vulkan & OpenGL backends, PBR, IBL, `gltfio`) |
| **Windowing & Input** | SDL3 |
| **ECS** | EnTT |
| **Physics** | Jolt Physics (`v5.3.0`) |
| **Audio** | miniaudio |
| **Scripting** | Luau (`0.736`) |
| **Animation** | Filament `gltfio::Animator` |
| **Editor UI** | Dear ImGui (via Filament `filagui`) |
| **Serialization** | `nlohmann/json` |

## Prerequisites (Linux)

- **Clang** (C++20)
- **CMake** >= 3.24 and **Ninja**
- **Git**
- System development headers for **Vulkan**, **OpenGL/EGL**, **Wayland**, **X11**, and **ALSA/PipeWire**
- `nlohmann_json` (optional system package; falls back to `third_party/nlohmann_json` if vendored)

## Getting Started

### 1. Fetch Third-Party Dependencies

Third-party libraries are kept under `third_party/` (gitignored):

```bash
mkdir -p third_party
git clone --depth 1 https://github.com/google/filament.git third_party/filament
git clone --depth 1 --branch release-3.2.x https://github.com/libsdl-org/SDL.git third_party/SDL
git clone --depth 1 --branch v5.3.0 https://github.com/jrouwe/JoltPhysics.git third_party/JoltPhysics
git clone --depth 1 https://github.com/skypjack/entt.git third_party/entt
git clone --depth 1 https://github.com/mackron/miniaudio.git third_party/miniaudio
git clone --depth 1 --branch v3.12.0 https://github.com/nlohmann/json.git third_party/nlohmann_json
git clone --depth 1 --branch 0.736 https://github.com/luau-lang/luau.git third_party/luau
```

### 2. Build the Filament SDK

Compile and install Filament (including `matc`, `cmgen`, `filagui`, and `imgui`) into `third_party/filament-sdk/`:

```bash
./scripts/build_filament.sh
```

> **Note:** This builds Filament from source in Release mode and may take several minutes on the first run.

### 3. Configure and Build Tungsten

```bash
cmake -S . -B build -G Ninja \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo

# Build just the editor or runtime
cmake --build build --target editor
cmake --build build --target runtime

# Or build everything (editor, runtime, and tests)
cmake --build build
```

### 4. Run

Run the editor or standalone runtime from the repository root:

```bash
./build/editor/editor
./build/runtime/runtime
```

You can also open a specific scene file on startup:

```bash
./build/editor/editor --scene assets/scenes/<scene>.json
./build/runtime/runtime --scene assets/scenes/<scene>.json
```

To run the unit and headless integration tests:

```bash
ctest --test-dir build --output-on-failure
```

## Beacon Run

```bash
./build/runtime/runtime --scene res://scenes/playertest.scene.json
./build/editor/editor --scene res://scenes/playertest.scene.json
```

In the editor, press **F5** to play. Use **WASD** to run, **Shift** to sprint, and **Space** to jump. Collect all three beacons by running up to them. Edit and save `assets/scripts/beacon_run.luau` during Play to reload the gameplay script.

### Scripting and animation

Add **Script** to an entity in the Inspector, then enter a VFS path or drag a `.luau` file from the Asset Browser onto the path field. A script returns a table with optional `start(self)`, `update(self, dt)`, and `fixedUpdate(self, dt)` functions. The engine passes the entity ID and delta time in seconds. Use `update` for input edges and `fixedUpdate` for per-tick forces. Engine mutations belong in these functions.

Each entity gets its own script state. A successful reload runs the new script's `start` before its next update. Compile and module initialization errors appear in the Console and preserve the running script. Stopping Play restores the scene and clears script state.

| Library | Bindings |
| :--- | :--- |
| `World` | Find, create, destroy, name and parent entities. Get and set transforms and change mesh visibility. |
| `Input` | Query axes and actions by name. Use `Input.cameraMove(forward, right)` for a camera-relative direction. |
| `Physics` | Use `addForce(entity, vector)`, `addImpulse(entity, vector)`, or `raycast(origin, direction, distance, ignoreEntity?, hitTriggers?)`. A raycast returns a hit table or `nil`. The library also exposes character movement, jumping, and grounding. |
| `Audio` | Play or stop an entity's audio source, or play one-shots with `play2D(path, volume?)` and `play3D(path, position, volume?)`. |
| `Animation` | Use `play(entity, clip, blendSeconds?, loop?, speed?, restart?)` and `stop(entity)`. |

Use Luau's `vector.create(x, y, z)` for 3D arguments. Add **Animation** to a glTF entity to choose its initial clip, looping, speed, and cross-fade duration. The clip can be a name or a zero-based selector such as `#0`. A scene in Edit mode shows the selected clip's first pose, and Play advances the animation.

## Project Layout

```text
tungsten/
├── assets/     # Materials (.mat), IBLs, glTF models, audio, and scenes
├── cmake/      # Toolchain, Filament discovery, dependencies, material compilation
├── editor/     # editor target (ImGui docking layout, panels, gizmos, play/edit session)
├── engine/     # tungsten-core static library (core, platform, ecs, render, physics, audio, scripting)
├── runtime/    # runtime target (standalone engine runtime, no editor/GUI dependencies)
├── scripts/    # Helper scripts (e.g. build_filament.sh)
├── tests/      # CTest unit and headless integration tests
└── tools/      # Asset generation utilities
```
