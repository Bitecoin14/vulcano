# Reads files from other programs, so that a damaged one can't take the main program down with it.
add_executable(cad_worker worker/main.cpp)
set_target_properties(cad_worker PROPERTIES OUTPUT_NAME vulcano-worker)
target_link_libraries(cad_worker PRIVATE cad_document)

add_executable(vulcano cli/main.cpp)
target_link_libraries(vulcano PRIVATE cad_commands cad_io cad_mcp)
add_dependencies(vulcano cad_worker)

# Benchmarks for scripts/bench.py. Not part of the installed program.
add_executable(cad_bench bench/main.cpp)
set_target_properties(cad_bench PROPERTIES OUTPUT_NAME vulcano-bench)
target_link_libraries(cad_bench PRIVATE cad_commands cad_io)
add_dependencies(cad_bench cad_worker)

if(CAD_GUI)
    add_subdirectory(gui)
endif()
