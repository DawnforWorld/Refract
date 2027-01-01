#include <refract/workspace.hpp>

#include <algorithm>
#include <deque>
#include <memory>

namespace refract {
namespace {
using Offset = std::optional<std::int64_t>;
using Op = Operation;

// Stay away from wrapped offsets, including in 32-bit address space.
constexpr std::int64_t bound = 1 << 29;
Offset plus(Offset address, std::int64_t delta)
{
    if (!address || delta < -2 * bound || delta > 2 * bound)
        return {};
    const auto result = *address + delta;
    return result >= -bound && result < bound ? Offset{result} : Offset{};
}

struct Value {
    std::optional<Address> literal;
    Offset pointer;
    std::string label;
    std::optional<Location> producer;
    bool operator==(const Value&) const = default;
    std::string text() const
    {
        if (literal)
            return hex(*literal);
        if (pointer)
            return "SP0" + std::string(*pointer < 0 ? "-" : "+") + hex(std::abs(*pointer));
        return label.empty() ? "?" : label;
    }
};

struct Store {
    Location site;
    unsigned size;
    std::string role;
    Value value;
    bool operator==(const Store&) const = default;
};
struct Cell {
    std::shared_ptr<const Store> store;
    unsigned index;
    bool operator==(const Cell& other) const
    {
        return index == other.index && *store == *other.store;
    }
};

struct State {
    std::map<std::string, Value> registers;
    std::map<std::int64_t, Cell> bytes;
    Value get(const std::string& key) const
    {
        const auto it = registers.find(key);
        return it == registers.end() ? Value{} : it->second;
    }
    bool merge(const State& incoming)
    {
        const auto intersect = [](auto& old, const auto& next) {
            return std::erase_if(old, [&](const auto& item) {
                auto it = next.find(item.first);
                return it == next.end() || it->second != item.second;
            });
        };
        const auto removed = intersect(registers, incoming.registers);
        return intersect(bytes, incoming.bytes) || removed;
    }
};

class Frame {
    const Function& fn;
    StackReport& report;
    const unsigned bits, word;
    const std::string sp, bp;
    std::int64_t entry;
    bool rooted;
    bool record{};
    Location site{};
    Offset before;
    bool clipped{};

    void emitEvent(std::string kind, std::string role, Offset address, unsigned size,
                   const Value& v, std::vector<StackPiece> pieces = {})
    {
        if (!record)
            return;
        if (report.events.size() >= 32768) {
            clipped = true;
            return;
        }
        report.events.push_back({site, std::move(kind), std::move(role), v.text(),
            address ? Offset{*address - entry} : Offset{},
            address && before ? Offset{*address - *before} : Offset{},
            rooted ? address : Offset{}, size, v.producer, std::move(pieces)});
    }

    Value operand(const State& state, const Operand& arg, unsigned width) const
    {
        if (arg.name.empty())
            return {truncateTo(arg.value, width)};
        Value v = state.get(registerKey(arg.name, fn.arch));
        if (v.literal)
            v.literal = truncateTo(*v.literal >> registerShift(arg.name), width);
        if (width != bits) {
            v.pointer.reset();
            v.label.clear();
        }
        if (!v.literal && !v.pointer && v.label.empty())
            v.label = arg.name;
        return v;
    }

    void put(State& state, const std::string& name, Value value, unsigned width)
    {
        const auto key = registerKey(name, fn.arch);
        if (width < bits)
            value.pointer.reset();
        if (width < 32) {
            const auto old = state.get(key);
            const auto shift = registerShift(name);
            const auto mask = truncateTo(UINT64_MAX, width) << shift;
            if (old.literal && value.literal)
                value.literal = (*old.literal & ~mask) | ((*value.literal << shift) & mask);
            else
                value = {};
        }
        value.producer = site;
        state.registers[key] = std::move(value);
    }

    Offset effective(const State& state, const Memory& m) const
    {
        if (m.addressBits != bits || (!m.segment.empty() && m.segment != "ss"))
            return {};
        auto base = state.get(m.base);
        if (m.index.empty())
            return plus(base.pointer, m.displacement);
        auto index = state.get(m.index);
        if (m.base.empty() && m.scale == 1)
            return plus(index.pointer, m.displacement);
        if (!index.literal)
            return {};
        const auto disp = truncateTo(*index.literal * m.scale + m.displacement, bits);
        return plus(base.pointer, bits == 32 ? std::int32_t(disp) : std::int64_t(disp));
    }

