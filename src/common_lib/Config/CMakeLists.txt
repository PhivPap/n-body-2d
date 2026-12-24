project(lib-config)

# Add library
add_library(${PROJECT_NAME}
    ${CMAKE_CURRENT_LIST_DIR}/src/BodyData.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Config.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ConfigKeys.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Realism.cpp)
target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)

# Link libraries & Set include paths
target_link_libraries(${PROJECT_NAME} PUBLIC sfml-system sfml-graphics)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-body)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-logger)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-stopwatch)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-constants)
target_link_libraries(${PROJECT_NAME} PRIVATE nlohmann_json::nlohmann_json)
