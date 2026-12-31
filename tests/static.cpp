#include "test.hpp"
#include <refract/model.hpp>

#include <algorithm>

using namespace refract;

namespace {
Bytes fixture(const Bytes& code, Architecture arch = Architecture::x86)
{
    auto file = examplePe(arch);
    CHECK(code.size() <= 20);
    std::copy(code.begin(), code.end(), file.begin() + 0x200);
    file[arch == Architecture::x86 ? 0x180 : 0x190] = static_cast<std::uint8_t>(code.size());
    return file;
}

void diamond(Architecture arch, Address a)
{
    const auto file = examplePe(arch);
    const auto image = parsePe(file);
    CHECK(image.arch == arch && image.entry == a);
    const auto f = decode(file);
    CHECK(f.entry == a && f.blocks.size() == 4);
    const auto& branch = f.blocks.at(a).back();
    CHECK(branch.address == a + 2 && branch.exits.size() == 2);
    CHECK(branch.exits[0].kind == EdgeKind::taken && branch.exits[0].target == a + 11);
    CHECK(branch.exits[1].kind == EdgeKind::fallthrough && branch.exits[1].target == a + 4);
    CHECK(f.blocks.at(a + 4)[0].args[0].value == 10);
    CHECK(f.blocks.at(a + 11).back().exits[0].target == a + 16);
    const auto graph = analyze(f);
    CHECK(graph.reachable.size() == 4 && graph.idom.size() == 3);
    CHECK(graph.idom.at(a + 16) == a);
    CHECK(decode(file, 0x1010).blocks.size() == 1);
    rejects([&] { decode(file, 0x1014); });
    rejects([&] { decode(file, 0); });
    for (std::size_t n = 0; n < file.size(); ++n)
        rejects([&] { decode(std::span(file).first(n)); });
}

void testStatic()
{
    diamond(Architecture::x86, 0x401000);
    diamond(Architecture::x64, 0x140001000);
    const Bytes mode{0x48, 0x89, 0xd8, 0xc3};
    CHECK(decode(fixture(mode)).blocks.begin()->second.size() == 3);
    CHECK(decode(fixture(mode, Architecture::x64)).blocks.begin()->second.size() == 2);
    for (const auto& code : std::vector<Bytes>{{0xff, 0xe0}, {0xeb, 0x7f}, {0x90}, {0x90, 0x0f},
                                               {0x75, 1, 0xb8, 0, 0, 0, 0, 0xc3}}) {
        const auto f = decode(fixture(code));
        const auto& out = f.blocks.at(f.entry).back().exits.at(0);
        CHECK(!out.target && !out.unresolved.empty());
    }
    const auto loop = decode(fixture({0x90, 0x90, 0x75, 0xfd, 0xc3}));
    CHECK(loop.blocks.size() == 3);
    CHECK(loop.blocks.at(loop.entry + 1).back().exits[0].target == loop.entry + 1);
    CHECK(analyze(loop).idom.at(loop.entry + 4) == loop.entry + 1);
    for (const auto offset : {0, 0x3c, 0x80, 0x84, 0x86, 0x94, 0x98, 0x18a, 0x18f, 0x19f}) {
        auto file = examplePe(Architecture::x86);
        file[offset] = 0xff;
        if (offset == 0x19f)
            file[offset] = 0;
        rejects([&] { decode(file); });
    }
    CHECK(render(integerExample().blocks.at(0).back(), Architecture::x86) == "return t + 20");
}
} // namespace

int main() { return runTests(testStatic); }
