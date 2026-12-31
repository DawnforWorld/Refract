#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Hand-built little-endian fixtures, independent of the parser and loader.
// Addresses and lengths are specified in the M1 test plan.
namespace fixtures {

using Bytes = std::vector<std::uint8_t>;
inline constexpr std::array<std::uint8_t, 18> code{
    0x85, 0xC0, 0x74, 0x06, 0xE8, 0x07, 0x00, 0x00, 0x00,
    0xC3, 0xFF, 0xE0, 0x90, 0x90, 0x90, 0x90, 0x90, 0xC3};

inline void put(Bytes& bytes, std::size_t offset, std::uint64_t value, std::size_t width = 4)
{
    for (std::size_t i = 0; i < width; ++i) {
        bytes.at(offset + i) = static_cast<std::uint8_t>(value);
        value >>= 8;
    }
}

inline Bytes pe(bool x64)
{
    Bytes b(0x400);
    put(b, 0, 0x5a4d, 2);
    put(b, 0x3c, 0x80);
    put(b, 0x80, 0x4550);
    put(b, 0x84, x64 ? 0x8664 : 0x14c, 2);
    put(b, 0x86, 1, 2);
    put(b, 0x94, x64 ? 0xf0 : 0xe0, 2);
    put(b, 0x96, x64 ? 0x2022 : 0x102, 2);
    put(b, 0x98, x64 ? 0x20b : 0x10b, 2);
    b[0x9a] = 14;
    put(b, 0x9c, 0x200);
    put(b, 0xa8, x64 ? 0 : 0x1020);
    put(b, 0xac, 0x1000);
    if (!x64) {
        put(b, 0xb0, 0x2000);
    }
    put(b, x64 ? 0xb0 : 0xb4, 0x400000, x64 ? 8 : 4);
    put(b, 0xb8, 0x1000);
    put(b, 0xbc, 0x200);
    put(b, 0xc0, 6, 2);
    put(b, 0xc8, 6, 2);
    put(b, 0xd0, 0x2000);
    put(b, 0xd4, 0x200);
    put(b, 0xdc, 3, 2);
    const auto width = x64 ? 8 : 4;
    for (int i = 0; i < 4; ++i) {
        put(b, 0xe0 + i * width, i % 2 ? 0x1000 : 0x100000, width);
    }
    put(b, x64 ? 0x104 : 0xf4, 16);
    const auto section = x64 ? 0x188 : 0x178;
    std::copy_n(".text", 5, b.begin() + section);
    put(b, section + 8, x64 ? 0x240 : 0x60);
    put(b, section + 12, 0x1000);
    put(b, section + 16, 0x200);
    put(b, section + 20, 0x200);
    put(b, section + 36, 0x60000020);
    std::copy(code.begin(), code.end(), b.begin() + 0x220);
    return b;
}

inline Bytes elf(bool x64)
{
    Bytes b(0x1060);
    put(b, 0, 0x464c457f);
    b[4] = x64 ? 2 : 1;
    b[5] = b[6] = 1;
    put(b, 16, x64 ? 3 : 2, 2);
    put(b, 18, x64 ? 62 : 3, 2);
    put(b, 20, 1);
    const auto width = x64 ? 8 : 4;
    const auto ph = x64 ? 64 : 52;
    const auto sizes = x64 ? 52 : 40;
    put(b, 24, x64 ? 0 : 0x401020, width);
    put(b, 24 + width, ph, width);
    put(b, sizes, ph, 2);
    put(b, sizes + 2, x64 ? 56 : 32, 2);
    put(b, sizes + 4, 1, 2);
    put(b, ph, 1); // PT_LOAD
    put(b, ph + (x64 ? 4 : 24), 5);
    put(b, ph + width, 0x1000, width);
    put(b, ph + 2 * width, 0x401000, width);
    put(b, ph + 3 * width, 0x401000, width);
    put(b, ph + 4 * width, 0x60, width);
    put(b, ph + 5 * width, 0x80, width);
    put(b, ph + (x64 ? 48 : 28), 0x1000, width);
    std::copy(code.begin(), code.end(), b.begin() + 0x1020);
    return b;
}

} // namespace fixtures
