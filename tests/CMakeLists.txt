add_subdirectory(architecture)

function(refract_test_executable name source)
    add_executable(${name} ${source})
    target_include_directories(${name} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
    set_property(TARGET ${name} PROPERTY FOLDER "Refract/Tests")
    target_compile_options(${name} PRIVATE /W4 /permissive- /utf-8)
    target_link_libraries(${name} PRIVATE ${ARGN})
endfunction()

if(TARGET Refract::Image)
    refract_test_executable(image_tests modules/image.cpp Refract::Image)
    add_test(NAME image_mapping COMMAND image_tests)
    set_tests_properties(image_mapping PROPERTIES LABELS "Image;T03;T04")
endif()

if(TARGET Refract::Loader)
    refract_test_executable(bin_tests modules/loader_bin.cpp Refract::Loader)
    foreach(id IN ITEMS T03 T04)
        add_test(NAME ${id}_bin COMMAND bin_tests ${id}
            "${CMAKE_CURRENT_BINARY_DIR}/fixtures/$<CONFIG>/${id}")
        set_tests_properties(${id}_bin PROPERTIES LABELS "Loader;${id}")
    endforeach()
endif()

if(TARGET Refract::Decoder)
    refract_import_qt()
    refract_import_spdlog()
    refract_test_executable(refract_smoke integration/toolchain.cpp
        Refract::Decoder Qt6::Widgets RefractDeps::Spdlog)
    add_custom_command(TARGET refract_smoke POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:refract_smoke> $<TARGET_FILE_DIR:refract_smoke>
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:refract_smoke>/platforms"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:Qt6::QOffscreenIntegrationPlugin> "$<TARGET_FILE_DIR:refract_smoke>/platforms"
        COMMAND_EXPAND_LISTS VERBATIM)
    add_test(NAME toolchain COMMAND refract_smoke -platform offscreen)
    set_tests_properties(toolchain PROPERTIES TIMEOUT 15)

    if(TARGET Refract::Loader)
        refract_test_executable(bin_decode integration/bin_decode.cpp Refract::Loader Refract::Decoder)
        set_target_properties(bin_decode PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/modes")
        add_custom_command(TARGET bin_decode POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:bin_decode> $<TARGET_FILE_DIR:bin_decode>
            COMMAND_EXPAND_LISTS VERBATIM)
        add_test(NAME T03_bin_modes COMMAND bin_decode)
        set_tests_properties(T03_bin_modes PROPERTIES LABELS "T03;Loader;Decoder")
    endif()
endif()
