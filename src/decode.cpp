#include "decode.hpp"

#include <capstone/capstone.h>

#include <deque>
#include <algorithm>
#include <stdexcept>

namespace refract {
namespace {
using View = std::span<const std::uint8_t>;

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
    explicit Decoder(Architecture arch)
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
            inst.op = insn->id == X86_INS_LOOP || insn->id == X86_INS_LOOPE || insn->id == X86_INS_LOOPNE
                ? Operation::loop : Operation::branch;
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
    csh handle{};
    cs_insn* insn{};

    void lift(Instruction& inst, const cs_x86& x) const
    {
        Operation op;
        switch (insn->id) {
        case X86_INS_NOP: inst.op = Operation::nop; return;
        case X86_INS_MOV: op = Operation::assign; break;
        case X86_INS_ADD: op = Operation::add; break;
        case X86_INS_SUB: op = Operation::sub; break;
        case X86_INS_AND: op = Operation::bitAnd; break;
        case X86_INS_OR: op = Operation::bitOr; break;
        case X86_INS_XOR: op = Operation::bitXor; break;
        default: return;
        }
        const auto gpr = [](const cs_x86_op& operand) {
            if (operand.type != X86_OP_REG || operand.size != 4)
                return false;
            const auto r = operand.reg;
            return r == X86_REG_EAX || r == X86_REG_EBX || r == X86_REG_ECX
                || r == X86_REG_EDX || r == X86_REG_ESI || r == X86_REG_EDI
                || r == X86_REG_EBP || r == X86_REG_ESP || (r >= X86_REG_R8D && r <= X86_REG_R15D);
        };
        if (x.op_count != 2 || !gpr(x.operands[0]))
            return;
        const auto& src = x.operands[1];
        Operand rhs;
        if (gpr(src))
            rhs.name = cs_reg_name(handle, src.reg);
        else if (src.type == X86_OP_IMM)
            rhs.value = static_cast<std::uint32_t>(src.imm);
        else
            return;
        inst.op = op;
        inst.destination = cs_reg_name(handle, x.operands[0].reg);
        if (op != Operation::assign) {
            inst.args.push_back({inst.destination});
            inst.writesFlags = true;
        }
        inst.args.push_back(rhs);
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
