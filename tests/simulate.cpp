#include "test.hpp"
#include <refract/simulate.hpp>
#include <refract/workspace.hpp>

using namespace refract;

namespace {
Function code(const Bytes& bytes, Architecture arch = Architecture::x64)
{
    auto file = examplePe(arch);
    file[arch == Architecture::x64 ? 0x190 : 0x180] = static_cast<std::uint8_t>(bytes.size());
    std::copy(bytes.begin(), bytes.end(), file.begin()+0x200);
    return decode(file);
}
void tests()
{
    for (auto arch : {Architecture::x64, Architecture::x86}) {
        const auto f = decode(examplePe(arch));
        const auto a = arch == Architecture::x64 ? "rax" : "eax";
        const auto c = arch == Architecture::x64 ? "rcx" : "ecx";
        CHECK(simulate(f).stop == "missing register ecx");
        auto zero = simulate(f, {{c,0}});
        CHECK(zero.stop == "return" && zero.registers.at(a) == 32);
        CHECK(simulate(f, {{c,1}}).registers.at(a) == 30);
        CHECK(simulate(f, {{c,1}}, {}, 1).pc == f.entry+2);
        rejects([&] { simulate(f, {{"al",1}}); });
    }
    struct Case { unsigned a, b, result; bool sub, carry, overflow; };
    for (auto v : {Case{127,1,128,false,false,true}, Case{255,1,0,false,true,false},
                   Case{128,128,0,false,true,true}, Case{1,2,255,true,true,false},
                   Case{128,1,127,true,false,true}}) {
        const auto f = code({std::uint8_t(v.sub ? 0x2c : 0x04),std::uint8_t(v.b),0xc3});
        auto result = simulate(f,{{"rax",0x100+v.a}});
        CHECK(result.stop == "return" && result.registers.at("rax") == 0x100+v.result);
        CHECK(result.steps[0].flags.find(v.carry ? "CF=1" : "CF=0") != std::string::npos);
        CHECK(result.steps[0].flags.find(v.overflow ? "OF=1" : "OF=0") != std::string::npos);
    }
    auto mem = code({0x53,0xff,0x34,0x24,0x83,0x04,0x24,1,0x58,0x59,0xc3});
    auto run = simulate(mem,{{"rsp",1024},{"rbx",3}});
    CHECK(run.stop == "return" && run.registers.at("rax") == 4 && run.registers.at("rcx") == 3);
    CHECK(run.memory.at(1008) == 4 && run.registers.at("rsp") == 1024);
    auto load = code({0x0f,0xbe,0x01,0x0f,0xaf,0xc0,0x6b,0x11,0xff,0xc3});
    CHECK(simulate(load,{{"rcx",5}}).stop == "missing byte 0x5");
    std::map<Address, std::uint8_t> input;
    input[5] = 0xfe;
    input[6] = input[7] = input[8] = 0xff;
    run = simulate(load,{{"rcx",5}},input);
    CHECK(run.stop == "return" && run.registers.at("rax") == 4 && run.registers.at("rdx") == 2);
    auto loop = code({0xeb,0xfe});
    CHECK(simulate(loop,{},{},37).steps.size() == 37);
    auto call = code({0x31,0xc0,0xe8,0,0,0,0,0xc3});
    auto bounded = simulate(call);
    CHECK(bounded.stop == "call" && bounded.steps.size() == 1 && bounded.registers.at("rax") == 0);
    CHECK(simulate(code({0x74,0,0xc3})).stop == "unknown condition");

    auto file = examplePe(Architecture::x64);
    const Bytes bad{0xe8,1,0,0,0,0xc3,0x48,0xc7,4,0x24,0,0,0,0,0xc3};
    std::copy(bad.begin(), bad.end(), file.begin()+0x200);
    auto w = Workspace::open(file, "unbalanced");
    auto base = w.location().function;
    auto stopped = w.simulate({{"rsp",1024}}, {}, 256, true);
    CHECK(stopped.stop == "return address mismatch" && stopped.pc == base+14);
    CHECK(stopped.steps.size() == 2 && stopped.registers.at("rsp") == 1016);
    CHECK(stopped.function == base+6 && w.visited() == 1);
    const Bytes recursive{0xe8,0xfb,0xff,0xff,0xff,0xc3};
    std::copy(recursive.begin(),recursive.end(),file.begin()+0x200);
    w = Workspace::open(file,"recursive");
    CHECK(w.simulate({{"rsp",1024}}, {}, 256, true).stop == "call depth limit");
    auto narrow = examplePe(Architecture::x86);
    const Bytes clean{0x6a,7,0xe8,1,0,0,0,0xc3,0x8b,0x44,0x24,4,0xc2,4,0};
    std::copy(clean.begin(),clean.end(),narrow.begin()+0x200);
    w = Workspace::open(narrow,"callee cleanup");
    run = w.simulate({{"esp",1024}}, {}, 256, true);
    CHECK(run.stop == "return" && run.registers.at("eax") == 7 && run.registers.at("esp") == 1024);
    const Bytes edit{0xe8,1,0,0,0,0xc3,0xb8,4,0,0,0,0xc3};
    std::copy(edit.begin(),edit.end(),file.begin()+0x200);
    w = Workspace::open(file, "edit");
    const auto callee = w.location().function+6;
    w.navigate(callee);
    w.page().session.edit(0,ConstantEdit{callee,0,4,9});
    CHECK(w.back());
    CHECK(w.simulate({{"rsp",1024}}, {}, 256, true).registers.at("rax") == 9);
}
} // namespace

int main() { return runTests(tests); }
