#!/usr/bin/env bash
set -euo pipefail

export CCACHE_DISABLE=1

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
FILAMENT_SRC="${ROOT_DIR}/third_party/filament"
FILAMENT_BUILD="${FILAMENT_SRC}/out/cmake-release"
FILAMENT_SDK="${ROOT_DIR}/third_party/filament-sdk"

if [ ! -d "${FILAMENT_SRC}" ]; then
    echo "Error: ${FILAMENT_SRC} does not exist." >&2
    exit 1
fi

rm -rf "${FILAMENT_BUILD}"
mkdir -p "${FILAMENT_BUILD}" "${FILAMENT_SDK}"

cmake -S "${FILAMENT_SRC}" -B "${FILAMENT_BUILD}" -G Ninja \
    -DCMAKE_C_COMPILER=/usr/bin/clang \
    -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
    -DCMAKE_CXX_FLAGS="-include cstdint" \
    -DCMAKE_CXX_FLAGS_RELEASE="-O3 -DNDEBUG -U_LIBCPP_ENABLE_THREAD_SAFETY_ANNOTATIONS" \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="${FILAMENT_SDK}" \
    -DUSE_STATIC_LIBCXX=OFF \
    -DFILAMENT_SKIP_SAMPLES=ON \
    -DFILAMENT_SKIP_SDL2=ON \
    -DFILAMENT_BUILD_TESTING=OFF \
    -DFILAMENT_SUPPORTS_WEBGPU=OFF \
    -DFILAMENT_SUPPORTS_VULKAN=ON \
    -DFILAMENT_SUPPORTS_OPENGL=ON \
    -DFILAMENT_SUPPORTS_WAYLAND=ON \
    -DFILAMENT_SUPPORTS_XLIB=ON \
    -DFILAMENT_SUPPORTS_XCB=ON

JOBS="$(nproc)"
cmake --build "${FILAMENT_BUILD}" -j "${JOBS}"
cmake --install "${FILAMENT_BUILD}"

# Ensure filagui and imgui (not installed by upstream Filament install rules) are packaged into the SDK
mkdir -p "${FILAMENT_SDK}/lib/x86_64" \
         "${FILAMENT_SDK}/include/filagui" \
         "${FILAMENT_SDK}/include/imgui"

cp -f "${FILAMENT_BUILD}/libs/filagui/libfilagui.a" "${FILAMENT_SDK}/lib/x86_64/"
cp -f "${FILAMENT_BUILD}/third_party/imgui/tnt/libimgui.a" "${FILAMENT_SDK}/lib/x86_64/"
cp -r "${FILAMENT_SRC}/libs/filagui/include/filagui/." "${FILAMENT_SDK}/include/filagui/"
cp -f "${FILAMENT_SRC}/third_party/imgui/"*.h "${FILAMENT_SDK}/include/imgui/"
cp -f "${FILAMENT_SRC}/third_party/imgui/"*.h "${FILAMENT_SDK}/include/"
mkdir -p "${FILAMENT_SDK}/include/bluevk"
cp -r "${FILAMENT_SRC}/libs/bluevk/include/bluevk/." "${FILAMENT_SDK}/include/bluevk/"

# Copy auxiliary static libraries required by gltfio / filament if not already installed
for extra_lib in \
    "${FILAMENT_BUILD}/third_party/cgltf/tnt/libcgltf.a" \
    "${FILAMENT_BUILD}/third_party/robin-map/tnt/libtsl.a" \
    "${FILAMENT_BUILD}/third_party/uberzlib/libuberzlib.a" \
    "${FILAMENT_BUILD}/libs/uberz/libuberz.a"; do
    if [ -f "${extra_lib}" ]; then
        cp -f "${extra_lib}" "${FILAMENT_SDK}/lib/x86_64/"
    fi
done

echo "Filament SDK installed to ${FILAMENT_SDK}"
