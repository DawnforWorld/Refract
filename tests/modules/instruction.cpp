#include <refract/instruction.hpp>

#include "check.hpp"
#include "step.hpp"

#include <array>
#include <future>
#include <limits>
#include <string_view>

namespace {
using namespace refract;
using Bytes = std::vector<std::uint8_t>;

DecodedInstruction first(const Bytes& bytes, X86Mode mode = X86Mode::x64, std::uint64_t address = 0x1000)
{
    auto step = decode_one(bytes, mode, address);
    if (!step.ok()) {
        throw std::runtime_error(step.error().reason);
    }
    CHECK(step.value().address == address);
    return std::move(step).value();
}

void check_operands()
{
    Bytes bytes{0x48, 0x89, 0xd8, 0xc3};
    const auto x64 = first(bytes);
    const auto x86 = first(bytes, X86Mode::x86);
    bytes.assign(bytes.size(), 0);
    CHECK(x86.mnemonic == "dec" && x86.size() == 1 && x86.bytes[0] == 0x48);
    CHECK(x86.operands.at(0).width_bits == 32);
    CHECK(std::get<RegisterOperand>(x86.operands[0].value).name == "eax");
    CHECK(x64.mnemonic == "mov" && x64.operand_text == "rax, rbx");
    CHECK(x64.bytes == Bytes({0x48, 0x89, 0xd8}) && x64.size() == 3);
    CHECK(x64.flow == FlowKind::Sequential && x64.can_fall_through() && !x64.direct_target);
    CHECK(x64.operands.size() == 2 && x64.operands[0].width_bits == 64);
    CHECK(std::get<RegisterOperand>(x64.operands[0].value).name == "rax");
    CHECK(std::get<RegisterOperand>(x64.operands[1].value).name == "rbx");

    const auto immediate = first({0x48, 0x83, 0xc0, 0xff}); // add rax, -1
    CHECK(std::get<ImmediateOperand>(immediate.operands.at(1).value).value == -1);
    CHECK(immediate.operands[1].width_bits == 64 && !immediate.direct_target);

    const auto indexed = first({0x48, 0x8b, 0x44, 0x8b, 0xf0});
    const auto& src = indexed.operands.at(1);
    const auto& mem = std::get<MemoryOperand>(src.value);
    CHECK(src.width_bits == 64 && !mem.segment && mem.base == "rbx" && mem.index == "rcx");
    CHECK(mem.scale == 4 && mem.displacement == -16);

    const auto segmented = first({0x65, 0x48, 0x8b, 0x04, 0x25, 0x30, 0, 0, 0});
    const auto& absolute = std::get<MemoryOperand>(segmented.operands.at(1).value);
    CHECK(absolute.segment == "gs" && !absolute.base && !absolute.index);
    CHECK(absolute.displacement == 0x30);
    CHECK(std::get<RegisterOperand>(x64.operands[1].value).name == "rbx");
    CHECK(mem.base == "rbx" && mem.displacement == -16); // Later decodes reused the scratch record.
}

void check_flow()
{
    for (const auto mode : {X86Mode::x86, X86Mode::x64}) {
        const auto loop = first({0xeb, 0xfe}, mode); // T05.1
        CHECK(loop.flow == FlowKind::UnconditionalBranch && !loop.can_fall_through());
        CHECK(loop.direct_target == 0x1000);
        const auto same = first({0x74, 0, 0xc3}, mode); // T05.2
        CHECK(same.flow == FlowKind::ConditionalBranch && same.direct_target == 0x1002);
        CHECK(same.can_fall_through() && same.size() == 2);
        CHECK(first({0xeb, 0xfd}, mode, 0x1002).direct_target == 0x1001); // T05.3 and T05.5
        CHECK(first({0x74, 5, 0xc3}, mode).direct_target == 0x1007); // T05.4
        const auto zero = first({0x74, 0xfe, 0xc3}, mode, 0); // T05.7
        CHECK(zero.direct_target.has_value() && *zero.direct_target == 0);

        const auto counter = first({0xe2, 0xfe}, mode);
        CHECK(counter.flow == FlowKind::ConditionalBranch && counter.direct_target == 0x1000);
        const auto indirect = first({0xff, 0xe0}, mode);
        CHECK(indirect.flow == FlowKind::UnconditionalBranch && !indirect.can_fall_through());
        CHECK(!indirect.direct_target);
        const auto& reg = std::get<RegisterOperand>(indirect.operands.at(0).value);
        CHECK(reg.name == (mode == X86Mode::x86 ? "eax" : "rax"));
        const auto call = first({0xe8, 7, 0, 0, 0}, mode, 0x401024);
        CHECK(call.flow == FlowKind::Call && call.can_fall_through() && call.direct_target == 0x401030);
        const auto ret = first({0xc2, 0x10, 0}, mode);
        CHECK(ret.flow == FlowKind::Return && !ret.can_fall_through() && !ret.direct_target);
        const auto trap = first({0xcc}, mode);
        CHECK(trap.flow == FlowKind::Unknown && !trap.can_fall_through() && !trap.direct_target);
    }

    const auto high = first({0x0f, 0x85, 0xfa, 0xff, 0xff, 0xff}, X86Mode::x64, 0xffff800000001000);
    CHECK(high.flow == FlowKind::ConditionalBranch && high.direct_target == high.address);
    const auto mem_call = first({0xff, 0x15, 0x34, 0x12, 0, 0});
    CHECK(mem_call.flow == FlowKind::Call && mem_call.can_fall_through() && !mem_call.direct_target);
    const auto& src = std::get<MemoryOperand>(mem_call.operands.at(0).value);
    CHECK(src.base == "rip" && src.displacement == 0x1234);
    const auto far_jump = first({0xea, 0x34, 0x12, 0, 0, 8, 0}, X86Mode::x86);
    CHECK(far_jump.flow == FlowKind::UnconditionalBranch && !far_jump.direct_target);
}

void check_failures()
{
    const auto expect = [](StepResult step, DecodeErrorCode code, std::uint64_t address) {
        CHECK(!step.ok() && step.error().code == code && step.error().address == address);
        CHECK(!step.error().reason.empty());
    };
    const Bytes prefix{0x90, 0x0f};
    CHECK(first(prefix).size() == 1);
    expect(decode_one({prefix.data() + 1, 1}, X86Mode::x64, 0x1001),
           DecodeErrorCode::Undecodable, 0x1001);
    expect(decode_one({}, X86Mode::x86, 0x1000), DecodeErrorCode::Undecodable, 0x1000);
    expect(decode_one({nullptr, 1}, X86Mode::x64, 0), DecodeErrorCode::InvalidInput, 0);
    expect(decode_one(prefix, static_cast<X86Mode>(99), 3), DecodeErrorCode::InvalidInput, 3);
    expect(decode_one(prefix, X86Mode::x86, 0x100000000), DecodeErrorCode::InvalidInput, 0x100000000);
    expect(decode_one(Bytes{0x0f}, X86Mode::x64, 0x1000), DecodeErrorCode::Undecodable, 0x1000);
    expect(decode_one(Bytes(16, 0x66), X86Mode::x64, 9), DecodeErrorCode::Undecodable, 9);
    const auto top = std::numeric_limits<std::uint64_t>::max();
    CHECK(first(prefix, X86Mode::x64, top).size() == 1);
    expect(decode_one(Bytes{0x85, 0xc0}, X86Mode::x64, top), DecodeErrorCode::Undecodable, top);
    expect(decode_one(Bytes{0x85, 0xc0}, X86Mode::x86, 0xffffffff), DecodeErrorCode::Undecodable, 0xffffffff);
    CHECK(first({0xc3}).flow == FlowKind::Return); // An earlier stop must not poison the next call.
}

void check_threads()
{
    // Each worker alternates modes, addresses and successful/failed decodes.
    std::array<std::future<void>, 4> workers;
    for (std::size_t i = 0; i < workers.size(); ++i) {
        workers[i] = std::async(std::launch::async, [i] {
            for (std::size_t j = 0; j < 128; ++j) {
                const auto mode = (i + j) % 2 == 0 ? X86Mode::x86 : X86Mode::x64;
                const auto address = 0x1000 * (i + 1) + j;
                const auto branch = first({0x74, 0xfe}, mode, address);
                const auto stop = decode_one(Bytes{0x0f}, mode, address + 2).error();
                CHECK(stop.code == DecodeErrorCode::Undecodable && stop.address == address + 2);
                const auto next = first({0x48, 0x89, 0xd8}, mode, address + 3);
                CHECK(next.size() == (mode == X86Mode::x86 ? 1u : 3u));
                CHECK(branch.direct_target == address && branch.bytes == Bytes({0x74, 0xfe}));
            }
        });
    }
    for (auto& worker : workers) {
        worker.get();
    }
}

void check_backend()
{
    const Bytes input{0x90};
    const auto reject = [&](detail::DecodeStep backend) {
        const auto step = detail::decode_one_with(input, X86Mode::x64, 0x401022, backend);
        CHECK(!step.ok() && step.error().code == DecodeErrorCode::BackendFailure);
        CHECK(step.error().address == 0x401022 && !step.error().reason.empty());
    };
    reject([](ByteView, X86Mode, std::uint64_t at) -> StepResult { return DecodedInstruction{at, {}}; });
    reject([](ByteView, X86Mode, std::uint64_t at) -> StepResult { return DecodedInstruction{at, {0x90, 0x90}}; });
    reject([](ByteView, X86Mode, std::uint64_t at) -> StepResult { return DecodedInstruction{at + 1, {0x90}}; });
    reject([](ByteView, X86Mode, std::uint64_t at) -> StepResult { return DecodedInstruction{at, {0xc3}}; });
    reject([](ByteView, X86Mode, std::uint64_t at) -> StepResult {
        return DecodeError{DecodeErrorCode::Undecodable, at + 1, "wrong stop"};
    });
    reject([](ByteView, X86Mode, std::uint64_t) -> StepResult { throw std::runtime_error("backend unavailable"); });

    const auto capped = detail::decode_one_with(Bytes(32, 0x90), X86Mode::x64, 0,
        [](ByteView view, X86Mode, std::uint64_t at) -> StepResult {
            CHECK(view.size == 15);
            return DecodedInstruction{at, {0x90}};
        });
    CHECK(capped.ok());
}
} // namespace

int main(int argc, char** argv)
{
    return run_test([&] {
        CHECK(argc == 2);
        const std::string_view test{argv[1]};
        if (test == "operands") {
            check_operands();
        } else if (test == "flow") {
            check_flow();
        } else if (test == "failures") {
            check_failures();
        } else if (test == "threads") {
            check_threads();
        } else {
            CHECK(test == "backend");
            check_backend();
        }
    });
}
