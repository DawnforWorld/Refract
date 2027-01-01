#include <refract/simulate.hpp>
#include "flags.hpp"

#include <format>
#include <stdexcept>

namespace refract {
namespace {
using Op = Operation;
struct Halt { std::string reason; };

class Machine {
    const Function& f;
    unsigned bits;
    std::string sp, bp;
    Simulation out;
    SimStep step{};
    std::optional<detail::Flags> flags;

    Address reg(const std::string& name, unsigned width)
    {
        auto it = out.registers.find(registerKey(name, f.arch));
        if (it == out.registers.end())
            throw Halt{"missing register " + name};
        const auto v = truncateTo(it->second >> registerShift(name), width);
        step.reads.push_back({name, {}, width, v});
        return v;
    }

    void put(const std::string& name, unsigned width, Address v)
    {
        const auto key = registerKey(name, f.arch);
        v = truncateTo(v, width);
        if (width < 32) {
            const auto shift = registerShift(name);
            const auto mask = truncateTo(UINT64_MAX, width) << shift;
            v = (reg(key, bits) & ~mask) | (v << shift);
        }
        out.registers[key] = v;
        step.writes.push_back({key, {}, bits, v});
    }

    Address address(const Instruction& inst)
    {
        const auto& m = *inst.memory;
        if (!m.segment.empty() || m.addressBits > bits)
            throw Halt{"unsupported addressing"};
        Address value = m.displacement;
        if (m.base == "rip" || m.base == "eip")
            value += inst.address + inst.bytes.size();
        else if (!m.base.empty())
            value += reg(m.base, m.addressBits);
        if (!m.index.empty())
            value += reg(m.index, m.addressBits) * m.scale;
        return truncateTo(value, m.addressBits);
    }

    Address load(Address at, unsigned width)
    {
        if (at > truncateTo(UINT64_MAX, bits) - (width / 8 - 1))
            throw Halt{"address wrap"};
        Address value = 0;
        for (unsigned i = 0; i < width / 8; ++i) {
            const auto it = out.memory.find(at + i);
            if (it == out.memory.end())
                throw Halt{"missing byte " + hex(at + i)};
            value |= Address(it->second) << (8 * i);
        }
        step.reads.push_back({{}, at, width, value});
        return value;
    }

