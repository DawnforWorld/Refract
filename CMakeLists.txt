cmake_minimum_required(VERSION 3.24)
project(Refract VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "Refract currently targets Windows.")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(capstone CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)
find_package(boost_graph CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8 /bigobj /MP)
endif()

add_library(refract_core STATIC src/pe.cpp src/decode.cpp src/model.cpp
    src/passes.cpp src/session.cpp src/storage.cpp src/ssa.cpp src/trace.cpp)
target_include_directories(refract_core PUBLIC include)
target_link_libraries(refract_core PRIVATE capstone::capstone Boost::graph nlohmann_json::nlohmann_json)

add_library(refract_ui STATIC app/ui.cpp app/graph.cpp app/window.cpp app/inspector.cpp app/replay.cpp)
target_include_directories(refract_ui PUBLIC app)
target_link_libraries(refract_ui PUBLIC refract_core Qt6::Widgets PRIVATE spdlog::spdlog)
add_executable(Refract WIN32 app/main.cpp)
target_link_libraries(Refract PRIVATE refract_ui)
set_target_properties(Refract PROPERTIES
    VS_DEBUGGER_ENVIRONMENT "PATH=$<TARGET_FILE_DIR:Qt6::Core>;%PATH%")

install(TARGETS Refract RUNTIME DESTINATION .)
install(FILES $<TARGET_RUNTIME_DLLS:Refract> DESTINATION .)
install(FILES $<TARGET_FILE:Qt6::QWindowsIntegrationPlugin> DESTINATION platforms)

option(REFRACT_PYTHON "Build the optional Python extension" OFF)
if(REFRACT_PYTHON)
    find_package(Python 3.10 REQUIRED COMPONENTS Interpreter Development.Module)
    find_package(pybind11 3 CONFIG REQUIRED)
    pybind11_add_module(refract_python NO_EXTRAS python/module.cpp)
    target_link_libraries(refract_python PRIVATE refract_core)
    set_target_properties(refract_python PROPERTIES OUTPUT_NAME refract PDB_NAME refract_python)
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    function(refract_test name source)
        add_executable(${name} ${source})
        target_link_libraries(${name} PRIVATE ${ARGN})
        add_test(NAME ${name} COMMAND ${name})
        set_tests_properties(${name} PROPERTIES
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            TIMEOUT 30)
    endfunction()
    refract_test(refract_smoke tests/toolchain.cpp Qt6::Widgets capstone::capstone spdlog::spdlog)
    refract_test(static_analysis tests/static.cpp refract_core)
    refract_test(workflows tests/workflows.cpp refract_core)
    refract_test(ssa tests/ssa.cpp refract_core)
    refract_test(trace tests/trace.cpp refract_core)
    set_tests_properties(trace PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    refract_test(desktop tests/desktop.cpp refract_ui Qt6::Test)
    set_tests_properties(desktop PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/tests")
    if(REFRACT_PYTHON)
        add_test(NAME python_sdk COMMAND Python::Interpreter
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/sdk.py" "$<TARGET_FILE_DIR:refract_python>")
        set_tests_properties(python_sdk PROPERTIES TIMEOUT 30)
    endif()
endif()
