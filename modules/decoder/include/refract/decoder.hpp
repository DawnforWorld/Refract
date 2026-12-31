#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace refract {

enum class X86Mode { x86, x64 };

// Non-owning. The caller keeps the bytes alive until decode_x86 returns.
struct ByteView {
    const std::uint8_t* data{};
    std::size_t size{};

    constexpr ByteView() noexcept = default;
    constexpr ByteView(const std::uint8_t* ptr, std::size_t length) noexcept
        : data(ptr), size(length) {}

    template <typename Buffer>
    constexpr ByteView(const Buffer& bytes) : ByteView(std::data(bytes), std::size(bytes)) {}
};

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
[[nodiscard]] DecodeResult decode_x86(ByteView bytes, X86Mode mode, std::uint64_t address = 0);

} // namespace refract
