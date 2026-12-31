cmake_minimum_required(VERSION 3.24)
project(GraphConsumer LANGUAGES CXX)
enable_testing()

set(REFRACT_COMPONENTS Graph)
add_subdirectory(../.. refract)
if(TARGET Refract::Decoder OR TARGET Refract::Image OR TARGET Refract::Loader
   OR TARGET Qt6::Widgets OR TARGET refract_format_adapter)
    message(FATAL_ERROR "Graph consumer acquired an unrelated dependency")
endif()

add_executable(graph_example main.cpp)
target_link_libraries(graph_example PRIVATE Refract::Graph)
add_test(NAME graph_consumer COMMAND graph_example)
set_tests_properties(graph_consumer PROPERTIES LABELS "Graph;Q1;T05")
