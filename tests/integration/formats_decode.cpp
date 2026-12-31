#include <refract/decoder.hpp>
#include <refract/loader.hpp>

#include "check.hpp"
#include "formats.hpp"

int main()
{
    return run_test([] {
        using namespace refract;
        for (bool x64 : {false, true}) {
            for (const auto format : {loader::Format::Pe, loader::Format::Elf}) {
                loader::Options options;
                if (x64) {
                    options.start = image::Address{0x401020};
                }
                auto bytes = format == loader::Format::Pe ? fixtures::pe(x64) : fixtures::elf(x64);
                const auto file = loader::load_bytes(std::move(bytes), options).value();
                CHECK(file.format == format && file.start == image::Address{0x401020});
                const auto slice = file.view.read(*file.start, 2).value();
                const auto mode = file.view.mode() == image::Mode::x86 ? X86Mode::x86 : X86Mode::x64;
                const auto decoded = decode_x86({slice.data(), slice.size()}, mode, file.start->value());
                CHECK(decoded.instructions.size() == 1 && decoded.bytes_consumed == 2);
                const auto& first = decoded.instructions.front();
                CHECK(first.address == 0x401020 && first.mnemonic == "test");
                CHECK(first.operands == "eax, eax");
            }
        }
    });
}
