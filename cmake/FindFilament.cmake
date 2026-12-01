# Locates pre-built Filament SDK under third_party/filament-sdk (or FILAMENT_SDK_DIR)

if(NOT DEFINED FILAMENT_SDK_DIR)
    set(FILAMENT_SDK_DIR "${CMAKE_SOURCE_DIR}/third_party/filament-sdk" CACHE PATH "Path to Filament SDK installation")
endif()

if(NOT EXISTS "${FILAMENT_SDK_DIR}/include/filament/Engine.h")
    message(FATAL_ERROR "Filament SDK not found at '${FILAMENT_SDK_DIR}'. Run scripts/build_filament.sh first.")
endif()

set(FILAMENT_INCLUDE_DIRS
    "${FILAMENT_SDK_DIR}/include"
)
if(NOT EXISTS "${FILAMENT_SDK_DIR}/include/bluevk/BlueVK.h" AND
   EXISTS "${CMAKE_SOURCE_DIR}/third_party/filament/libs/bluevk/include")
    list(APPEND FILAMENT_INCLUDE_DIRS "${CMAKE_SOURCE_DIR}/third_party/filament/libs/bluevk/include")
endif()

find_program(FILAMENT_MATC_EXECUTABLE
    NAMES matc
    PATHS "${FILAMENT_SDK_DIR}/bin"
    NO_DEFAULT_PATH
)
find_program(FILAMENT_CMGEN_EXECUTABLE
    NAMES cmgen
    PATHS "${FILAMENT_SDK_DIR}/bin"
    NO_DEFAULT_PATH
)

set(FILAMENT_LIB_DIR "${FILAMENT_SDK_DIR}/lib/x86_64")
if(NOT EXISTS "${FILAMENT_LIB_DIR}")
    set(FILAMENT_LIB_DIR "${FILAMENT_SDK_DIR}/lib")
endif()

set(_filament_lib_names
    filament
    backend
    bluevk
    bluegl
    filabridge
    filaflat
    filamat
    shaders
    smol-v
    gltfio
    gltfio_core
    uberarchive
    uberzlib
    basis_transcoder
    dracodec
    meshoptimizer
    stb
    ktxreader
    image
    imageio-lite
    geometry
    mikktspace
    ibl
    ibl-lite
    camutils
    utils
    matp
    matdbg
    civetweb
    perfetto
    zstd
    abseil
)

set(_filament_resolved_libs "")
foreach(_lib_name IN LISTS _filament_lib_names)
    set(_candidate "${FILAMENT_LIB_DIR}/lib${_lib_name}.a")
    if(EXISTS "${_candidate}")
        list(APPEND _filament_resolved_libs "${_candidate}")
    endif()
endforeach()

if(NOT TARGET Filament::Filament)
    add_library(Filament::Filament INTERFACE IMPORTED)
    set_target_properties(Filament::Filament PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${FILAMENT_INCLUDE_DIRS}"
        INTERFACE_LINK_LIBRARIES "-Wl,--start-group;${_filament_resolved_libs};-Wl,--end-group;dl;pthread;m;z"
    )
endif()

set(_filament_imgui_libs "")
foreach(_lib_name IN ITEMS filagui imgui)
    set(_candidate "${FILAMENT_LIB_DIR}/lib${_lib_name}.a")
    if(EXISTS "${_candidate}")
        list(APPEND _filament_imgui_libs "${_candidate}")
    endif()
endforeach()

if(NOT TARGET Filament::ImGui)
    add_library(Filament::ImGui INTERFACE IMPORTED)
    set_target_properties(Filament::ImGui PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${FILAMENT_SDK_DIR}/include/imgui"
        INTERFACE_LINK_LIBRARIES "${_filament_imgui_libs};Filament::Filament"
    )
endif()

set(Filament_FOUND TRUE)
message(STATUS "Found Filament SDK: ${FILAMENT_SDK_DIR} (matc=${FILAMENT_MATC_EXECUTABLE})")
