project(tests)

# Every test executable returns non-zero if one of its checks failed
add_executable(test-config ${CMAKE_CURRENT_LIST_DIR}/ConfigTest.cpp)
target_link_libraries(test-config PRIVATE lib-config lib-body lib-logger
        nlohmann_json::nlohmann_json)
add_test(NAME config COMMAND test-config)

add_executable(test-input-output ${CMAKE_CURRENT_LIST_DIR}/InputOutputTest.cpp)
target_link_libraries(test-input-output PRIVATE lib-input-output lib-logger)
add_test(NAME input-output COMMAND test-input-output)

# test-orbit [solar-system.csv solar-system.json]: orbital elements, attractors and orbit
# tracing, and with the committed Solar System the elements the generator gave it, also to the
# equators of its config's poles
add_executable(test-orbit ${CMAKE_CURRENT_LIST_DIR}/OrbitTest.cpp)
target_link_libraries(test-orbit PRIVATE lib-graphics-orbit lib-graphics-named-bodies
        lib-input-output lib-config lib-constants lib-logger)
add_test(NAME kepler COMMAND test-orbit ${CMAKE_SOURCE_DIR}/scenarios/solar-system.csv
        ${CMAKE_SOURCE_DIR}/scenarios/solar-system.json)

# test-camera: projections from the world to the window, and the orbit camera
add_executable(test-camera ${CMAKE_CURRENT_LIST_DIR}/CameraTest.cpp)
target_link_libraries(test-camera PRIVATE lib-graphics-camera lib-constants lib-logger)
add_test(NAME camera COMMAND test-camera)

# test-render: colours, render groups and the tone curve's math
add_executable(test-render ${CMAKE_CURRENT_LIST_DIR}/RenderTest.cpp)
target_link_libraries(test-render PRIVATE lib-graphics-render lib-graphics-named-bodies
        lib-constants lib-logger)
add_test(NAME render COMMAND test-render)

# test-renderer-gl: the renderer's passes, read back from float buffers. Skipped (77) without a
# display or float render targets.
add_executable(test-renderer-gl ${CMAKE_CURRENT_LIST_DIR}/RendererGlTest.cpp)
target_link_libraries(test-renderer-gl PRIVATE lib-graphics-render lib-constants lib-logger
        sfml-window)
add_test(NAME renderer-gl COMMAND test-renderer-gl)
set_tests_properties(renderer-gl PROPERTIES SKIP_RETURN_CODE 77)

# test-ui: where the panels go, dates, when the config panel's timestep warns, and the body
# finder's matches
add_executable(test-ui ${CMAKE_CURRENT_LIST_DIR}/UiTest.cpp)
target_link_libraries(test-ui PRIVATE lib-ui lib-graphics-panel lib-graphics-finder lib-logger)
add_test(NAME ui COMMAND test-ui)

# test-hub: the scenario hub's catalogue, and running the generator
add_executable(test-hub ${CMAKE_CURRENT_LIST_DIR}/HubTest.cpp)
target_link_libraries(test-hub PRIVATE lib-hub lib-logger lib-constants)
add_test(NAME hub COMMAND test-hub)

# test-controller: the keys' timestep and a scenario's limit to it, and what the keys do
add_executable(test-controller ${CMAKE_CURRENT_LIST_DIR}/ControllerTest.cpp)
target_link_libraries(test-controller PRIVATE lib-controller lib-constants)
add_test(NAME controller COMMAND test-controller)

add_executable(test-named-bodies ${CMAKE_CURRENT_LIST_DIR}/NamedBodiesTest.cpp)
target_link_libraries(test-named-bodies PRIVATE lib-graphics-named-bodies
        lib-graphics-selector lib-graphics-render lib-graphics-text lib-body lib-constants
        lib-logger)
add_test(NAME named-bodies COMMAND test-named-bodies)

