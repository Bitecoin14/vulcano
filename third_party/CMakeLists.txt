# Source code from FreeCAD's repositories. See the README in each folder for the exact version.
# Compiler warnings are left off here: the code is kept unmodified, and problems are reported to FreeCAD.
find_package(Eigen3 CONFIG REQUIRED)
find_package(Boost CONFIG REQUIRED COMPONENTS graph)

file(GLOB planegcs_sources CONFIGURE_DEPENDS planegcs/App/planegcs/*.cpp)
add_library(planegcs STATIC ${planegcs_sources})
target_include_directories(planegcs SYSTEM PUBLIC planegcs/App/planegcs planegcs/shim)
target_link_libraries(planegcs PUBLIC Eigen3::Eigen Boost::graph Threads::Threads)
set_target_properties(planegcs PROPERTIES CXX_STANDARD 23) # its source uses std::unreachable

file(GLOB ondsel_sources CONFIGURE_DEPENDS ondselsolver/OndselSolver/*.cpp)
# OndselSolver's own build leaves these out as well.
list(FILTER ondsel_sources EXCLUDE REGEX "/(ASMTAtPointJoint|ASMTInLineJoint|Functions|StepFunction|Transitions)\\.cpp$")
add_library(ondselsolver STATIC ${ondsel_sources})
target_include_directories(ondselsolver SYSTEM PUBLIC ondselsolver/OndselSolver)

foreach(lib planegcs ondselsolver)
    if(MSVC)
        target_compile_options(${lib} PRIVATE /w /utf-8 /EHsc /bigobj /permissive-)
        target_compile_definitions(${lib} PUBLIC _USE_MATH_DEFINES NOMINMAX)
    else()
        target_compile_options(${lib} PRIVATE -w)
    endif()
endforeach()
