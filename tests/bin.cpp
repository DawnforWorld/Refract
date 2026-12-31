#include <refract/loader.hpp>

#include "check.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string_view>

namespace {

using namespace refract;
using image::Address;
using image::FileOffset;
using loader::ErrorCode;
using loader::Options;
using Bytes = std::vector<std::uint8_t>;

Bytes sample()
{
    constexpr std::array<std::uint8_t, 18> code{
        0x85, 0xC0, 0x74, 0x06, 0xE8, 0x07, 0x00, 0x00, 0x00,
        0xC3, 0xFF, 0xE0, 0x90, 0x90, 0x90, 0x90, 0x90, 0xC3};
    Bytes bytes(0x300);
    std::copy(code.begin(), code.end(), bytes.begin() + 0x120);
    return bytes;
}

Options mapping()
{
    auto options = Options::raw_x64();
    options.base = Address{0x400000};
    options.file_offset = FileOffset{0x100};
    options.length = 0x200;
    options.start = Address{0x400020};
    return options;
}

void write_fixture(const std::filesystem::path& path, const Bytes& bytes)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!bytes.empty()) {
        output.write(reinterpret_cast<const char*>(bytes.data()),
                     static_cast<std::streamsize>(bytes.size()));
    }
    output.close();
    CHECK(output.good());
}

void check_t03(const loader::LoadedImage& loaded)
{
    CHECK(loaded.format == loader::Format::Bin);
    CHECK(loaded.view.mode() == image::Mode::x64);
    CHECK(loaded.start == Address{0x400020});
    const auto range = loaded.raw_range();
    CHECK(range && range->first == Address{0x400000} && range->last == Address{0x4001FF});
    CHECK(range->file_offset == FileOffset{0x100} && range->length == 0x200);
    const auto at = loaded.locate(*loaded.start);
    CHECK(at.file_offset == FileOffset{0x120} && at.contiguous == 0x1E0);
    CHECK(loaded.locate(range->last).file_offset == FileOffset{0x2FF});
    const auto back = loaded.addresses(FileOffset{0x120}).value();
    CHECK(back.size() == 1 && back[0].address == *loaded.start);
    CHECK(loaded.addresses(FileOffset{0xFF}).value().empty());
    const auto slice = loaded.view.read(*loaded.start, 0x200).value();
    CHECK(slice.size() == 0x1E0 && slice.data()[0] == 0x85 && slice.data()[1] == 0xC0);
}

void test_t03(const std::filesystem::path& directory)
{
    const auto defaults = Options::raw();
    CHECK(!defaults.mode && !defaults.length);
    CHECK(defaults.base == Address{0} && defaults.file_offset == FileOffset{0});
    CHECK(defaults.start == Address{0});

    auto bytes = sample();
    const auto in_memory = loader::load_bytes(bytes, mapping()).value();
    bytes[0x120] = 0;
    check_t03(in_memory);

    for (const auto* name : {"raw.bin", "raw"}) {
        const auto path = directory / name;
        const auto original = sample();
        write_fixture(path, original);
        CHECK(loader::load_file(path).error().code == ErrorCode::UnknownFormat);

        const auto full = loader::load_file(path, Options::raw_x64()).value();
        CHECK(full.raw_range()->length == 0x300 && full.start == Address{0});
        CHECK(full.locate(Address{0}).file_offset == FileOffset{0});
        const auto old = loader::load_file(path, mapping()).value();
        check_t03(old);

        auto changed = mapping();
        changed.base = Address{0x401000};
        changed.start = Address{0x401020};
        changed.length.reset();
        const auto remapped = loader::load_file(path, changed).value();
        CHECK(remapped.raw_range()->length == 0x200);
        CHECK(remapped.addresses(FileOffset{0x120}).value().at(0).address == Address{0x401020});
        CHECK(old.view.version() != remapped.view.version());
        CHECK(old.view.input_id() != remapped.view.input_id());

        std::ifstream disk(path, std::ios::binary);
        const Bytes after{std::istreambuf_iterator<char>{disk}, std::istreambuf_iterator<char>{}};
        CHECK(after == original);
        disk.close();

        // A caller can retain this exact candidate while the file on disk changes.
        write_fixture(path, Bytes(0x300));
        check_t03(old);
        const auto reloaded = loader::load_file(path, mapping()).value();
        CHECK(reloaded.view.read(*reloaded.start, 1).value().data()[0] == 0);
    }
}

void test_t04(const std::filesystem::path& directory)
{
    const auto bytes = sample();
    const auto previous = loader::load_bytes(bytes, mapping()).value();
    const auto version = previous.view.version();
    const auto empty = directory / "empty.bin";
    write_fixture(empty, {});
    CHECK(loader::load_file(empty, mapping()).error().code == ErrorCode::EmptyInput);
    CHECK(loader::load_file(empty / "missing", mapping()).error().code == ErrorCode::ReadFailed);
    CHECK(loader::load_bytes({}, mapping()).error().code == ErrorCode::EmptyInput);
    CHECK(loader::load_bytes(bytes).error().code == ErrorCode::UnknownFormat);

    const auto expect = [&](const Options& options, ErrorCode code, std::string_view field) {
        const auto result = loader::load_bytes(bytes, options);
        CHECK(!result.ok());
        const auto& error = result.error();
        CHECK(error.code == code && error.field == field && !error.reason.empty());
        CHECK(error.input_id && *error.input_id != previous.view.input_id());
        CHECK(previous.view.version() == version);
        check_t03(previous);
        return error;
    };
    expect(Options::raw(), ErrorCode::ModeRequired, "mode");
    expect(Options::raw(static_cast<image::Mode>(99)), ErrorCode::UnsupportedArch, "mode");
    auto options = mapping();
    options.length = 0;
    expect(options, ErrorCode::InvalidMapping, "length");
    options.length = 0x201;
    CHECK(expect(options, ErrorCode::OutOfRange, "length").file_offset == FileOffset{0x100});
    options.length = std::numeric_limits<std::uint64_t>::max();
    expect(options, ErrorCode::OutOfRange, "length");
    options.length.reset();
    options.file_offset = FileOffset{std::numeric_limits<std::uint64_t>::max()};
    expect(options, ErrorCode::OutOfRange, "file_offset");

    options = mapping();
    options.start = Address{0x400200};
    const auto error = expect(options, ErrorCode::InvalidStart, "start");
    CHECK(error.stage == loader::Stage::Start && error.address == options.start);
    options.start = Address{0x3FFFFF};
    expect(options, ErrorCode::InvalidStart, "start");

    options = Options::raw_x86();
    options.start = options.base = Address{0xFFFFFFF0};
    options.length = 0x20;
    CHECK(expect(options, ErrorCode::AddressOverflow, "base").address == options.base);
    options.length = 0x10;
    CHECK(loader::load_bytes(bytes, options).value().raw_range()->last == Address{0xFFFFFFFF});

    options = Options::raw_x64();
    options.start = options.base = Address{std::numeric_limits<std::uint64_t>::max()};
    options.length = 2;
    expect(options, ErrorCode::AddressOverflow, "base");
    options.length = 1;
    CHECK(loader::load_bytes(bytes, options).value().raw_range()->last == options.base);
}

} // namespace

int main(int argc, char** argv)
{
    return run_test([&] {
        CHECK(argc == 3);
        const std::filesystem::path directory{argv[2]};
        std::filesystem::create_directories(directory);
        if (std::string_view{argv[1]} == "T03") {
            test_t03(directory);
        } else {
            CHECK(std::string_view{argv[1]} == "T04");
            test_t04(directory);
        }
    });
}
