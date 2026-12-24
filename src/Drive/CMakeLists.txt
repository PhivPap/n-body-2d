project(lib-drive)

# Add library
add_library(${PROJECT_NAME}
    ${CMAKE_CURRENT_LIST_DIR}/src/App.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/KeyNames.cpp
    ${CMAKE_CURRENT_LIST_DIR}/src/Script.cpp)
target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)

# Link libraries & Set include paths
target_link_libraries(${PROJECT_NAME} PUBLIC lib-session)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-controller)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-ui)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-hub)
target_link_libraries(${PROJECT_NAME} PUBLIC nlohmann_json::nlohmann_json)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-stopwatch)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-graphics-text)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-constants)

# n-body-drive, next to n-body, linked like it
add_executable(n-body-drive ${CMAKE_CURRENT_LIST_DIR}/src/main.cpp)
set_target_properties(n-body-drive PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
target_link_options(n-body-drive PRIVATE $<$<CXX_COMPILER_ID:GNU>:-mdaz-ftz>)
target_link_libraries(n-body-drive PRIVATE lib-drive lib-logger argparse)
copy_assets(n-body-drive)
