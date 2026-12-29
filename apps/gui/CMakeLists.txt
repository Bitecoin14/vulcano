# The window. Needs Qt, so it is only built with CAD_GUI.
find_package(Qt6 CONFIG REQUIRED COMPONENTS Widgets OpenGLWidgets)
add_library(cad_gui STATIC heat_panel.cpp look.cpp panel.cpp start_page.cpp viewport.cpp window.cpp work.cpp)
target_include_directories(cad_gui PUBLIC .)
target_link_libraries(cad_gui PUBLIC cad_commands cad_io cad_view Qt6::Widgets Qt6::OpenGLWidgets)

# Not called "Vulcano", because Windows can't tell that from "vulcano", the program for the command line.
add_executable(vulcano-gui main.cpp measure.cpp)
target_link_libraries(vulcano-gui PRIVATE cad_gui)
target_compile_definitions(vulcano-gui PRIVATE VULCANO_VERSION="${PROJECT_VERSION}")
set_target_properties(vulcano-gui PROPERTIES WIN32_EXECUTABLE ON) # no console window
add_dependencies(vulcano-gui cad_worker)

# Drives the window like a user and looks at the pictures.
add_executable(cad_gui_tests ${CMAKE_SOURCE_DIR}/tests/gui_test.cpp)
target_link_libraries(cad_gui_tests PRIVATE cad_gui Catch2::Catch2)
add_dependencies(cad_gui_tests cad_worker)
foreach(part view tools panel files heat)
    add_test(NAME gui_${part} COMMAND cad_gui_tests "[${part}]")
endforeach()
foreach(program vulcano-gui cad_gui_tests)
    qt_add_resources(${program} examples_of_${program} PREFIX /examples BASE ${CMAKE_SOURCE_DIR}/examples FILES ${CMAKE_SOURCE_DIR}/examples/bracket.json ${CMAKE_SOURCE_DIR}/examples/flange.json)
endforeach()

if(WIN32)
    # Qt loads this plugin when the program starts, so the linker doesn't know that it is needed.
    add_custom_target(qt_platform
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/platforms
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:Qt6::QWindowsIntegrationPlugin> ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/platforms)
    add_dependencies(vulcano-gui qt_platform)
    add_dependencies(cad_gui_tests qt_platform)
endif()