    void store(Address at, unsigned width, Address value)
    {
        if (at > truncateTo(UINT64_MAX, bits) - (width / 8 - 1))
            throw Halt{"address wrap"};
        for (unsigned i = 0; i < width / 8; ++i)
            out.memory[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
        step.writes.push_back({{}, at, width, truncateTo(value, width)});
    }

    void execute(const Instruction& inst)
    {
        const auto op = inst.op;
        switch (op) {
        case Op::nop: return;
        case Op::call: throw Halt{"call"};
        case Op::unknown: throw Halt{"unknown instruction"};
        case Op::loop: throw Halt{"unsupported loop"};
        case Op::pushFlags:
        case Op::popFlags: throw Halt{"full flags unavailable"};
        case Op::branch: {
            bool taken = true;
            if (inst.exits.size() == 2) {
                if (!flags || inst.condition == Condition::none)
                    throw Halt{"unknown condition"};
                taken = flags->evaluate(inst.condition);
            }
            step.next = inst.exits[taken ? 0 : 1].target;
            return;
        }
        case Op::ret:
            if (inst.bytes.empty() || (inst.bytes.front() != 0xc3 && inst.bytes.front() != 0xc2))
                throw Halt{"unsupported return"};
            return;
        case Op::pop:
        case Op::leave: {
            const auto top = reg(op == Op::leave ? bp : sp, bits);
            const auto v = load(top, bits);
            put(sp, bits, top + bits / 8);
            put(op == Op::leave ? bp : inst.destination, bits, v);
            return;
        }
        default: break;
        }

        const auto width = inst.width;
        const auto srcWidth = inst.sourceWidth ? inst.sourceWidth : width;
        const auto arg = [&](unsigned n) {
            const auto& item = inst.args.at(n);
            return item.name.empty() ? item.value : reg(item.name, srcWidth);
        };
        const auto at = inst.memory ? address(inst) : 0;
        if (op == Op::lea || op == Op::load) {
            put(inst.destination, width, op == Op::lea ? at : load(at, width));
            return;
        }
        if (op == Op::store) {
            store(at, width, arg(0));
            return;
        }
        if (op == Op::push) {
            const auto v = inst.memory ? load(at, bits) : arg(0);
            const auto top = truncateTo(reg(sp, bits) - bits / 8, bits);
            store(top, bits, v);
            put(sp, bits, top);
            return;
        }

        Address a{}, b{};
        const bool same = (op == Op::bitXor || op == Op::sub || op == Op::compare)
            && inst.args.size() == 2 && inst.args[0] == inst.args[1];
        if (inst.memory) {
            a = load(at, srcWidth);
            if (!inst.args.empty())
                b = arg(0);
            if (inst.memoryRhs)
                std::swap(a, b);
        } else if (!same) {
            a = arg(0);
            if (inst.args.size() == 2)
                b = arg(1);
        }

        if (op != Op::test && op != Op::compare) {
            const auto v = evaluateScalar(op, width, a, b, inst.sourceWidth);
            if (!v)
                throw Halt{"unsupported operation"};
            if (memoryUpdate(inst))
                store(at, width, *v);
            else
                put(inst.destination, width, *v);
        }
        const bool shift = op == Op::shl || op == Op::shr || op == Op::sar;
        if (inst.writesFlags && !(shift && (b & (width == 64 ? 63 : 31)) == 0)) {
            flags = detail::arithmeticFlags(op, width, a, b);
            step.flags = flags ? std::format("CF={} ZF={} SF={} OF={} PF={}", int(flags->carry),
                int(flags->zero), int(flags->sign), int(flags->overflow), int(flags->parity)) : "?";
        }
    }

public:
    explicit Machine(const Function& fn)
        : f(fn), bits(f.arch == Architecture::x64 ? 64 : 32),
          sp(bits == 64 ? "rsp" : "esp"), bp(bits == 64 ? "rbp" : "ebp") {}

    Simulation run(const std::map<std::string, Address>& registers,
                   std::map<Address, std::uint8_t> memory, unsigned limit)
    {
        if (!limit || limit > 65536 || memory.size() > 1048576)
            throw std::invalid_argument("Simulation bounds exceeded");
        const std::set<std::string> names = bits == 32
            ? std::set<std::string>{"eax","ebx","ecx","edx","esi","edi","esp","ebp"}
            : std::set<std::string>{"rax","rbx","rcx","rdx","rsi","rdi","rsp","rbp",
                                    "r8","r9","r10","r11","r12","r13","r14","r15"};
        for (const auto& [key, value] : registers)
            if (!names.contains(key) || truncateTo(value, bits) != value)
                throw std::invalid_argument("Expected a full-width register and value: " + key);
        if (bits == 32 && !memory.empty() && memory.rbegin()->first > UINT32_MAX)
            throw std::invalid_argument("Address exceeds 32 bits");
        out.registers = registers;
        out.memory = std::move(memory);
        Address block = f.entry;
        std::size_t offset = 0;
        out.pc = block;
        out.stop = "step limit";
        while (out.steps.size() < limit) {
            const auto& items = f.blocks.at(block);
            const auto& inst = items.at(offset);
            step = {inst.address};
            try {
                if (inst.bytes.empty())
                    throw Halt{"native IR required"};
                execute(inst);
            } catch (const Halt& halt) {
                out.stop = halt.reason;
                break;
            }
            if (offset + 1 < items.size())
                step.next = items[++offset].address;
            else if (inst.op != Op::ret) {
                if (inst.op != Op::branch)
                    step.next = inst.exits.front().target;
                offset = 0;
                if (step.next)
                    block = *step.next;
            }
            out.steps.push_back(std::move(step));
            if (!out.steps.back().next) {
                out.stop = inst.op == Op::ret ? "return" : "unresolved edge";
                break;
            }
            out.pc = *out.steps.back().next;
        }
        return std::move(out);
    }
};
} // namespace

Simulation simulate(const Function& function, std::map<std::string, Address> registers,
                    std::map<Address, std::uint8_t> memory, unsigned limit)
{
    validate(function);
    return Machine(function).run(registers, std::move(memory), limit);
}
} // namespace refract
