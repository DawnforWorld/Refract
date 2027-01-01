#include "test.hpp"
#include <refract/session.hpp>

#include <algorithm>
#include <random>

using namespace refract;

namespace {
void diamond()
{
    const auto f = decode(examplePe(Architecture::x64));
    const auto a = f.entry, b = a + 11, c = a + 4, d = a + 16;
    Session s(f);
    const auto& graph = s.current().analysis->ssa;
    const Definition phi{"rax", Origin::phi, d};
    const Definition fromB{"rax", Origin::write, b}, fromC{"rax", Origin::write, c};
    const std::vector<PhiInput> inputs{{c, EdgeKind::jump, fromC}, {b, EdgeKind::next, fromB}};
    CHECK(graph.phis.size() == 1 && graph.phis.at(phi) == inputs);
    CHECK((graph.uses.at(phi) == std::vector<Use>{{d, 0, false}}));
    CHECK((graph.uses.at(fromB) == std::vector<Use>{{d, 1, true}}));
    s.edit(0, TargetEdit{a, EdgeKind::taken, b, c});
    const auto& changed = s.current().analysis->ssa;
    CHECK(changed.phis.empty() && !changed.uses.contains(fromB));
    CHECK((changed.uses.at(fromC) == std::vector<Use>{{d, 0, false}}));
    CHECK(Session::load(s.save()).current().analysis->ssa == changed);
    CHECK(s.at(0).analysis->ssa == graph);
}

void loops()
{
    auto file = examplePe(Architecture::x86);
    const Bytes code{0xb8, 0, 0, 0, 0, 0x83, 0xc0, 1, 0x75, 0xfb, 0xc3};
    std::copy(code.begin(), code.end(), file.begin() + 0x200);
    const auto f = decode(file);
    const auto a = f.entry, header = a + 5;
    const auto graph = analyze(f).ssa;
    const Definition phi{"eax", Origin::phi, header};
    CHECK(graph.phis.size() == 1);
    const auto& inputs = graph.phis.at(phi);
    CHECK(inputs.size() == 2 && inputs.front().value.address == a);
    CHECK((inputs.back().value == Definition{"eax", Origin::write, header}));
    CHECK((graph.uses.at(phi).front() == Use{header, 0, false}));

    auto loop = decode(file, 0x1005);
    const auto entry = analyze(loop).ssa;
    CHECK(!entry.phis.at(phi)[0].predecessor);
    CHECK(entry.phis.at(phi)[0].value.origin == Origin::input);
    loop.blocks.at(header).back().exits[1].target = header;
    const auto parallel = analyze(loop).ssa;
    const auto& args = parallel.phis.at(phi);
    CHECK(args.size() == 3 && args[1].edge != args[2].edge && args[1].value == args[2].value);
    CHECK(parallel.uses.at(args[1].value).size() == 2);
}

void barriers()
{
    auto f = integerExample();
    auto& block = f.blocks.at(0);
    block.back().address = 2;
    Instruction unknown;
    unknown.address = 1;
    block.insert(block.begin() + 1, unknown);
    const auto graph = analyze(f).ssa;
    CHECK((graph.uses.at({"t", Origin::opaque, 1}) == std::vector<Use>{{2, 0, false}}));
    CHECK(graph.uses.at({"t", Origin::write, 0}).empty());
    Session s(integerExample());
    s.begin(0, examples()[0]);
    s.finish();
    CHECK(s.current().analysis->ssa.uses.at({"t", Origin::write, 0}).empty());
}

// Independent oracle for small graphs. A removed block dominates exactly the
// reachable nodes that disappear when traversing without it.
void generatedGraphs()
{
    std::mt19937 random(0x5a7);
    for (unsigned sample = 0; sample < 128; ++sample) {
        Function f;
        const unsigned count = 2 + random() % 7;
        f.entry = 2 * (random() % count);
        for (Address id = 0; id < 2 * count; id += 2) {
            Instruction add{id, {}, "x += 1", Operation::add, "x", {{"x"}, {"", 1}}, {}};
            Instruction branch{id + 1, {}, "jnz", Operation::branch, {}, {},
                {{EdgeKind::taken, 2 * (random() % count), {}},
                 {EdgeKind::fallthrough, 2 * (random() % count), {}}}};
            f.blocks[id] = {add, branch};
        }
        const auto graph = analyze(f);
        const auto traverse = [&](std::optional<Address> omit) {
            std::set<Address> seen;
            std::vector<Address> work{f.entry};
            while (!work.empty()) {
                const auto id = work.back();
                work.pop_back();
                if (id == omit || !seen.insert(id).second)
                    continue;
                for (const auto& edge : f.blocks.at(id).back().exits)
                    work.push_back(*edge.target);
            }
            return seen;
        };
        const auto live = traverse({});
        CHECK(live == graph.reachable);
        for (const auto id : live) {
            std::set<Address> chain{id};
            for (auto p = id; p != f.entry;) {
                p = graph.idom.at(p);
                CHECK(chain.insert(p).second);
            }
            for (const auto p : live)
                CHECK(chain.contains(p) == !traverse(p).contains(id));

            // Each block reads x before redefining it. A join needs a phi
            // exactly when distinct definitions flow in, not just two edges.
            std::vector<PhiInput> expected;
            std::set<Definition> values;
            if (id == f.entry)
                expected.push_back({{}, EdgeKind::next, {"x", Origin::input, id}});
            for (auto pred : live)
                for (const auto& edge : f.blocks.at(pred).back().exits)
                    if (edge.target == id)
                        expected.push_back({pred, edge.kind, {"x", Origin::write, pred}});
            for (const auto& arg : expected)
                values.insert(arg.value);
            const Definition phi{"x", Origin::phi, id};
            CHECK(graph.ssa.phis.contains(phi) == (values.size() > 1));
            if (values.size() > 1)
                CHECK(graph.ssa.phis.at(phi) == expected);
            const auto& refs = graph.ssa.uses.at(values.size() > 1 ? phi : *values.begin());
            CHECK(std::ranges::find(refs, Use{id, 0, false}) != refs.end());
        }
    }
}
} // namespace

int main()
{
    return runTests([] { diamond(); loops(); barriers(); generatedGraphs(); });
}
