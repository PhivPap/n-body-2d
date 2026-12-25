project(lib-graphics)

set(LOCAL_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/lib")

# Add local lib directories
add_subdirectory(${LOCAL_LIB_DIR}/Text)
add_subdirectory(${LOCAL_LIB_DIR}/Options)
add_subdirectory(${LOCAL_LIB_DIR}/Camera)
add_subdirectory(${LOCAL_LIB_DIR}/CameraRig)
add_subdirectory(${LOCAL_LIB_DIR}/Panel)
add_subdirectory(${LOCAL_LIB_DIR}/Selector)
add_subdirectory(${LOCAL_LIB_DIR}/ActionLog)
add_subdirectory(${LOCAL_LIB_DIR}/NamedBodies)
add_subdirectory(${LOCAL_LIB_DIR}/Orbit)
add_subdirectory(${LOCAL_LIB_DIR}/Render)
add_subdirectory(${LOCAL_LIB_DIR}/Finder)

# Add library
add_library(${PROJECT_NAME}
    ${CMAKE_CURRENT_LIST_DIR}/src/Action.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Graphics.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Marks.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Orbits.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Panels.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Picker.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Scene.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Sunlight.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Trails.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/VelocityColors.cpp)
target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)

# Link libraries & Set include paths
target_link_libraries(${PROJECT_NAME} PUBLIC lib-config)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-body)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-stopwatch)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-constants)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-rlcaller)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-options)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-camera)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-camera-rig)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-buffered-mean-calculator)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-panel)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-selector)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-action-log)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-named-bodies)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-orbit)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-render)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-finder)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-graphics-text)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-ui)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-logger)