# test-simulation <test> <algorithm> [interval [order]] runs one physics test on one algorithm,
# linked like the simulator (see the top-level CMakeLists.txt), with the extra forces every
# `interval` steps and the integrator of `order` 2 (the leapfrog) or 4
add_executable(test-simulation ${CMAKE_CURRENT_LIST_DIR}/SimulationTest.cpp)
target_link_libraries(test-simulation PRIVATE lib-simulation lib-logger)
target_link_options(test-simulation PRIVATE $<$<CXX_COMPILER_ID:GNU>:-mdaz-ftz>)
add_test(NAME orbit-all-pairs COMMAND test-simulation orbit "All Pairs")
add_test(NAME orbit-barnes-hut COMMAND test-simulation orbit Barnes-Hut)
add_test(NAME agreement-barnes-hut COMMAND test-simulation agreement Barnes-Hut)
add_test(NAME pause-all-pairs COMMAND test-simulation pause "All Pairs")
add_test(NAME pause-barnes-hut COMMAND test-simulation pause Barnes-Hut)
add_test(NAME degenerate-all-pairs COMMAND test-simulation degenerate "All Pairs")
add_test(NAME degenerate-barnes-hut COMMAND test-simulation degenerate Barnes-Hut)
add_test(NAME planar-all-pairs COMMAND test-simulation planar "All Pairs")
add_test(NAME planar-barnes-hut COMMAND test-simulation planar Barnes-Hut)
add_test(NAME accuracy-all-pairs COMMAND test-simulation accuracy "All Pairs")
add_test(NAME accuracy-barnes-hut COMMAND test-simulation accuracy Barnes-Hut)
add_test(NAME moons-all-pairs COMMAND test-simulation moons "All Pairs")
add_test(NAME moons-barnes-hut COMMAND test-simulation moons Barnes-Hut)
add_test(NAME particles-all-pairs COMMAND test-simulation particles "All Pairs")
add_test(NAME particles-barnes-hut COMMAND test-simulation particles Barnes-Hut)
add_test(NAME relativity-all-pairs COMMAND test-simulation relativity "All Pairs")
add_test(NAME relativity-barnes-hut COMMAND test-simulation relativity Barnes-Hut)
add_test(NAME oblateness-all-pairs COMMAND test-simulation oblateness "All Pairs")
add_test(NAME oblateness-barnes-hut COMMAND test-simulation oblateness Barnes-Hut)
add_test(NAME reactions-all-pairs COMMAND test-simulation reactions "All Pairs")
add_test(NAME reactions-barnes-hut COMMAND test-simulation reactions Barnes-Hut)
add_test(NAME realism-all-pairs COMMAND test-simulation realism "All Pairs")
add_test(NAME realism-barnes-hut COMMAND test-simulation realism Barnes-Hut)
add_test(NAME cadence-all-pairs COMMAND test-simulation cadence "All Pairs")
add_test(NAME cadence-barnes-hut COMMAND test-simulation cadence Barnes-Hut)
add_test(NAME pause-every-16-all-pairs COMMAND test-simulation pause "All Pairs" 16)
add_test(NAME pause-every-16-barnes-hut COMMAND test-simulation pause Barnes-Hut 16)
add_test(NAME relativity-every-16-all-pairs COMMAND test-simulation relativity "All Pairs" 16)
add_test(NAME relativity-every-16-barnes-hut COMMAND test-simulation relativity Barnes-Hut 16)
add_test(NAME oblateness-every-16-all-pairs COMMAND test-simulation oblateness "All Pairs" 16)
add_test(NAME oblateness-every-16-barnes-hut COMMAND test-simulation oblateness Barnes-Hut 16)
add_test(NAME integrator-all-pairs COMMAND test-simulation integrator "All Pairs")
add_test(NAME integrator-barnes-hut COMMAND test-simulation integrator Barnes-Hut)
add_test(NAME pause-fourth-order-all-pairs COMMAND test-simulation pause "All Pairs" 1 4)
add_test(NAME pause-fourth-order-barnes-hut COMMAND test-simulation pause Barnes-Hut 1 4)
add_test(NAME pause-every-16-fourth-order-all-pairs COMMAND test-simulation pause "All Pairs" 16 4)
add_test(NAME pause-every-16-fourth-order-barnes-hut
        COMMAND test-simulation pause Barnes-Hut 16 4)
add_test(NAME cadence-fourth-order-all-pairs COMMAND test-simulation cadence "All Pairs" 1 4)
add_test(NAME cadence-fourth-order-barnes-hut COMMAND test-simulation cadence Barnes-Hut 1 4)
add_test(NAME relativity-fourth-order-all-pairs
        COMMAND test-simulation relativity "All Pairs" 1 4)
