#include "test.hpp"
#include <refract/session.hpp>

#include <algorithm>

using namespace refract;

namespace {
std::string result(const Snapshot& snap)
{
    const auto& f = *snap.function;
    return render(f.blocks.at(f.entry).back(), f.arch);
}

void orderAndHistory()
{
    Session s(integerExample(), "u32");
    const auto profiles = examples();
    s.begin(0, profiles[0]);
    CHECK(s.step() && !s.current().changed);
    CHECK(s.step() && result(s.current()) == "return 10 + 20");
    CHECK(s.step() && result(s.current()) == "return 30");
    CHECK(!s.step());
    const auto a = s.cursor();
    s.begin(0, profiles[1]);
    CHECK(s.step() && s.step() && !s.current().changed);
    CHECK(result(s.current()) == "return t + 20");
    s.finish();
    const auto b = s.cursor();
    CHECK(result(s.at(b)) == "return 10 + 20");
    CHECK(result(s.at(a)) == "return 30" && *s.at(0).function == integerExample());
    auto c = profiles[1];
    c.id = "C";
    c.steps.push_back({"again", "core.ir.constant-folding"});
    CHECK(importProfile(exportProfile(c)) == c);
    s.begin(0, c);
    s.finish();
    CHECK(result(s.current()) == "return 30" && s.at(b).plan == profiles[1]);
    s.select(b);
    const auto saved = s.save();
    auto loaded = Session::load(saved);
    CHECK(loaded.save() == saved && loaded.cursor() == b);
    auto registry = Registry::builtins();
    registry.installed.erase("demo.review");
    auto offline = Session::load(saved, registry);
    CHECK(result(offline.current()) == "return 10 + 20");
    CHECK(offline.registry().missing(*offline.current().plan).find("demo.review@1.0.0") != std::string::npos);
    rejects([&] { offline.begin(0, profiles[0]); });
    offline.select(1);
    rejects([&] { offline.step(); });
    CHECK(offline.size() == s.size());
    rejects([&] { Session::load("{}"); });
    rejects([&] { importProfile("{\"schemaVersion\":2}"); });
    auto bad = c;
    bad.steps.back().id = "fold";
    rejects([&] { s.begin(0, bad); });
    bad = c;
    bad.steps.back().pass = "unknown";
    rejects([&] { s.begin(0, bad); });
    c.steps[1].enabled = c.steps.back().enabled = false;
    s.begin(0, c);
    s.finish();
    CHECK(!s.current().changed && result(s.current()) == "return 10 + 20");
}

void editGraphAndReplay()
{
    const auto input = decode(examplePe(Architecture::x64));
    Session s(input);
    const auto a = input.entry, b = a + 11, c = a + 4, d = a + 16;
    const auto plan = examples().front();
    const auto edited = s.edit(0, TargetEdit{a, EdgeKind::taken, b, c});
    const auto& snap = s.current();
    const auto& out = snap.function->blocks.at(a).back().exits;
    CHECK(out.size() == 2 && out[0].target == c && out[1].target == c && out[0].kind != out[1].kind);
    CHECK(!snap.analysis->reachable.contains(b) && !snap.analysis->idom.contains(b));
    CHECK(snap.analysis->idom.at(d) == c);
    s.select(0);
    CHECK(*s.current().function == input && s.current().analysis->idom.at(d) == a);
    const auto before = s.save();
    rejects([&] { s.edit(0, TargetEdit{a, EdgeKind::taken, b, a + 1}); });
    rejects([&] { s.edit(0, TargetEdit{a, EdgeKind::taken, c, a}); });
    rejects([&] { s.edit(edited, TargetEdit{a, EdgeKind::taken, c, a}); });
    rejects([&] { s.edit(0, ConstantEdit{b, 0, 12, 1ULL << 32}); });
    rejects([&] { s.edit(0, ConstantEdit{b, 0, 13, 4}); });
    CHECK(s.save() == before);
    s.select(edited);
    const auto seed = s.edit(edited, ConstantEdit{c, 0, 10, 25});
    s.begin(seed, plan);
    s.finish();
    s.begin(seed, plan);
    s.finish();
    const auto cached = s.cursor();
    CHECK(s.current().cached);
    s.begin(seed, plan);
    s.finish(false);
    CHECK(!s.current().cached);
    for (std::size_t i = 0; i < plan.steps.size(); ++i) {
        CHECK(*s.at(cached - i).function == *s.at(s.cursor() - i).function);
        CHECK(*s.at(cached - i).analysis == *s.at(s.cursor() - i).analysis);
    }
    CHECK(Session::load(s.save()).save() == s.save());
}

void replayEdits()
{
    Session s(integerExample());
    const auto plans = examples();
    s.begin(0, plans[0]);
    const auto edit = s.edit(s.cursor(), ConstantEdit{1, 1, 20, 23});
    s.finish();
    CHECK(result(s.current()) == "return 33");
    CHECK(!s.current().edit);
    const auto branch = s.begin(0, plans[1]);
    auto restored = Session::load(s.save());
    const auto replay = restored.replay(branch, edit);
    CHECK(restored.current().parent == branch && restored.current().plan == plans[1]);
    const auto before = restored.save();
    rejects([&] { restored.replay(replay, edit); });
    rejects([&] { restored.replay(replay, 0); });
    CHECK(restored.save() == before);
    restored.finish();
    CHECK(result(restored.current()) == "return 10 + 23");
    CHECK(Session::load(restored.save()).save() == restored.save());
    auto invalid = before;
    invalid.replace(invalid.find("\"after\":23"), 10, "\"after\":99");
    rejects([&] { Session::load(invalid); });

    Session cfg(decode(examplePe(Architecture::x86)));
    const auto a = cfg.current().function->entry;
    const auto edge = cfg.edit(0, TargetEdit{a, EdgeKind::taken, a + 11, a + 4});
    const auto other = cfg.begin(0, plans[1]);
    cfg.replay(other, edge);
    CHECK(*cfg.current().analysis == *cfg.at(edge).analysis);
    CHECK(cfg.at(0).analysis->reachable.size() == 4);
}

void rules()
{
    const auto choices = examples();
    const auto input = integerExample();
    Session s(input);
    CHECK(!s.registry().recommend(input, choices, false).run);
    CHECK(s.registry().recommend(input, choices, true).run == 0);
    CHECK(!s.registry().recommend(input, {choices[1]}, true).run);
    auto copy = choices[0];
    copy.id = "other";
    const auto conflict = s.registry().recommend(input, {choices[0], copy}, true);
    CHECK(!conflict.run && conflict.evidence[0].matches && conflict.evidence[1].matches);
    const auto edited = s.edit(0, ConstantEdit{0, 0, 10, 0xffffffff});
    const auto original = s.begin(edited, choices[0], true);
    s.finish();
    CHECK(result(s.current()) == "return 19");
    copy.rule = "demo.integer-sample@2.0.0";
    CHECK(!s.registry().recommend(*s.at(edited).function, {copy}, true).run);
    s.begin(edited, copy);
    s.finish();
    CHECK(!s.current().cached && s.at(original).plan->rule == choices[0].rule);
    CHECK(s.at(original).detail != s.at(s.cursor() - 3).detail);
}

void barriersAndFailures()
{
    const auto plan = examples()[0];
    for (const bool barrier : {true, false}) {
        auto file = examplePe(Architecture::x64);
        const Bytes code{0xb8, 10, 0, 0, 0, static_cast<std::uint8_t>(barrier ? 0x91 : 0x90),
                         0x83, 0xc0, 20, 0xc3};
        std::copy(code.begin(), code.end(), file.begin() + 0x200);
        Session s(decode(file));
        s.begin(0, plan);
        s.finish();
        const auto& add = s.current().function->blocks.begin()->second.at(2);
        CHECK(add.writesFlags);
        if (barrier)
            CHECK(add.op == Operation::add && add.args[0].name == "eax");
        else
            CHECK(add.op == Operation::assign && add.args[0].value == 30);
    }
    auto registry = Registry::builtins();
    registry.passes.at("demo.review.describe").apply = [](Function& f) {
        f.blocks.clear();
        return "bad";
    };
    Session s(integerExample(), {}, registry);
    s.begin(0, plan);
    const auto before = s.save();
    rejects([&] { s.step(); });
    CHECK(s.save() == before);
}
} // namespace

int main()
{
    return runTests([] {
        orderAndHistory();
        editGraphAndReplay();
        replayEdits();
        rules();
        barriersAndFailures();
    });
}
