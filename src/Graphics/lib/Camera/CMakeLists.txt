project(lib-graphics-camera)

# Add library
add_library(${PROJECT_NAME}
    ${CMAKE_CURRENT_LIST_DIR}/src/Projection.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Camera.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Motion.cpp)
target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
# The camera's sums are exact as written: its target's rounding kept apart (TwoSum), and its eye's
# offset a product rounded before it is added, the same wherever it is taken. A fused multiply-add
# adds the product unrounded: with -march=native, the eye of a camera whose target was 1e54 m away
# came out 1e38 m off.
target_compile_options(${PROJECT_NAME} PRIVATE -ffp-contract=off)

# Link libraries & Set include paths
target_link_libraries(${PROJECT_NAME} PUBLIC sfml-system)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-constants)
