cmake_minimum_required(VERSION 3.24)
project(RefractFormats LANGUAGES CXX)

find_package(LIEF 1.0.0 EXACT CONFIG REQUIRED COMPONENTS STATIC NO_DEFAULT_PATH)
add_library(refract_formats SHARED adapter.cpp)
target_link_libraries(refract_formats PRIVATE LIEF::LIEF)
target_compile_options(refract_formats PRIVATE /utf-8 /Zc:__cplusplus /permissive- /W4)
set_target_properties(refract_formats PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
    MSVC_RUNTIME_LIBRARY MultiThreaded
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_BINARY_DIR}/bin")