add_test(NAME relativity-fourth-order-barnes-hut COMMAND test-simulation relativity Barnes-Hut 1 4)
add_test(NAME oblateness-fourth-order-all-pairs
        COMMAND test-simulation oblateness "All Pairs" 1 4)
add_test(NAME oblateness-fourth-order-barnes-hut COMMAND test-simulation oblateness Barnes-Hut 1 4)
# Tiny extra kicks act in full (the GPU's single precision pulls blur the test)
add_test(NAME tiny-kicks-all-pairs COMMAND test-simulation tiny-kicks "All Pairs")
add_test(NAME tiny-kicks-barnes-hut COMMAND test-simulation tiny-kicks Barnes-Hut)
add_test(NAME tiny-kicks-fourth-order-all-pairs
        COMMAND test-simulation tiny-kicks "All Pairs" 1 4)
add_test(NAME tiny-kicks-fourth-order-barnes-hut
        COMMAND test-simulation tiny-kicks Barnes-Hut 1 4)
# Tesseral harmonics, tides and precessing poles are the CPU algorithms' alone
foreach(test tesseral tides precessing-poles)
    add_test(NAME ${test}-all-pairs COMMAND test-simulation ${test} "All Pairs")
    add_test(NAME ${test}-barnes-hut COMMAND test-simulation ${test} Barnes-Hut)
endforeach()
add_test(NAME tesseral-every-16-all-pairs COMMAND test-simulation tesseral "All Pairs" 16)
add_test(NAME tides-fourth-order-all-pairs COMMAND test-simulation tides "All Pairs" 1 4)
add_test(NAME precessing-poles-every-16-all-pairs
        COMMAND test-simulation precessing-poles "All Pairs" 16)
add_test(NAME precessing-poles-every-16-fourth-order-barnes-hut
        COMMAND test-simulation precessing-poles Barnes-Hut 16 4)
# Relativity between all pairs is All Pairs' alone
add_test(NAME all-pairs-relativity-all-pairs
        COMMAND test-simulation all-pairs-relativity "All Pairs")
add_test(NAME all-pairs-relativity-every-16-all-pairs
        COMMAND test-simulation all-pairs-relativity "All Pairs" 16)
