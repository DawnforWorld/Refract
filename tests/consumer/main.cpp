#include <refract/decoder.hpp>

#include <array>
#include <cstdlib>

int main()
{
    using refract::X86Mode;
    if (!refract::decode_x86({}, X86Mode::x86).instructions.empty()) {
        return EXIT_FAILURE;
    }
    // The incomplete final instruction must not be silently skipped.
    constexpr std::array<std::uint8_t, 3> bytes{0x90, 0xc3, 0x0f};
    const auto result = refract::decode_x86(bytes, X86Mode::x64, 0x100000000);
    return result.bytes_consumed == 2 && result.instructions.size() == 2 &&
           result.instructions[0].mnemonic == "nop" && result.instructions[1].size == 1 &&
           result.instructions[1].address == 0x100000001 && result.instructions[1].mnemonic == "ret"
        ? EXIT_SUCCESS : EXIT_FAILURE;
}
