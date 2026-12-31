#include "../format_api.hpp"

#include <LIEF/ELF.hpp>
#include <LIEF/PE.hpp>
#include <LIEF/logging.hpp>

#include <algorithm>
#include <cstring>
#include <limits>
#include <new>
#include <vector>

namespace {
using namespace refract::loader::abi;

template<class Range, class Convert>
Status copy_records(const Range& records, Header& header, Record* out, std::uint32_t capacity,
                    Convert convert)
{
    if (records.size() > std::numeric_limits<std::uint32_t>::max()) {
        return Status::Limit;
    }
    header.count = static_cast<std::uint32_t>(records.size());
    if (!out) {
        return Status::Ok;
    }
    if (capacity < header.count) {
        return Status::InsufficientCapacity;
    }
    for (const auto& record : records) {
        *out++ = convert(record);
    }
    return Status::Ok;
}

Status read_pe(const std::uint8_t* data, std::size_t size, Header& header,
               Record* out, std::uint32_t capacity)
{
    LIEF::PE::ParserConfig config;
    config.parse_imports = config.parse_exports = config.parse_signature = false;
    config.parse_reloc = config.parse_rsrc = false;
    auto file = LIEF::PE::Parser::parse(data, size, config);
    if (!file) {
        return Status::Malformed;
    }
    header.image_base = file->optional_header().imagebase();
    header.entry = file->optional_header().addressof_entrypoint();
    return copy_records(file->sections(), header, out, capacity, [](const LIEF::PE::Section& s) {
        Record record{s.virtual_address(), s.pointerto_raw_data(), s.sizeof_raw_data(),
                      s.virtual_size(), s.characteristics(), 0, {}};
        const auto& name = s.name();
        std::memcpy(record.name, name.data(), std::min(sizeof(record.name), name.size()));
        return record;
    });
}

Status read_elf(const std::uint8_t* data, std::size_t size, Header& header,
                Record* out, std::uint32_t capacity)
{
    LIEF::ELF::ParserConfig config;
    config.parse_relocations = config.parse_dyn_symbols = config.parse_symtab_symbols = false;
    config.parse_symbol_versions = config.parse_notes = config.parse_overlay = false;
    auto file = LIEF::ELF::Parser::parse(std::vector<std::uint8_t>(data, data + size), config);
    if (!file) {
        return Status::Malformed;
    }
    header.image_base = 0;
    header.entry = file->header().entrypoint();
    // Include every program header. The loader checks e_phnum before it filters PT_LOAD.
    return copy_records(file->segments(), header, out, capacity, [](const LIEF::ELF::Segment& s) {
        return Record{s.virtual_address(), s.file_offset(), s.physical_size(), s.virtual_size(),
                      static_cast<std::uint32_t>(s.flags()), static_cast<std::uint32_t>(s.type()), {}};
    });
}
} // namespace

extern "C" __declspec(dllexport) refract::loader::abi::Status refract_read_formats(
    refract::loader::abi::Kind kind, const std::uint8_t* data, std::uint64_t size,
    refract::loader::abi::Header* header, refract::loader::abi::Record* out,
    std::uint32_t capacity) noexcept
{
    using namespace refract::loader::abi;
    if (!header || header->version != version || header->header_size != sizeof(Header) ||
        header->record_size != sizeof(Record) || !data || !size || (!out && capacity)) {
        return Status::Incompatible;
    }
    try {
        // This DLL has a private static copy of LIEF. Do not print its parser
        // diagnostics twice to the host console during the two-pass read.
        [[maybe_unused]] static const bool quiet = [] {
            LIEF::logging::disable();
            return true;
        }();
        if (kind == Kind::Pe) {
            return read_pe(data, size, *header, out, capacity);
        }
        if (kind == Kind::Elf) {
            return read_elf(data, size, *header, out, capacity);
        }
        return Status::Incompatible;
    } catch (const std::bad_alloc&) {
        return Status::Limit;
    } catch (...) {
        return Status::Failed;
    }
}

static_assert(std::is_same_v<decltype(&refract_read_formats), refract::loader::abi::Read>);