    Value access(State& state, Offset address, unsigned size, std::string role,
                 const Value* write = nullptr, bool candidate = false, Offset relative = {})
    {
        std::vector<StackPiece> pieces;
        Value value;
        Address combined{};
        bool known = true;
        for (unsigned i = 0; i < size; ++i) {
            auto it = address ? state.bytes.find(*address + i) : state.bytes.end();
            if (it == state.bytes.end()) {
                known = false;
                if (record) {
                    if (pieces.empty() || pieces.back().writer)
                        pieces.push_back({i, 0});
                    ++pieces.back().size;
                }
                continue;
            }
            const auto& [store, index] = it->second;
            if (record) {
                if (pieces.empty() || pieces.back().writer != store->site
                    || pieces.back().writerOffset + pieces.back().size != index)
                    pieces.push_back({i, 0, index, store->site, store->role});
                ++pieces.back().size;
            }
            if (!i && !index && store->size == size)
                value = store->value;
            if (i && (index != i || state.bytes.find(*address) == state.bytes.end()
                      || *store != *state.bytes.at(*address).store))
                value = {};
            if (store->value.literal)
                combined |= ((*store->value.literal >> (8 * index)) & 255) << (8 * i);
            else
                known = false;
        }
        if (known)
            value.literal = combined;
        if (write) {
            value = *write;
            if (!address) {
                state.bytes.clear();
            } else {
                if (state.bytes.size() + size > 1024) {
                    state.bytes.clear();
                    clipped = true;
                }
                auto store = std::make_shared<Store>(Store{site, size, role, value});
                for (unsigned i = 0; i < size; ++i)
                    state.bytes[*address + i] = {store, i};
            }
        }
        const auto count = report.events.size();
        emitEvent(write ? "write" : candidate ? "argument" : "read",
                  std::move(role), address, size, value, std::move(pieces));
        if (count < report.events.size() && !report.events.back().spOffset)
            report.events.back().spOffset = relative;
        return value;
    }

    void arguments(State& state)
    {
        if (!record || !report.windowsAbi)
            return;
        if (bits == 64)
            for (const auto* reg : {"rcx", "rdx", "r8", "r9"}) {
                const auto v = state.get(reg);
                if (v.producer && v.producer->function == fn.entry)
                    emitEvent("argument", reg, {}, word, v);
            }
        for (unsigned i = 0; i < 12; ++i) {
            const auto address = plus(before, i * word + (bits == 64 ? 32 : 0));
            if (!address || *address >= entry)
                break;
            const auto it = state.bytes.find(*address);
            if (it == state.bytes.end() || it->second.index)
                continue;
            const auto& store = *it->second.store;
            if (!store.value.producer && !store.value.label.empty())
                continue; // A spill of an incoming register is not evidence of argument setup.
            if (store.site.function == fn.entry && (store.role == "store" || store.role == "push"))
                access(state, address, std::min(store.size, word),
                       "arg" + std::to_string(i + (bits == 64 ? 5 : 1)), nullptr, true);
        }
    }

    Value calculate(const Instruction& inst, const Value& a, const Value& b) const
    {
        if (inst.op == Op::assign || inst.op == Op::load)
            return a;
        if (a.pointer && b.literal && inst.width == bits && (inst.op == Op::add || inst.op == Op::sub)) {
            const auto amount = inst.op == Op::sub ? Address{} - *b.literal : *b.literal;
            return {{}, plus(a.pointer, bits == 32 ? std::int32_t(amount) : std::int64_t(amount))};
        }
        if ((inst.op == Op::bitXor || inst.op == Op::sub) && inst.args.size() == 2
            && inst.args[0] == inst.args[1])
            return {0};
        if (a.literal && (b.literal || inst.op == Op::bitNot
                          || inst.op == Op::zeroExtend || inst.op == Op::signExtend))
            return {evaluateScalar(inst.op, inst.width, *a.literal, b.literal.value_or(0), inst.sourceWidth)};
        return {};
    }

