#include "../structured.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <limits>
#include <memory>

namespace refract::loader::detail {
namespace {

Error backend_error(const image::Input& input, std::string_view field, std::string_view reason)
{
    return {Stage::Parse, ErrorCode::BackendFailure, field, reason, input.id()};
}

bool compatible(const abi::Header& header)
{
    return header.version == abi::version && header.header_size == sizeof(abi::Header) &&
           header.record_size == sizeof(abi::Record);
}

} // namespace

Result<Parsed> read_records(const image::Input& input, Format format, abi::Read read)
{
    const auto kind = format == Format::Pe ? abi::Kind::Pe : abi::Kind::Elf;
    const abi::Header request{abi::version, sizeof(abi::Header), sizeof(abi::Record), 0, 0, 0};
    auto query = request;
    const auto status = read(kind, input.data(), input.size(), &query, nullptr, 0);
    if (status == abi::Status::Malformed) {
        return Error{Stage::Parse, ErrorCode::MalformedHeader, "header", "Parser rejected header",
                     input.id()};
    }
    if (status == abi::Status::Limit) {
        return Error{Stage::Parse, ErrorCode::LimitReached, "records", "Parser limit reached",
                     input.id()};
    }
    // M1 accepts 16-bit section/program header counts. Never allocate a buffer
    // based on an arbitrary DLL response.
    if (status != abi::Status::Ok || !compatible(query) ||
        query.count > std::numeric_limits<std::uint16_t>::max()) {
        return backend_error(input, "query", "Invalid adapter query response");
    }

    auto filled = request;
    std::vector<abi::Record> records(query.count);
    const auto result = read(kind, input.data(), input.size(), &filled, records.data(), query.count);
    if (result != abi::Status::Ok || !compatible(filled) || filled.count != query.count ||
        filled.image_base != query.image_base || filled.entry != query.entry) {
        return backend_error(input, "records", "Adapter response changed or record transfer failed");
    }
    return Parsed{filled.image_base, filled.entry, std::move(records)};
}

Result<Parsed> parse_formats(const image::Input& input, Format format)
{
    // Resolve only beside the host executable, never relative to the sample or CWD.
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length >= path.size()) {
        return backend_error(input, "adapter", "Cannot locate executable directory");
    }
    path.resize(length);
    const auto dll = std::filesystem::path(path).parent_path() / L"refract_formats.dll";
    using Module = std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>;
    Module module{LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32), &FreeLibrary};
    if (!module) {
        return backend_error(input, "adapter", "Cannot load refract_formats.dll beside executable");
    }
    const auto symbol = GetProcAddress(module.get(), "refract_read_formats");
    if (!symbol) {
        return backend_error(input, "adapter", "Missing refract_read_formats export");
    }
    // GetProcAddress returns an untyped Windows entry point.
#pragma warning(suppress: 4191)
    return read_records(input, format, reinterpret_cast<abi::Read>(symbol));
}

} // namespace refract::loader::detail
