cmake_minimum_required(VERSION 3.24)

# The digests are from the four original M1 acceptance samples. Read raw
# little-endian fields here, independently of both the loader and the writer.
function(check_sample name length entry_offset entry code_offset digest)
    set(path "${ROOT}/${name}")
    file(SIZE "${path}" size)
    file(SHA256 "${path}" actual)
    string(LENGTH "${entry}" digits)
    math(EXPR width "${digits} / 2")
    file(READ "${path}" raw_entry OFFSET ${entry_offset} LIMIT ${width} HEX)
    file(READ "${path}" code OFFSET ${code_offset} LIMIT 18 HEX)
    message(STATUS "${name} size=${size} entry_bytes=${raw_entry} code_offset=${code_offset} SHA256=${actual}")
    if(NOT size EQUAL length OR NOT actual STREQUAL digest OR NOT raw_entry STREQUAL entry
       OR NOT code STREQUAL "85c07406e807000000c3ffe09090909090c3")
        message(FATAL_ERROR "Fixture differs from the M1 input: ${name}")
    endif()
endfunction()

check_sample(T01/pe32 1024 168 20100000 544
    6399365ff50b2bc6518eb583f6a2d416e1738fdf988c5bb6360d1d045d7c70d9)
check_sample(T01/pe64 1024 168 00000000 544
    431cba358ef9d14224d6407ccc18def8839eab0032d8ab3e21301cc9f44e68aa)
check_sample(T02/elf32 4192 24 20104000 4128
    b408e404a694718411aa95c59c6813ddee6df59a86b941db7701b0f2ddb67cf6)
check_sample(T02/elf64 4192 24 0000000000000000 4128
    a79ba3310617b459d54571913f4fb88d77e5b21b64665f9d8a6e58915d33b8f1)
