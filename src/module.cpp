#include "decode.hpp"

#include <algorithm>
#include <format>
#include <stdexcept>

namespace refract {
namespace {
constexpr std::size_t functionLimit = 200000;
constexpr std::size_t instructionLimit = 1500000;

// A directory can occupy a different section from its tables and strings.
// Every individual range must be fully backed by file bytes.
class Reader {
    const Image& image;
    const Bytes& bytes;

public:
    Reader(const Image& img, const Bytes& file) : image(img), bytes(file) {}

    Address va(Address rva) const
    {
        if (rva >= image.imageSize)
            throw std::invalid_argument("RVA outside image");
        return image.base + rva;
    }
    Address read(Address rva, unsigned length = 4) const
    {
        const auto pos = image.offset(va(rva), length);
        if (!pos)
            throw std::invalid_argument("unmapped directory data at RVA " + hex(rva));
        Address result = 0;
        for (unsigned i = 0; i < length; ++i)
            result |= Address{bytes[*pos + i]} << (8 * i);
        return result;
    }
    std::string string(Address rva) const
    {
        std::string result;
        for (unsigned i = 0; i < 1024; ++i) {
            const auto c = read(rva + i, 1);
            if (!c && !result.empty())
                return result;
            if (c < 32 || c > 126)
                throw std::invalid_argument("invalid PE symbol name");
            result += static_cast<char>(c);
        }
        throw std::invalid_argument("unterminated PE symbol name");
    }
};

void annotate(const Image& image, std::map<Address, std::string>& labels,
              Address va, std::string text, std::size_t limit)
{
    if (!image.offset(va) || text.size() > limit || text.find('\0') != std::string::npos)
        throw std::invalid_argument("Invalid annotation address or length");
    if (text.empty())
        labels.erase(va);
    else
        labels[va] = std::move(text);
}
} // namespace

Module::Module(Bytes file) : file_(std::move(file)), image_(parsePe(file_))
{
    const auto& img = image_;
    const auto pe = img.peOffset;
    const auto opt = pe + 24;
    const bool wide = img.arch == Architecture::x64;
    Reader reader(img, file_);
    fields_ = {
        {0x3c, "LONG", "IMAGE_DOS_HEADER.e_lfanew", pe},
        {pe + 4, "WORD", "IMAGE_FILE_HEADER.Machine", reader.read(pe + 4, 2)},
        {pe + 6, "WORD", "IMAGE_FILE_HEADER.NumberOfSections", img.sections.size()},
        {pe + 8, "DWORD", "IMAGE_FILE_HEADER.TimeDateStamp", reader.read(pe + 8)},
        {pe + 20, "WORD", "IMAGE_FILE_HEADER.SizeOfOptionalHeader", reader.read(pe + 20, 2)},
        {pe + 22, "WORD", "IMAGE_FILE_HEADER.Characteristics", reader.read(pe + 22, 2)},
        {opt, "WORD", "OptionalHeader.Magic", reader.read(opt, 2)},
        {opt + 16, "DWORD", "OptionalHeader.AddressOfEntryPoint", img.entry - img.base},
        {opt + (wide ? 24u : 28u), wide ? "ULONGLONG" : "DWORD", "OptionalHeader.ImageBase", img.base},
        {opt + 56, "DWORD", "OptionalHeader.SizeOfImage", img.imageSize},
        {opt + 60, "DWORD", "OptionalHeader.SizeOfHeaders", img.headerSize},
        {opt + 68, "WORD", "OptionalHeader.Subsystem", reader.read(opt + 68, 2)}
    };

    seed(img.entry, "Entry", "entry");
    for (unsigned index : {0u, 1u, 3u}) {
        if (!img.directories[index].rva || !img.directories[index].size)
            continue;
        try {
            loadDirectory(index);
        } catch (const std::invalid_argument& e) {
            diagnostics_.push_back(std::format("Directory {}: {}", index, e.what()));
        }
    }
    if (functions_.empty() && !img.executable.empty())
        seed(img.base + img.executable.front().rva, "Section start");
}

void Module::loadDirectory(unsigned index)
{
    const auto& d = image_.directories[index];
    const Address start = d.rva;
    const auto wide = image_.arch == Architecture::x64;
    Reader reader(image_, file_);
    if (index == 3 && wide) {
        // Runtime function records describe ranges, including compiler-generated
        // fragments. They are evidence of boundaries, not source-level symbols.
        const auto count = d.size / 12;
        if (count > functionLimit)
            throw std::invalid_argument("too many runtime function records");
        for (unsigned i = 0; i < count; ++i) {
            const auto row = start + 12 * i;
            const auto first = reader.read(row);
            const auto stop = reader.read(row + 4);
            if (first < stop && stop <= image_.imageSize
                && image_.offset(image_.base + first, stop - first))
                seed(image_.base + first, ".pdata", {}, image_.base + stop);
        }
    } else if (index == 0) {
        if (d.size < 40)
            throw std::invalid_argument("short export directory");
        const auto ordinalBase = reader.read(start + 16);
        const auto count = reader.read(start + 20), named = reader.read(start + 24);
        const auto eat = reader.read(start + 28), names = reader.read(start + 32);
        const auto ordinals = reader.read(start + 36);
        if (count > functionLimit || named > functionLimit || (count && !eat) || (named && (!names || !ordinals)))
            throw std::invalid_argument("invalid export tables");
        std::map<Address, std::string> symbols;
        for (Address i = 0; i < named; ++i) {
            const auto ordinal = reader.read(ordinals + i * 2, 2);
            if (ordinal >= count)
                throw std::invalid_argument("invalid export ordinal");
            symbols.try_emplace(ordinal, reader.string(reader.read(names + 4 * i)));
        }
        for (Address i = 0; i < count; ++i) {
            const auto target = reader.read(eat + i * 4);
            if (!target || (target >= start && target < start + d.size))
                continue; // an empty slot or a forwarded export
            seed(reader.va(target), "Export", symbols.contains(i)
                ? symbols.at(i) : std::format("ordinal_{}", ordinalBase + i));
        }
    } else if (index == 1) {
        const auto width = wide ? 8u : 4u;
        const auto flag = Address{1} << (width * 8 - 1);
        std::size_t slots = 0;
        for (Address row = start; row + 20 <= start + d.size; row += 20) {
            const auto table = reader.read(row);
            const auto dll = reader.read(row + 12), iat = reader.read(row + 16);
            if (!table && !dll && !iat)
                return;
            if (!dll || !iat || row - start >= 20 * 4096)
                throw std::invalid_argument("invalid import descriptor");
            const auto library = reader.string(dll);
            for (Address delta = 0;; delta += width) {
                const auto thunk = reader.read((table ? table : iat) + delta, width);
                if (!thunk)
                    break;
                const auto slot = reader.va(iat + delta);
                if (++slots > 65536 || !image_.offset(slot, width) || (!(thunk & flag) && thunk >= image_.imageSize))
                    throw std::invalid_argument("invalid import slot or thunk");
                const auto symbol = thunk & flag ? std::format("#{}", thunk & 0xffff)
                                                 : reader.string(thunk + 2);
                imports_.emplace(slot, Import{slot, library, symbol});
            }
        }
    }
}

void Module::seed(Address va, const std::string& source, std::string name, std::optional<Address> end)
{
    if (!image_.isCode(va))
        return;
    if (auto it = functions_.find(va); it != functions_.end()) {
        if (end)
            it->second.end = end;
        if (source == "Export") {
            it->second.name = std::move(name);
            it->second.source = source;
        }
        return;
    }
    if (functions_.size() >= functionLimit) {
        limited_ = true;
        return;
    }
    if (name.empty())
        name = std::format("sub_{:X}", va);
    functions_.emplace(va, Symbol{va, std::move(name), source, end});
    pending_.push_back(va);
}

std::string Module::name(Address va) const
{
    if (auto it = names_.find(va); it != names_.end())
        return it->second;
    if (usesSignature(va))
        return candidates(va).front().name;
    if (auto it = functions_.find(va); it != functions_.end())
        return it->second.name;
    if (auto it = imports_.find(va); it != imports_.end())
        return it->second.library + "!" + it->second.name;
    return hex(va);
}

std::string Module::preview(Address va) const
{
    if (names_.contains(va) || functions_.contains(va) || imports_.contains(va))
        return name(va);
    if (image_.isCode(va))
        return hex(va);
    const auto pos = image_.offset(va);
    if (!pos)
        return hex(va);
    for (unsigned width : {1u, 2u}) {
        std::string text;
        for (std::size_t i = 0; i < 96; ++i) {
            if (!image_.offset(va, (i + 1) * width))
                break;
            const auto c = file_[*pos + i * width];
            if (width == 2 && file_[*pos + i * width + 1])
                break;
            if (!c && i >= 4)
                return (width == 2 ? "L\"" : "\"") + text + "\"";
            if (c == '\n' || c == '\r' || c == '\t') {
                text += c == '\n' ? "\\n" : c == '\r' ? "\\r" : "\\t";
                continue;
            }
            if (c < 32 || c > 126)
                break;
            if (c == '\\' || c == '"')
                text += '\\';
            text += static_cast<char>(c);
        }
    }
    return hex(va);
}

void Module::rename(Address va, std::string text) { annotate(image_, names_, va, std::move(text), 256); }
void Module::comment(Address va, std::string text) { annotate(image_, comments_, va, std::move(text), 4096); }

void Module::bookmark(Address va, bool enabled)
{
    if (!image_.isCode(va))
        throw std::invalid_argument("Bookmark outside code");
    if (enabled)
        bookmarks_.insert(va);
    else
        bookmarks_.erase(va);
}

std::optional<Address> Module::containing(Address va) const
{
    if (functions_.contains(va))
        return va;
    if (auto it = owner_.find(va); it != owner_.end())
        return it->second;
    auto it = functions_.upper_bound(va);
    if (it != functions_.begin()) {
        const auto& candidate = std::prev(it)->second;
        if (candidate.end && va < *candidate.end)
            return candidate.address;
    }
    return {};
}

Function Module::collect(Address va)
{
    const auto end = functions_.contains(va) ? functions_.at(va).end : std::optional<Address>{};
    std::vector<Reference> refs;
    auto f = decodeFunction(file_, image_, va, end, &refs);
    if (!indexed_.insert(va).second)
        return f;
    indexExtent(f);
    bool partial = false;
    for (const auto& [_, block] : f.blocks) {
        for (const auto& inst : block)
            owner_.try_emplace(inst.address, va);
        for (const auto& exit : block.back().exits)
            partial |= exit.unresolved.ends_with(" limit");
    }
    if (partial && ++truncated_ <= 10)
        diagnostics_.push_back(hex(va) + " truncated at analysis limit");
    for (const auto& ref : refs) {
        if (ref.kind == ReferenceKind::call && ref.to != ref.from + 5)
            seed(ref.to, "Call");
        if (ref.kind == ReferenceKind::jump && end && (ref.to < va || ref.to >= *end))
            seed(ref.to, "Branch");
        incoming_.emplace(ref.to, references_.size());
        outgoing_.emplace(va, references_.size());
        references_.push_back(ref);
    }
    return f;
}

Function Module::open(Address va)
{
    auto f = collect(va);
    seed(va, "Manual");
    return f;
}

ScanProgress Module::progress() const
{
    return {indexed_.size(), pending_.size(), owner_.size(), failed_, truncated_, limited_};
}

ScanProgress Module::scan(std::size_t batch)
{
    while (batch && !pending_.empty() && !limited_) {
        const auto entry = pending_.front();
        pending_.pop_front();
        if (indexed_.contains(entry))
            continue;
        --batch;
        try {
            collect(entry);
        } catch (const std::invalid_argument& e) {
            if (++failed_ <= 10)
                diagnostics_.push_back(hex(entry) + " " + e.what());
        }
        limited_ |= owner_.size() >= instructionLimit || references_.size() >= instructionLimit;
    }
    return progress();
}

std::vector<Reference> Module::incoming(Address va) const
{
    std::vector<Reference> result;
    const auto [first, last] = incoming_.equal_range(va);
    for (auto i = first; i != last; ++i)
        result.push_back(references_[i->second]);
    return result;
}

std::vector<Reference> Module::outgoing(Address function) const
{
    std::vector<Reference> result;
    const auto [first, last] = outgoing_.equal_range(function);
    for (auto i = first; i != last; ++i)
        result.push_back(references_[i->second]);
    return result;
}

std::string describe(ReferenceKind kind)
{
    switch (kind) {
    case ReferenceKind::call: return "call";
    case ReferenceKind::jump: return "branch";
    case ReferenceKind::indirectCall: return "call [slot]";
    case ReferenceKind::indirectJump: return "jmp [slot]";
    case ReferenceKind::read: return "read";
    case ReferenceKind::write: return "write";
    case ReferenceKind::address: return "address";
    }
    throw std::invalid_argument("Unknown reference kind");
}
} // namespace refract
