add_library(tungsten-editor-lib STATIC
    EditorCamera.cpp
    EditorDockLayout.cpp
    EditorPanels.cpp
    EditorSession.cpp
    TransformGizmo.cpp
)

target_include_directories(tungsten-editor-lib PUBLIC
    "${CMAKE_SOURCE_DIR}"
)

target_link_libraries(tungsten-editor-lib PUBLIC
    tungsten-core
)

add_executable(tungsten-editor
    main.cpp
)

target_link_libraries(tungsten-editor PRIVATE
    tungsten-editor-lib
)
