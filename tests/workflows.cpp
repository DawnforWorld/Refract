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

Function wideFunction(const Bytes& code)
{
    auto file = examplePe(Architecture::x64);
    CHECK(code.size() < 256);
    file[0x190] = static_cast<std::uint8_t>(code.size());
    std::copy(code.begin(), code.end(), file.begin() + 0x200);
    return decode(file);
}

void wideSemantics()
{
    const auto f = wideFunction({
        0x48, 0xb8, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, // movabs rax, -1
        0x89, 0xc3,                         // mov ebx, eax
        0x48, 0x89, 0xda,                   // mov rdx, rbx
        0x48, 0x83, 0xc0, 1,                // add rax, 1
        0x48, 0x83, 0xfa, 0xff,             // cmp rdx, -1
        0x75, 1, 0x90, 0xc3});
    const auto& first = f.blocks.at(f.entry);
    CHECK(first[0].width == 64 && first[0].args.front().value == UINT64_MAX);
    CHECK(first[1].width == 32 && first[2].width == 64);
    CHECK(first[4].op == Operation::compare && first[4].writesFlags && first[5].readsFlags);
    const auto ssa = analyze(f).ssa;
    CHECK(ssa.uses.at({"rax", Origin::write, f.entry}).size() == 2);
    CHECK(ssa.uses.at({"rbx", Origin::write, first[1].address}).front().address == first[2].address);
    CHECK(ssa.uses.at({"flags", Origin::write, first[4].address}).front().address == first[5].address);
    Session s(f);
    s.begin(0, examples().front());
    s.finish();
    const auto& transformed = s.current().function->blocks.at(f.entry);
    CHECK(transformed[2].args.front().name.empty() && transformed[2].args.front().value == UINT32_MAX);
    CHECK(transformed[3].op == Operation::assign && transformed[3].args.front().value == 0);
    CHECK(transformed[4].op == Operation::compare && transformed[4].args[1].value == UINT64_MAX);
    s.select(0);
    s.edit(0, ConstantEdit{f.entry, 0, UINT64_MAX, 0x100000001ULL});
    CHECK(Session::load(s.save()).save() == s.save());

    const auto mem = wideFunction({
        0x53,                               // push rbx
        0x48, 0x8b, 0x44, 0x8b, 0xe0,       // mov rax, [rbx+rcx*4-32]
        0x48, 0x89, 0x44, 0x24, 8,          // mov [rsp+8], rax
        0x48, 0x8d, 0x4c, 0x24, 8,          // lea rcx, [rsp+8]
        0xff, 0x15, 0, 0, 0, 0,             // call [rip]
        0x5b, 0xc3});
    const auto& ops = mem.blocks.at(mem.entry);
    CHECK(ops[0].op == Operation::push && ops[5].op == Operation::pop);
    CHECK(ops[1].op == Operation::load && ops[1].memory->displacement == -32);
    CHECK(describe(*ops[1].memory) == "[rbx + rcx*4 - 0x20]");
    CHECK(ops[2].op == Operation::store && ops[3].op == Operation::lea);
    CHECK(ops[4].op == Operation::call && ops[4].memory->base == "rip");
    CHECK(analyze(mem).ssa.uses.at({"rsp", Origin::write, mem.entry}).size() == 2);
    Session memorySession(mem);
    CHECK(Session::load(memorySession.save()).save() == memorySession.save());

    Session call(wideFunction({0xb8, 42, 0, 0, 0, 0xe8, 0, 0, 0, 0, 0x48, 0x89, 0xc1, 0xc3}));
    call.begin(0, examples()[0]);
    call.finish();
    CHECK(call.current().function->blocks.begin()->second[2].args[0].name == "rax");
}

void narrowSemantics()
{
    const auto f = wideFunction({
        0xb8, 0x78, 0x56, 0x34, 0x12, 0xb4, 0xab, 0xb0, 0x11, // eax, ah, al
        0x48, 0x89, 0xc3, 0x0f, 0xb6, 0xcc, 0x0f, 0xbe, 0xd4, // rbx=rax, zext/sext ah
        0x80, 0x78, 1, 0, 0x3b, 0x03, 0x48, 0x0f, 0xbf, 0x03, // cmp, cmp, movsx rax,[rbx]
        0xc3});
    const auto& in = f.blocks.at(f.entry);
    CHECK(in[1].width == 8 && in[4].sourceWidth == 8 && in[5].op == Operation::signExtend);
    CHECK(in[6].memory && !in[6].memoryRhs && in[7].memoryRhs);
    CHECK(render(in[6], f.arch).find("cmp8(load8[rax + 0x1], 0)") != std::string::npos);
    CHECK(render(in[7], f.arch).find("cmp32(eax, load32[rbx])") != std::string::npos);
    CHECK(analyze(f).ssa.uses.at({"rax", Origin::write, f.entry}).front().address == in[1].address);
    Session s(f);
    rejects([&] { s.edit(0, ConstantEdit{in[1].address, 0, 0xab, 256}); });
    s.begin(0, examples()[0]);
    s.finish();
    const auto& out = s.current().function->blocks.at(f.entry);
    CHECK(out[3].args.front().value == 0x1234ab11);
    CHECK(out[4].args.front().value == 0xab && out[5].args.front().value == 0xffffffab);
    CHECK(out[8].memory && out[8].op == Operation::signExtend && out[8].sourceWidth == 16);
    CHECK(Session::load(s.save()).save() == s.save());

    Session unknown(wideFunction({0x66, 0xb8, 1, 2, 0x48, 0x89, 0xc3, 0xc3}));
    unknown.begin(0, examples()[0]);
    unknown.finish();
    CHECK(unknown.current().function->blocks.begin()->second[1].args.front().name == "rax");
}

