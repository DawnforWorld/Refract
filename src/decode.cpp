#include "decode.hpp"

#include <capstone/capstone.h>

#include <deque>
#include <algorithm>
#include <stdexcept>

namespace refract {
namespace {
using View = std::span<const std::uint8_t>;

Condition condition(unsigned id)
{
    switch (id) {
    case X86_INS_JO: return Condition::jo;
    case X86_INS_JNO: return Condition::jno;
    case X86_INS_JB: return Condition::jb;
    case X86_INS_JAE: return Condition::jae;
    case X86_INS_JE: return Condition::je;
    case X86_INS_JNE: return Condition::jne;
    case X86_INS_JBE: return Condition::jbe;
    case X86_INS_JA: return Condition::ja;
    case X86_INS_JS: return Condition::js;
    case X86_INS_JNS: return Condition::jns;
    case X86_INS_JP: return Condition::jp;
    case X86_INS_JNP: return Condition::jnp;
    case X86_INS_JL: return Condition::jl;
    case X86_INS_JGE: return Condition::jge;
    case X86_INS_JLE: return Condition::jle;
    case X86_INS_JG: return Condition::jg;
    default: return Condition::none;
    }
}

View mapBytes(View file, const Image& image, Address va)
{
    if (va < image.base)
        return {};
    const auto rva = va - image.base;
    for (const auto& section : image.executable) {
        if (rva >= section.rva && rva - section.rva < section.size) {
            const auto delta = rva - section.rva;
            return file.subspan(section.fileOffset + delta, section.size - delta);
        }
    }
    return {};
}

class Decoder {
public:
    explicit Decoder(Architecture arch) : nativeWidth(arch == Architecture::x64 ? 64u : 32u)
    {
        if (cs_open(CS_ARCH_X86, arch == Architecture::x64 ? CS_MODE_64 : CS_MODE_32, &handle)
            != CS_ERR_OK)
            throw std::runtime_error("Cannot initialize Capstone");
        if (cs_option(handle, CS_OPT_DETAIL, CS_OPT_ON) != CS_ERR_OK || !(insn = cs_malloc(handle))) {
            cs_close(&handle);
            throw std::runtime_error("Cannot enable instruction detail");
        }
    }
    ~Decoder()
    {
        cs_free(insn, 1);
        cs_close(&handle);
    }
    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    // Work from Capstone operands, never from the formatted assembly. An
    // indirect call references a slot, not the code address stored in it.
    std::optional<Reference> reference(const Image& image, Address entry) const
    {
        const auto& x = insn->detail->x86;
        const bool call = cs_insn_group(handle, insn, CS_GRP_CALL);
        const bool jump = cs_insn_group(handle, insn, CS_GRP_JUMP);
        for (unsigned i = 0; i < x.op_count; ++i) {
            const auto& op = x.operands[i];
            if ((jump || call) && x.op_count == 1 && op.type == X86_OP_IMM) {
                const auto target = image.arch == Architecture::x86
                    ? static_cast<std::uint32_t>(op.imm) : static_cast<Address>(op.imm);
                return Reference{entry, insn->address, target, call ? ReferenceKind::call : ReferenceKind::jump};
            }
            if (op.type != X86_OP_MEM || op.mem.index != X86_REG_INVALID
                || op.mem.segment != X86_REG_INVALID || insn->id == X86_INS_NOP)
                continue;
            auto target = static_cast<Address>(op.mem.disp);
            if (op.mem.base == X86_REG_RIP || op.mem.base == X86_REG_EIP)
                target += insn->address + insn->size;
            else if (op.mem.base != X86_REG_INVALID)
                continue;
            if (x.addr_size == 4)
                target = static_cast<std::uint32_t>(target);
            if (!image.offset(target))
                continue;
            const auto kind = call ? ReferenceKind::indirectCall : jump ? ReferenceKind::indirectJump
                : insn->id == X86_INS_LEA ? ReferenceKind::address
                : (op.access & CS_AC_WRITE) ? ReferenceKind::write : ReferenceKind::read;
            return Reference{entry, insn->address, target, kind};
        }
        return {};
    }