    void step(State& state, const Instruction& inst, bool entering)
    {
        site = {fn.entry, inst.address};
        before = state.get(sp).pointer;
        const auto op = inst.op;
        if (op == Op::unknown) {
            emitEvent("barrier", "opaque", {}, 0, {});
            state = {};
            return;
        }
        if (op == Op::loop)
            state.registers.erase(bits == 32 ? "ecx" : "rcx");
        if (op == Op::ret && !inst.bytes.empty() && (inst.bytes[0] == 0xc3 || inst.bytes[0] == 0xc2)) {
            access(state, before, word, "return", nullptr, false, 0);
            return;
        }
        if (op == Op::pop || op == Op::popFlags || op == Op::leave) {
            const auto top = op == Op::leave ? state.get(bp).pointer : before;
            auto v = access(state, top, word, op == Op::leave ? "leave" : op == Op::pop ? "pop" : "flags",
                            nullptr, false, op == Op::leave ? Offset{} : Offset{0});
            put(state, sp, {{}, plus(top, word)}, bits);
            if (op != Op::popFlags)
                put(state, op == Op::leave ? bp : inst.destination, v, bits);
            return;
        }

        const auto width = inst.sourceWidth ? inst.sourceWidth : inst.width;
        const auto addr = inst.memory ? effective(state, *inst.memory) : Offset{};
        Value mem;
        const bool stackBase = inst.memory && (inst.memory->base == sp || inst.memory->base == bp
                            || state.get(inst.memory->base).pointer);
        const Offset relative = inst.memory && inst.memory->base == sp && inst.memory->index.empty()
            && inst.memory->addressBits == bits && (inst.memory->segment.empty() || inst.memory->segment == "ss")
            ? Offset{inst.memory->displacement} : Offset{};
        if (inst.memory && op != Op::lea && op != Op::store && (addr || stackBase))
            mem = access(state, addr, width / 8, op == Op::push ? "push-source"
                         : op == Op::call ? "target" : memoryUpdate(inst) ? "update" : "load",
                         nullptr, false, relative);

        auto a = inst.args.empty() ? mem : operand(state, inst.args[0], width);
        if (op == Op::push || op == Op::pushFlags || op == Op::call) {
            std::string role = "push";
            if (op == Op::call) {
                arguments(state);
                role = "return";
                a = {truncateTo(inst.address + inst.bytes.size(), bits)};
            } else if (op == Op::pushFlags) {
                role = "flags";
                a = {{}, {}, bits == 32 ? "eflags" : "rflags"};
            } else if (!inst.args.empty() && !inst.args.front().name.empty()) {
                role = "register";
            }
            const auto top = plus(before, -std::int64_t(word));
            access(state, top, word, role, &a, false, -std::int64_t(word));
            if (op != Op::call || entering) {
                put(state, sp, {{}, top}, bits);
            } else {
                emitEvent("barrier", report.windowsAbi ? "abi-return" : "call", {}, 0, {});
                state.bytes.clear();
                if (!report.windowsAbi) {
                    state.registers.clear();
                } else {
                    for (const char* reg : {"rax","rcx","rdx","r8","r9","r10","r11","eax","ecx","edx","esp"})
                        state.registers.erase(reg);
                }
            }
            return;
        }
        if (op == Op::store || memoryUpdate(inst)) {
            const auto v = op == Op::store ? a : calculate(inst, mem, a);
            if (addr || stackBase)
                access(state, addr, inst.width / 8, op == Op::store ? "store" : "update", &v, false, relative);
            else if (!state.bytes.empty()) {
                state.bytes.clear();
                emitEvent("barrier", "alias", {}, 0, {});
            }
            return;
        }
        if (inst.destination.empty())
            return;
        auto b = inst.args.size() > 1 ? operand(state, inst.args[1], inst.width) : mem;
        auto result = op == Op::lea ? Value{{}, addr} : calculate(inst, a, b);
        put(state, inst.destination, result, inst.width);
        if (registerKey(inst.destination, fn.arch) == sp) {
            const auto top = state.get(sp);
            emitEvent("adjust", sp, top.pointer, 0, top);
        }
    }

public:
    Frame(const Function& function, StackReport& output, std::int64_t base, bool root)
        : fn(function), report(output), bits(fn.arch == Architecture::x64 ? 64 : 32),
          word(bits / 8), sp(bits == 64 ? "rsp" : "esp"), bp(bits == 64 ? "rbp" : "ebp"),
          entry(base), rooted(root) {}

