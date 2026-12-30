#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace refract {

enum class X86Mode { x86, x64 };

struct Instruction {
    std::uint64_t address;
    std::uint16_t size;
    std::string mnemonic;
    std::string operands;
};

struct DecodeResult {
    std::vector<Instruction> instructions;
    std::size_t bytes_consumed{};
};

// Decode a contiguous prefix. An invalid or truncated instruction stops decoding.
// Backend failures throw std::runtime_error. Returned values own their text.
[[nodiscard]] DecodeResult decode_x86(std::span<const std::uint8_t> bytes,
                                      X86Mode mode, std::uint64_t address = 0);

} // namespace refract