    std::optional<Instruction> read(View data, Address address)
    {
        auto* ptr = data.data();
        auto size = data.size();
        auto next = address;
        if (!cs_disasm_iter(handle, &ptr, &size, &next, insn))
            return {};
        Instruction inst;
        inst.address = address;
        inst.bytes.assign(insn->bytes, insn->bytes + insn->size);
        inst.assembly = insn->mnemonic;
        if (insn->op_str[0])
            inst.assembly += std::string(" ") + insn->op_str;

        const auto& x = insn->detail->x86;
        const auto group = [&](std::uint8_t g) { return cs_insn_group(handle, insn, g); };
        if (group(CS_GRP_RET)) {
            inst.op = Operation::ret;
        } else if (group(CS_GRP_JUMP) || insn->id == X86_INS_LOOP
                   || insn->id == X86_INS_LOOPE || insn->id == X86_INS_LOOPNE) {
            const bool conditional = insn->id != X86_INS_JMP && insn->id != X86_INS_LJMP;
            inst.condition = condition(insn->id);
            inst.op = insn->id == X86_INS_LOOP || insn->id == X86_INS_LOOPE || insn->id == X86_INS_LOOPNE
                ? Operation::loop : Operation::branch;
            inst.readsFlags = conditional && insn->id != X86_INS_LOOP && insn->id != X86_INS_JCXZ
                && insn->id != X86_INS_JECXZ && insn->id != X86_INS_JRCXZ;
            Edge target{conditional ? EdgeKind::taken : EdgeKind::jump, {}, {}};
            if (x.op_count == 1 && x.operands[0].type == X86_OP_IMM)
                target.target = static_cast<Address>(x.operands[0].imm);
            else
                target.unresolved = "indirect/far jump";
            inst.exits.push_back(target);
            if (conditional)
                inst.exits.push_back({EdgeKind::fallthrough, next, {}});
        } else if (group(CS_GRP_INT) || group(CS_GRP_IRET) || insn->id == X86_INS_HLT
                   || insn->id == X86_INS_UD2 || insn->id == X86_INS_SYSRET
                   || insn->id == X86_INS_SYSEXIT) {
            inst.exits.push_back({EdgeKind::next, {}, "system/trap"});
        } else {
            // Calls are opaque barriers. Assume a return without traversing the callee.
            lift(inst, x);
            inst.exits.push_back({EdgeKind::next, next, {}});
        }
        return inst;
    }

private:
    unsigned nativeWidth;
    csh handle{};
    cs_insn* insn{};

    std::string reg(x86_reg r) const
    {
        const auto* name = cs_reg_name(handle, r);
        return name ? name : "";
    }

    static bool general(const cs_x86_op& operand)
    {
        if (operand.type != X86_OP_REG)
            return false;
        const auto r = operand.reg;
        if (operand.size == 1)
            return r == X86_REG_AL || r == X86_REG_AH || r == X86_REG_BL || r == X86_REG_BH
                || r == X86_REG_CL || r == X86_REG_CH || r == X86_REG_DL || r == X86_REG_DH
                || r == X86_REG_SIL || r == X86_REG_DIL || r == X86_REG_BPL || r == X86_REG_SPL
                || (r >= X86_REG_R8B && r <= X86_REG_R15B);
        if (operand.size == 2)
            return r == X86_REG_AX || r == X86_REG_BX || r == X86_REG_CX || r == X86_REG_DX
                || r == X86_REG_SI || r == X86_REG_DI || r == X86_REG_BP || r == X86_REG_SP
                || (r >= X86_REG_R8W && r <= X86_REG_R15W);
        if (operand.size == 8)
            return r == X86_REG_RAX || r == X86_REG_RBX || r == X86_REG_RCX
                || r == X86_REG_RDX || r == X86_REG_RSI || r == X86_REG_RDI
                || r == X86_REG_RBP || r == X86_REG_RSP || (r >= X86_REG_R8 && r <= X86_REG_R15);
        return operand.size == 4 && (r == X86_REG_EAX || r == X86_REG_EBX || r == X86_REG_ECX
            || r == X86_REG_EDX || r == X86_REG_ESI || r == X86_REG_EDI
            || r == X86_REG_EBP || r == X86_REG_ESP || (r >= X86_REG_R8D && r <= X86_REG_R15D));
    }

