# Compile each entry header on its own, with only its target's usage requirements.
function(refract_header_test module name)
    set(source "${CMAKE_CURRENT_BINARY_DIR}/${name}_header.cpp")
    file(CONFIGURE OUTPUT "${source}" CONTENT "#include <refract/${name}.hpp>\n")
    add_library(refract_${name}_header OBJECT "${source}")
    target_link_libraries(refract_${name}_header PRIVATE Refract::${module})
    set_property(TARGET refract_${name}_header PROPERTY FOLDER "Refract/Tests/Architecture")
endfunction()

foreach(module IN LISTS refract_modules)
    if(TARGET Refract::${module})
        string(TOLOWER "${module}" name)
        refract_header_test(${module} ${name})
    endif()
endforeach()
if(TARGET Refract::Decoder)
    refract_header_test(Decoder instruction)
endif()

function(refract_reject_dependency case target property)
    add_test(NAME architecture_${case}
        COMMAND "${CMAKE_COMMAND}" -S "${CMAKE_CURRENT_SOURCE_DIR}/invalid"
            -B "${CMAKE_CURRENT_BINARY_DIR}/${case}/$<CONFIG>"
            -G "${CMAKE_GENERATOR}" "-DCASE=${case}")
    # A generic configuration error must not count as detecting this violation.
    set_tests_properties(architecture_${case} PROPERTIES
        LABELS "architecture;Q2"
        FAIL_REGULAR_EXPRESSION "Unexpectedly accepted invalid dependency case"
        PASS_REGULAR_EXPRESSION "Refract architecture: ${target} ${property}")
endfunction()

refract_reject_dependency(extra_link        refract_image   LINK_LIBRARIES)
refract_reject_dependency(private_image     refract_loader  INTERFACE_LINK_LIBRARIES)
refract_reject_dependency(public_capstone   refract_decoder INTERFACE_LINK_LIBRARIES)
refract_reject_dependency(public_boost      refract_graph   INTERFACE_LINK_LIBRARIES)
refract_reject_dependency(graph_decoder     refract_graph   LINK_LIBRARIES)
refract_reject_dependency(exported_private  refract_image   INTERFACE_INCLUDE_DIRECTORIES)