void memoryArithmetic()
{
    const auto f = wideFunction({0x9c, 0xff, 0x74, 0x24, 8, 0x9d,
        0x83, 0x44, 0x24, 8, 4, 0x03, 0x44, 0x24, 8,
        0xb8, 0x80, 0, 0, 0, 0xf6, 0xd0, 0xc0, 0xe8, 0x22, 0xc9, 0xc3});
    const auto& code = f.blocks.at(f.entry);
    CHECK(code[0].op == Operation::pushFlags && code[0].readsFlags);
    CHECK(code[1].op == Operation::push && code[1].memory && code[1].args.empty());
    CHECK(code[2].op == Operation::popFlags && code[2].writesFlags);
    CHECK(memoryUpdate(code[3]) && !memoryUpdate(code[4]) && code[4].memoryRhs);
    CHECK(render(code[3], f.arch).starts_with("store32[rsp + 0x8] = load32[rsp + 0x8] + 4"));
    CHECK(render(code[4], f.arch).starts_with("eax:u32 = eax + load32[rsp + 0x8]"));
    CHECK(code[6].op == Operation::bitNot && code[7].op == Operation::shr && code[8].op == Operation::leave);
    CHECK(evaluateScalar(Operation::sar, 8, 0x80, 9) == 255);
    CHECK(evaluateScalar(Operation::sar, 64, 1ULL << 63, 63) == UINT64_MAX);
    CHECK(evaluateScalar(Operation::shl, 32, 1, 36) == 16);
    Session s(f);
    s.begin(0, nativeProfile());
    s.finish();
    const auto& out = s.current().function->blocks.at(f.entry);
    CHECK(out[7].op == Operation::assign && out[7].args[0].value == 31);
    CHECK(Session::load(s.save()).save() == s.save());
}

void nativeFlow()
{
    auto plan = nativeProfile();
    CHECK(importProfile(exportProfile(plan)) == plan);
    for (auto arch : {Architecture::x86, Architecture::x64}) {
        const auto f = decode(examplePe(arch));
        const auto a = f.entry;
        Session s(f);
        s.begin(0, plan, true);
        s.finish();
        CHECK(s.current().function->blocks.at(a + 16).front().args[0].name == "eax");
        s.select(0);
        const auto equal = s.edit(0, ConstantEdit{a + 11, 0, 12, 10});
        s.begin(equal, plan);
        s.finish();
        CHECK(s.current().function->blocks.at(a + 16).front().args[0].value == 30);
        CHECK(*s.at(0).function == f);
    }
    // A back edge invalidates the first iteration's constant before publication.
    Session loop(wideFunction({0xb8, 10, 0, 0, 0, 0x83, 0xc0, 1, 0x75, 0xfb, 0x89, 0xc3, 0xc3}));
    loop.begin(0, plan);
    loop.finish();
    const auto& cyclic = *loop.current().function;
    CHECK(cyclic.blocks.at(cyclic.entry + 5)[0].args[0].name == "eax");
    CHECK(cyclic.blocks.at(cyclic.entry + 10)[0].args[0].name == "eax");

    // A proven edge changes the meet. Refinement can then fold the join.
    const auto f = wideFunction({0x31, 0xc9, 0x85, 0xc9, 0x74, 7,
        0xb8, 10, 0, 0, 0, 0xeb, 5, 0xb8, 12, 0, 0, 0, 0x83, 0xc0, 20, 0xc3});
    Session s(f);
    s.begin(0, plan);
    s.finish();
    const auto& final = *s.current().function;
    CHECK(final.blocks.at(f.entry).back().condition == Condition::je);
    CHECK(final.blocks.at(f.entry).back().exits.size() == 1);
    CHECK(!s.current().analysis->reachable.contains(f.entry + 6));
    CHECK(final.blocks.at(f.entry + 18)[0].args[0].value == 32);
    CHECK(s.at(0).analysis->reachable.size() == 4);
    CHECK(Session::load(s.save()).save() == s.save());
    s.begin(0, plan);
    s.finish();
    CHECK(s.current().cached && *s.current().function == final);
    s.begin(0, plan);
    s.finish(false);
    CHECK(!s.current().cached && *s.current().function == final);
}

void nativeConditions()
{
    const auto plan = nativeProfile();
    // cmp al,1 with al=0x80: 0x7f, signed overflow, no borrow, odd parity.
    const bool taken[]{true,false,false,true,false,true,false,true,false,true,false,true,true,false,true,false};
    for (unsigned i = 0; i < 16; ++i) {
        Session s(wideFunction({0xb8, 0x80, 0, 0, 0, 0x3c, 1, static_cast<std::uint8_t>(0x70 + i),
                                1, 0x90, 0xc3}));
        s.begin(0, plan);
        s.finish();
        const auto& exits = s.current().function->blocks.begin()->second.back().exits;
        CHECK(exits.size() == 1 && exits.front().kind == (taken[i] ? EdgeKind::taken : EdgeKind::fallthrough));
    }
    for (const auto& barrier : {Bytes{0x91}, Bytes{0xe8, 0, 0, 0, 0}, Bytes{0x83, 0xc3, 1},
                                Bytes{0x80, 0x38, 0}}) {
        Bytes code{0x39, 0xc0}; // cmp eax,eax
        code.insert(code.end(), barrier.begin(), barrier.end());
        code.insert(code.end(), {0x74, 1, 0x90, 0xc3});
        Session s(wideFunction(code));
        s.begin(0, plan);
        s.finish();
        CHECK(s.current().function->blocks.begin()->second.back().exits.size() == 2);
    }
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
        wideSemantics();
        narrowSemantics();
        memoryArithmetic();
        nativeFlow();
        nativeConditions();
        rules();
        barriersAndFailures();
    });
}
