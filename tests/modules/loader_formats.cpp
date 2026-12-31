#include <refract/loader.hpp>

#include "check.hpp"
#include "formats.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>

namespace {
using namespace refract;
using namespace refract::loader;
using image::Address;
using image::FileOffset;
using image::LocationKind;
using fixtures::Bytes;
using fixtures::put;

LoadedImage success(Result<LoadedImage> result)
{
    if (!result.ok()) {
        std::cerr << result.error().field << ": " << result.error().reason << '\n';
    }
    CHECK(result.ok());
    return std::move(result).value();
}

void check_mapping(const LoadedImage& file, Format format, bool x64)
{
    const auto pe = format == Format::Pe;
    CHECK(file.format == format && !file.raw_range());
    CHECK(file.view.mode() == (x64 ? image::Mode::x64 : image::Mode::x86));
    CHECK(file.kind == (!x64 ? FileKind::Executable :
                        pe ? FileKind::DynamicLibrary : FileKind::SharedObject));
    CHECK(file.records.size() == 1 && file.view.regions().size() == 1);
    const auto& record = file.records.front();
    CHECK(record.table_index == 0 && record.name == (pe ? ".text" : "PT_LOAD"));
    CHECK(record.flags == (pe ? 0x60000020u : 5u));
    CHECK(record.declared_file_size == (pe ? 0x200u : 0x60u));
    CHECK(file.view.regions().front().address == Address{0x401000});
    CHECK(file.image_base.has_value() == pe);
    if (pe) {
        CHECK(file.image_base == Address{0x400000});
    }
    CHECK(file.raw_entry == (x64 ? 0u : pe ? 0x1020u : 0x401020u));
    if (x64) {
        CHECK(!file.start && file.notices.size() == 1);
        CHECK(file.notices[0].code == NoticeCode::NoEntry);
    } else {
        CHECK(file.start == Address{0x401020} && file.notices.empty());
    }

    const FileOffset offset{pe ? 0x220u : 0x1020u};
    CHECK(file.locate(Address{0x401020}).file_offset == offset);
    const auto hits = file.addresses(offset).value();
    CHECK(hits.size() == 1 && hits.front().address == Address{0x401020});
    const auto bytes = file.view.read(Address{0x401020}, fixtures::code.size()).value();
    CHECK(bytes.size() == fixtures::code.size());
    CHECK(std::equal(fixtures::code.begin(), fixtures::code.end(), bytes.data()));

    if (pe && !x64) {
        CHECK(file.addresses(FileOffset{0x25f}).value().at(0).address == Address{0x40105f});
        CHECK(file.addresses(FileOffset{0x260}).value().empty());
        CHECK(file.locate(Address{0x401060}).kind == LocationKind::Unmapped);
    } else {
        const auto first_zero = pe ? 0x401200u : 0x401060u;
        const auto end = pe ? 0x401240u : 0x401080u;
        CHECK(file.locate(Address{first_zero - 1}).file_offset == FileOffset{pe ? 0x3ffu : 0x105fu});
        for (const auto address : {first_zero, end - 1}) {
            const auto zero = file.locate(Address{address});
            CHECK(zero.kind == LocationKind::ZeroFill && !zero.file_offset);
        }
        CHECK(file.locate(Address{end}).kind == LocationKind::Unmapped);
    }
}

void check_inputs(const std::filesystem::path& dir, Format format)
{
    std::filesystem::create_directories(dir);
    const auto pe = format == Format::Pe;
    for (const auto x64 : {false, true}) {
        const auto bytes = pe ? fixtures::pe(x64) : fixtures::elf(x64);
        check_mapping(success(load_bytes(bytes)), format, x64);
        const auto stem = (pe ? "pe" : "elf") + std::string(x64 ? "64" : "32");
        for (const auto& name : {stem + (pe ? (x64 ? ".dll" : ".exe") : ".elf"), stem}) {
            const auto path = dir / name;
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            out.close();
            CHECK(out.good());
            check_mapping(success(load_file(path)), format, x64);
            std::ifstream in(path, std::ios::binary);
            const Bytes after{std::istreambuf_iterator<char>(in), {}};
            CHECK(bytes == after);
        }
        Options options;
        options.format = format;
        options.start = Address{x64 ? 0x401020u : 0x401021u};
        const auto chosen = success(load_bytes(bytes, options));
        CHECK(chosen.start == options.start);
        CHECK(chosen.locate(*chosen.start).file_offset == FileOffset{(pe ? 0x220u : 0x1020u) + !x64});
    }
}

void check_pe()
{
    auto bytes = fixtures::pe(false);
    put(bytes, 0xa8, 0x1800);
    const auto outside = success(load_bytes(bytes));
    CHECK(!outside.start && outside.notices.at(0).code == NoticeCode::UnusableEntry);
    CHECK(outside.notices[0].address == Address{0x401800});
    CHECK(outside.locate(Address{0x401020}).file_offset == FileOffset{0x220});

    bytes = fixtures::pe(false);
    put(bytes, 0x180, 0);
    const auto empty = success(load_bytes(bytes));
    CHECK(empty.records.size() == 1 && !empty.start);
    CHECK(empty.notices.at(0).code == NoticeCode::EmptyVirtualSection);
    CHECK(empty.locate(Address{0x401020}).kind == LocationKind::Unmapped);

    bytes = fixtures::pe(false);
    bytes.resize(0x600);
    put(bytes, 0x86, 2, 2);
    put(bytes, 0xd0, 0x3000);
    std::copy_n(bytes.begin() + 0x178, 40, bytes.begin() + 0x1a0);
    std::copy_n(".data", 5, bytes.begin() + 0x1a0);
    put(bytes, 0x1ac, 0x2000);
    put(bytes, 0x1b4, 0x400);
    const auto two = success(load_bytes(bytes));
    CHECK(two.records.size() == 2 && two.records[1].name == ".data");
    CHECK(two.addresses(FileOffset{0x400}).value().at(0).address == Address{0x402000});
    CHECK(two.locate(Address{0x402000}).file_offset == FileOffset{0x400});
    CHECK(two.locate(Address{0x401000}).file_offset == FileOffset{0x200});

    put(bytes, 0x1ac, 0x1000); // The entry now has two conflicting file sources.
    const auto conflict = success(load_bytes(bytes));
    CHECK(!conflict.start && conflict.notices.at(0).code == NoticeCode::UnusableEntry);
    CHECK(conflict.locate(Address{0x401020}).kind == LocationKind::Conflict);
    Options options;
    options.start = Address{0x401020};
    CHECK(load_bytes(bytes, options).error().code == ErrorCode::InvalidStart);
}

void check_elf()
{
    auto bytes = fixtures::elf(true);
    bytes.resize(0x2060);
    put(bytes, 56, 3, 2);
    std::copy_n(bytes.begin() + 64, 56, bytes.begin() + 176);
    // The middle entry is PT_NULL and counts towards e_phnum, but has no mapping.
    put(bytes, 184, 0x2000, 8);
    put(bytes, 192, 0x402000, 8);
    put(bytes, 200, 0x402000, 8);
    const auto two = success(load_bytes(bytes));
    CHECK(two.records.size() == 2 && two.records[1].table_index == 2);
    CHECK(two.locate(Address{0x402000}).file_offset == FileOffset{0x2000});
    CHECK(two.addresses(FileOffset{0x2000}).value().at(0).address == Address{0x402000});
    put(bytes, 184, 0x1000, 8);
    const auto changed = success(load_bytes(bytes));
    CHECK(changed.locate(Address{0x402000}).file_offset == FileOffset{0x1000});
    CHECK(changed.locate(Address{0x401000}).file_offset == FileOffset{0x1000});
    CHECK(changed.addresses(FileOffset{0x1000}).value().size() == 2);
}

void check_errors()
{
    const auto old = success(load_bytes(fixtures::pe(false)));
    auto expect = [&](Bytes bytes, ErrorCode code, std::string_view field, Options options = {}) {
        const auto result = load_bytes(std::move(bytes), options);
        CHECK(!result.ok());
        const auto& error = result.error();
        if (error.code != code || error.field != field) {
            std::cerr << "Expected " << field << ", got " << error.field << ": " << error.reason << '\n';
        }
        CHECK(error.code == code && error.field == field && !error.reason.empty());
        CHECK(error.input_id && *error.input_id != old.view.input_id());
        CHECK(old.locate(*old.start).file_offset == FileOffset{0x220});
        return error;
    };
    auto bytes = fixtures::pe(false);
    bytes.resize(0x84);
    expect(bytes, ErrorCode::MalformedHeader, "COFF header");
    bytes = fixtures::pe(false);
    bytes.resize(0x19f);
    expect(bytes, ErrorCode::MalformedHeader, "section table");
    bytes = fixtures::elf(false);
    bytes.resize(83);
    expect(bytes, ErrorCode::MalformedHeader, "program header table");
    bytes = fixtures::elf(true);
    put(bytes, 32, UINT64_MAX, 8);
    expect(bytes, ErrorCode::MalformedHeader, "program header table");

    bytes = fixtures::pe(false);
    bytes.pop_back(); // All virtual bytes remain. Only the last byte of raw padding is missing.
    CHECK(expect(bytes, ErrorCode::OutOfRange, "SizeOfRawData").file_offset == FileOffset{0x200});
    bytes = fixtures::elf(false);
    bytes.resize(0x1081);
    put(bytes, 68, 0x81);
    expect(bytes, ErrorCode::InvalidMapping, "p_filesz");
    bytes = fixtures::elf(true);
    bytes.pop_back();
    expect(bytes, ErrorCode::OutOfRange, "p_filesz");

    bytes = fixtures::pe(false);
    put(bytes, 0xb4, 0xfffff000);
    expect(bytes, ErrorCode::AddressOverflow, "VirtualAddress");
    bytes = fixtures::elf(true);
    put(bytes, 80, UINT64_MAX - 0x7e, 8);
    expect(bytes, ErrorCode::AddressOverflow, "address");

    bytes = fixtures::elf(false);
    put(bytes, 52, 0);
    expect(bytes, ErrorCode::InvalidMapping, "PT_LOAD");

    bytes = fixtures::pe(false);
    put(bytes, 0x84, 0xaa64, 2);
    CHECK(expect(bytes, ErrorCode::UnsupportedArch, "Machine").field_value == 0xaa64);
    bytes = fixtures::elf(true);
    bytes[5] = 2;
    expect(bytes, ErrorCode::UnsupportedArch, "EI_DATA");
    bytes = fixtures::elf(false);
    put(bytes, 18, 62, 2);
    CHECK(expect(bytes, ErrorCode::UnsupportedArch, "e_machine").file_offset == FileOffset{18});

    Options options;
    options.start = Address{0x401060};
    CHECK(expect(fixtures::elf(false), ErrorCode::InvalidStart, "start", options).address == options.start);
    CHECK(success(load_bytes(fixtures::pe(false))).start == old.start);
}
} // namespace

int main(int argc, char** argv)
{
    return run_test([&] {
        CHECK(argc == 3);
        const std::string_view id{argv[1]};
        if (id == "T01") {
            check_inputs(argv[2], Format::Pe);
            check_pe();
        } else if (id == "T02") {
            check_inputs(argv[2], Format::Elf);
            check_elf();
        } else {
            CHECK(id == "T04");
            check_errors();
        }
    });
}
