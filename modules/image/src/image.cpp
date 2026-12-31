#include <refract/image.hpp>

#include <algorithm>
#include <atomic>
#include <limits>

namespace refract::image {
namespace {

std::uint64_t next_id() noexcept
{
    static std::atomic<std::uint64_t> sequence{1};
    return sequence.fetch_add(1, std::memory_order_relaxed);
}

std::optional<Error> validate(const Region& region, std::size_t index, const Input& input,
                              std::uint64_t max_address)
{
    const auto fail = [&](ErrorCode code, std::string_view field, std::string_view reason) {
        return Error{code, field, reason, input.id(), index, region.address, region.file_offset};
    };
    if (region.file_length > region.memory_length) {
        return fail(ErrorCode::InvalidMapping, "file_length", "File data exceeds the mapped length");
    }
    const auto offset = region.file_offset.value();
    if (region.file_length != 0) {
        if (offset > input.size()) {
            return fail(ErrorCode::OutOfRange, "file_offset", "Offset is past the end of the input");
        }
        if (region.file_length > input.size() - offset) {
            return fail(ErrorCode::OutOfRange, "file_length", "File range exceeds the input");
        }
    }

    // Check the inclusive last address. A valid range can end at UINT64_MAX.
    const auto base = region.address.value();
    if (base > max_address ||
        (region.memory_length != 0 && region.memory_length - 1 > max_address - base)) {
        return fail(ErrorCode::AddressOverflow, "address", "Mapping exceeds the address width");
    }
    return std::nullopt;
}

} // namespace

struct Image::State {
    Input input;
    Mode mode;
    std::vector<Region> regions;
    std::uint64_t version;
};

Input::Input(std::vector<std::uint8_t> bytes)
    : bytes_(std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes))), id_(next_id())
{
}

Result<Image> Image::create(Input input, Mode mode, std::vector<Region> regions)
{
    if (mode != Mode::x86 && mode != Mode::x64) {
        return Error{ErrorCode::UnsupportedArch, "mode", "Unsupported instruction mode", input.id()};
    }
    const auto maximum = mode == Mode::x86 ? std::numeric_limits<std::uint32_t>::max()
                                           : std::numeric_limits<std::uint64_t>::max();
    for (std::size_t i = 0; i < regions.size(); ++i) {
        if (auto error = validate(regions[i], i, input, maximum)) {
            return *error;
        }
    }
    return Image{std::make_shared<const State>(
        State{std::move(input), mode, std::move(regions), next_id()})};
}

Mode Image::mode() const noexcept { return state_->mode; }
std::uint64_t Image::input_id() const noexcept { return state_->input.id(); }
std::uint64_t Image::version() const noexcept { return state_->version; }
const std::vector<Region>& Image::regions() const noexcept { return state_->regions; }

Location Image::locate(Address address) const
{
    Location result;
    const auto x = address.value();
    // Work in distances. Neither an end address nor an end sentinel needs to fit in 64 bits.
    auto remaining = std::numeric_limits<std::uint64_t>::max();
    for (std::size_t i = 0; i < regions().size(); ++i) {
        const auto& region = regions()[i];
        if (region.memory_length == 0) {
            continue;
        }
        const auto base = region.address.value();
        if (x < base) {
            remaining = std::min(remaining, base - x);
            continue;
        }
        const auto delta = x - base;
        if (delta >= region.memory_length) {
            continue;
        }
        const bool backed = delta < region.file_length;
        remaining = std::min(remaining, (backed ? region.file_length : region.memory_length) - delta);
        std::optional<FileOffset> offset;
        if (backed) {
            offset = FileOffset{region.file_offset.value() + delta};
        }

        if (result.sources.empty()) {
            result.kind = backed ? LocationKind::File : LocationKind::ZeroFill;
            result.file_offset = offset;
        } else if (result.file_offset != offset) {
            // Equal byte values at different offsets do not imply a unique source.
            result.kind = LocationKind::Conflict;
            result.file_offset.reset();
        }
        result.sources.push_back(i);
    }
    if (!result.sources.empty()) {
        result.contiguous = remaining;
    }
    return result;
}

Result<Address> Image::check_start(Address address) const
{
    const auto kind = locate(address).kind;
    if (kind == LocationKind::File) {
        return address;
    }
    const auto reason = kind == LocationKind::ZeroFill ? "Start is in zero-filled memory"
                      : kind == LocationKind::Conflict ? "Start has conflicting sources"
                                                      : "Start is not mapped";
    return Error{ErrorCode::InvalidStart, "start", reason, input_id(), {}, address};
}

Result<std::vector<MappingHit>> Image::addresses(FileOffset pos) const
{
    if (pos.value() >= state_->input.size()) {
        return Error{ErrorCode::OutOfRange, "file_offset", "Offset is outside the input",
                     input_id(), {}, {}, pos};
    }
    std::vector<MappingHit> hits;
    for (std::size_t i = 0; i < regions().size(); ++i) {
        const auto& region = regions()[i];
        if (pos.value() < region.file_offset.value()) {
            continue;
        }
        const auto delta = pos.value() - region.file_offset.value();
        if (delta < region.file_length) {
            hits.push_back({Address{region.address.value() + delta}, i});
        }
    }
    std::sort(hits.begin(), hits.end(), [](const MappingHit& a, const MappingHit& b) {
        if (a.address != b.address) {
            return a.address.value() < b.address.value();
        }
        return a.region_id < b.region_id;
    });
    return hits;
}

Result<ReadSlice> Image::read(Address address, std::size_t limit) const
{
    auto location = locate(address);
    if (limit == 0) {
        return ReadSlice{std::move(location), 0, {}};
    }
    if (location.kind == LocationKind::Unmapped) {
        return Error{ErrorCode::Unmapped, "address", "Address is not mapped", input_id(), {}, address};
    }
    if (location.kind == LocationKind::Conflict) {
        return Error{ErrorCode::Conflict, "address", "Conflicting sources", input_id(), {}, address};
    }
    const auto length = std::min<std::size_t>(limit, location.contiguous);
    std::shared_ptr<const std::uint8_t> data;
    if (location.file_offset) {
        const auto& bytes = state_->input.bytes_;
        data = std::shared_ptr<const std::uint8_t>{bytes, bytes->data() + location.file_offset->value()};
    }
    return ReadSlice{std::move(location), length, std::move(data)};
}

} // namespace refract::image
