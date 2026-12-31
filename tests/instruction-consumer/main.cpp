#include <refract/instruction.hpp>

#include <array>
#include <iostream>

int main()
{
    using namespace refract;
    const std::array<std::uint8_t, 4> bytes{0x74, 0x06, 0xff, 0xe0};
    const auto branch = decode_one(bytes, X86Mode::x64, 0x401022);
    if (!branch.ok()) {
        std::cerr << branch.error().reason << '\n';
        return 1;
    }
    const auto& jump = branch.value();
    if (jump.flow != FlowKind::ConditionalBranch || jump.size() != 2 ||
        !jump.can_fall_through() || jump.direct_target != 0x40102a) {
        return 2;
    }
    std::cout << std::hex << "conditional target=0x" << *jump.direct_target
              << " fallthrough=0x" << jump.address + jump.size() << '\n';

    const auto next = decode_one({bytes.data() + 2, 2}, X86Mode::x64, 0x401024);
    if (!next.ok() || next.value().flow != FlowKind::UnconditionalBranch ||
        next.value().direct_target || next.value().can_fall_through() ||
        next.value().operands.size() != 1) {
        return 3;
    }
    const auto* reg = std::get_if<RegisterOperand>(&next.value().operands[0].value);
    if (!reg || reg->name != "rax") {
        return 4;
    }
    std::cout << "indirect target=unknown register=" << reg->name << '\n';
    return 0;
}
