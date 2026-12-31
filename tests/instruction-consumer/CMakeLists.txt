cmake_minimum_required(VERSION 3.24)
project(InstructionConsumer LANGUAGES CXX)
enable_testing()

add_subdirectory(../.. refract)
if(TARGET Refract::Loader OR TARGET Refract::Image OR TARGET Qt6::Widgets OR TARGET refract_format_adapter)
    message(FATAL_ERROR "Single-instruction consumer acquired an unrelated dependency")
endif()

add_executable(instruction_example main.cpp)
target_link_libraries(instruction_example PRIVATE Refract::Decoder)
add_custom_command(TARGET instruction_example POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:instruction_example> $<TARGET_FILE_DIR:instruction_example>
    COMMAND_EXPAND_LISTS VERBATIM)
add_test(NAME instruction_consumer COMMAND instruction_example)
set_tests_properties(instruction_consumer PROPERTIES LABELS "Decoder;Q1;T05")
