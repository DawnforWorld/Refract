#include "structured.hpp"

#include <cstring>

namespace refract::loader::detail {
namespace {

// Validate fixed fields and table extents before invoking a parser. Reads use
// the little-endian Windows x64 host, without casting file bytes to C++ structs.
class Header {
public:
    explicit Header(const image::Input& input) : input_(input) {}

    Result<Layout> pe() const;
    Result<Layout> elf() const;

private:
    template<class T>
    T get(std::uint64_t offset) const
    {
        T value;
        std::memcpy(&value, input_.data() + offset, sizeof(T));
        return value;
    }

    bool contains(std::uint64_t offset, std::uint64_t size) const
    {
        return offset <= input_.size() && size <= input_.size() - offset;
    }

    Error malformed(std::string_view field, std::uint64_t offset) const
    {
        return {Stage::Identify, ErrorCode::MalformedHeader, field, "Invalid or truncated header",
                input_.id(), {}, image::FileOffset{offset}};
    }

    Error unsupported(std::string_view field, std::uint64_t offset, std::uint64_t value) const
    {
        return {Stage::Identify, ErrorCode::UnsupportedArch, field, "Unsupported architecture or encoding",
                input_.id(), {}, image::FileOffset{offset}, {}, value};
    }

    const image::Input& input_;
};

Result<Layout> Header::pe() const
{
    if (!contains(0, 64)) {
        return malformed("DOS header", 0);
    }
    const std::uint64_t pe = get<std::uint32_t>(0x3c);
    if (pe < 64 || !contains(pe, 4) || get<std::uint32_t>(pe) != 0x4550) {
        return malformed("PE signature", pe);
    }
    if (!contains(pe + 4, 20)) {
        return malformed("COFF header", pe + 4);
    }
    const auto machine = get<std::uint16_t>(pe + 4);
    const auto count = get<std::uint16_t>(pe + 6);
    const auto flags = get<std::uint16_t>(pe + 22);
    const auto optional_size = get<std::uint16_t>(pe + 20);
    const auto optional = pe + 24;
    if (optional_size < 2 || !contains(optional, optional_size)) {
        return malformed("SizeOfOptionalHeader", pe + 20);
    }
    const auto magic = get<std::uint16_t>(optional);
    if (machine != 0x14c && machine != 0x8664) {
        return unsupported("Machine", pe + 4, machine);
    }
    const bool x64 = machine == 0x8664;
    if (magic != (x64 ? 0x20b : 0x10b)) {
        return unsupported("Magic", optional, magic);
    }
    const std::uint32_t fixed = x64 ? 112 : 96;
    if (optional_size < fixed || get<std::uint32_t>(optional + fixed - 4) > (optional_size - fixed) / 8) {
        return malformed("optional header", optional);
    }
    const auto table = optional + optional_size;
    if (!count || count > (input_.size() - table) / 40) {
        return malformed("section table", table);
    }
    const auto kind = (flags & 0x2000) ? FileKind::DynamicLibrary : FileKind::Executable;
    return Layout{Format::Pe, kind, x64 ? image::Mode::x64 : image::Mode::x86,
                  count, image::FileOffset{table}};
}

Result<Layout> Header::elf() const
{
    if (!contains(0, 16)) {
        return malformed("e_ident", 0);
    }
    const auto width = get<std::uint8_t>(4);
    if (width != 1 && width != 2) {
        return unsupported("EI_CLASS", 4, width);
    }
    if (get<std::uint8_t>(5) != 1) {
        return unsupported("EI_DATA", 5, get<std::uint8_t>(5));
    }
    const bool x64 = width == 2;
    const std::uint16_t size = x64 ? 64 : 52;
    if (!contains(0, size)) {
        return malformed("ELF header", 0);
    }
    const auto type = get<std::uint16_t>(16);
    if (type != 2 && type != 3) {
        return Error{Stage::Identify, ErrorCode::UnknownFormat, "e_type",
                     "Expected ELF executable or shared object", input_.id(), {},
                     image::FileOffset{16}, {}, type};
    }
    const auto machine = get<std::uint16_t>(18);
    if (machine != (x64 ? 62 : 3)) {
        return unsupported("e_machine", 18, machine);
    }
    if (get<std::uint8_t>(6) != 1 || get<std::uint32_t>(20) != 1) {
        return malformed("ELF version", get<std::uint8_t>(6) != 1 ? 6 : 20);
    }
    const auto table = x64 ? get<std::uint64_t>(32) : get<std::uint32_t>(28);
    const auto sizes = x64 ? 52 : 40;
    const auto stride = get<std::uint16_t>(sizes + 2);
    const auto count = get<std::uint16_t>(sizes + 4);
    if (get<std::uint16_t>(sizes) != size) {
        return malformed("e_ehsize", sizes);
    }
    if (stride != (x64 ? 56 : 32)) {
        return malformed("e_phentsize", sizes + 2);
    }
    if (table < size || !contains(table, 0) || !count || count > (input_.size() - table) / stride) {
        return malformed("program header table", table);
    }
    return Layout{Format::Elf, type == 2 ? FileKind::Executable : FileKind::SharedObject,
                  x64 ? image::Mode::x64 : image::Mode::x86, count, image::FileOffset{table}};
}

} // namespace

Result<Layout> identify(const image::Input& input, Format requested)
{
    if (input.size() >= 2 && std::memcmp(input.data(), "MZ", 2) == 0 &&
        (requested == Format::Auto || requested == Format::Pe)) {
        return Header(input).pe();
    }
    if (input.size() >= 4 && std::memcmp(input.data(), "\x7f" "ELF", 4) == 0 &&
        (requested == Format::Auto || requested == Format::Elf)) {
        return Header(input).elf();
    }
    return Error{Stage::Identify, ErrorCode::UnknownFormat, "format",
                 "No matching PE or ELF header", input.id()};
}

} // namespace refract::loader::detail
