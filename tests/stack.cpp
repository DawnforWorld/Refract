#include "test.hpp"
#include <refract/workspace.hpp>

#include <algorithm>

using namespace refract;

namespace {
Workspace openCode(const Bytes& code, Architecture arch = Architecture::x64)
{
    auto file = examplePe(arch);
    file[arch == Architecture::x64 ? 0x190 : 0x180] = static_cast<std::uint8_t>(code.size());
    std::copy(code.begin(), code.end(), file.begin() + 0x200);
    return Workspace::open(std::move(file), "stack");
}

StackAccess find(const StackReport& report, std::string role, std::string kind = "read")
{
    for (const auto& event : report.events)
        if (event.kind == kind && event.role == role)
            return event;
    throw std::runtime_error("Missing stack event " + kind + " " + role);
}

void nested()
{
    auto w = openCode({
        0x53,0x9c,0x57,0xe8,1,0,0,0,0xc3, // push rbx, flags, rdi, call +9
        0xe8,1,0,0,0,0xc3,                // call +15
        0x48,0x8b,0x44,0x24,0x20,         // load original rbx
        0x48,0xc7,0x44,0x24,0x20,7,0,0,0,
        0xff,0x74,0x24,0x18,0x9d,          // push [rsp+24], popfq
        0x48,0x8d,0x64,0x24,0x20,0xc3});
    auto base = w.location().function;
    w.focus(base + 3);
    w.navigate(base + 9);
    w.navigate(base + 15);
    auto r = w.stack();
    CHECK(r.callers.size() == 2 && r.diagnostics.empty());
    auto read = find(r, "load");
    CHECK(read.entryOffset == 32 && read.spOffset == 32 && read.rootOffset == -8);
    CHECK(read.value == "rbx" && read.sources.size() == 1);
    CHECK(read.sources[0].writer->instruction == base && read.sources[0].size == 8);
    const auto save = find(r,"register","write");
    CHECK(save.readers.size() == 1 && save.readers[0] == read.site);
    CHECK(save.overwrites.size() == 1 && save.overwrites[0].instruction == base+20);
    CHECK(find(r,"store","write").sources[0].writer == read.sources[0].writer);
    CHECK(find(r,"push-source").sources[0].role == "flags");
    CHECK(find(r,"flags").sources[0].writer->instruction == base + 29);
    auto ret = find(r,"return");
    CHECK(ret.spOffset == 0 && ret.entryOffset == 32 && ret.value == "0x7");
    CHECK(!find(w.stack(false),"load").sources[0].writer);
    auto copy = Workspace::load(w.save());
    CHECK(copy.stack().callers == r.callers);
    CHECK(find(copy.stack(),"load").value == "rbx");
    CHECK(w.back() && w.forward() && w.stack().callers == r.callers);
    for (const auto& e : w.stack(true, true).events)
        CHECK(e.kind != "argument");
    w.page().callers[0].instruction++;
    CHECK(!w.stack().diagnostics.empty() && !find(w.stack(),"load").sources[0].writer);
}

void partial()
{
    auto w = openCode({0xc7,0x44,0x24,8,0x78,0x56,0x34,0x12,
                       0xc6,0x44,0x24,9,0xaa,
                       0x8b,0x44,0x24,8,
                       0x83,0x44,0x24,8,1,0xc3});
    auto r = w.stack();
    auto e = find(r,"load");
    CHECK(e.value == "0x1234AA78" && e.sources.size() == 3);
    CHECK(e.sources[0].size == 1 && e.sources[1].first == 1);
    CHECK(e.sources[2].size == 2 && e.sources[2].writerOffset == 2);
    CHECK(e.sources[0].writer == e.sources[2].writer);
    CHECK(find(r,"update","write").value == "0x1234AA79");
    auto split = openCode({0x74,7, 0xc6,0x44,0x24,8,1, 0xeb,5,
                           0xc6,0x44,0x24,9,2, 0x66,0x8b,0x44,0x24,8,0xc3});
    e = find(split.stack(),"load");
    CHECK(e.value == "?" && e.sources.size() == 1 && !e.sources[0].writer);
    auto loop = openCode({0x50,0x75,0xfd,0x58,0xc3});
    CHECK(!find(loop.stack(),"pop").entryOffset);
    auto alias = openCode({0x50,0x89,0x01,0x58,0xc3});
    CHECK(!find(alias.stack(),"pop").sources[0].writer);
    auto dynamic = openCode({0x48,0x29,0xc4,0x8b,0x44,0x24,8,0xc3});
    auto load = find(dynamic.stack(),"load");
    CHECK(!load.entryOffset && !load.rootOffset && load.spOffset == 8);
    auto saved = openCode({0x48,0x89,0x5c,0x24,8,0x48,0x83,0xec,0x28,0xe8,1,0,0,0,0xc3,0xc3});
    for (const auto& event : saved.stack(true,true).events)
        CHECK(event.kind != "argument");
}

void conventions()
{
    auto w = openCode({0x48,0x83,0xec,0x28,0xba,4,0,0,0,0xc7,0x44,0x24,0x20,8,0,0,0,
                       0xe8,1,0,0,0,0xc3,0xc3});
    CHECK(!find(w.stack(),"return").entryOffset);
    auto r = w.stack(true, true);
    CHECK(find(r,"rdx","argument").value == "0x4");
    CHECK(find(r,"arg5","argument").value == "0x8");
    CHECK(find(r,"return").entryOffset == -40);
    auto x86 = openCode({0x6a,7,0xe8,1,0,0,0,0xc3,0x55,0x8b,0xec,0x83,0xec,0x10,
                         0x8b,0x45,8,0xc9,0xc3},Architecture::x86);
    auto base = x86.location().function;
    x86.focus(base+2);
    x86.navigate(base+8);
    r = x86.stack(true,true);
    CHECK(find(r,"arg1","argument").value == "0x7");
    auto read = find(r,"load");
    CHECK(read.value == "0x7" && read.spOffset == 24 && read.entryOffset == 4 && read.rootOffset == -4);
    CHECK(find(r,"return").value == hex(base+7));
}
} // namespace

int main()
{
    return runTests([] { nested(); partial(); conventions(); });
}
