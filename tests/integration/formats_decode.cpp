#include <refract/instruction.hpp>
#include <refract/loader.hpp>

#include "check.hpp"
#include "formats.hpp"

#include <string_view>

namespace {
using namespace refract;
using image::Address;
using image::FileOffset;
using loader::Format;

void check_first()
{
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
}

struct Expected {
    std::size_t offset;
    std::size_t size;
    FlowKind flow;
    bool falls_through;
    std::optional<std::uint64_t> target;
};

// Fixed addresses from T05. Instruction checks are independent of future CFG traversal.
void check_instructions(Format format, bool x64)
{
    constexpr std::uint64_t start = 0x401020;
    constexpr Expected instructions[]{
        {0x00, 2, FlowKind::Sequential, true, {}},
        {0x02, 2, FlowKind::ConditionalBranch, true, 0x40102a},
        {0x04, 5, FlowKind::Call, true, 0x401030},
        {0x09, 1, FlowKind::Return, false, {}},
        {0x0a, 2, FlowKind::UnconditionalBranch, false, {}},
        {0x10, 1, FlowKind::Sequential, true, {}},
        {0x11, 1, FlowKind::Return, false, {}},
    };

    loader::Options options;
    fixtures::Bytes bytes;
    std::size_t offset;
    std::size_t end; // First byte outside the file-backed part of this mapping.
    if (format == Format::Bin) {
        options = x64 ? loader::Options::raw_x64() : loader::Options::raw_x86();
        options.base = Address{0x401000};
        options.file_offset = FileOffset{0x100};
        options.length = 0x200;
        bytes.resize(0x300);
        offset = 0x120;
        end = 0x300;
        std::copy(fixtures::code.begin(), fixtures::code.end(), bytes.begin() + offset);
    } else if (format == Format::Pe) {
        bytes = fixtures::pe(x64);
        offset = 0x220;
        end = x64 ? 0x400 : 0x260;
    } else {
        bytes = fixtures::elf(x64);
        offset = 0x1020;
        end = 0x1060;
    }
    options.start = Address{start};
    bytes[end - 2] = 0x90;
    bytes[end - 1] = 0x0f;
    const auto input = loader::load_bytes(std::move(bytes), options).value();
    CHECK(input.format == format && input.start == options.start);
    const auto mode = input.view.mode() == image::Mode::x86 ? X86Mode::x86 : X86Mode::x64;
    CHECK(mode == (x64 ? X86Mode::x64 : X86Mode::x86));
    const auto decode_at = [&](std::uint64_t address) {
        const auto slice = input.view.read(Address{address}, max_x86_instruction_size).value();
        CHECK(slice.location().file_offset == FileOffset{offset + (address - start)});
        return decode_one({slice.data(), slice.size()}, mode, address);
    };

    for (const auto& expected : instructions) {
        const auto instruction = decode_at(start + expected.offset).value();
        CHECK(instruction.address == start + expected.offset && instruction.size() == expected.size);
        CHECK(std::equal(instruction.bytes.begin(), instruction.bytes.end(),
                         fixtures::code.begin() + expected.offset));
        CHECK(instruction.flow == expected.flow && instruction.direct_target == expected.target);
        CHECK(instruction.can_fall_through() == expected.falls_through);
        if (expected.offset == 0x0a) {
            const auto& reg = std::get<RegisterOperand>(instruction.operands.at(0).value);
            CHECK(reg.name == (x64 ? "rax" : "eax"));
        }
    }

    const auto last = start + (end - offset) - 1;
    const auto valid = decode_at(last - 1).value();
    CHECK(valid.mnemonic == "nop" && valid.size() == 1);
    const auto stop = decode_at(last).error();
    CHECK(stop.code == DecodeErrorCode::Undecodable && stop.address == last);
}
} // namespace

int main(int argc, char** argv)
{
    return run_test([&] {
        if (argc == 1) {
            check_first();
            return;
        }
        CHECK(argc == 2 && std::string_view(argv[1]) == "T05");
        for (const auto format : {Format::Pe, Format::Elf, Format::Bin}) {
            check_instructions(format, false);
            check_instructions(format, true);
        }
    });
}
