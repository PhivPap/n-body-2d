project(lib-graphics-render)

# Add library
add_library(${PROJECT_NAME}
    ${CMAKE_CURRENT_LIST_DIR}/src/BodyRadius.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Colors.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Disc.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ToneMath.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/RenderGroups.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FloatTarget.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HdrRenderer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Lighting.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Shadow.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Grid.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/WorldTrails.cpp)
target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)

# Link libraries & Set include paths
target_link_libraries(${PROJECT_NAME} PUBLIC lib-body lib-config sfml-graphics)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-camera)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-named-bodies)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-constants)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-logger)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-stopwatch)
