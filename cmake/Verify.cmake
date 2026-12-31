cmake_minimum_required(VERSION 3.24)

cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH repo)
set(consumers consumer instruction-consumer graph-consumer loader-consumer format-consumer)

function(refract_verify_step)
    execute_process(
        COMMAND ${ARGV}
        WORKING_DIRECTORY "${repo}"
        ENCODING UTF-8
        COMMAND_ECHO STDOUT
        COMMAND_ERROR_IS_FATAL ANY
    )
endfunction()

refract_verify_step("${CMAKE_COMMAND}" --preset windows-x64
    -DREFRACT_BUILD_TESTS=ON -DREFRACT_BUILD_FORMAT_ADAPTER=ON)
foreach(consumer IN LISTS consumers)
    set(packages)
    if(NOT consumer STREQUAL "loader-consumer")
        set(packages "-DREFRACT_PACKAGES_DIR:PATH=${repo}/out/packages")
    endif()
    refract_verify_step("${CMAKE_COMMAND}" -S "tests/${consumer}" -B "out/build/${consumer}"
        -G "Visual Studio 17 2022" -A x64 ${packages})
endforeach()

foreach(config IN ITEMS Debug Release)
    string(TOLOWER "${config}" suffix)
    refract_verify_step("${CMAKE_COMMAND}" --build --preset "windows-x64-${suffix}")
    refract_verify_step("${CMAKE_CTEST_COMMAND}" --preset "windows-x64-${suffix}")
    foreach(consumer IN LISTS consumers)
        refract_verify_step("${CMAKE_COMMAND}" --build "out/build/${consumer}" --config "${config}")
        refract_verify_step("${CMAKE_CTEST_COMMAND}" --test-dir "out/build/${consumer}"
            -C "${config}" --output-on-failure --no-tests=error)
    endforeach()
endforeach()

# Each build tree produces one Release /MT adapter for both caller configurations.
foreach(dir IN ITEMS windows-x64/tests/formats windows-x64/tests/decode format-consumer)
    refract_verify_step("${CMAKE_COMMAND}" -E compare_files
        "out/build/${dir}/Debug/refract_formats.dll" "out/build/${dir}/Release/refract_formats.dll")
endforeach()
