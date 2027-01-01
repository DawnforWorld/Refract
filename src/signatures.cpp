#include <refract/module.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <stdexcept>

namespace refract {
namespace {
using Json = nlohmann::json;
constexpr std::size_t maxLibrary = 16 * 1024 * 1024;
constexpr std::size_t maxLength = 4096 * 15;
constexpr std::size_t minAutomatic = 12;

void checkText(const std::string& text, std::size_t limit, bool optional = false)
{
    if ((!optional && text.find_first_not_of(' ') == std::string::npos) || text.size() > limit
        || std::ranges::any_of(text, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::invalid_argument("Invalid signature metadata");
}

void checkBuild(const std::string& current, const std::string& build)
{
    checkText(build, 128);
    if (!current.empty() && current != build)
        throw std::invalid_argument("Signature build mismatch: " + current + " / " + build);
}

std::string encode(std::string_view bytes)
{
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(bytes.size() * 2);
    for (const unsigned char byte : bytes) {
        result += digits[byte >> 4];
        result += digits[byte & 15];
    }
    return result;
}

std::string decodeHex(const std::string& hex)
{
    if (hex.empty() || hex.size() % 2 || hex.size() > maxLength * 2)
        throw std::invalid_argument("Invalid signature length");
    const auto digit = [](char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        throw std::invalid_argument("Invalid signature hex");
    };
    std::string result;
    result.reserve(hex.size() / 2);
    for (std::size_t i = 0; i < hex.size(); i += 2)
        result += static_cast<char>(digit(hex[i]) * 16 + digit(hex[i + 1]));
    return result;
}

Json record(std::string_view bytes, const LibrarySymbol& symbol)
{
    return {{"code", encode(bytes)}, {"library", symbol.library}, {"version", symbol.version},
            {"name", symbol.name}, {"prototype", symbol.prototype}};
}

void append(auto& table, std::size_t& count, std::size_t& size, std::string_view bytes,
            const LibrarySymbol& symbol)
{
    checkText(symbol.name, 256);
    checkText(symbol.prototype, 1024, true);
    checkText(symbol.library, 128);
    checkText(symbol.version, 64);
    const auto it = table.find(bytes);
    if (it != table.end()) {
        if (std::ranges::find(it->second, symbol) != it->second.end())
            return;
        if (it->second.size() >= 64)
            throw std::invalid_argument("Too many candidates for one signature");
    }
    const auto length = record(bytes, symbol).dump().size() + 1;
    if (count >= 20000 || size + length + 512 > maxLibrary)
        throw std::invalid_argument("Signature library exceeds limits");
    table[std::string(bytes)].push_back(symbol);
    size += length;
    ++count;
}
} // namespace

// Exact signatures are only meaningful for a complete contiguous body.
// Keep a view into the immutable PE, without copying code for every function.
void Module::indexExtent(const Function& f)
{
    Address cursor = f.entry;
    bool returns = false;
    for (const auto& [_, block] : f.blocks) {
        for (const auto& inst : block) {
            if (inst.address != cursor || inst.bytes.empty())
                return;
            cursor += inst.bytes.size();
        }
        for (const auto& edge : block.back().exits)
            if (!edge.target)
                return;
        returns |= block.back().op == Operation::ret;
    }
    const auto length = cursor - f.entry;
    if (returns && length && length <= maxLength && image_.offset(f.entry, length))
        extents_.emplace(f.entry, length);
}

std::size_t Module::signatureLength(Address entry) const
{
    const auto it = extents_.find(entry);
    return it == extents_.end() ? 0 : it->second;
}

std::string_view Module::code(Address entry) const
{
    const auto length = signatureLength(entry);
    if (!length)
        return {};
    return {reinterpret_cast<const char*>(file_.data() + image_.offset(entry, length).value()), length};
}

void Module::addSignature(Address entry, LibrarySymbol symbol, const std::string& build)
{
    checkBuild(signatureBuild_, build);
    if (!indexed_.contains(entry))
        open(entry);
    const auto bytes = code(entry);
    if (bytes.empty())
        throw std::invalid_argument("Signature requires contiguous code, resolved exits and a return");
    append(signatures_, signatureCount_, signatureBytes_, bytes, symbol);
    signatureBuild_ = build;
}

const std::vector<LibrarySymbol>& Module::candidates(Address entry) const
{
    static const std::vector<LibrarySymbol> empty;
    if (signatures_.empty())
        return empty;
    const auto it = signatures_.find(code(entry));
    return it == signatures_.end() ? empty : it->second;
}

bool Module::usesSignature(Address entry) const
{
    if (signatures_.empty() || names_.contains(entry) || signatureLength(entry) < minAutomatic)
        return false;
    const auto it = functions_.find(entry);
    return it != functions_.end() && it->second.source != "Export" && candidates(entry).size() == 1;
}

std::string Module::exportSignatures() const
{
    if (signatures_.empty())
        throw std::invalid_argument("No signatures to export");
    auto entries = Json::array();
    for (const auto& [bytes, symbols] : signatures_)
        for (const auto& symbol : symbols)
            entries.push_back(record(bytes, symbol));
    return Json{{"schemaVersion", 1}, {"platform", "windows"}, {"build", signatureBuild_},
                {"arch", image_.arch == Architecture::x64 ? "x64" : "x86"}, {"entries", std::move(entries)}}.dump();
}

void Module::importSignatures(std::string_view input)
{
    if (input.size() > maxLibrary)
        throw std::invalid_argument("Signature file exceeds 16 MiB");
    const auto data = Json::parse(input);
    if (!data.at("schemaVersion").is_number_integer() || data.at("schemaVersion") != 1
        || data.at("platform") != "windows"
        || data.at("arch") != (image_.arch == Architecture::x64 ? "x64" : "x86"))
        throw std::invalid_argument("Signature schema, platform or architecture mismatch");
    const auto build = data.at("build").get<std::string>();
    checkBuild(signatureBuild_, build);
    const auto& entries = data.at("entries");
    if (!entries.is_array() || entries.empty() || entries.size() > 20000)
        throw std::invalid_argument("Invalid signature count");
    auto next = signatures_;
    auto count = signatureCount_, size = signatureBytes_;
    for (const auto& row : entries) {
        const auto bytes = decodeHex(row.at("code").get<std::string>());
        append(next, count, size, bytes,
               {row.at("name").get<std::string>(), row.at("prototype").get<std::string>(),
                row.at("library").get<std::string>(), row.at("version").get<std::string>()});
    }
    signatureBuild_ = build;
    signatures_.swap(next);
    signatureCount_ = count;
    signatureBytes_ = size;
}

void Module::clearSignatures()
{
    signatures_.clear();
    signatureCount_ = signatureBytes_ = 0;
    signatureBuild_.clear();
}
} // namespace refract
