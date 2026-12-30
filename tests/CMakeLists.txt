refract_import_qt()
refract_import_spdlog()

add_executable(refract_smoke toolchain.cpp)
target_compile_options(refract_smoke PRIVATE /W4 /permissive- /utf-8)
target_link_libraries(refract_smoke PRIVATE Refract::Decoder Qt6::Widgets RefractDeps::Spdlog)
add_custom_command(TARGET refract_smoke POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:refract_smoke> $<TARGET_FILE_DIR:refract_smoke>
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:refract_smoke>/platforms"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:Qt6::QOffscreenIntegrationPlugin> "$<TARGET_FILE_DIR:refract_smoke>/platforms"
    COMMAND_EXPAND_LISTS VERBATIM)
add_test(NAME toolchain COMMAND refract_smoke -platform offscreen)
set_tests_properties(toolchain PROPERTIES TIMEOUT 15)
