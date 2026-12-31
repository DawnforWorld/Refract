#pragma once

#include <cstdint>
#include <type_traits>

// Private wire format. Both sides use the same fixed-width, caller-owned
// records. No CRT-managed objects, borrowed strings or exceptions cross the DLL.
namespace refract::loader::abi {

inline constexpr std::uint32_t version = 1;
enum class Kind : std::uint32_t { Pe = 1, Elf = 2 };
enum class Status : std::uint32_t { Ok, Incompatible, InsufficientCapacity, Malformed, Failed, Limit };

struct Record {
    std::uint64_t address; // PE section RVA or ELF segment virtual address
    std::uint64_t offset;
    std::uint64_t file_size;
    std::uint64_t memory_size;
    std::uint32_t flags;
    std::uint32_t type; // ELF segment type, zero for PE
    char name[8];
};

struct Header {
    std::uint32_t version;
    std::uint32_t header_size;
    std::uint32_t record_size;
    std::uint32_t count;
    std::uint64_t image_base;
    std::uint64_t entry;
};

static_assert(sizeof(Header) == 32 && std::is_trivial_v<Header> && std::is_standard_layout_v<Header>);
static_assert(sizeof(Record) == 48 && std::is_trivial_v<Record> && std::is_standard_layout_v<Record>);

using Read = Status (*)(Kind, const std::uint8_t*, std::uint64_t, Header*, Record*,
                       std::uint32_t capacity) noexcept;

} // namespace refract::loader::abi
