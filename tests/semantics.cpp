#include "test.hpp"
#include <refract/workspace.hpp>

#include <fstream>

using namespace refract;

namespace {
Workspace program(const Bytes& code, Architecture arch = Architecture::x64)
{
    auto bytes = examplePe(arch);
    bytes[arch == Architecture::x64 ? 0x190 : 0x180] = static_cast<std::uint8_t>(code.size());
    std::copy(code.begin(), code.end(), bytes.begin() + 0x200);
    return Workspace::open(std::move(bytes), "fields");
}

std::string inventory(Address rva = 4096)
{
    return R"({"schemaVersion":1,"arch":"x64","platform":"windows","mode":"unknown",
        "source":"inventory","version":"2","types":{"Item":[
        {"offset":4,"name":"quantity","type":"unsigned","bits":32}]},
        "bindings":[{"id":"item","structure":"Item","input":"rcx","functionRva":)"
        + std::to_string(rva) + "}]}";
}

void pe()
{
    for (const auto arch : {Architecture::x64, Architecture::x86}) {
        auto w = program(arch == Architecture::x64 ? Bytes{0x0f, 0xb7, 0x05, 0x7f, 0xf0, 0xff, 0xff, 0xc3}
            : Bytes{0x0f, 0xb7, 0x05, 0x86, 0x00, 0x40, 0, 0xc3}, arch);
        const auto matches = w.module()->fieldAccesses(w.page().session.current());
        CHECK(matches.size() == 1 && matches[0].structure == "IMAGE_FILE_HEADER");
        CHECK(matches[0].field == "NumberOfSections" && matches[0].bits == 16);
    }
    auto normal = program({0x0f, 0xb7, 0x81, 0x86, 0, 0, 0, 0xc3});
    normal.module()->rename(normal.location().function, "IMAGE_FILE_HEADER");
    CHECK(normal.module()->fieldAccesses(normal.page().session.current()).empty());
}

void context()
{
    auto w = program({0x65, 0x8b, 0x04, 0x25, 0x34, 0x12, 0, 0, 0xc3});
    auto& m = *w.module();
    const auto& snapshot = w.page().session.current();
    CHECK(m.fieldAccesses(snapshot).empty());
    m.setLayout(m.layoutTemplate());
    const auto matches = m.fieldAccesses(snapshot);
    CHECK(matches.size() == 1 && matches[0].structure == "TEB" && matches[0].field.empty());
    CHECK(matches[0].offset == 0x1234 && matches[0].access == "read");
    auto wrong = m.layout();
    wrong.replace(wrong.find("user"), 4, "unknown");
    rejects([&] { m.setLayout(wrong); });
    CHECK(m.fieldAccesses(snapshot).size() == 1);
    auto x86 = program({0x64, 0xa1, 0x34, 0x12, 0, 0, 0xc3}, Architecture::x86);
    rejects([&] { x86.module()->setLayout(m.layout()); });
    x86.module()->setLayout(x86.module()->layoutTemplate());
    CHECK(x86.module()->fieldAccesses(x86.page().session.current()).size() == 1);
    auto other = program({0x64, 0x8b, 0x04, 0x25, 0x34, 0x12, 0, 0, 0xc3});
    other.module()->setLayout(m.layout());
    CHECK(other.module()->fieldAccesses(other.page().session.current()).empty());
}

void values()
{
    auto w = program({0x48, 0x89, 0xca, 0x8b, 0x42, 4, 0x89, 0x42, 4, 0x83, 0xf8, 1,
                      0x0f, 0xb7, 0x42, 4, 0x48, 0x8d, 0x42, 4, 0xc3});
    auto& m = *w.module();
    m.setLayout(inventory());
    const auto& s = w.page().session.current();
    const auto items = m.fieldAccesses(s);
    CHECK(items.size() == 4 && items[0].field == "quantity" && items[0].consumers.size() == 2);
    CHECK(items[1].access == "write" && items[1].field == "quantity");
    CHECK(items[2].bits == 16 && items[2].field.empty());
    CHECK(items[3].access == "address" && items[3].field == "quantity");
    m.rename(items[0].instruction, "manual");
    CHECK(m.fieldAccesses(s)[0].field == "quantity");
    auto copy = Workspace::load(w.save());
    CHECK(copy.module()->fieldAccesses(copy.page().session.current()).size() == 4);
    const auto before = m.layout();
    rejects([&] { m.setLayout(inventory(0)); });
    rejects([&] { m.setLayout("{}"); });
    CHECK(m.layout() == before);
    m.clearLayout();
    CHECK(m.fieldAccesses(s).empty() && m.name(items[0].instruction) == "manual");

    for (const auto clobber : {Bytes{0x89, 0xca}, Bytes{0x48, 0x89, 0xca, 0xe8, 0, 0, 0, 0}}) {
        auto code = clobber;
        code.insert(code.end(), {0x8b, 0x42, 4, 0xc3});
        auto lost = program(code);
        lost.module()->setLayout(inventory());
        CHECK(lost.module()->fieldAccesses(lost.page().session.current()).empty());
    }
}

void join()
{
    auto w = program({0x85, 0xc0, 0x74, 5, 0x48, 0x89, 0xca, 0xeb, 3,
                      0x48, 0x89, 0xda, 0x8b, 0x42, 4, 0xc3});
    auto& s = w.page().session;
    auto& m = *w.module();
    m.setLayout(inventory());
    CHECK(m.fieldAccesses(s.current()).empty());
    const auto entry = w.location().function;
    s.edit(0, TargetEdit{entry, EdgeKind::taken, entry + 9, entry + 4});
    CHECK(m.fieldAccesses(s.current()).at(0).field == "quantity");
    CHECK(m.fieldAccesses(s.at(0)).empty());
    auto agree = program({0x85, 0xc0, 0x74, 5, 0x48, 0x89, 0xca, 0xeb, 3,
                          0x48, 0x89, 0xca, 0x8b, 0x42, 4, 0xc3});
    agree.module()->setLayout(inventory());
    CHECK(agree.module()->fieldAccesses(agree.page().session.current()).at(0).field == "quantity");
}

void real()
{
    std::ifstream file("module_fixture.dll", std::ios::binary);
    auto w = Workspace::open(Bytes{std::istreambuf_iterator<char>{file}, {}}, "module_fixture.dll");
    auto& m = *w.module();
    for (const auto& [va, symbol] : m.functions()) {
        if (symbol.name != "item_count")
            continue;
        w.navigate(va);
        m.setLayout(inventory(va - m.image().base));
        const auto accesses = m.fieldAccesses(w.page().session.current());
        // Unoptimized MSVC can spill the pointer to the stack first.
#ifdef NDEBUG
        CHECK(accesses.size() == 1);
#endif
        for (const auto& item : accesses)
            CHECK(item.field == "quantity" && item.access == "read");
        return;
    }
    CHECK(false);
}
} // namespace

int main()
{
    return runTests([] { pe(); context(); values(); join(); real(); });
}
