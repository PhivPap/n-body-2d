project(lib-session)

# Add library
add_library(${PROJECT_NAME} ${CMAKE_CURRENT_LIST_DIR}/src/Session.cpp)
target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)

# Link libraries & Set include paths
target_link_libraries(${PROJECT_NAME} PUBLIC lib-config)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-body)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-hub)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-simulation)
target_link_libraries(${PROJECT_NAME} PUBLIC lib-graphics)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-input-output)
target_link_libraries(${PROJECT_NAME} PRIVATE lib-logger)
