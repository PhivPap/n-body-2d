project(lib-graphics-camera-rig)

# Add library
add_library(${PROJECT_NAME} ${CMAKE_CURRENT_LIST_DIR}/src/CameraRig.cpp)
target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)

# Link libraries & Set include paths
target_link_libraries(${PROJECT_NAME} PUBLIC lib-body lib-config sfml-system)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-action-log)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-camera)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-orbit)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-constants)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-logger)