add_test(NAME stats-all-pairs COMMAND test-simulation stats "All Pairs")
add_test(NAME stats-barnes-hut COMMAND test-simulation stats Barnes-Hut)
add_test(NAME live-all-pairs COMMAND test-simulation live "All Pairs")
add_test(NAME live-barnes-hut COMMAND test-simulation live Barnes-Hut)
if(NBODY_CUDA)
    add_test(NAME orbit-barnes-hut-gpu COMMAND test-simulation orbit "Barnes-Hut GPU")
    add_test(NAME agreement-barnes-hut-gpu COMMAND test-simulation agreement "Barnes-Hut GPU")
    add_test(NAME pause-barnes-hut-gpu COMMAND test-simulation pause "Barnes-Hut GPU")
    add_test(NAME degenerate-barnes-hut-gpu COMMAND test-simulation degenerate "Barnes-Hut GPU")
    add_test(NAME planar-barnes-hut-gpu COMMAND test-simulation planar "Barnes-Hut GPU")
    add_test(NAME accuracy-barnes-hut-gpu COMMAND test-simulation accuracy "Barnes-Hut GPU")
    add_test(NAME moons-barnes-hut-gpu COMMAND test-simulation moons "Barnes-Hut GPU")
    add_test(NAME particles-barnes-hut-gpu COMMAND test-simulation particles "Barnes-Hut GPU")
    add_test(NAME relativity-barnes-hut-gpu COMMAND test-simulation relativity "Barnes-Hut GPU")
    add_test(NAME oblateness-barnes-hut-gpu COMMAND test-simulation oblateness "Barnes-Hut GPU")
    add_test(NAME reactions-barnes-hut-gpu COMMAND test-simulation reactions "Barnes-Hut GPU")
    add_test(NAME realism-barnes-hut-gpu COMMAND test-simulation realism "Barnes-Hut GPU")
    add_test(NAME cadence-barnes-hut-gpu COMMAND test-simulation cadence "Barnes-Hut GPU")
    add_test(NAME pause-every-16-barnes-hut-gpu
            COMMAND test-simulation pause "Barnes-Hut GPU" 16)
    add_test(NAME relativity-every-16-barnes-hut-gpu
            COMMAND test-simulation relativity "Barnes-Hut GPU" 16)
    add_test(NAME oblateness-every-16-barnes-hut-gpu
            COMMAND test-simulation oblateness "Barnes-Hut GPU" 16)
    add_test(NAME integrator-barnes-hut-gpu COMMAND test-simulation integrator "Barnes-Hut GPU")
    add_test(NAME pause-fourth-order-barnes-hut-gpu
            COMMAND test-simulation pause "Barnes-Hut GPU" 1 4)
    add_test(NAME pause-every-16-fourth-order-barnes-hut-gpu
            COMMAND test-simulation pause "Barnes-Hut GPU" 16 4)
    add_test(NAME cadence-fourth-order-barnes-hut-gpu
            COMMAND test-simulation cadence "Barnes-Hut GPU" 1 4)
    add_test(NAME stats-barnes-hut-gpu COMMAND test-simulation stats "Barnes-Hut GPU")
    add_test(NAME live-barnes-hut-gpu COMMAND test-simulation live "Barnes-Hut GPU")
    add_test(NAME tiny-kicks-barnes-hut-gpu COMMAND test-simulation tiny-kicks "Barnes-Hut GPU")
    add_test(NAME direct-barnes-hut-gpu COMMAND test-simulation direct "Barnes-Hut GPU")
    add_test(NAME direct-every-16-barnes-hut-gpu
            COMMAND test-simulation direct "Barnes-Hut GPU" 16)
    # Which refuse tesseral harmonics, tides and precessing poles
    foreach(test tesseral tides precessing-poles)
        add_test(NAME ${test}-barnes-hut-gpu COMMAND test-simulation ${test} "Barnes-Hut GPU")
    endforeach()
    # Launch-bound tests that share the GPU by time slices take longer together than in turn (40 s
    # against 23 s with -j8)
    get_property(tests DIRECTORY PROPERTY TESTS)
    list(FILTER tests INCLUDE REGEX "-barnes-hut-gpu$")
    set_tests_properties(${tests} PROPERTIES RESOURCE_LOCK gpu)
endif()

# bench speed|accuracy <csv> <algorithm> ...: steps per second and force errors, for measuring
# (not a test), linked like the simulator
add_executable(bench ${CMAKE_CURRENT_LIST_DIR}/Bench.cpp)
target_link_libraries(bench PRIVATE lib-simulation lib-input-output lib-logger argparse
        nlohmann_json::nlohmann_json)
target_link_options(bench PRIVATE $<$<CXX_COMPILER_ID:GNU>:-mdaz-ftz>)

# The scenario generator's --verify runs the simulator on a few scenarios and checks that their
# orbits hold and their energy is conserved. It needs Python 3 with numpy and scipy.
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    execute_process(COMMAND ${Python3_EXECUTABLE} -c "import numpy, scipy"
            RESULT_VARIABLE python_modules_missing OUTPUT_QUIET ERROR_QUIET)
endif()
if(Python3_Interpreter_FOUND AND NOT python_modules_missing)
    set(generator ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/scripts/scenario-generator.py --verify
            --out-dir ${CMAKE_CURRENT_BINARY_DIR}/scenarios --simulator $<TARGET_FILE:n-body>)
    set(scenarios three-body-figure-eight solar-system)
    # Unoptimized, the Solar System's 8 million steps take minutes
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        list(REMOVE_ITEM scenarios solar-system)
    endif()
    add_test(NAME scenarios COMMAND ${generator} --scale 0.1 ${scenarios})
    # The scenario hub lists the generator's scenarios with --list --json
    add_test(NAME scenario-list COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/scripts/scenario-generator.py --list --json)
    # Kepler-16 runs on the GPU at full scale (1.5k bodies), but on All Pairs at --scale 0.1
    if(NBODY_CUDA)
        add_test(NAME scenarios-gpu COMMAND ${generator} kepler-16)
    endif()
else()
    message(STATUS "Python 3 with numpy and scipy not found: the scenario tests are left out")
endif()
