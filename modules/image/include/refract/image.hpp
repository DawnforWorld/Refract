#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace refract::image {

enum class Mode { x86, x64 };

class Address {
public:
    constexpr explicit Address(std::uint64_t value) noexcept : value_(value) {}
    [[nodiscard]] constexpr std::uint64_t value() const noexcept { return value_; }
    friend constexpr bool operator==(Address a, Address b) noexcept { return a.value_ == b.value_; }
    friend constexpr bool operator!=(Address a, Address b) noexcept { return !(a == b); }

private:
    std::uint64_t value_;
};

class FileOffset {
public:
    constexpr explicit FileOffset(std::uint64_t value) noexcept : value_(value) {}
    [[nodiscard]] constexpr std::uint64_t value() const noexcept { return value_; }
    friend constexpr bool operator==(FileOffset a, FileOffset b) noexcept { return a.value_ == b.value_; }
    friend constexpr bool operator!=(FileOffset a, FileOffset b) noexcept { return !(a == b); }

private:
    std::uint64_t value_;
};

// Copies share the immutable input. The id identifies this capture, not a file path or digest.
class Input {
public:
    explicit Input(std::vector<std::uint8_t> bytes);
    [[nodiscard]] std::uint64_t id() const noexcept { return id_; }
    [[nodiscard]] std::size_t size() const noexcept { return bytes_->size(); }
    [[nodiscard]] const std::uint8_t* data() const noexcept { return bytes_->data(); }

private:
    friend class Image;
    std::shared_ptr<const std::vector<std::uint8_t>> bytes_;
    std::uint64_t id_;
};

struct Region {
    Address address;
    std::uint64_t memory_length;
    FileOffset file_offset;
    std::uint64_t file_length;
};

enum class LocationKind { File, ZeroFill, Unmapped, Conflict };

struct Location {
    LocationKind kind{LocationKind::Unmapped};
    std::optional<FileOffset> file_offset;
    std::uint64_t contiguous{}; // Bytes until the next change of sources or backing.
    std::vector<std::size_t> sources; // Indices in the original region list.
};

struct MappingHit {
    Address address;
    std::size_t region_id;
};

enum class ErrorCode {
    UnsupportedArch, InvalidMapping, AddressOverflow, OutOfRange, InvalidStart, Unmapped, Conflict
};

struct Error {
    ErrorCode code;
    std::string_view field;  // Literal names and reasons are valid for the program lifetime.
    std::string_view reason;
    std::uint64_t input_id;
    std::optional<std::size_t> region_id{};
    std::optional<Address> address{};
    std::optional<FileOffset> file_offset{};
};

// Inspect ok() before selecting the matching alternative. A temporary yields an owned value.
template<class T, class E = Error>
class [[nodiscard]] Result {
public:
    Result(T value) : data_(std::move(value)) {}
    Result(E error) : data_(std::move(error)) {}

    [[nodiscard]] bool ok() const noexcept { return std::holds_alternative<T>(data_); }
    [[nodiscard]] const T& value() const & { return std::get<T>(data_); }
    [[nodiscard]] T value() && { return std::get<T>(std::move(data_)); }
    [[nodiscard]] const E& error() const & { return std::get<E>(data_); }
    [[nodiscard]] E error() && { return std::get<E>(std::move(data_)); }

private:
    std::variant<T, E> data_;
};

// Retains file bytes after the Image is released. Zero-filled and empty slices have no pointer.
class ReadSlice {
public:
    [[nodiscard]] const std::uint8_t* data() const noexcept { return data_.get(); }
    [[nodiscard]] std::size_t size() const noexcept { return size_; }
    [[nodiscard]] const Location& location() const noexcept { return location_; }

private:
    friend class Image;
    ReadSlice(Location location, std::size_t size, std::shared_ptr<const std::uint8_t> data)
        : location_(std::move(location)), size_(size), data_(std::move(data)) {}

    Location location_;
    std::size_t size_;
    std::shared_ptr<const std::uint8_t> data_;
};

// Each successful create gives a new mapping version. Copies share the same read-only state.
class Image {
public:
    static Result<Image> create(Input input, Mode mode, std::vector<Region> regions);

    [[nodiscard]] Mode mode() const noexcept;
    [[nodiscard]] std::uint64_t input_id() const noexcept;
    [[nodiscard]] std::uint64_t version() const noexcept;
    [[nodiscard]] const std::vector<Region>& regions() const noexcept;

    [[nodiscard]] Location locate(Address address) const;
    Result<Address> check_start(Address address) const;
    Result<std::vector<MappingHit>> addresses(FileOffset pos) const;
    Result<ReadSlice> read(Address address, std::size_t limit) const;

private:
    struct State;
    explicit Image(std::shared_ptr<const State> state) : state_(std::move(state)) {}
    std::shared_ptr<const State> state_;
};

} // namespace refract::image
