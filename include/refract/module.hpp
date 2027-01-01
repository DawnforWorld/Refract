#pragma once

#include <refract/model.hpp>

#include <deque>
#include <memory>
#include <string_view>

namespace refract {
enum class ReferenceKind { call, jump, indirectCall, indirectJump, read, write, address };

struct Reference {
    Address function, from, to;
    ReferenceKind kind;
    auto operator<=>(const Reference&) const = default;
};

struct Symbol {
    Address address;
    std::string name;
    std::string source;
    std::optional<Address> end;
};

struct Import {
    Address slot;
    std::string library;
    std::string name;
};

struct Field {
    std::size_t offset;
    std::string type;
    std::string name;
    Address value;
};

struct LibrarySymbol {
    std::string name, prototype, library, version;
    bool operator==(const LibrarySymbol&) const = default;
};

struct Layout;
struct Snapshot;
struct FieldAccess {
    Address instruction;
    std::string access, object, structure, field, type, source;
    std::int64_t offset;
    unsigned bits;
    std::vector<Address> consumers;
};

struct ScanProgress {
    std::size_t scanned{}, pending{}, instructions{}, failed{}, truncated{};
    bool limited{};
};

std::string describe(ReferenceKind kind);

// Static module facts are separate from per-function edit histories. Discovery
// can be advanced in bounded batches by a UI event loop or a headless caller.
class Module {
public:
    explicit Module(Bytes file);
    const Image& image() const { return image_; }
    const Bytes& bytes() const { return file_; }
    const auto& functions() const { return functions_; }
    const auto& imports() const { return imports_; }
    const auto& diagnostics() const { return diagnostics_; }
    const auto& fields() const { return fields_; }
    const auto& references() const { return references_; }
    const auto& names() const { return names_; }
    const auto& comments() const { return comments_; }
    const auto& bookmarks() const { return bookmarks_; }
    std::string name(Address va) const;
    std::string preview(Address va) const;
    void rename(Address va, std::string text);
    void comment(Address va, std::string text);
    void bookmark(Address va, bool enabled);
    void addSignature(Address entry, LibrarySymbol symbol, const std::string& build);
    void importSignatures(std::string_view json);
    void clearSignatures();
    std::string exportSignatures() const;
    const auto& signatureBuild() const { return signatureBuild_; }
    std::size_t signatureCount() const { return signatureCount_; }
    const std::vector<LibrarySymbol>& candidates(Address entry) const;
    std::size_t signatureLength(Address entry) const;
    bool usesSignature(Address entry) const;
    std::string layout() const;
    std::string layoutTemplate() const;
    void setLayout(std::string_view json);
    void clearLayout() { layout_.reset(); }
    std::vector<FieldAccess> fieldAccesses(const Snapshot& snapshot) const;
    std::vector<Reference> incoming(Address va) const;
    std::vector<Reference> outgoing(Address function) const;
    std::optional<Address> containing(Address va) const;
    Function open(Address va);
    ScanProgress progress() const;
    ScanProgress scan(std::size_t batch = 64);

private:
    Bytes file_;
    Image image_;
    std::shared_ptr<const Layout> layout_;
    std::map<Address, Symbol> functions_;
    std::map<Address, Import> imports_;
    std::map<Address, std::string> names_, comments_;
    std::set<Address> bookmarks_;
    std::vector<std::string> diagnostics_;
    std::vector<Field> fields_;
    std::vector<Reference> references_;
    std::multimap<Address, std::size_t> incoming_, outgoing_;
    std::map<Address, Address> owner_;
    std::deque<Address> pending_;
    std::set<Address> indexed_;
    std::map<Address, std::size_t> extents_;
    using Library = std::map<std::string, std::vector<LibrarySymbol>, std::less<>>;
    Library signatures_;
    std::string signatureBuild_;
    std::size_t signatureCount_{}, signatureBytes_{};
    std::string_view code(Address entry) const;
    void indexExtent(const Function& f);
    std::size_t failed_{}, truncated_{};
    bool limited_{};
    void loadDirectory(unsigned index);
    void seed(Address va, const std::string& source, std::string name = {}, std::optional<Address> end = {});
    Function collect(Address va);
};
} // namespace refract
