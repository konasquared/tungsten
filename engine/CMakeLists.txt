add_library(tungsten-core STATIC
    audio/AudioEngine.cpp
    audio/MiniaudioImpl.cpp
    core/Application.cpp
    core/HotReloader.cpp
    core/Log.cpp
    core/ProjectManifest.cpp
    core/Time.cpp
    core/Vfs.cpp
    ecs/SceneSerializer.cpp
    ecs/TransformSystem.cpp
    ecs/World.cpp
    physics/PhysicsDebugRenderer.cpp
    physics/PhysicsWorld.cpp
    platform/Input.cpp
    platform/Window.cpp
    render/CameraController.cpp
    render/AnimationPlayer.cpp
    render/DebugDraw.cpp
    render/EnvironmentSystem.cpp
    render/GltfLoader.cpp
    render/MaterialManager.cpp
    render/MeshManager.cpp
    render/RenderContext.cpp
    render/RenderSystem.cpp
    render/SdlVulkanPlatform.cpp
    scripting/ScriptBindings.cpp
    scripting/ScriptSystem.cpp
)

add_dependencies(tungsten-core tungsten_materials)

set_source_files_properties(render/SdlVulkanPlatform.cpp PROPERTIES
    COMPILE_OPTIONS "-fno-rtti"
)

target_include_directories(tungsten-core PUBLIC
    "${CMAKE_SOURCE_DIR}"
)

target_compile_definitions(tungsten-core PUBLIC
    JPH_DEBUG_RENDERER
    TUNGSTEN_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    TUNGSTEN_COMPILED_MATERIALS_DIR="${TUNGSTEN_COMPILED_MATERIALS_DIR}"
)

target_link_libraries(tungsten-core PUBLIC
    Filament::Filament
    EnTT::EnTT
    SDL3::SDL3-static
    Jolt
    miniaudio
)

target_link_libraries(tungsten-core PRIVATE
    nlohmann_json::nlohmann_json
    Luau.Compiler
    Luau.VM
)
