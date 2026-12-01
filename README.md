# Tungsten

A lightweight, modern 3D game engine and editor built in C++20 around **Google Filament**, **SDL3**, **EnTT**, **Jolt Physics**, and **miniaudio**.

See [PLAN.md](PLAN.md) for the full architecture and phased roadmap.

## Features & Stack

| Subsystem | Library |
| :--- | :--- |
| **Rendering** | Google Filament (Vulkan & OpenGL backends, PBR, IBL, `gltfio`) |
| **Windowing & Input** | SDL3 |
| **ECS** | EnTT |
| **Physics** | Jolt Physics (`v5.3.0`) |
| **Audio** | miniaudio |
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

## Project Layout

```text
tungsten/
├── assets/     # Materials (.mat), IBLs, glTF models, audio, and scenes
├── cmake/      # Toolchain, Filament discovery, dependencies, material compilation
├── editor/     # editor target (ImGui docking layout, panels, gizmos, play/edit session)
├── engine/     # tungsten-core static library (core, platform, ecs, render, physics, audio)
├── runtime/    # runtime target (standalone engine runtime, no editor/GUI dependencies)
├── scripts/    # Helper scripts (e.g. build_filament.sh)
├── tests/      # CTest unit and headless integration tests
└── tools/      # Asset generation utilities
```
