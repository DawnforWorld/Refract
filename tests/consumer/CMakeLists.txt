cmake_minimum_required(VERSION 3.24)
project(DecoderConsumer LANGUAGES CXX)
enable_testing()
add_subdirectory(../.. refract)
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE Refract::Decoder)
add_custom_command(TARGET consumer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:consumer> $<TARGET_FILE_DIR:consumer>
    COMMAND_EXPAND_LISTS VERBATIM)
add_test(NAME decoder_consumer COMMAND consumer)
