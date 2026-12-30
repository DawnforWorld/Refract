cmake_minimum_required(VERSION 3.24)
project(Refract VERSION 0.1.0 LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "Refract currently targets Windows.")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(capstone CONFIG REQUIRED)
find_package(spdlog CONFIG REQUIRED)

enable_testing()
add_executable(refract_smoke tests/toolchain.cpp)
target_compile_features(refract_smoke PRIVATE cxx_std_20)
set_target_properties(refract_smoke PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(refract_smoke PRIVATE Qt6::Widgets capstone::capstone spdlog::spdlog)
if(MSVC)
    target_compile_options(refract_smoke PRIVATE /W4 /permissive- /utf-8)
endif()

add_test(NAME toolchain COMMAND refract_smoke -platform offscreen)
set_tests_properties(toolchain PROPERTIES
    ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>"
    TIMEOUT 15)
