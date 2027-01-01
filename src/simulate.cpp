#include <refract/simulate.hpp>
#include <refract/workspace.hpp>
#include "decode.hpp"
#include "flags.hpp"

#include <format>
#include <functional>
#include <stdexcept>

namespace refract {
namespace {
using Op = Operation;
struct Halt { std::string reason; };
using Resolver = std::function<const Function*(Address)>;

struct Cursor {
    const Function* function;
    Address block;
    std::size_t offset;
};

struct Continuation {
    Cursor cursor;
    Address top, expected;
};

class Machine {
    const Function& f;
    unsigned bits;
    std::string sp, bp;
    Simulation out;
    SimStep step{};
    std::optional<detail::Flags> flags;
    std::vector<Continuation> calls;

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

    void enter(Cursor& pos, const Instruction& inst, const Resolver& resolve)
    {
        if (inst.args.size() != 1 || !inst.args[0].name.empty() || inst.bytes.size() != 5
            || inst.bytes[0] != 0xe8 || inst.width != bits)
            throw Halt{"indirect or unsupported call"};
        if (calls.size() == 32)
            throw Halt{"call depth limit"};
        const Address ret = truncateTo(inst.address + inst.bytes.size(), bits);
        const auto& items = pos.function->blocks.at(pos.block);
        Cursor next = pos;
        if (pos.offset + 1 < items.size()) {
            if (items[++next.offset].address != ret)
                throw Halt{"unknown continuation"};
        } else {
            if (inst.exits.empty() || inst.exits.front().target != ret)
                throw Halt{"unknown continuation"};
            next = {pos.function, ret, 0};
        }
        const auto* callee = resolve(inst.args[0].value);
        if (!callee)
            throw Halt{"unavailable callee"};
        const auto top = truncateTo(reg(sp, bits) - bits / 8, bits);
        store(top, bits, ret);
        put(sp, bits, top);
        calls.push_back({next, top, ret});
        step.next = callee->entry;
        pos = {callee, callee->entry, 0};
    }

    void resume(Cursor& pos, const Instruction& inst)
    {
        const auto& caller = calls.back();
        const auto top = reg(sp, bits);
        if (top != caller.top || load(top, bits) != caller.expected)
            throw Halt{"return address mismatch"};
        unsigned cleanup = 0;
        if (inst.bytes.front() == 0xc2) {
            if (inst.bytes.size() != 3)
                throw Halt{"unsupported return"};
            cleanup = inst.bytes[1] | (unsigned(inst.bytes[2]) << 8);
        }
        put(sp, bits, top + bits / 8 + cleanup);
        pos = caller.cursor;
        step.next = caller.expected;
        calls.pop_back();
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
                   std::map<Address, std::uint8_t> memory, unsigned limit, const Resolver& resolve = {})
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
        Cursor pos{&f, f.entry, 0};
        out.function = out.pc = f.entry;
        out.stop = "step limit";
        while (out.steps.size() < limit) {
            const auto& items = pos.function->blocks.at(pos.block);
            const auto& inst = items.at(pos.offset);
            step = {inst.address};
            step.function = pos.function->entry;
            step.depth = static_cast<unsigned>(calls.size());
            auto [line, inserted] = out.listing.try_emplace({step.function, inst.address});
            if (inserted)
                line->second = render(inst, f.arch);
            try {
                if (inst.bytes.empty())
                    throw Halt{"native IR required"};
                if (inst.op == Op::call && resolve) {
                    enter(pos, inst, resolve);
                } else {
                    execute(inst);
                    if (inst.op == Op::ret) {
                        if (!calls.empty())
                            resume(pos, inst);
                    } else if (pos.offset + 1 < items.size()) {
                        step.next = items[++pos.offset].address;
                    } else {
                        if (inst.op != Op::branch)
                            step.next = inst.exits.front().target;
                        pos.offset = 0;
                        if (step.next)
                            pos.block = *step.next;
                    }
                }
            } catch (const Halt& halt) {
                out.stop = halt.reason;
                break;
            }
            out.steps.push_back(std::move(step));
            if (!out.steps.back().next) {
                out.stop = inst.op == Op::ret ? "return" : "unresolved edge";
                break;
            }
            out.pc = *out.steps.back().next;
            out.function = pos.function->entry;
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

Simulation Workspace::simulate(std::map<std::string, Address> registers,
                               std::map<Address, std::uint8_t> memory,
                               unsigned limit, bool followCalls) const
{
    const auto& root = *active_.session.current().function;
    if (!module_ || !followCalls)
        return refract::simulate(root, std::move(registers), std::move(memory), limit);
    std::map<Address, Function> decoded;
    const auto resolve = [&](Address entry) -> const Function* {
        if (entry == root.entry)
            return &root;
        if (const auto it = others_.find(entry); it != others_.end())
            return it->second.session.current().function.get();
        if (const auto it = decoded.find(entry); it != decoded.end())
            return &it->second;
        if (!module_->image().isCode(entry))
            return nullptr;
        if (decoded.size() >= 32)
            throw Halt{"function limit"};
        const auto& symbols = module_->functions();
        const auto end = symbols.contains(entry) ? symbols.at(entry).end : std::optional<Address>{};
        try {
            auto fn = decodeFunction(module_->bytes(), module_->image(), entry, end, nullptr);
            return &decoded.emplace(entry, std::move(fn)).first->second;
        } catch (const std::invalid_argument&) {
            return nullptr;
        }
    };
    return Machine(root).run(registers, std::move(memory), limit, resolve);
}
} // namespace refract
