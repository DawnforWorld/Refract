#include "structured.hpp" // Private parser replacement point, never exported to callers.
#include "check.hpp"
#include "formats.hpp"

#include <limits>

namespace {
using namespace refract;
using namespace refract::loader;
using image::Address;
using image::FileOffset;
using image::LocationKind;

detail::Parsed fixed(Format format)
{
    if (format == Format::Pe) {
        return {0x400000, 0x1020, {{0x1000, 0x200, 0x200, 0x60, 0x60000020, 0, ".text"}}};
    }
    return {0, 0x401020, {{0x401000, 0x1000, 0x60, 0x80, 5, 1, {}}}};
}

void check_replacement()
{
    for (const auto format : {Format::Pe, Format::Elf}) {
        const bool pe = format == Format::Pe;
        image::Input input{pe ? fixtures::pe(false) : fixtures::elf(false)};
        auto raw = fixed(format);
        auto load = [&] {
            return detail::load_with(input, {}, [&](const auto& snapshot, Format detected) {
                CHECK(detected == format && snapshot.data() == input.data());
                return raw;
            });
        };

        const auto file = load().value();
        CHECK(file.view.input_id() == input.id() && file.start == Address{0x401020});
        const FileOffset expected{pe ? 0x220u : 0x1020u};
        CHECK(file.locate(*file.start).file_offset == expected);
        CHECK(file.addresses(expected).value().at(0).address == *file.start);
        const auto tail = file.locate(Address{0x401060});
        CHECK(tail.kind == (pe ? LocationKind::Unmapped : LocationKind::ZeroFill));
        CHECK(!tail.file_offset);

        raw.records.front().file_size = pe ? 0x201 : 0x81;
        CHECK(load().error().code == (pe ? ErrorCode::OutOfRange : ErrorCode::InvalidMapping));
        raw.records.clear();
        CHECK(load().error().code == ErrorCode::MalformedHeader);
    }

    const image::Input unknown{{0x01, 0x02}};
    const auto result = detail::load_with(unknown, {}, [](const auto&, Format) -> Result<detail::Parsed> {
        throw std::logic_error("The parser was called before identifying the input");
    });
    CHECK(result.error().code == ErrorCode::UnknownFormat);
}

enum class Fault { Version, Length, Capacity, ChangedCount, ChangedHeader, TooMany, Missing, Valid };

template<Fault fault>
abi::Status respond(abi::Kind kind, const std::uint8_t*, std::uint64_t, abi::Header* header,
                    abi::Record* records, std::uint32_t capacity) noexcept
{
    if (kind != abi::Kind::Pe) {
        return abi::Status::Failed;
    }
    header->count = 1;
    header->image_base = 0x400000;
    header->entry = 0x1020;
    if constexpr (fault == Fault::Missing) {
        header->count = 0; // Same count twice, but disagrees with NumberOfSections.
    } else if constexpr (fault == Fault::Version) {
        ++header->version;
    } else if constexpr (fault == Fault::TooMany) {
        header->count = std::numeric_limits<std::uint32_t>::max();
    } else if (records) {
        if (capacity != 1 || fault == Fault::Capacity) {
            return abi::Status::InsufficientCapacity;
        }
        *records = {0x1000, 0x200, 0x200, 0x60, 0x60000020, 0, ".text"};
        if constexpr (fault == Fault::ChangedCount) {
            ++header->count;
        } else if constexpr (fault == Fault::ChangedHeader) {
            ++header->entry;
        } else if constexpr (fault == Fault::Length) {
            ++header->record_size;
        }
    }
    return abi::Status::Ok;
}

void check_protocol()
{
    image::Input input{fixtures::pe(false)};
    auto load = [&](abi::Read read) {
        return detail::load_with(input, {}, [read](const auto& bytes, Format format) {
            return detail::read_records(bytes, format, read);
        });
    };
    for (const auto read : {respond<Fault::Version>, respond<Fault::Length>, respond<Fault::Capacity>,
                            respond<Fault::ChangedCount>, respond<Fault::ChangedHeader>,
                            respond<Fault::TooMany>}) {
        const auto error = load(read).error();
        CHECK(error.stage == Stage::Parse && error.code == ErrorCode::BackendFailure);
    }
    CHECK(load(respond<Fault::Missing>).error().code == ErrorCode::MalformedHeader);
    CHECK(load(respond<Fault::Valid>).value().start == Address{0x401020});
}

void check_without_dll()
{
    // This executable lives in a separate directory, without the format adapter.
    const auto bin = load_bytes(fixtures::pe(false), Options::raw_x86()).value();
    CHECK(bin.format == Format::Bin && bin.start == Address{0});
    CHECK(load_bytes(fixtures::pe(false)).error().code == ErrorCode::BackendFailure);
    CHECK(load_bytes(fixtures::elf(true)).error().code == ErrorCode::BackendFailure);
    CHECK(bin.locate(Address{1}).file_offset == FileOffset{1});
    CHECK(load_bytes(fixtures::elf(true), Options::raw_x64()).ok());
}
} // namespace

int main(int argc, char** argv)
{
    return run_test([&] {
        CHECK(argc == 2);
        const std::string_view test{argv[1]};
        if (test == "replacement") {
            check_replacement();
        } else if (test == "protocol") {
            check_protocol();
        } else {
            CHECK(test == "missing_dll");
            check_without_dll();
        }
    });
}
