cmake_minimum_required(VERSION 3.24)
project(LoaderConsumer LANGUAGES CXX)
enable_testing()
set(REFRACT_COMPONENTS Loader)
add_subdirectory(../.. refract)

if(TARGET Refract::Decoder OR TARGET Qt6::Widgets OR TARGET RefractDeps::Capstone)
    message(FATAL_ERROR "The standalone BIN consumer acquired an unrelated dependency")
endif()

add_executable(view_example main.cpp)
target_link_libraries(view_example PRIVATE Refract::Loader)
add_test(NAME loader_consumer COMMAND view_example)
set_tests_properties(loader_consumer PROPERTIES LABELS "Q1;T03;T04")
