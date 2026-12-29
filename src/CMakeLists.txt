# The program without a window. Each folder is a library that can only use the ones it names here.
function(cad_library name)
    cmake_parse_arguments(ARG "" "" "SOURCES;USES;HIDDEN" ${ARGN})
    add_library(cad_${name} STATIC)
    list(TRANSFORM ARG_SOURCES PREPEND ${name}/)
    target_sources(cad_${name} PRIVATE ${ARG_SOURCES})
    target_include_directories(cad_${name} PUBLIC ${name})
    target_link_libraries(cad_${name} PUBLIC cad_options ${ARG_USES} PRIVATE ${ARG_HIDDEN})
endfunction()

cad_library(base SOURCES expression.cpp text.cpp files.cpp base64.cpp process.cpp)
cad_library(perf SOURCES perf.cpp perf_report.cpp USES Threads::Threads)

# PlaneGCS is only used here. Its header needs Eigen.
cad_library(sketch SOURCES sketch.cpp profile.cpp split_solver.cpp USES cad_base cad_perf HIDDEN planegcs)

# Only geometry and io may include OCCT headers. It is hidden from everything that uses them.
cad_library(geometry SOURCES geometry.cpp sweep.cpp mesh.cpp storage.cpp inspect.cpp naming.cpp check_boolean.cpp USES cad_base cad_perf cad_sketch HIDDEN TKernel TKMath TKG2d TKG3d TKGeomBase TKBRep
            TKGeomAlgo TKTopAlgo TKPrim TKBO TKBool TKFillet TKShHealing TKMesh)
target_include_directories(cad_geometry PRIVATE ${OpenCASCADE_INCLUDE_DIR})

cad_library(io SOURCES step.cpp stl.cpp USES cad_geometry HIDDEN TKDESTEP TKXSBase TKDE TKernel TKMath TKBRep TKTopAlgo TKShHealing)
target_include_directories(cad_io PRIVATE ${OpenCASCADE_INCLUDE_DIR})

cad_library(document SOURCES definitions.cpp document.cpp sketches.cpp importing.cpp linked.cpp standards.cpp zip.cpp USES cad_geometry cad_io nlohmann_json::nlohmann_json HIDDEN ZLIB::ZLIB)
# The standards pack is a data file, and becomes a part of the program here.
file(READ ${CMAKE_SOURCE_DIR}/standards/iso/pack.json ISO_PACK)
configure_file(document/standards_pack.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/standards_pack.cpp @ONLY)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/standards/iso/pack.json)
target_sources(cad_document PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/standards_pack.cpp)
cad_library(commands SOURCES session.cpp journal.cpp USES cad_document)
