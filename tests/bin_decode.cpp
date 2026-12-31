#include <refract/decoder.hpp>
#include <refract/loader.hpp>

#include "check.hpp"

#include <cstdint>
#include <vector>

int main()
{
    return run_test([] {
        using namespace refract;
        const std::vector<std::uint8_t> bytes{0x48, 0x89, 0xD8, 0xC3};
        const auto x86 = loader::load_bytes(bytes, loader::Options::raw_x86()).value();
        const auto x64 = loader::load_bytes(bytes, loader::Options::raw_x64()).value();

        for (const auto* loaded : {&x86, &x64}) {
            const auto& view = loaded->view;
            const auto start = *loaded->start;
            const auto slice = view.read(start, bytes.size()).value();
            CHECK(slice.location().file_offset == image::FileOffset{0});
            const auto mode = view.mode() == image::Mode::x86 ? X86Mode::x86 : X86Mode::x64;
            const auto result = decode_x86({slice.data(), slice.size()}, mode, start.value());
            CHECK(result.bytes_consumed == 4);
            const auto& instructions = result.instructions;
            if (loaded == &x86) {
                CHECK(instructions.size() == 3);
                CHECK(instructions[0].size == 1 && instructions[1].size == 2);
            } else {
                CHECK(instructions.size() == 2 && instructions[0].size == 3);
            }
            CHECK(instructions.back().size == 1 && instructions.back().address == 3);
        }
    });
}
