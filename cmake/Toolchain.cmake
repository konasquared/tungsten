# Toolchain & standard library configuration for Tungsten Engine

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TUNGSTEN_USE_LIBCXX "Use LLVM libc++ instead of GNU libstdc++" OFF)

if(TUNGSTEN_USE_LIBCXX)
    include(CheckCXXSourceCompiles)
    include(CMakePushCheckState)
    cmake_push_check_state()
    set(CMAKE_REQUIRED_FLAGS "-stdlib=libc++")
    check_cxx_source_compiles("
        #include <vector>
        int main() { std::vector<int> v{1, 2}; return v[0] - 1; }
    " TUNGSTEN_HAS_LIBCXX)
    cmake_pop_check_state()

    if(TUNGSTEN_HAS_LIBCXX)
        add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-stdlib=libc++>)
        add_link_options(-stdlib=libc++ -lc++ -lc++abi)
        message(STATUS "Tungsten: using Clang + libc++")
    else()
        message(FATAL_ERROR "TUNGSTEN_USE_LIBCXX=ON requested, but libc++ headers/libraries were not found.")
    endif()
else()
    message(STATUS "Tungsten: using ${CMAKE_CXX_COMPILER_ID} with system C++ standard library (libstdc++)")
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options(
        $<$<COMPILE_LANGUAGE:CXX>:-Wall>
        $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
        $<$<COMPILE_LANGUAGE:CXX>:-Wno-unused-parameter>
    )
endif()
