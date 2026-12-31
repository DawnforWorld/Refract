cmake_minimum_required(VERSION 3.24)

cmake_path(GET CMAKE_CURRENT_LIST_DIR PARENT_PATH repo)
set(consumer_build "out/build/consumer")

function(refract_verify_step)
    execute_process(
        COMMAND ${ARGV}
        WORKING_DIRECTORY "${repo}"
        ENCODING UTF-8
        COMMAND_ECHO STDOUT
        COMMAND_ERROR_IS_FATAL ANY
    )
endfunction()

refract_verify_step("${CMAKE_COMMAND}" --preset windows-x64)
refract_verify_step("${CMAKE_COMMAND}" -S tests/consumer -B "${consumer_build}"
    -G "Visual Studio 17 2022" -A x64 "-DREFRACT_PACKAGES_DIR:PATH=${repo}/out/packages")

foreach(config IN ITEMS Debug Release)
    string(TOLOWER "${config}" suffix)
    refract_verify_step("${CMAKE_COMMAND}" --build --preset "windows-x64-${suffix}")
    refract_verify_step("${CMAKE_CTEST_COMMAND}" --preset "windows-x64-${suffix}")
    refract_verify_step("${CMAKE_COMMAND}" --build "${consumer_build}" --config "${config}")
    refract_verify_step("${CMAKE_CTEST_COMMAND}" --test-dir "${consumer_build}"
        -C "${config}" --output-on-failure --no-tests=error)
endforeach()
