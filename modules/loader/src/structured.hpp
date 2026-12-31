#pragma once

#include <refract/loader.hpp>
#include "adapters/format_api.hpp"

#include <functional>

namespace refract::loader::detail {

struct Layout {
    Format format;
    FileKind kind;
    image::Mode mode;
    std::uint16_t record_count;
    image::FileOffset table;
};

Result<Layout> identify(const image::Input& input, Format requested);

struct Parsed {
    std::uint64_t image_base;
    std::uint64_t entry;
    std::vector<abi::Record> records;
};

using Parse = std::function<Result<Parsed>(const image::Input&, Format)>;

Error mapping_error(const image::Error& error, Format format);
Result<LoadedImage> load_with(image::Input input, const Options& options, const Parse& parse);
Result<Parsed> parse_formats(const image::Input& input, Format format);
Result<Parsed> read_records(const image::Input& input, Format format, abi::Read read);

} // namespace refract::loader::detail
