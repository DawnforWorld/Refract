#include <refract/loader.hpp>

#include <fstream>
#include <limits>
#include <new>
#include <utility>

namespace refract::loader {
namespace {

Error mapping_error(const image::Error& error)
{
    auto stage = Stage::Mapping;
    auto code = ErrorCode::InvalidMapping;
    auto field = error.field;
    switch (error.code) {
    case image::ErrorCode::UnsupportedArch:
        code = ErrorCode::UnsupportedArch;
        break;
    case image::ErrorCode::OutOfRange:
        code = ErrorCode::OutOfRange;
        if (field == "file_length") {
            field = "length";
        }
        break;
    case image::ErrorCode::AddressOverflow:
        code = ErrorCode::AddressOverflow;
        field = "base";
        break;
    case image::ErrorCode::InvalidStart:
        code = ErrorCode::InvalidStart;
        stage = Stage::Start;
        break;
    default:
        break;
    }
    return {stage, code, field, error.reason, error.input_id, error.address, error.file_offset,
            error.region_id};
}

Result<LoadedImage> load_raw(image::Input input, const Options& options)
{
    if (!options.mode) {
        return Error{Stage::Mapping, ErrorCode::ModeRequired, "mode", "Select x86 or x64", input.id()};
    }
    const auto offset = options.file_offset.value();
    if (offset > input.size()) {
        return Error{Stage::Mapping, ErrorCode::OutOfRange, "file_offset", "Offset exceeds input",
                     input.id(), {}, options.file_offset};
    }
    const auto length = options.length.value_or(input.size() - offset);
    if (length == 0) {
        return Error{Stage::Mapping, ErrorCode::InvalidMapping, "length", "Empty BIN mapping",
                     input.id(), {}, options.file_offset};
    }

    const image::Region region{options.base, length, options.file_offset, length};
    auto view = image::Image::create(std::move(input), *options.mode, {region});
    if (!view.ok()) {
        return mapping_error(view.error());
    }
    const auto start = view.value().check_start(options.start.value_or(image::Address{0}));
    if (!start.ok()) {
        return mapping_error(start.error());
    }
    return LoadedImage{std::move(view).value(), Format::Bin, start.value()};
}

} // namespace

Options Options::raw(std::optional<image::Mode> mode)
{
    Options options;
    options.format = Format::Bin;
    options.mode = mode;
    options.start = image::Address{0};
    return options;
}

std::optional<RawRange> LoadedImage::raw_range() const
{
    if (format != Format::Bin || view.regions().size() != 1) {
        return std::nullopt;
    }
    const auto& region = view.regions().front();
    if (region.memory_length == 0 || region.memory_length != region.file_length) {
        return std::nullopt;
    }
    // Image::create has already checked the inclusive end.
    const image::Address last{region.address.value() + (region.memory_length - 1)};
    return RawRange{region.address, last, region.file_offset, region.file_length};
}

Result<LoadedImage> load_bytes(std::vector<std::uint8_t> bytes, const Options& options)
{
    if (bytes.empty()) {
        return Error{Stage::Read, ErrorCode::EmptyInput, "input", "No bytes to load"};
    }
    try {
        image::Input input{std::move(bytes)};
        if (options.format == Format::Bin) {
            return load_raw(std::move(input), options);
        }
        // Raw data must never be selected by extension or as a fallback for an unknown header.
        return Error{Stage::Identify, ErrorCode::UnknownFormat, "format",
                     "No supported header recognized", input.id()};
    } catch (const std::bad_alloc&) {
        return Error{Stage::Mapping, ErrorCode::LimitReached, "input", "Not enough memory to map input"};
    }
}

Result<LoadedImage> load_file(const std::filesystem::path& path, const Options& options)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto end = file.tellg();
    if (end < 0 || !file.seekg(0)) {
        return Error{Stage::Read, ErrorCode::ReadFailed, "path", "Cannot open or seek the input"};
    }
    const auto length = static_cast<std::uint64_t>(end);
    std::vector<std::uint8_t> bytes;
    if (length > bytes.max_size() ||
        length > static_cast<std::uint64_t>(std::numeric_limits<std::streamsize>::max())) {
        return Error{Stage::Read, ErrorCode::LimitReached, "input", "File is too large to read"};
    }
    try {
        bytes.resize(static_cast<std::size_t>(length));
    } catch (const std::bad_alloc&) {
        return Error{Stage::Read, ErrorCode::LimitReached, "input", "Not enough memory to read file"};
    }
    if (length != 0 && !file.read(reinterpret_cast<char*>(bytes.data()),
                                  static_cast<std::streamsize>(length))) {
        return Error{Stage::Read, ErrorCode::ReadFailed, "input", "Incomplete file read"};
    }
    return load_bytes(std::move(bytes), options);
}

} // namespace refract::loader
