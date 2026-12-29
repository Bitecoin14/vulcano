# M0 prototypes. Each one is a program that measures or tests a risk and returns 0 only if it passes.
add_library(proto_common STATIC common/png.cpp)
target_include_directories(proto_common PUBLIC common ${OpenCASCADE_INCLUDE_DIR})
target_link_libraries(proto_common PUBLIC cad_options cad_geometry cad_perf Threads::Threads PRIVATE ZLIB::ZLIB)

# Only the OCCT toolkits that are needed; the linker brings in what they depend on.
set(OCCT_MODELLING TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep TKGeomAlgo TKTopAlgo TKPrim TKBO TKFillet TKShHealing)

function(add_prototype name)
    add_executable(${name} ${ARGN})
    target_link_libraries(${name} PRIVATE proto_common)
endfunction()

add_prototype(s1_naming s1_naming/main.cpp)
target_link_libraries(s1_naming PRIVATE ${OCCT_MODELLING})
add_test(NAME s1_naming COMMAND s1_naming)

add_prototype(s4_recorder s4_recorder/main.cpp)
target_link_libraries(s4_recorder PRIVATE ${OCCT_MODELLING})
add_test(NAME s4_recorder COMMAND s4_recorder)
set_tests_properties(s4_recorder PROPERTIES RUN_SERIAL ON) # measures time

add_prototype(s5_sketch_solver s5_sketch_solver/main.cpp)
target_link_libraries(s5_sketch_solver PRIVATE planegcs)
add_test(NAME s5_sketch_solver COMMAND s5_sketch_solver)

add_prototype(split_sketch s5_sketch_solver/split_test.cpp)
target_link_libraries(split_sketch PRIVATE cad_sketch planegcs)
add_test(NAME split_sketch COMMAND split_sketch)
set_tests_properties(split_sketch PROPERTIES RUN_SERIAL ON) # measures time

add_prototype(s6_offscreen s6_offscreen/main.cpp)
target_link_libraries(s6_offscreen PRIVATE ${OCCT_MODELLING} TKMesh TKService TKV3d TKOpenGl)
add_test(NAME s6_offscreen COMMAND s6_offscreen ${CMAKE_BINARY_DIR}/s6.png)

add_prototype(s7_drawing_views s7_drawing_views/main.cpp)
target_link_libraries(s7_drawing_views PRIVATE ${OCCT_MODELLING} TKHLR TKMesh)
add_test(NAME s7_drawing_views COMMAND s7_drawing_views)
set_tests_properties(s7_drawing_views PROPERTIES RUN_SERIAL ON) # measures time

add_prototype(s8_assembly_solver s8_assembly_solver/main.cpp)
target_link_libraries(s8_assembly_solver PRIVATE ondselsolver)
add_test(NAME s8_assembly_solver COMMAND s8_assembly_solver)
set_tests_properties(s5_sketch_solver s8_assembly_solver PROPERTIES RUN_SERIAL ON) # they measure time

add_prototype(hole_speed hole_speed/main.cpp)
target_link_libraries(hole_speed PRIVATE ${OCCT_MODELLING})
add_test(NAME hole_same COMMAND hole_speed same)
add_test(NAME hole_speed COMMAND hole_speed speed)
set_tests_properties(hole_same PROPERTIES PROCESSORS 12)
set_tests_properties(hole_speed PROPERTIES RUN_SERIAL ON) # measures time

add_prototype(cancel cancel/main.cpp)
target_link_libraries(cancel PRIVATE ${OCCT_MODELLING} TKMesh TKOffset TKDESTEP)
add_test(NAME cancel COMMAND cancel)
set_tests_properties(cancel PROPERTIES RUN_SERIAL ON) # measures time

# Step 0 of M3.1 (docs/plan/M3.1.md, section 11).
add_prototype(sketch_areas sketch_areas/main.cpp)
target_link_libraries(sketch_areas PRIVATE cad_sketch)
add_test(NAME sketch_areas COMMAND sketch_areas)
add_test(NAME sketch_areas_speed COMMAND sketch_areas speed)
add_prototype(sketch_drag sketch_drag/main.cpp)
target_link_libraries(sketch_drag PRIVATE cad_sketch)
add_test(NAME sketch_drag COMMAND sketch_drag)
add_prototype(shells shells/main.cpp)
target_link_libraries(shells PRIVATE ${OCCT_MODELLING} TKOffset)
add_test(NAME shells COMMAND shells)
add_test(NAME shells_speed COMMAND shells speed)
set_tests_properties(sketch_areas shells PROPERTIES PROCESSORS 12)
set_tests_properties(sketch_areas_speed sketch_drag shells_speed PROPERTIES RUN_SERIAL ON) # they measure time

if(CAD_GUI)
    find_package(Qt6 CONFIG REQUIRED COMPONENTS Widgets)
    add_prototype(s2_viewport s2_viewport/main.cpp)
    target_link_libraries(s2_viewport PRIVATE Qt6::Widgets ${OCCT_MODELLING} TKMesh TKService TKV3d TKOpenGl)

    # S3: the same window plus every library part that version 1.0 needs, to measure size and start-up time.
    add_prototype(s3_size s2_viewport/main.cpp s2_viewport/everything.cpp)
    target_compile_definitions(s3_size PRIVATE CAD_EVERYTHING)
    target_link_libraries(s3_size PRIVATE Qt6::Widgets ${OCCT_MODELLING} TKMesh TKService TKV3d TKOpenGl TKHLR TKOffset
        TKXCAF TKBinXCAF TKDESTEP TKDEIGES TKDESTL planegcs ondselsolver)
    add_test(NAME s3_everything COMMAND s3_size --everything)

    if(WIN32)
        # Qt loads this plugin when the program starts, so the linker doesn't know that it is needed.
        add_custom_target(qt_plugins
            COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/platforms
            COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:Qt6::QWindowsIntegrationPlugin> ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/platforms)
        add_dependencies(s2_viewport qt_plugins)
        add_dependencies(s3_size qt_plugins)
    endif()

    # Also step 0 of M3.1, in the real 3D view. Run it once with QT_SCALE_FACTOR=2, too.
    add_executable(window_layer window_layer/main.cpp)
    target_link_libraries(window_layer PRIVATE cad_gui)
    if(WIN32)
        add_dependencies(window_layer qt_platform)
    endif()
    add_test(NAME window_layer COMMAND window_layer)
    set_tests_properties(window_layer PROPERTIES RUN_SERIAL ON) # measures time
endif()
