cmake_minimum_required(VERSION 3.24)

project(tungsten VERSION 0.3.0 LANGUAGES C CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

include(Toolchain)
include(FindFilament)
include(Dependencies)
include(CompileMaterials)

set(TUNGSTEN_COMPILED_MATERIALS_DIR "${CMAKE_BINARY_DIR}/generated/materials")
set(TUNGSTEN_PBR_FILAMAT "${TUNGSTEN_COMPILED_MATERIALS_DIR}/standard_pbr.filamat")
set(TUNGSTEN_DEBUG_LINE_FILAMAT "${TUNGSTEN_COMPILED_MATERIALS_DIR}/debug_line.filamat")

tungsten_compile_material(
    "${CMAKE_SOURCE_DIR}/assets/materials/standard_pbr.mat"
    "${TUNGSTEN_PBR_FILAMAT}"
)
tungsten_compile_material(
    "${CMAKE_SOURCE_DIR}/assets/materials/debug_line.mat"
    "${TUNGSTEN_DEBUG_LINE_FILAMAT}"
)

add_custom_target(tungsten_materials ALL
    DEPENDS
        "${TUNGSTEN_PBR_FILAMAT}"
        "${TUNGSTEN_DEBUG_LINE_FILAMAT}"
)

add_subdirectory(engine)
add_subdirectory(runtime)
add_subdirectory(editor)

enable_testing()
add_subdirectory(tests)
