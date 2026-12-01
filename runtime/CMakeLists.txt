add_executable(runtime
    main.cpp
)

target_link_libraries(runtime PRIVATE
    tungsten-core
)
