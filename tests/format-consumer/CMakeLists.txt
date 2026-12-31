cmake_minimum_required(VERSION 3.24)
project(FormatConsumer LANGUAGES CXX)
enable_testing()

set(REFRACT_COMPONENTS Loader)
set(REFRACT_BUILD_FORMAT_ADAPTER ON)
add_subdirectory(../.. refract)
if(TARGET Refract::Decoder OR TARGET Qt6::Widgets OR TARGET LIEF::LIEF)
    message(FATAL_ERROR "Format consumer acquired an implementation dependency")
endif()

add_executable(inspect_image main.cpp)
target_link_libraries(inspect_image PRIVATE Refract::Loader)
refract_deploy_format_adapter(inspect_image)

add_test(NAME format_consumer COMMAND inspect_image)
set_tests_properties(format_consumer PROPERTIES LABELS "Q1;T01;T02")
