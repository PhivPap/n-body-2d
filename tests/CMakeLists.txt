project(tests)

# Every test executable returns non-zero if one of its checks failed. `ctest -L <label>` runs some:
# unit (a few seconds in all), physics (test-simulation), gpu, scenarios (the generator's).

# test-config <solar-system.json>: what makes a config valid or not and how it is refused, from the
# committed config, which has every key
add_executable(test-config ${CMAKE_CURRENT_LIST_DIR}/ConfigTest.cpp)
target_link_libraries(test-config PRIVATE lib-config lib-body lib-constants lib-logger
        nlohmann_json::nlohmann_json)
add_test(NAME config COMMAND test-config ${CMAKE_SOURCE_DIR}/scenarios/solar-system.json)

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

# test-camera-rig: what moves the view's camera, and what each move does to the trails, without
# drawing
add_executable(test-camera-rig ${CMAKE_CURRENT_LIST_DIR}/CameraRigTest.cpp)
target_link_libraries(test-camera-rig PRIVATE lib-graphics-camera-rig lib-constants lib-logger)
add_test(NAME camera-rig COMMAND test-camera-rig)

# test-render [name]: what lib/Render works out on the CPU, a file per module; only the tests whose
# names contain an argument
add_executable(test-render
    ${CMAKE_CURRENT_LIST_DIR}/Render/BodyRadiusTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/BodyVertexTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/BodyVerticesTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/ColorsTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/CueTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/DiscTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/GridTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/LightingTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/RenderGroupsTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/RenderTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/ShadowTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/ToneMathTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/Render/WorldTrailsTest.cpp)
