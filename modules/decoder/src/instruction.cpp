#include "step.hpp"
#include "capstone_decoder.hpp"

#include <algorithm>
#include <limits>

namespace refract {
namespace {

detail::CapstoneDecoder& decoder_for(X86Mode mode)
{
    // Function analysis may request one instruction at a time in either mode.
    // Keep scratch records local to the thread and never expose them to callers.
    if (mode == X86Mode::x86) {
        thread_local detail::CapstoneDecoder decoder(X86Mode::x86, true);
        return decoder;
    }
    thread_local detail::CapstoneDecoder decoder(X86Mode::x64, true);
    return decoder;
}

std::string register_name(csh handle, x86_reg reg)
{
    const char* name = cs_reg_name(handle, reg);
    if (!name || !*name) {
        throw std::runtime_error("Missing register name");
    }
    return name;
}

std::optional<std::string> optional_register(csh handle, x86_reg reg)
{
    if (reg == X86_REG_INVALID) {
        return std::nullopt;
    }
    return register_name(handle, reg);
}

Operand convert_operand(csh handle, const cs_x86_op& op)
{
    std::optional<std::uint16_t> width;
    if (op.size) {
        width = static_cast<std::uint16_t>(op.size * 8);
    }
    switch (op.type) {
    case X86_OP_REG:
        return {width, RegisterOperand{register_name(handle, op.reg)}};
    case X86_OP_IMM:
        return {width, ImmediateOperand{op.imm}};
    case X86_OP_MEM:
        return {width, MemoryOperand{optional_register(handle, op.mem.segment),
                                    optional_register(handle, op.mem.base),
                                    optional_register(handle, op.mem.index),
                                    op.mem.scale, op.mem.disp}};
    default:
        throw std::runtime_error("Unsupported operand record");
    }
}

FlowKind classify(const cs_insn& raw)
{
    switch (raw.id) {
    case X86_INS_CALL:
    case X86_INS_LCALL:
        return FlowKind::Call;
    case X86_INS_JMP:
    case X86_INS_LJMP:
        return FlowKind::UnconditionalBranch;
    case X86_INS_LOOP:
    case X86_INS_LOOPE:
    case X86_INS_LOOPNE:
    case X86_INS_JCXZ:
    case X86_INS_JECXZ:
    case X86_INS_JRCXZ:
        return FlowKind::ConditionalBranch;
    case X86_INS_RET:
    case X86_INS_RETF:
    case X86_INS_RETFQ:
    case X86_INS_IRET:
    case X86_INS_IRETD:
    case X86_INS_IRETQ:
        return FlowKind::Return;
    case X86_INS_HLT:
    case X86_INS_UD0:
    case X86_INS_UD1:
    case X86_INS_UD2:
    case X86_INS_RSM:
    case X86_INS_SYSCALL:
    case X86_INS_SYSENTER:
    case X86_INS_SYSEXIT:
    case X86_INS_SYSEXITQ:
    case X86_INS_SYSRET:
    case X86_INS_SYSRETQ:
    case X86_INS_XABORT:
    case X86_INS_XBEGIN:
    case X86_INS_VMCALL:
    case X86_INS_VMLAUNCH:
    case X86_INS_VMRESUME:
    case X86_INS_VMMCALL:
        return FlowKind::Unknown;
    default:
        break;
    }

    const auto& detail = *raw.detail;
    const auto in_group = [&](std::uint8_t group) {
        const auto* end = detail.groups + detail.groups_count;
        return std::find(detail.groups, end, group) != end;
    };
    if (in_group(CS_GRP_JUMP)) {
        return FlowKind::ConditionalBranch; // Remaining Jcc instructions.
    }
    if (in_group(CS_GRP_INT) || in_group(CS_GRP_BRANCH_RELATIVE)) {
        return FlowKind::Unknown;
    }
    return FlowKind::Sequential;
}

StepResult from_capstone(ByteView bytes, X86Mode mode, std::uint64_t address)
{
    auto& decoder = decoder_for(mode);
    const auto start = address;
    const auto* raw = decoder.next(bytes, address);
    if (!raw) {
        return DecodeError{DecodeErrorCode::Undecodable, start, "Cannot decode instruction at this address"};
    }
    if (!raw->detail || raw->id == X86_INS_INVALID || raw->size > std::size(raw->bytes) ||
        raw->detail->groups_count > std::size(raw->detail->groups) ||
        raw->detail->x86.op_count > std::size(raw->detail->x86.operands)) {
        throw std::runtime_error("Invalid instruction detail record");
    }

    DecodedInstruction result;
    result.address = raw->address;
    result.bytes.assign(raw->bytes, raw->bytes + raw->size);
    result.mnemonic = raw->mnemonic;
    result.operand_text = raw->op_str;
    result.flow = classify(*raw);

    const auto& x86 = raw->detail->x86;
    result.operands.reserve(x86.op_count);
    for (std::size_t i = 0; i < x86.op_count; ++i) {
        result.operands.push_back(convert_operand(decoder.handle(), x86.operands[i]));
    }
    // Capstone resolves near relative immediates against the supplied address.
    // Never treat a far pointer, RET adjustment or memory displacement as a destination.
    if ((result.flow == FlowKind::ConditionalBranch || raw->id == X86_INS_JMP ||
         raw->id == X86_INS_CALL) && x86.op_count == 1 && x86.operands[0].type == X86_OP_IMM) {
        const auto target = x86.operands[0].imm;
        result.direct_target = mode == X86Mode::x86 ? static_cast<std::uint32_t>(target)
                                                    : static_cast<std::uint64_t>(target);
    }
    return result;
}

} // namespace

StepResult detail::decode_one_with(ByteView bytes, X86Mode mode, std::uint64_t address, DecodeStep decode)
{
    if (bytes.size == 0) {
        return DecodeError{DecodeErrorCode::Undecodable, address, "No instruction bytes available"};
    }
    if (!bytes.data || (mode != X86Mode::x86 && mode != X86Mode::x64)) {
        return DecodeError{DecodeErrorCode::InvalidInput, address, "Invalid byte buffer or instruction mode"};
    }
    const auto limit = mode == X86Mode::x86 ? std::numeric_limits<std::uint32_t>::max()
                                             : std::numeric_limits<std::uint64_t>::max();
    if (address > limit) {
        return DecodeError{DecodeErrorCode::InvalidInput, address, "Address exceeds instruction mode"};
    }
    bytes.size = std::min(bytes.size, max_x86_instruction_size);
    if (bytes.size - 1 > limit - address) {
        bytes.size = static_cast<std::size_t>(limit - address + 1);
    }
    try {
        auto step = decode(bytes, mode, address);
        if (!step.ok()) {
            if (step.error().address != address) {
                return DecodeError{DecodeErrorCode::BackendFailure, address, "Mismatched stop address"};
            }
            return step;
        }
        const auto& decoded = step.value();
        if (decoded.address != address || !decoded.size() || decoded.size() > bytes.size ||
            !std::equal(decoded.bytes.begin(), decoded.bytes.end(), bytes.data)) {
            return DecodeError{DecodeErrorCode::BackendFailure, address, "Instruction does not match input"};
        }
        return step;
    } catch (const std::runtime_error& error) {
        return DecodeError{DecodeErrorCode::BackendFailure, address, error.what()};
    }
}

StepResult decode_one(ByteView bytes, X86Mode mode, std::uint64_t address)
{
    return detail::decode_one_with(bytes, mode, address, from_capstone);
}

} // namespace refract
