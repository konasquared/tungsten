add_library(tungsten-editor-lib STATIC
    EditorCamera.cpp
    EditorDockLayout.cpp
    EditorPanels.cpp
    EditorSession.cpp
    ImGuiLayer.cpp
    TransformGizmo.cpp
)

target_include_directories(tungsten-editor-lib PUBLIC
    "${CMAKE_SOURCE_DIR}"
)

target_link_libraries(tungsten-editor-lib PUBLIC
    tungsten-core
    Filament::ImGui
)

add_executable(editor
    main.cpp
)

target_link_libraries(editor PRIVATE
    tungsten-editor-lib
)
