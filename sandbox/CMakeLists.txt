add_executable(tungsten-sandbox
    main.cpp
)

target_link_libraries(tungsten-sandbox PRIVATE
    tungsten-core
)