    Memory memory(const cs_x86& x, const cs_x86_op& operand) const
    {
        const auto& m = operand.mem;
        return {reg(m.segment), reg(m.base), reg(m.index), m.disp,
                m.index == X86_REG_INVALID ? 1u : static_cast<unsigned>(m.scale),
                static_cast<unsigned>(x.addr_size * 8)};
    }

    Operand scalar(const cs_x86_op& op, unsigned bits) const
    {
        if (op.type == X86_OP_IMM)
            return {{}, truncateTo(static_cast<Address>(op.imm), bits)};
        return {reg(op.reg)};
    }

    void lift(Instruction& inst, const cs_x86& x) const
    {
        if (insn->id == X86_INS_PUSHFQ || insn->id == X86_INS_PUSHFD
            || insn->id == X86_INS_POPFQ || insn->id == X86_INS_POPFD) {
            const bool push = insn->id == X86_INS_PUSHFQ || insn->id == X86_INS_PUSHFD;
            inst.op = push ? Operation::pushFlags : Operation::popFlags;
            inst.width = nativeWidth;
            inst.readsFlags = push;
            inst.writesFlags = !push;
            return;
        }
        if (insn->id == X86_INS_LEAVE && !x.prefix[2] && !x.prefix[3]) {
            inst.op = Operation::leave;
            inst.width = nativeWidth;
            return;
        }
        if (x.op_count == 1 && general(x.operands[0]) && insn->id == X86_INS_NOT) {
            inst.op = Operation::bitNot;
            inst.width = x.operands[0].size * 8u;
            inst.destination = reg(x.operands[0].reg);
            inst.args.push_back({inst.destination});
            return;
        }
        if (x.op_count == 1 && (insn->id == X86_INS_PUSH || insn->id == X86_INS_POP
                                || insn->id == X86_INS_CALL)) {
            const auto& arg = x.operands[0];
            if (arg.size * 8u != nativeWidth)
                return;
            if ((insn->id == X86_INS_CALL || insn->id == X86_INS_PUSH) && arg.type == X86_OP_MEM) {
                inst.memory = memory(x, arg);
                inst.op = insn->id == X86_INS_CALL ? Operation::call : Operation::push;
            } else if (insn->id == X86_INS_POP) {
                if (!general(arg) || arg.reg == X86_REG_RSP || arg.reg == X86_REG_ESP)
                    return;
                inst.destination = reg(arg.reg);
                inst.op = Operation::pop;
            } else {
                if (!general(arg) && arg.type != X86_OP_IMM)
                    return;
                inst.op = insn->id == X86_INS_PUSH ? Operation::push : Operation::call;
                inst.args.push_back(scalar(arg, nativeWidth));
            }
            inst.width = nativeWidth;
            return;
        }
        Operation op;
        switch (insn->id) {
        case X86_INS_NOP: inst.op = Operation::nop; return;
        case X86_INS_MOVABS:
        case X86_INS_MOV: op = Operation::assign; break;
        case X86_INS_MOVZX: op = Operation::zeroExtend; break;
        case X86_INS_MOVSXD:
        case X86_INS_MOVSX: op = Operation::signExtend; break;
        case X86_INS_LEA: op = Operation::lea; break;
        case X86_INS_CMP: op = Operation::compare; break;
        case X86_INS_TEST: op = Operation::test; break;
        case X86_INS_ADD: op = Operation::add; break;
        case X86_INS_SUB: op = Operation::sub; break;
        case X86_INS_IMUL:
            if (x.op_count < 2 || !general(x.operands[0]))
                return;
            op = Operation::multiply;
            if (x.op_count == 3) {
                const auto& dst = x.operands[0];
                const auto& src = x.operands[1];
                const auto& factor = x.operands[2];
                if (dst.size != src.size || factor.type != X86_OP_IMM
                    || (!general(src) && src.type != X86_OP_MEM))
                    return;
                inst.op = op;
                inst.width = dst.size * 8u;
                inst.destination = reg(dst.reg);
                inst.writesFlags = true;
                if (src.type == X86_OP_MEM) {
                    inst.memory = memory(x, src);
                    inst.memoryRhs = true;
                } else {
                    inst.args.push_back(scalar(src, inst.width));
                }
                inst.args.push_back(scalar(factor, inst.width));
                return;
            }
            break;
        case X86_INS_AND: op = Operation::bitAnd; break;
        case X86_INS_OR: op = Operation::bitOr; break;
        case X86_INS_XOR: op = Operation::bitXor; break;
        case X86_INS_SHL:
        case X86_INS_SAL: op = Operation::shl; break;
        case X86_INS_SHR: op = Operation::shr; break;
        case X86_INS_SAR: op = Operation::sar; break;
        default: return;
        }
        if (x.op_count != 2)
            return;
        const auto& dst = x.operands[0];
        const auto& src = x.operands[1];
        const unsigned bits = dst.size * 8;
        if (bits != 8 && bits != 16 && bits != 32 && bits != 64)
            return;
        if (op == Operation::zeroExtend || op == Operation::signExtend) {
            if (!general(dst) || src.size >= dst.size || (src.size != 1 && src.size != 2 && src.size != 4)
                || (!general(src) && src.type != X86_OP_MEM))
                return;
            inst.op = op;
            inst.destination = reg(dst.reg);
            inst.width = bits;
            inst.sourceWidth = src.size * 8u;
            if (src.type == X86_OP_MEM)
                inst.memory = memory(x, src);
            else
                inst.args.push_back(scalar(src, inst.sourceWidth));
            return;
        }
        const bool scalarSource = src.type == X86_OP_IMM || (general(src) && src.size == dst.size);
        const bool shift = op == Operation::shl || op == Operation::shr || op == Operation::sar;
        if (shift && (!general(dst) || src.type != X86_OP_IMM))
            return;
        if (op != Operation::assign && op != Operation::lea
            && ((dst.type == X86_OP_MEM && scalarSource)
                || (general(dst) && src.type == X86_OP_MEM && src.size == dst.size))) {
            inst.op = op;
            inst.width = bits;
            inst.writesFlags = true;
            inst.memoryRhs = src.type == X86_OP_MEM;
            if (inst.memoryRhs && op != Operation::compare && op != Operation::test)
                inst.destination = reg(dst.reg);
            inst.memory = memory(x, inst.memoryRhs ? src : dst);
            inst.args.push_back(scalar(inst.memoryRhs ? dst : src, bits));
            return;
        }
        if (op == Operation::assign && dst.type == X86_OP_MEM && scalarSource) {
            inst.memory = memory(x, dst);
            inst.width = bits;
            inst.op = Operation::store;
            inst.args.push_back(scalar(src, bits));
            return;
        }
        if (!general(dst))
            return;
        if ((op == Operation::assign || op == Operation::lea) && src.type == X86_OP_MEM) {
            inst.memory = memory(x, src);
            inst.width = bits;
            inst.op = op == Operation::lea ? Operation::lea : Operation::load;
            if (op == Operation::lea)
                inst.memory->segment.clear();
            inst.destination = reg(dst.reg);
            return;
        }
        if (!scalarSource || op == Operation::lea)
            return;
        inst.width = bits;
        inst.op = op;
        if (op != Operation::compare && op != Operation::test)
            inst.destination = reg(dst.reg);
        if (op != Operation::assign) {
            inst.args.push_back(scalar(dst, bits));
            inst.writesFlags = true;
        }
        inst.args.push_back(scalar(src, bits));
    }
};
} // namespace

Function decode(View file, std::optional<std::uint32_t> rva)
{
    const auto image = parsePe(file);
    if (rva && *rva > UINT64_MAX - image.base)
        throw std::invalid_argument("RVA overflow");
    const auto entry = rva ? image.base + *rva : image.entry;
    return decodeFunction(file, image, entry, {}, nullptr);
}

Function decodeFunction(View file, const Image& image, Address entry,
                        std::optional<Address> end, std::vector<Reference>* references)
{
    Decoder decoder(image.arch);
    std::deque<Address> pending{entry};
    std::map<Address, Instruction> decoded;
    std::map<Address, std::string> failed;
    // Decode one path at a time. Split blocks only once all incoming edges are known.
    while (!pending.empty()) {
        const auto pc = pending.front();
        pending.pop_front();
        if (decoded.contains(pc) || failed.contains(pc))
            continue;
        if (end && (pc < entry || pc >= *end)) {
            failed[pc] = "function boundary";
            continue;
        }
        auto data = mapBytes(file, image, pc);
        if (end)
            data = data.first(std::min(data.size(), *end - pc));
        if (data.empty()) {
            failed[pc] = "unmapped/non-executable";
            continue;
        }
        if (decoded.size() >= 4096) {
            failed[pc] = "instruction limit";
            continue;
        }
        auto inst = decoder.read(data, pc);
        if (!inst) {
            failed[pc] = "invalid/truncated instruction";
            continue;
        }
        const auto after = decoded.lower_bound(pc);
        if ((after != decoded.end() && after->first < pc + inst->bytes.size())
            || (after != decoded.begin()
                && pc - std::prev(after)->first < std::prev(after)->second.bytes.size())) {
            failed[pc] = "overlapping instruction";
            continue;
        }
        if (references)
            if (const auto ref = decoder.reference(image, entry))
                references->push_back(*ref);
        for (const auto& edge : inst->exits) {
            if (!edge.target)
                continue;
            if (edge.kind == EdgeKind::next || edge.kind == EdgeKind::fallthrough)
                pending.push_front(*edge.target);
            else
                pending.push_back(*edge.target);
        }
        decoded.emplace(pc, std::move(*inst));
    }
    if (!decoded.contains(entry))
        throw std::invalid_argument(hex(entry) + " - " + failed.at(entry));

    std::set<Address> leaders{entry};
    for (auto& [_, inst] : decoded) {
        for (auto& edge : inst.exits) {
            if (!edge.target)
                continue;
            if (const auto failure = failed.find(*edge.target); failure != failed.end()) {
                edge.unresolved = hex(*edge.target) + " - " + failure->second;
                edge.target.reset();
            } else if (edge.kind != EdgeKind::next) {
                leaders.insert(*edge.target);
            }
        }
    }
    Function function{image.arch, entry, {}};
    for (const auto leader : leaders) {
        auto& block = function.blocks[leader];
        auto pc = leader;
        for (;;) {
            auto& inst = block.emplace_back(std::move(decoded.at(pc)));
            if (inst.exits.size() != 1 || inst.exits[0].kind != EdgeKind::next
                || !inst.exits[0].target || leaders.contains(*inst.exits[0].target))
                break;
            pc = *inst.exits[0].target;
            inst.exits.clear();
        }
    }
    if (function.blocks.size() > 512) {
        // Keep a connected BFS prefix. Never leave an edge pointing at a
        // discarded block or report a reference from a discarded instruction.
        std::set<Address> keep{entry}, sites;
        std::deque<Address> queue{entry};
        while (!queue.empty()) {
            auto& block = function.blocks.at(queue.front());
            queue.pop_front();
            for (const auto& inst : block)
                sites.insert(inst.address);
            for (auto& edge : block.back().exits) {
                if (!edge.target || keep.contains(*edge.target))
                    continue;
                if (keep.size() == 512) {
                    edge.unresolved = hex(*edge.target) + " - block limit";
                    edge.target.reset();
                } else {
                    queue.push_back(*edge.target);
                    keep.insert(*edge.target);
                }
            }
        }
        std::erase_if(function.blocks, [&](const auto& pair) { return !keep.contains(pair.first); });
        if (references)
            std::erase_if(*references, [&](const auto& ref) { return !sites.contains(ref.from); });
    }
    validate(function);
    return function;
}
} // namespace refract
