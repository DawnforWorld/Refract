#pragma once

#include <refract/image.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace refract::loader {

enum class Format { Auto, Bin };

struct Options {
    Format format{Format::Auto};
    std::optional<image::Mode> mode;
    image::FileOffset file_offset{0};
    std::optional<std::uint64_t> length; // Omitted means the rest of this input.
    image::Address base{0};
    std::optional<image::Address> start;

    // Raw mode is always opt-in. A missing instruction mode must be chosen by the caller.
    [[nodiscard]] static Options raw(std::optional<image::Mode> mode = std::nullopt);
    [[nodiscard]] static Options raw_x86() { return raw(image::Mode::x86); }
    [[nodiscard]] static Options raw_x64() { return raw(image::Mode::x64); }
};

enum class Stage { Read, Identify, Mapping, Start };
enum class ErrorCode {
    ReadFailed, EmptyInput, UnknownFormat, UnsupportedArch, ModeRequired,
    OutOfRange, InvalidMapping, AddressOverflow, InvalidStart, LimitReached
};

struct Error {
    Stage stage;
    ErrorCode code;
    std::string_view field; // Diagnostic strings refer to static storage.
    std::string_view reason;
    std::optional<std::uint64_t> input_id{};
    std::optional<image::Address> address{};
    std::optional<image::FileOffset> file_offset{};
    std::optional<std::size_t> region_id{};
};

template<class T>
using Result = image::Result<T, Error>;

struct RawRange {
    image::Address first;
    image::Address last; // Inclusive, even when the mapping ends at the top of address space.
    image::FileOffset file_offset;
    std::uint64_t length;
};

struct LoadedImage {
    image::Image view;
    Format format;
    std::optional<image::Address> start;

    [[nodiscard]] std::optional<RawRange> raw_range() const;
    [[nodiscard]] image::Location locate(image::Address address) const { return view.locate(address); }
    image::Result<std::vector<image::MappingHit>> addresses(image::FileOffset offset) const
    {
        return view.addresses(offset);
    }
};

// Reads a single snapshot. Keep the returned view to reuse the exact bytes that were checked.
Result<LoadedImage> load_file(const std::filesystem::path& path, const Options& options = {});
Result<LoadedImage> load_bytes(std::vector<std::uint8_t> bytes, const Options& options = {});

} // namespace refract::loader
