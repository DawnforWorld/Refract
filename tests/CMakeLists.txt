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

if(TARGET Refract::Graph)
    # Link the same public contract tests twice. Only the production target uses Boost.
    add_library(graph_reference STATIC support/reference_graph.cpp)
    target_include_directories(graph_reference PUBLIC "${PROJECT_SOURCE_DIR}/modules/graph/include")
    target_compile_features(graph_reference PUBLIC cxx_std_17)
    target_compile_options(graph_reference PRIVATE /W4 /permissive- /utf-8)
    set_property(TARGET graph_reference PROPERTY FOLDER "Refract/Tests")

    function(refract_graph_tests name implementation)
        refract_test_executable(${name}_tests modules/graph.cpp ${implementation})
        foreach(case IN ITEMS queries errors paths)
            add_test(NAME ${name}_${case} COMMAND ${name}_tests ${case})
            set_tests_properties(${name}_${case} PROPERTIES LABELS "Graph;T05;Q2" TIMEOUT 20)
        endforeach()
    endfunction()
    refract_graph_tests(graph Refract::Graph)
    refract_graph_tests(graph_reference graph_reference)
endif()

if(TARGET Refract::Loader)
    refract_test_executable(parser_tests modules/loader_protocol.cpp Refract::Loader)
    target_include_directories(parser_tests PRIVATE "${PROJECT_SOURCE_DIR}/modules/loader/src")
    set_target_properties(parser_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/without-adapter")
    foreach(case IN ITEMS replacement protocol missing_dll)
        add_test(NAME loader_${case} COMMAND parser_tests ${case})
        set_tests_properties(loader_${case} PROPERTIES LABELS "Loader;Q2;formats")
    endforeach()

    refract_test_executable(bin_tests modules/loader_bin.cpp Refract::Loader)
    foreach(id IN ITEMS T03 T04)
        add_test(NAME ${id}_bin COMMAND bin_tests ${id}
            "${CMAKE_CURRENT_BINARY_DIR}/fixtures/$<CONFIG>/${id}")
        set_tests_properties(${id}_bin PROPERTIES LABELS "Loader;${id}")
    endforeach()
endif()

if(TARGET refract_format_adapter)
    refract_test_executable(format_tests modules/loader_formats.cpp Refract::Loader)
    set_target_properties(format_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/formats")
    refract_deploy_format_adapter(format_tests)
    foreach(id IN ITEMS T01 T02 T04)
        add_test(NAME ${id}_formats COMMAND format_tests ${id}
            "${CMAKE_CURRENT_BINARY_DIR}/fixtures/$<CONFIG>/${id}")
        set_tests_properties(${id}_formats PROPERTIES LABELS "Loader;${id};formats")
    endforeach()
    set_tests_properties(T01_formats T02_formats PROPERTIES FIXTURES_SETUP format_samples)
    add_test(NAME format_fixture_layout COMMAND "${CMAKE_COMMAND}"
        "-DROOT=${CMAKE_CURRENT_BINARY_DIR}/fixtures/$<CONFIG>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/support/CheckFormatFixtures.cmake")
    set_tests_properties(format_fixture_layout PROPERTIES FIXTURES_REQUIRED format_samples LABELS "formats")
endif()

if(TARGET Refract::Decoder)
    function(refract_decoder_test name source dir)
        refract_test_executable(${name} ${source} Refract::Decoder ${ARGN})
        set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${dir}")
        add_custom_command(TARGET ${name} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:${name}> $<TARGET_FILE_DIR:${name}>
            COMMAND_EXPAND_LISTS VERBATIM)
    endfunction()

    refract_decoder_test(instruction_tests modules/instruction.cpp instruction)
    target_include_directories(instruction_tests PRIVATE "${PROJECT_SOURCE_DIR}/modules/decoder/src")
    foreach(case IN ITEMS operands flow failures backend threads)
        add_test(NAME instruction_${case} COMMAND instruction_tests ${case})
        set_tests_properties(instruction_${case} PROPERTIES LABELS "Decoder;T05;Q2")
    endforeach()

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
endif()

if(TARGET Refract::Loader AND TARGET Refract::Decoder)
    refract_decoder_test(bin_decode integration/bin_decode.cpp modes Refract::Loader)
    add_test(NAME T03_bin_modes COMMAND bin_decode)
    set_tests_properties(T03_bin_modes PROPERTIES LABELS "T03;Loader;Decoder")

    if(TARGET refract_format_adapter)
        refract_decoder_test(formats_decode integration/formats_decode.cpp decode Refract::Loader)
        refract_deploy_format_adapter(formats_decode)
        add_test(NAME formats_decode COMMAND formats_decode)
        set_tests_properties(formats_decode PROPERTIES LABELS "T01;T02;Loader;Decoder;formats")
        add_test(NAME T05_instructions COMMAND formats_decode T05)
        set_tests_properties(T05_instructions PROPERTIES LABELS "T05;Loader;Decoder;formats")
    endif()
endif()
