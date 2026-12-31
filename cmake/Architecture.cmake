# Select dependencies before the modules that need them.
set(refract_modules Image Loader Decoder Graph)

# Audit the configured targets independently of their target_link_libraries calls.
function(refract_check_property target property)
    get_property(actual TARGET ${target} PROPERTY ${property})
    set(expected ${ARGN})
    list(SORT actual)
    list(SORT expected)
    if(NOT "${actual}" STREQUAL "${expected}")
        message(FATAL_ERROR
            "Refract architecture: ${target} ${property}\n"
            "  Expected: [${expected}]\n"
            "  Actual:   [${actual}]")
    endif()
endfunction()

function(refract_check_module name layer)
    get_target_property(target Refract::${name} ALIASED_TARGET)
    set_property(TARGET ${target} PROPERTY FOLDER "Refract/${layer}")
    cmake_parse_arguments(rule "" "" "PUBLIC;PRIVATE" ${ARGN})

    refract_check_property(${target} LINK_LIBRARIES ${rule_PUBLIC} ${rule_PRIVATE})
    set(exports ${rule_PUBLIC})
    # A static library's private dependencies travel to the final linker only.
    foreach(dependency IN LISTS rule_PRIVATE)
        list(APPEND exports "$<LINK_ONLY:${dependency}>")
    endforeach()
    refract_check_property(${target} INTERFACE_LINK_LIBRARIES ${exports})
    get_target_property(source ${target} SOURCE_DIR)
    refract_check_property(${target} INTERFACE_INCLUDE_DIRECTORIES "${source}/include")
endfunction()

function(refract_check_architecture)
    set(rule_Image   Foundation)
    set(rule_Decoder Foundation PRIVATE RefractDeps::Capstone)
    set(rule_Graph   Foundation PRIVATE RefractDeps::BoostGraph)
    set(rule_Loader  Domain     PUBLIC  Refract::Image)
    foreach(name IN LISTS refract_modules)
        if(NOT DEFINED rule_${name})
            message(FATAL_ERROR "Missing Refract dependency rule for ${name}")
        endif()
        if(TARGET Refract::${name})
            refract_check_module(${name} ${rule_${name}})
        endif()
    endforeach()
endfunction()
