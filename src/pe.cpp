#include <refract/model.hpp>

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace refract {
namespace {
template<typename T>
T read(std::span<const std::uint8_t> bytes, std::size_t offset)
{
    if (offset > bytes.size() || sizeof(T) > bytes.size() - offset)
        throw std::invalid_argument("Truncated PE header");
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i)
        value |= std::uint64_t{bytes[offset + i]} << (8 * i);
    return static_cast<T>(value);
}
} // namespace

Image parsePe(std::span<const std::uint8_t> file)
{
    if (read<std::uint16_t>(file, 0) != 0x5a4d)
        throw std::invalid_argument("Expected MZ header");
    const std::size_t pe = read<std::uint32_t>(file, 0x3c);
    if (pe < 64 || read<std::uint32_t>(file, pe) != 0x4550)
        throw std::invalid_argument("Invalid PE signature");

    const auto machine = read<std::uint16_t>(file, pe + 4);
    const auto count = read<std::uint16_t>(file, pe + 6);
    const auto optionalSize = read<std::uint16_t>(file, pe + 20);
    const auto optional = pe + 24;
    const auto magic = read<std::uint16_t>(file, optional);
    const bool wide = machine == 0x8664 && magic == 0x20b;
    if (!wide && !(machine == 0x14c && magic == 0x10b))
        throw std::invalid_argument("Expected x86 PE32 or x64 PE32+");
    if (!count || count > 96 || optionalSize < (wide ? 112 : 96))
        throw std::invalid_argument("Invalid section count or optional header size");
    const auto table = optional + optionalSize;
    const auto headers = read<std::uint32_t>(file, optional + 60);
    if (headers > file.size() || table + 40 * count > headers)
        throw std::invalid_argument("Invalid section table bounds");

    const auto base = wide ? read<std::uint64_t>(file, optional + 24)
                           : read<std::uint32_t>(file, optional + 28);
    const auto entry = read<std::uint32_t>(file, optional + 16);
    const auto size = read<std::uint32_t>(file, optional + 56);
    const auto limit = wide ? std::numeric_limits<Address>::max() : 0xffffffffULL;
    if (!size || size > limit - base || entry >= size)
        throw std::invalid_argument("Invalid address range");
    Image image{wide ? Architecture::x64 : Architecture::x86, base, base + entry, {}, {}};
    image.headerSize = headers;
    image.imageSize = size;
    image.peOffset = static_cast<std::uint32_t>(pe);
    const unsigned directoryBase = wide ? 112 : 96;
    const auto directories = read<std::uint32_t>(file, optional + directoryBase - 4);
    if (directories > (optionalSize - directoryBase) / 8)
        throw std::invalid_argument("PE data directories exceed optional header");
    for (unsigned i = 0; i < std::min(16u, directories); ++i) {
        const auto pos = optional + directoryBase + 8 * i;
        image.directories[i] = {read<std::uint32_t>(file, pos), read<std::uint32_t>(file, pos + 4)};
    }
    std::map<Address, Address> ranges;
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = table + 40 * i;
        const auto virtualSize = read<std::uint32_t>(file, at + 8);
        const auto rva = read<std::uint32_t>(file, at + 12);
        const auto rawSize = read<std::uint32_t>(file, at + 16);
        const auto raw = read<std::uint32_t>(file, at + 20);
        const auto flags = read<std::uint32_t>(file, at + 36);
        if (rawSize && (raw < headers || raw > file.size() || rawSize > file.size() - raw))
            throw std::invalid_argument("Invalid section file bounds");
        const auto extent = virtualSize ? virtualSize : rawSize;
        std::string name;
        for (auto c : file.subspan(at, 8)) {
            if (!c)
                break;
            name += c >= 32 && c < 127 ? static_cast<char>(c) : '?';
        }
        const Section section{rva, std::min(rawSize, extent), raw, name, rawSize, virtualSize, flags};
        image.sections.push_back(section);
        if (!extent)
            continue;
        const auto end = Address{rva} + extent;
        if (rva < headers || end > size)
            throw std::invalid_argument("Invalid section address range");
        for (auto [start, stop] : ranges)
            if (rva < stop && start < end)
                throw std::invalid_argument("Overlapping sections");
        ranges.emplace(rva, end);
        if ((flags & 0x20000000) && rawSize)
            image.executable.push_back(section);
    }
    return image;
}

std::optional<std::size_t> Image::offset(Address va, std::size_t length) const
{
    if (va < base || !length)
        return {};
    const auto rva = va - base;
    if (rva < headerSize && length <= headerSize - rva)
        return rva;
    for (const auto& section : sections) {
        if (rva < section.rva)
            continue;
        const auto delta = rva - section.rva;
        if (delta < section.size && length <= section.size - delta)
            return section.fileOffset + delta;
    }
    return {};
}

std::optional<Address> Image::address(std::size_t pos) const
{
    if (pos < headerSize)
        return base + pos;
    std::optional<Address> match;
    for (const auto& s : sections) {
        if (pos >= s.fileOffset && pos - s.fileOffset < s.size) {
            if (match)
                return {}; // aliased raw data has no unique virtual address
            match = base + s.rva + (pos - s.fileOffset);
        }
    }
    return match;
}

bool Image::isCode(Address va) const
{
    if (va < base)
        return false;
    const auto rva = va - base;
    return std::ranges::any_of(executable, [rva](const Section& s) {
        return rva >= s.rva && rva - s.rva < s.size;
    });
}

// A self-contained test fixture with a diamond and a single join. The padding
// after the last instruction is not part of the section's virtual contents.
Bytes examplePe(Architecture arch)
{
    const bool wide = arch == Architecture::x64;
    Bytes file(0x400);
    const auto put = [&](std::size_t offset, Address value, int width = 4) {
        for (int i = 0; i < width; ++i)
            file.at(offset + i) = static_cast<std::uint8_t>(value >> (8 * i));
    };
    put(0, 0x5a4d, 2);
    put(0x3c, 0x80);
    put(0x80, 0x4550);
    put(0x84, wide ? 0x8664 : 0x14c, 2);
    put(0x86, 1, 2);
    const auto optionalSize = wide ? 240 : 224;
    put(0x94, optionalSize, 2);
    put(0x96, wide ? 0x23 : 0x103, 2);
    const auto opt = 0x98;
    put(opt, wide ? 0x20b : 0x10b, 2);
    put(opt + 4, 0x200);
    put(opt + 16, 0x1000);
    put(opt + 20, 0x1000);
    if (wide)
        put(opt + 24, 0x140000000, 8);
    else
        put(opt + 28, 0x400000);
    put(opt + 32, 0x1000);
    put(opt + 36, 0x200);
    put(opt + 40, 6, 2);
    put(opt + 48, 6, 2);
    put(opt + 56, 0x2000);
    put(opt + 60, 0x200);
    put(opt + 68, 3, 2);
    put(opt + optionalSize - 132, 16);
    const Bytes code{
        0x85, 0xc9, 0x74, 0x07,             // test ecx, ecx; je +7
        0xb8, 10, 0, 0, 0, 0xeb, 0x05,      // mov eax, 10; jmp +5
        0xb8, 12, 0, 0, 0,                  // mov eax, 12
        0x83, 0xc0, 20, 0xc3                // add eax, 20; ret
    };
    const auto section = opt + optionalSize;
    put(section, 0x747865742e, 5);
    put(section + 8, code.size());
    put(section + 12, 0x1000);
    put(section + 16, 0x200);
    put(section + 20, 0x200);
    put(section + 36, 0x60000020);
    std::copy(code.begin(), code.end(), file.begin() + 0x200);
    return file;
}
} // namespace refract
