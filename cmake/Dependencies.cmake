set(REFRACT_PACKAGES_DIR "${CMAKE_BINARY_DIR}/_packages" CACHE PATH
    "Cache for verified Windows x64 dependencies")

# A changed digest gets a fresh directory. Mark the package ready only after
# extraction succeeds, including the nested payload in a .conda archive.
function(refract_fetch name url sha256)
    string(SUBSTRING "${sha256}" 0 16 key)
    set(dir "${REFRACT_PACKAGES_DIR}/${name}-${key}")
    set(${name}_ROOT "${dir}" PARENT_SCOPE)
    file(MAKE_DIRECTORY "${dir}")
    file(LOCK "${dir}/.lock" GUARD FUNCTION TIMEOUT 300)
    if(EXISTS "${dir}/.ready")
        return()
    endif()

    message(STATUS "Downloading ${name}")
    set(archive "${dir}/package")
    file(DOWNLOAD "${url}" "${archive}"
        EXPECTED_HASH "SHA256=${sha256}" TLS_VERIFY ON INACTIVITY_TIMEOUT 90)
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${dir}" ${ARGN})
    if(url MATCHES "[.]conda$")
        get_filename_component(filename "${url}" NAME_WLE)
        file(ARCHIVE_EXTRACT INPUT "${dir}/pkg-${filename}.tar.zst" DESTINATION "${dir}")
    endif()
    file(TOUCH "${dir}/.ready")
endfunction()

function(refract_import_capstone)
    refract_fetch(capstone
        "https://conda.anaconda.org/conda-forge/win-64/libcapstone-5.0.9-hfd05255_3.conda"
        7487081a23591f874f9111046df5e10777425efadf1bfadc5c36d8db3ff72a7b)
    # The C ABI is shared by both configurations. Capstone releases its own allocations.
    add_library(RefractDeps::Capstone SHARED IMPORTED)
    set_target_properties(RefractDeps::Capstone PROPERTIES
        IMPORTED_IMPLIB "${capstone_ROOT}/Library/lib/capstone.lib"
        IMPORTED_LOCATION "${capstone_ROOT}/Library/bin/capstone.dll"
        INTERFACE_INCLUDE_DIRECTORIES "${capstone_ROOT}/Library/include")
endfunction()

function(refract_import_boost_graph)
    # adjacency_list and breadth_first_search only need headers.
    refract_fetch(boost_headers
        "https://conda.anaconda.org/conda-forge/win-64/libboost-headers-1.88.0-h57928b3_9.conda"
        4eaa60fa6e99644e26c4921c69d7c6b6ce107e1cc9c30577d5bb4944fd4d48ad)
    add_library(RefractDeps::BoostGraph INTERFACE IMPORTED)
    target_include_directories(RefractDeps::BoostGraph INTERFACE "${boost_headers_ROOT}/Library/include")
endfunction()

function(refract_import_spdlog)
    refract_fetch(spdlog
        "https://github.com/gabime/spdlog/archive/refs/tags/v1.17.0.tar.gz"
        d8862955c6d74e5846b3f580b1605d2428b11d97a410d86e2fb13e857cd3a744
        PATTERNS "spdlog-1.17.0/include/*" "spdlog-1.17.0/LICENSE")
    add_library(RefractDeps::Spdlog INTERFACE IMPORTED)
    target_include_directories(RefractDeps::Spdlog INTERFACE "${spdlog_ROOT}/spdlog-1.17.0/include")
endfunction()

function(refract_import_qt)
    if(NOT Qt6_ROOT AND NOT Qt6_DIR)
        refract_fetch(qtbase
            "https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_6121/qt6_6121_msvc2022_64/qt.qt6.6121.win64_msvc2022_64/6.12.1-0-202611180427qtbase-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z"
            7e96dac9569f350c4e328be9f4a53ed18175ebfeec3e997cdd16832582ceb71e)
        set(Qt6_ROOT "${qtbase_ROOT}")
    endif()
    find_package(Qt6 CONFIG REQUIRED COMPONENTS Widgets)
endfunction()
