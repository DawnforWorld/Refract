#include "test.hpp"
#include <refract/module.hpp>

#include <algorithm>
#include <fstream>

using namespace refract;

namespace {
Address find(const Module& m, const std::string& text)
{
    for (const auto& [va, symbol] : m.functions())
        if (symbol.name == text)
            return va;
    throw std::runtime_error("No export named " + text);
}

void modules()
{
    std::ifstream file("module_fixture.dll", std::ios::binary);
    CHECK(file.good());
    Bytes bytes{std::istreambuf_iterator<char>{file}, {}};
    Module m(bytes);
    const auto& image = m.image();
    CHECK(image.arch == Architecture::x64);
    CHECK(!image.sections.empty() && image.offset(image.entry));
    CHECK(image.address(*image.offset(image.entry)) == image.entry);
    CHECK(image.offset(image.base + 0x3c) == 0x3c);
    CHECK(!image.address(bytes.size()) && !image.offset(image.base - 1));
    CHECK(m.fields().at(2).value == image.sections.size());
    CHECK(m.diagnostics().empty());
    const auto caller = find(m, "check_result");
    const auto helper = find(m, "local_helper");
    CHECK(m.functions().at(helper).end);
    CHECK(m.open(caller).entry == caller);
    CHECK(!m.progress().limited);
    CHECK(std::ranges::any_of(m.incoming(helper), [=](const auto& ref) {
        return ref.function == caller && ref.kind == ReferenceKind::call;
    }));
    for (unsigned i = 0; m.progress().pending && i < 1000; ++i)
        m.scan(8);
    CHECK(!m.progress().pending && !m.progress().limited);
    CHECK(m.references().size() > 3);
    bool imported = false;
    for (const auto& [slot, symbol] : m.imports()) {
        if (symbol.name == "GetCurrentProcessId") {
            CHECK(!m.incoming(slot).empty());
            CHECK(m.name(slot).find("!GetCurrentProcessId") != std::string::npos);
            imported = true;
        }
    }
    CHECK(imported);
    auto previewBytes = examplePe(Architecture::x64);
    const std::string line = "hello!\n";
    std::copy(line.begin(), line.end(), previewBytes.begin() + 0x40);
    Module preview(std::move(previewBytes));
    CHECK(preview.preview(preview.image().base + 0x40) == "\"hello!\\n\"");
    const auto size = m.references().size();
    m.open(caller);
    CHECK(m.references().size() == size);
    m.rename(helper, "辅助函数");
    CHECK(m.name(helper) == "辅助函数");
    CHECK(find(m, "local_helper") == helper);
    m.rename(helper, {});
    CHECK(m.name(helper) == "local_helper");
    m.comment(caller, "checked");
    m.bookmark(caller, true);
    CHECK(m.bookmarks().contains(caller));
    rejects([&] { m.open(image.base); });
    rejects([&] { m.bookmark(0, true); });

    auto damaged = bytes;
    const auto exports = image.peOffset + 24 + 112;
    std::fill_n(damaged.begin() + exports, 4, std::uint8_t{0xff});
    Module partial(std::move(damaged));
    CHECK(!partial.diagnostics().empty());
    CHECK(!partial.imports().empty());
    CHECK(partial.open(image.entry).entry == image.entry);

    auto longFile = examplePe(Architecture::x86);
    longFile.resize(0xa00);
    for (auto offset : {0x180, 0x188}) {
        longFile[offset] = 0;
        longFile[offset + 1] = 8;
    }
    for (int i = 0; i < 600; ++i) {
        longFile[0x200 + i * 2] = 0x75;
        longFile[0x201 + i * 2] = 0;
    }
    longFile[0x200 + 1200] = 0xc3;
    Module large(std::move(longFile));
    const auto prefix = large.open(large.image().entry);
    CHECK(large.progress().truncated == 1 && prefix.blocks.size() == 512);
    CHECK(prefix.blocks.rbegin()->second.back().exits[0].unresolved.ends_with("block limit"));
    CHECK(large.references().size() == 512);
    CHECK(analyze(prefix).reachable.size() == 512);

    for (const auto arch : {Architecture::x86, Architecture::x64}) {
        auto fixture = examplePe(arch);
        const Bytes code{0xe8, 2, 0, 0, 0, 0xc3, 0x90, 0xc3};
        std::copy(code.begin(), code.end(), fixture.begin() + 0x200);
        Module small(std::move(fixture));
        const auto va = small.image().entry;
        small.scan(100);
        CHECK(small.functions().contains(va + 7));
        CHECK(small.incoming(va + 7).at(0).from == va);
        CHECK(small.containing(va + 5) == va);
    }
}
} // namespace

int main() { return runTests(modules); }
