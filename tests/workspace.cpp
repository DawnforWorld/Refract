#include "test.hpp"
#include <refract/workspace.hpp>

using namespace refract;

namespace {
void testWorkspace()
{
    auto file = examplePe(Architecture::x64);
    const Bytes code{0xb8, 10, 0, 0, 0, 0xe8, 1, 0, 0, 0, 0xc3, 0xb8, 20, 0, 0, 0, 0xc3};
    std::copy(code.begin(), code.end(), file.begin() + 0x200);
    auto ws = Workspace::open(file, "中文路径.exe");
    auto& session = ws.page().session;
    const auto caller = ws.location().function, callee = caller + 11;
    CHECK(ws.module()->functions().contains(callee));
    ws.module()->rename(callee, "compute");
    ws.module()->bookmark(caller + 5, true);
    ws.module()->comment(caller + 5, "call site");
    ws.focus(caller + 5);
    session.edit(0, ConstantEdit{caller, 0, 10, 15});
    ws.page().baseline = session.cursor();
    ws.page().draft = examples().at(1);
    session.begin(session.cursor(), examples().front());
    session.step();
    const auto savedCaller = session.save();
    ws.navigate(callee);
    CHECK(ws.visited() == 2 && session.size() == 1 && !ws.page().baseline);
    session.edit(0, ConstantEdit{callee, 0, 20, 21});
    const auto savedCallee = session.save();
    CHECK(ws.back() && ws.canForward());
    CHECK(session.save() == savedCaller && ws.location().instruction == caller + 5);
    rejects([&] { ws.navigate(callee, callee + 2); });
    rejects([&] { ws.navigate(0); });
    CHECK(session.save() == savedCaller && ws.canForward() && ws.visited() == 2);
    CHECK(ws.forward() && session.save() == savedCallee);
    CHECK(ws.back());
    const auto project = ws.save();
    auto restored = Workspace::load(project);
    CHECK(restored.visited() == 2 && restored.module()->bytes() == file);
    CHECK(restored.module()->name(callee) == "compute");
    CHECK(restored.module()->comments().at(caller + 5) == "call site");
    CHECK(restored.module()->bookmarks().contains(caller + 5));
    CHECK(restored.location() == ws.location() && restored.page().session.save() == savedCaller);
    CHECK(restored.page().draft == ws.page().draft && restored.page().baseline == 1);
    restored.navigate(callee);
    CHECK(restored.page().session.save() == savedCallee);
    CHECK(restored.back());
    restored.navigate(caller, caller + 10);
    CHECK(!restored.canForward());
    CHECK(restored.page().session.save() == savedCaller);
    auto damaged = project;
    damaged.at(12 + 0x201) ^= 1;
    rejects([&] { Workspace::load(damaged); });
    rejects([&] { Workspace::load(project.substr(0, 20)); });
    auto legacy = Workspace::load(savedCaller);
    CHECK(!legacy.module() && legacy.page().session.save() == savedCaller);
    rejects([&] { legacy.navigate(callee); });
}
} // namespace
int main() { return runTests(testWorkspace); }
