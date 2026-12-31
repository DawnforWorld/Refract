#include <refract/image.hpp>

#include "check.hpp"

#include <limits>
#include <type_traits>

namespace {

using namespace refract::image;
static_assert(!std::is_convertible_v<FileOffset, Address>);
static_assert(!std::is_convertible_v<Address, FileOffset>);
static_assert(!std::is_convertible_v<std::uint64_t, Address>);
static_assert(!std::is_convertible_v<std::uint64_t, FileOffset>);

void boundaries()
{
    const Input bytes{{0x11, 0x22, 0x33}};
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    for (auto mode : {Mode::x86, Mode::x64}) {
        const auto last = mode == Mode::x86 ? 0xFFFFFFFFULL : maximum;
        const Region valid{Address{last - 1}, 2, FileOffset{1}, 2};
        const auto view = Image::create(bytes, mode, {valid}).value();
        const auto hit = view.locate(Address{last});
        CHECK(hit.file_offset == FileOffset{2});
        CHECK(hit.contiguous == 1);
        CHECK(view.addresses(FileOffset{2}).value().at(0).address == Address{last});
        CHECK(view.read(Address{last}, 8).value().size() == 1);
        CHECK(view.locate(Address{0}).kind == LocationKind::Unmapped);
        auto past_end = valid;
        ++past_end.memory_length;
        const auto invalid = Image::create(bytes, mode, {valid, past_end});
        CHECK(invalid.error().code == ErrorCode::AddressOverflow);
        CHECK(invalid.error().region_id == 1);
        CHECK(invalid.error().input_id == bytes.id());
        CHECK(invalid.error().address == valid.address);
    }
    const Region above32{Address{0x100000000}, 1, FileOffset{0}, 1};
    CHECK(Image::create(bytes, Mode::x86, {above32}).error().code == ErrorCode::AddressOverflow);
    const Region overfile{Address{0}, 2, FileOffset{maximum}, 2};
    CHECK(Image::create(bytes, Mode::x64, {overfile}).error().code == ErrorCode::OutOfRange);
    const Region oversized{Address{0}, maximum, FileOffset{2}, maximum};
    CHECK(Image::create(bytes, Mode::x64, {oversized}).error().code == ErrorCode::OutOfRange);
    const Region inconsistent{Address{0}, 1, FileOffset{0}, 2};
    CHECK(Image::create(bytes, Mode::x64, {inconsistent}).error().code == ErrorCode::InvalidMapping);
}

void sources_and_versions()
{
    Input input{std::vector<std::uint8_t>(0x30)};
    const Region high{Address{0x2000}, 1, FileOffset{0x10}, 1};
    const Region low{Address{0x1000}, 1, FileOffset{0x10}, 1};
    const auto view = Image::create(input, Mode::x64, {high, low}).value();
    const auto hits = view.addresses(FileOffset{0x10}).value();
    CHECK(hits.size() == 2);
    CHECK(hits[0].address == low.address && hits[0].region_id == 1);
    CHECK(hits[1].address == high.address && hits[1].region_id == 0);
    CHECK(view.addresses(FileOffset{0x11}).value().empty());
    CHECK(view.addresses(FileOffset{0x30}).error().code == ErrorCode::OutOfRange);

    const auto alias = Image::create(input, Mode::x86, {high, low, low}).value();
    CHECK(alias.input_id() == view.input_id());
    CHECK(alias.version() != view.version());
    CHECK(alias.mode() == Mode::x86 && view.mode() == Mode::x64);
    const auto same = alias.locate(low.address);
    CHECK(same.file_offset == low.file_offset);
    CHECK(same.sources == std::vector<std::size_t>({1, 2}));
    CHECK(alias.addresses(low.file_offset).value().at(1).region_id == 2);
    CHECK(alias.check_start(low.address).ok());

    const Region other{low.address, 1, FileOffset{0x20}, 1};
    const Region zero{low.address, 1, FileOffset{0}, 0};
    for (const auto& alternative : {other, zero}) {
        const auto conflict = Image::create(input, Mode::x64, {low, alternative, low}).value();
        const auto location = conflict.locate(low.address);
        CHECK(location.kind == LocationKind::Conflict);
        CHECK(!location.file_offset);
        CHECK(location.sources.size() == 3);
        CHECK(conflict.addresses(low.file_offset).value().size() == 2);
        CHECK(conflict.read(low.address, 1).error().code == ErrorCode::Conflict);
        CHECK(conflict.check_start(low.address).error().code == ErrorCode::InvalidStart);
        CHECK(view.locate(low.address).sources.size() == 1);
    }
}

void overlapping_ranges()
{
    // At +2 two file sources coincide. At +3 one becomes zero-fill, then drops out at +5.
    const auto view = Image::create(Input{{0x10, 0x11, 0x12, 0x13, 0x14, 0x15}}, Mode::x64,
        {{Address{0}, 8, FileOffset{0}, 6}, {Address{2}, 3, FileOffset{2}, 1}}).value();
    CHECK(view.read(Address{0}, 8).value().size() == 2);
    CHECK(view.read(Address{2}, 8).value().size() == 1);
    const auto conflicting = view.locate(Address{3});
    CHECK(conflicting.kind == LocationKind::Conflict && conflicting.contiguous == 2);
    CHECK(!conflicting.file_offset);
    CHECK(view.read(Address{4}, 1).error().code == ErrorCode::Conflict);
    CHECK(view.addresses(FileOffset{4}).value().at(0).address == Address{4});
    const auto tail = view.read(Address{5}, 8).value();
    CHECK(tail.size() == 1 && tail.data()[0] == 0x15);
    CHECK(view.locate(Address{6}).kind == LocationKind::ZeroFill);
    CHECK(view.locate(Address{7}).contiguous == 1);
    CHECK(view.locate(Address{8}).kind == LocationKind::Unmapped);
}

void limited_reads()
{
    const auto view = Image::create(Input{{0x11, 0x22, 0x33, 0x44}}, Mode::x64,
        {{Address{0}, 6, FileOffset{0}, 4}, {Address{2}, 1, FileOffset{2}, 1}}).value();
    const auto prefix = view.read(Address{0}, 10).value();
    CHECK(prefix.size() == 2 && prefix.data()[1] == 0x22);
    CHECK(prefix.location().file_offset == FileOffset{0});
    CHECK(view.read(Address{0}, 1).value().size() == 1);
    CHECK(view.locate(Address{2}).contiguous == 1);
    CHECK(view.locate(Address{3}).contiguous == 1);

    const auto zeros = view.read(Address{4}, 5).value();
    CHECK(zeros.location().kind == LocationKind::ZeroFill);
    CHECK(zeros.size() == 2 && zeros.data() == nullptr);
    CHECK(!zeros.location().file_offset);
    CHECK(view.check_start(Address{4}).error().code == ErrorCode::InvalidStart);
    CHECK(view.read(Address{6}, 1).error().code == ErrorCode::Unmapped);
    CHECK(view.read(Address{6}, 0).value().size() == 0);
    CHECK(view.read(Address{0}, 0).value().data() == nullptr);

    const auto detached = Image::create(Input{{0xCA, 0xFE}}, Mode::x86,
        {{Address{0x10}, 2, FileOffset{0}, 2}}).value().read(Address{0x10}, 2).value();
    CHECK(detached.size() == 2);
    CHECK(detached.data()[0] == 0xCA && detached.data()[1] == 0xFE);
}

} // namespace

int main()
{
    return run_test([] {
        boundaries();
        sources_and_versions();
        overlapping_ranges();
        limited_reads();
    });
}
