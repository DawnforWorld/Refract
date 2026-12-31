include(ExternalProject)

# The upstream static library uses the release CRT (/MT). Keep the adapter in
# its own build tree so neither the caller's CRT nor its configurations change.
refract_fetch(lief
    "https://github.com/lief-project/LIEF/releases/download/1.0.0/LIEF-1.0.0-win64.zip"
    1ad0799a5e699505f7e4ad31fd196105867cf29fd8b74485f32d02cfaba94fe2)
set(adapter_dir "${CMAKE_CURRENT_BINARY_DIR}/format-adapter")
set(adapter_file "${adapter_dir}/bin/refract_formats.dll")
get_property(multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(multi_config)
    set(adapter_config "-DCMAKE_CONFIGURATION_TYPES:STRING=Release")
else()
    set(adapter_config "-DCMAKE_BUILD_TYPE:STRING=Release")
endif()
ExternalProject_Add(refract_format_adapter
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/modules/loader/src/adapters/lief"
    BINARY_DIR "${adapter_dir}"
    CMAKE_ARGS
        "-DLIEF_DIR:PATH=${lief_ROOT}/LIEF-1.0.0-win64/lib/cmake/LIEF"
        "${adapter_config}"
    BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config Release
    BUILD_ALWAYS TRUE
    BUILD_BYPRODUCTS "${adapter_file}"
    INSTALL_COMMAND "")
set_target_properties(refract_format_adapter PROPERTIES
    FOLDER "Refract/Domain" REFRACT_ADAPTER_FILE "${adapter_file}")

# A delay-loaded file is not a link dependency. Refresh it even when only
# adapter sources changed and the consumer executable does not need to relink.
function(refract_deploy_format_adapter target)
    get_target_property(dll refract_format_adapter REFRACT_ADAPTER_FILE)
    add_custom_target(${target}_formats
        COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${target}>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${dll}" "$<TARGET_FILE_DIR:${target}>"
        DEPENDS refract_format_adapter VERBATIM)
    set_property(TARGET ${target}_formats PROPERTY FOLDER "Refract/Domain")
    add_dependencies(${target} ${target}_formats)
endfunction()
