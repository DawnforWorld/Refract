#include "structured.hpp"

#include <algorithm>
#include <limits>

namespace refract::loader::detail {
namespace {

void select_entry(LoadedImage& loaded, std::uint64_t limit)
{
    const auto entry = *loaded.raw_entry;
    const auto base = loaded.image_base ? loaded.image_base->value() : 0;
    if (entry == 0) {
        loaded.notices.push_back({NoticeCode::NoEntry});
        return;
    }
    if (entry > limit - base) {
        loaded.notices.push_back({NoticeCode::UnusableEntry});
        return;
    }
    const image::Address address{base + entry};
    if (loaded.view.check_start(address).ok()) {
        loaded.start = address;
    } else {
        loaded.notices.push_back({NoticeCode::UnusableEntry, {}, address});
    }
}

Result<LoadedImage> map_records(image::Input input, const Layout& layout, const Parsed& parsed,
                                std::optional<image::Address> start)
{
    const bool pe = layout.format == Format::Pe;
    if (parsed.records.size() != layout.record_count) {
        return Error{Stage::Parse, ErrorCode::MalformedHeader,
                     pe ? "NumberOfSections" : "e_phnum", "Parsed count differs from file header",
                     input.id(), {}, layout.table};
    }

    const auto limit = layout.mode == image::Mode::x86 ? std::numeric_limits<std::uint32_t>::max()
                                                        : std::numeric_limits<std::uint64_t>::max();
    const auto base = pe ? parsed.image_base : 0;
    if (base > limit) {
        return Error{Stage::Mapping, ErrorCode::AddressOverflow, "ImageBase",
                     "Base exceeds address width", input.id(), {}, {}, {}, base};
    }

    std::vector<image::Region> regions;
    std::vector<RegionInfo> summaries;
    std::vector<Notice> notices;
    for (std::size_t i = 0; i < parsed.records.size(); ++i) {
        const auto& rec = parsed.records[i];
        if (!pe && rec.type != 1) { // PT_LOAD
            continue;
        }
        const auto id = regions.size();
        const image::FileOffset offset{rec.offset};
        if (rec.address > limit - base) {
            return Error{Stage::Mapping, ErrorCode::AddressOverflow, "VirtualAddress",
                         "Region start exceeds address width", input.id(), {}, offset, id, rec.address};
        }
        const image::Address address{base + rec.address};
        if (!pe && rec.file_size > rec.memory_size) {
            return Error{Stage::Mapping, ErrorCode::InvalidMapping, "p_filesz",
                         "p_filesz exceeds p_memsz", input.id(), address, offset, id, rec.file_size};
        }
        // PE alignment padding must exist in the input, even when excluded from the image.
        if (rec.file_size && (rec.offset > input.size() || rec.file_size > input.size() - rec.offset)) {
            return Error{Stage::Mapping, ErrorCode::OutOfRange, pe ? "SizeOfRawData" : "p_filesz",
                         "Declared file range exceeds the input", input.id(), address, offset, id,
                         rec.file_size};
        }
        if (pe && !rec.memory_size && rec.file_size) {
            notices.push_back({NoticeCode::EmptyVirtualSection, id, address});
        }
        regions.push_back({address, rec.memory_size, offset, std::min(rec.file_size, rec.memory_size)});
        const auto name_end = std::find(rec.name, rec.name + sizeof(rec.name), '\0');
        summaries.push_back({i, pe ? std::string(rec.name, name_end) : "PT_LOAD",
                             rec.flags, rec.file_size});
    }
    if (regions.empty()) {
        return Error{Stage::Mapping, ErrorCode::InvalidMapping, "PT_LOAD",
                     "No loadable segments", input.id(), {}, layout.table};
    }

    auto view = image::Image::create(std::move(input), layout.mode, std::move(regions));
    if (!view.ok()) {
        return mapping_error(view.error(), layout.format);
    }
    LoadedImage loaded{std::move(view).value(), layout.format, {}, layout.kind};
    if (pe) {
        loaded.image_base = image::Address{base};
    }
    loaded.raw_entry = parsed.entry;
    loaded.records = std::move(summaries);
    loaded.notices = std::move(notices);
    select_entry(loaded, limit);
    if (start) {
        const auto selected = loaded.view.check_start(*start);
        if (!selected.ok()) {
            return mapping_error(selected.error(), layout.format);
        }
        loaded.start = *start;
    }
    return loaded;
}

} // namespace

Result<LoadedImage> load_with(image::Input input, const Options& options, const Parse& parse)
{
    const auto layout = identify(input, options.format);
    if (!layout.ok()) {
        return layout.error();
    }
    const auto parsed = parse(input, layout.value().format);
    if (!parsed.ok()) {
        return parsed.error();
    }
    return map_records(std::move(input), layout.value(), parsed.value(), options.start);
}

} // namespace refract::loader::detail