target_include_directories(test-render PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_link_libraries(test-render PRIVATE lib-graphics-render lib-graphics-named-bodies
        lib-constants lib-logger)
add_test(NAME render COMMAND test-render)

# test-renderer-gl [name]: the renderer's passes, a file per pass, read back from float buffers;
# likewise. Skipped (77) without a display or float render targets.
add_executable(test-renderer-gl
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/BloomPassTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/DiscPassTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/ExposurePassTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/FloatTargetTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/GridTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/HdrRendererTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/LightShaderTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/LinePassTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/PhosphorPassTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/RendererGlTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/TonemapPassTest.cpp
    ${CMAKE_CURRENT_LIST_DIR}/RendererGl/WorldTrailPassTest.cpp)
target_include_directories(test-renderer-gl PRIVATE ${CMAKE_CURRENT_LIST_DIR})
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

# test-trails: which bodies have world trails, and when the trails on screen start anew
add_executable(test-trails ${CMAKE_CURRENT_LIST_DIR}/TrailsTest.cpp)
target_link_libraries(test-trails PRIVATE lib-graphics lib-constants)
add_test(NAME trails COMMAND test-trails)

# test-app <solar-system.json>: the whole app offscreen, by its keys, its mouse and scripts as
# n-body-drive runs them, on the committed Solar System and a small scenario of its own. Skipped
# (77) as renderer-gl is.
add_executable(test-app ${CMAKE_CURRENT_LIST_DIR}/AppTest.cpp)
target_link_options(test-app PRIVATE $<$<CXX_COMPILER_ID:GNU>:-mdaz-ftz>)
target_link_libraries(test-app PRIVATE lib-drive lib-graphics-render lib-constants lib-logger)
copy_assets(test-app)
add_test(NAME app COMMAND test-app ${CMAKE_SOURCE_DIR}/scenarios/solar-system.json)
set_tests_properties(app PROPERTIES SKIP_RETURN_CODE 77)

set_tests_properties(config input-output kepler camera camera-rig render renderer-gl ui hub
        controller named-bodies trails app PROPERTIES LABELS unit)

# test-cadence: when the extra forces kick and by how much, without a simulation
add_executable(test-cadence ${CMAKE_CURRENT_LIST_DIR}/CadenceTest.cpp)
target_link_libraries(test-cadence PRIVATE lib-simulation lib-logger)
add_test(NAME cadence COMMAND test-cadence)

# test-softening: the softening length by a config's factor
add_executable(test-softening ${CMAKE_CURRENT_LIST_DIR}/SofteningTest.cpp)
target_link_libraries(test-softening PRIVATE lib-simulation lib-logger)
add_test(NAME softening COMMAND test-softening)
set_tests_properties(cadence softening PROPERTIES LABELS unit)

# test-simulation <test> <algorithm> [interval [order]] runs one physics test on one algorithm,
# linked like the simulator (see the top-level CMakeLists.txt), with the extra forces every
# `interval` steps and the integrator of `order` 2 (the leapfrog) or 4
add_executable(test-simulation ${CMAKE_CURRENT_LIST_DIR}/SimulationTest.cpp)
target_link_libraries(test-simulation PRIVATE lib-simulation lib-logger)
target_link_options(test-simulation PRIVATE $<$<CXX_COMPILER_ID:GNU>:-mdaz-ftz>)

# physics_tests(<algorithms> [EVERY <interval>] [ORDER 4] TESTS <test>...) registers each test on
# each of the algorithms, of a list below: `pause-every-16-fourth-order-barnes-hut-gpu`. Those on
# the GPU are left out of a build without CUDA, and take turns on it: launch-bound tests that share
# it by time slices take longer together (40 s against 23 s with -j8).
set(all "All Pairs" "Barnes-Hut" "Barnes-Hut GPU")
set(cpu "All Pairs" "Barnes-Hut")
set(trees "Barnes-Hut" "Barnes-Hut GPU")
set(all_pairs "All Pairs")
set(cpu_tree "Barnes-Hut")
set(gpu "Barnes-Hut GPU")
function(physics_tests algorithms)
    cmake_parse_arguments(PARSE_ARGV 1 arg "" "EVERY;ORDER" "TESTS")
    foreach(test ${arg_TESTS})
        foreach(algorithm ${${algorithms}})
            string(TOLOWER ${algorithm} slug)
            string(REPLACE " " "-" slug ${slug})
            set(name ${test})
            set(command test-simulation ${test} ${algorithm})
            if(arg_EVERY)
                string(APPEND name -every-${arg_EVERY})
                list(APPEND command ${arg_EVERY})
            endif()
            if(arg_ORDER)
                string(APPEND name -fourth-order)
                if(NOT arg_EVERY)
                    list(APPEND command 1)
                endif()
                list(APPEND command ${arg_ORDER})
            endif()
            if(algorithm STREQUAL "Barnes-Hut GPU")
                if(NBODY_CUDA)
                    add_test(NAME ${name}-${slug} COMMAND ${command})
                    set_tests_properties(${name}-${slug} PROPERTIES RESOURCE_LOCK gpu
                            LABELS "physics;gpu")
                endif()
            else()
                add_test(NAME ${name}-${slug} COMMAND ${command})
                set_tests_properties(${name}-${slug} PROPERTIES LABELS physics)
            endif()
        endforeach()
    endforeach()
endfunction()

physics_tests(all TESTS orbit pause lockstep degenerate planar accuracy moons particles relativity
        oblateness reactions realism cadence integrator stats live tiny-kicks)
physics_tests(trees TESTS agreement)
physics_tests(all EVERY 16 TESTS pause relativity oblateness)
physics_tests(all ORDER 4 TESTS pause cadence)
physics_tests(all EVERY 16 ORDER 4 TESTS pause lockstep)
# The GPU's single precision pulls blur tiny kicks at the fourth order
physics_tests(cpu ORDER 4 TESTS relativity oblateness tiny-kicks)
# Tesseral harmonics, tides and precessing poles are the CPU algorithms' alone: the GPU's refuse
physics_tests(all TESTS tesseral tides precessing-poles)
physics_tests(all_pairs EVERY 16 TESTS tesseral precessing-poles)
physics_tests(all_pairs ORDER 4 TESTS tides)
physics_tests(cpu_tree EVERY 16 ORDER 4 TESTS precessing-poles)
# Relativity between all pairs is All Pairs' alone, and direct summation the GPU's
physics_tests(all_pairs TESTS all-pairs-relativity)
physics_tests(all_pairs EVERY 16 TESTS all-pairs-relativity)
physics_tests(gpu TESTS direct)
physics_tests(gpu EVERY 16 TESTS direct)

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
    # What the generator repeats of the C++ code (names, limits, the legend's keys), against that
    # code's own, which simulator-facts prints
    add_executable(simulator-facts ${CMAKE_CURRENT_LIST_DIR}/SimulatorFacts.cpp)
    target_link_libraries(simulator-facts PRIVATE lib-hub lib-graphics-render
            lib-graphics-named-bodies lib-config lib-body lib-constants lib-logger
            nlohmann_json::nlohmann_json)
    add_test(NAME scenario-mirrors COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_LIST_DIR}/generator_mirrors_test.py $<TARGET_FILE:simulator-facts>)
    set_tests_properties(scenarios scenario-list scenario-mirrors PROPERTIES LABELS scenarios)
    # Kepler-16 runs on the GPU at full scale (1.5k bodies), but on All Pairs at --scale 0.1
    if(NBODY_CUDA)
        add_test(NAME scenarios-gpu COMMAND ${generator} kepler-16)
        set_tests_properties(scenarios-gpu PROPERTIES LABELS "scenarios;gpu")
    endif()
else()
    message(STATUS "Python 3 with numpy and scipy not found: the scenario tests are left out")
endif()

# What the drivers of OpenGL and of the window system leak isn't ours
if(NBODY_SANITIZE MATCHES "address")
    get_property(tests DIRECTORY PROPERTY TESTS)
    set_tests_properties(${tests} PROPERTIES
            ENVIRONMENT "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_LIST_DIR}/lsan.supp")
endif()
