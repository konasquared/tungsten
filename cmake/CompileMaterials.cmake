# Compiles Filament .mat material definitions to .filamat blobs via matc

function(tungsten_compile_material INPUT_MAT OUTPUT_FILAMAT)
    if(NOT FILAMENT_MATC_EXECUTABLE)
        message(FATAL_ERROR "FILAMENT_MATC_EXECUTABLE is not set. Cannot compile ${INPUT_MAT}.")
    endif()

    get_filename_component(OUTPUT_DIR "${OUTPUT_FILAMAT}" DIRECTORY)

    add_custom_command(
        OUTPUT "${OUTPUT_FILAMAT}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${OUTPUT_DIR}"
        COMMAND "${FILAMENT_MATC_EXECUTABLE}"
            --api vulkan
            --api opengl
            --platform desktop
            -o "${OUTPUT_FILAMAT}"
            "${INPUT_MAT}"
        DEPENDS "${INPUT_MAT}" "${FILAMENT_MATC_EXECUTABLE}"
        COMMENT "Compiling Filament material ${INPUT_MAT} -> ${OUTPUT_FILAMAT}"
        VERBATIM
    )
endfunction()