    // Fixed point first, materialize uses only from the final block inputs.
    bool run(State& state, std::optional<Address> call)
    {
        std::map<Address, State> input{{fn.entry, state}};
        std::deque<Address> queue{fn.entry};
        std::set<Address> queued{fn.entry};
        std::size_t steps{}, cells{};
        while (!queue.empty()) {
            const auto pc = queue.front();
            queue.pop_front();
            queued.erase(pc);
            auto next = input.at(pc);
            const auto& block = fn.blocks.at(pc);
            for (const auto& inst : block) {
                if (++steps > 131072) {
                    report.diagnostics.push_back("work-limit");
                    return false;
                }
                step(next, inst, false);
            }
            for (const auto& edge : block.back().exits) {
                if (!edge.target || !fn.blocks.contains(*edge.target))
                    continue;
                const auto target = *edge.target;
                auto [it, fresh] = input.try_emplace(target, next);
                if (fresh && (cells += next.bytes.size()) > 262144) {
                    report.diagnostics.push_back("state-limit");
                    return false;
                }
                if ((fresh || it->second.merge(next)) && queued.insert(target).second)
                    queue.push_back(target);
            }
        }
        std::set<Address> relevant;
        if (call) {
            auto block = fn.blocks.upper_bound(*call);
            if (block == fn.blocks.begin() || !input.contains(std::prev(block)->first))
                return false;
            std::map<Address, std::vector<Address>> predecessors;
            for (const auto& [src, items] : fn.blocks)
                for (const auto& edge : items.back().exits)
                    if (edge.target)
                        predecessors[*edge.target].push_back(src);
            queue.push_back(std::prev(block)->first);
            while (!queue.empty()) {
                const auto pc = queue.front();
                queue.pop_front();
                if (relevant.insert(pc).second)
                    for (auto pred : predecessors[pc])
                        queue.push_back(pred);
            }
        }
        record = true;
        bool found = !call;
        for (auto& [pc, current] : input) {
            if (call && !relevant.contains(pc))
                continue;
            for (const auto& inst : fn.blocks.at(pc)) {
                step(current, inst, call == inst.address);
                if (call == inst.address) {
                    state = std::move(current);
                    found = true;
                    break;
                }
            }
        }
        if (clipped)
            report.diagnostics.push_back("storage-limit");
        return found;
    }
};
} // namespace

void StackReport::attachTrace(const Trace& trace)
{
    // Each modeled instruction has at most one stack access per direction.
    std::map<std::pair<Address, bool>, StackAccess*> index;
    for (auto& e : events) {
        if (e.site.function != trace.entry)
            continue;
        e.observations.clear();
        if (e.spOffset && (e.kind == "read" || e.kind == "write"))
            index[{e.site.instruction, e.kind == "write"}] = &e;
    }
    for (const auto& event : trace.events) {
        if (!event.complete || !event.sp || !event.instruction)
            continue;
        for (const auto& access : event.memory) {
            auto it = index.find({*event.instruction, access.write});
            if (it == index.end() || it->second->bytes != access.size)
                continue;
            auto& e = *it->second;
            const auto delta = *e.spOffset;
            const Address address = *event.sp + Address(delta);
            if (address != access.address || (delta < 0 ? address > *event.sp : address < *event.sp))
                continue;
            e.observations.push_back({event.id, address, access.value, event.mapping == "bytes match",
                                      event.missingBefore != 0});
        }
    }
}

StackReport Workspace::stack(bool withCallers, bool windowsAbi) const
{
    StackReport report;
    report.windowsAbi = windowsAbi;
    const auto& fn = *active_.session.current().function;
    const std::string sp = fn.arch == Architecture::x64 ? "rsp" : "esp";
    State state;
    state.registers[sp].pointer = 0;
    bool rooted = true;
    if (withCallers) {
        const auto& chain = active_.callers;
        for (std::size_t i = 0; i < chain.size(); ++i) {
            const auto site = chain[i];
            const auto target = i + 1 == chain.size() ? fn.entry : chain[i + 1].function;
            const auto page = others_.find(site.function);
            bool valid = false;
            if (page != others_.end()) {
                const auto& caller = *page->second.session.current().function;
                const auto block = caller.blocks.upper_bound(site.instruction);
                if (block != caller.blocks.begin())
                    valid = std::ranges::any_of(std::prev(block)->second, [&](const Instruction& inst) {
                        return inst.address == site.instruction && inst.op == Op::call
                            && inst.args.size() == 1 && inst.args[0] == Operand{"", target};
                    });
                if (valid)
                    valid = Frame(caller, report, *state.get(sp).pointer, rooted).run(state, site.instruction);
            }
            if (!valid) {
                report.diagnostics.push_back("stale-context");
                report.callers.clear();
                report.events.clear();
                state = {};
                state.registers[sp].pointer = 0;
                rooted = true;
                continue;
            }
            report.callers.push_back(site);
            if (!state.get(sp).pointer) {
                report.diagnostics.push_back("unknown-sp");
                state = {};
                state.registers[sp].pointer = 0;
                rooted = false;
            }
        }
    }
    Frame(fn, report, *state.get(sp).pointer, rooted).run(state, {});
    std::map<Location, StackAccess*> writes;
    for (auto& event : report.events)
        if (event.kind == "write")
            writes[event.site] = &event;
    for (const auto& event : report.events) {
        if (event.kind != "read" && event.kind != "write")
            continue;
        std::set<Location> seen;
        for (const auto& piece : event.sources) {
            if (!piece.writer || !seen.insert(*piece.writer).second)
                continue;
            if (const auto it = writes.find(*piece.writer); it != writes.end()) {
                auto& uses = event.kind == "read" ? it->second->readers : it->second->overwrites;
                uses.push_back(event.site);
            }
        }
    }
    return report;
}
} // namespace refract
