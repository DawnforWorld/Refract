cmake_minimum_required(VERSION 3.24)
project(Refract VERSION 0.1.0 LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "Refract requires the Windows x64 MSVC toolchain.")
endif()

if(PROJECT_IS_TOP_LEVEL)
    set_property(GLOBAL PROPERTY USE_FOLDERS ON)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
endif()

option(REFRACT_BUILD_TESTS "Build Refract tests (including the Qt integration test)" ${PROJECT_IS_TOP_LEVEL})
include(cmake/Dependencies.cmake)
include(cmake/Architecture.cmake)
add_subdirectory(modules)

if(TARGET Refract::Loader)
    option(REFRACT_BUILD_FORMAT_ADAPTER "Build the private PE/ELF adapter" ${PROJECT_IS_TOP_LEVEL})
    if(REFRACT_BUILD_FORMAT_ADAPTER)
        include(cmake/FormatAdapter.cmake)
    endif()
endif()

if(REFRACT_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

refract_check_architecture()
