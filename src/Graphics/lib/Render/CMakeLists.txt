project(lib-graphics-render)

# The shaders, embedded in the library: written into shader_files.inc, for src/Shader.cpp, again
# when one of them changes
set(shaders
    bloom_down.frag
    bloom_prefilter.frag
    bloom_up.frag
    deposit.frag
    deposit.vert
    disc.frag
    grid.frag
    grid.vert
    histogram.frag
    histogram.vert
    histogram_window.glsl
    line.frag
    line.vert
    reduce.frag
    segment.frag
    segment.geom
    tone.glsl
    tonemap.frag
    trail.frag
    white.frag)
list(TRANSFORM shaders PREPEND ${CMAKE_CURRENT_LIST_DIR}/shaders/)
set(shader_files ${CMAKE_CURRENT_BINARY_DIR}/shader_files.inc)
add_custom_command(OUTPUT ${shader_files}
    COMMAND ${CMAKE_COMMAND} "-DSHADERS=${shaders}" -DOUTPUT=${shader_files}
        -P ${CMAKE_CURRENT_LIST_DIR}/embed_shaders.cmake
    DEPENDS ${shaders} ${CMAKE_CURRENT_LIST_DIR}/embed_shaders.cmake
    VERBATIM)

# Add library
add_library(${PROJECT_NAME}
    ${CMAKE_CURRENT_LIST_DIR}/src/BloomPass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BodyRadius.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/BodyVertices.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Colors.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Disc.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/DiscPass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ExposurePass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/FloatTarget.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Grid.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/HdrRenderer.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Lighting.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/LightShader.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/LinePass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/PhosphorPass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/RenderGroups.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Shader.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Shadow.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/TonemapPass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/ToneMath.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/WorldTrailPass.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/WorldTrails.cpp
    ${shader_files})
target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})

# Link libraries & Set include paths
target_link_libraries(${PROJECT_NAME} PUBLIC lib-body lib-config sfml-graphics)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-camera)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics-named-bodies)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-constants)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-logger)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-stopwatch)
