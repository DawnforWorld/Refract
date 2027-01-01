#include "ssa.hpp"

#include <deque>
#include <stdexcept>

namespace refract {
namespace {
using Names = std::set<std::string>;
using Bindings = std::map<std::string, Definition>;
using Blocks = std::set<Address>;
using Incoming = std::vector<std::pair<Address, EdgeKind>>;

struct Effects {
    std::vector<std::string> reads;
    Names writes;
    bool barrier{};
};

Effects effects(const Instruction& inst, Architecture arch)
{
    Effects result;
    result.barrier = inst.op == Operation::unknown || inst.op == Operation::call;
    for (const auto& arg : inst.args)
        result.reads.push_back(registerKey(arg.name, arch));
    if (inst.memory) {
        const auto& m = *inst.memory;
        for (const auto* reg : {&m.base, &m.index})
            if (!reg->empty() && *reg != "rip" && *reg != "eip")
                result.reads.push_back(registerKey(*reg, arch));
    }
    if (!inst.destination.empty()) {
        const auto key = registerKey(inst.destination, arch);
        if (inst.width < 32)
            result.reads.push_back(key); // the rest of the physical register survives
        result.writes.insert(key);
    }
    if (inst.op == Operation::push || inst.op == Operation::pop
        || inst.op == Operation::pushFlags || inst.op == Operation::popFlags) {
        const auto sp = arch == Architecture::x64 ? "rsp" : "esp";
        result.reads.emplace_back(sp);
        result.writes.insert(sp);
    }
    if (inst.op == Operation::leave) {
        const auto bp = arch == Architecture::x64 ? "rbp" : "ebp";
        result.reads.emplace_back(bp);
        result.writes.insert(bp);
        result.writes.emplace(arch == Architecture::x64 ? "rsp" : "esp");
    }
    if (inst.op == Operation::loop) {
        const auto counter = arch == Architecture::x64 ? "rcx" : "ecx";
        result.reads.emplace_back(counter);
        result.writes.insert(counter);
    }
    if (inst.readsFlags)
        result.reads.emplace_back("flags");
    if (inst.writesFlags)
        result.writes.insert("flags");
    return result;
}
} // namespace

Ssa buildSsa(const Function& function, const Analysis& cfg)
{
    Names names;
    std::map<Address, Incoming> predecessors;
    std::map<Address, Blocks> children, frontier;
    std::map<Address, Effects> access;
    for (auto id : cfg.reachable) {
        const auto& block = function.blocks.at(id);
        for (const auto& inst : block) {
            const auto& e = access.emplace(inst.address, effects(inst, function.arch)).first->second;
            names.insert(e.writes.begin(), e.writes.end());
            for (const auto& name : e.reads)
                if (!name.empty())
                    names.insert(name);
        }
        for (const auto& edge : block.back().exits)
            if (edge.target)
                predecessors[*edge.target].emplace_back(id, edge.kind);
        if (id != function.entry)
            children[cfg.idom.at(id)].insert(id);
    }
    if (names.size() > 64)
        throw std::invalid_argument("Too many distinct scalar variables (limit 64)");

    // For an entry backedge the implicit initial predecessor belongs outside
    // the dominator tree. Its join still needs a phi at the entry itself.
    for (const auto& [join, incoming] : predecessors) {
        if (incoming.size() < 2 && join != function.entry)
            continue;
        for (auto [runner, _] : incoming) {
            while (join == function.entry || runner != cfg.idom.at(join)) {
                frontier[runner].insert(join);
                if (runner == function.entry)
                    break;
                runner = cfg.idom.at(runner);
            }
        }
    }

    // Pruned SSA. Propagate demand backwards only through blocks without a
    // definition, then place live phis on the iterated dominance frontier.
    std::map<Address, Names> phis;
    for (const auto& name : names) {
        Blocks defines, liveIn;
        for (auto id : cfg.reachable) {
            for (const auto& inst : function.blocks.at(id)) {
                const auto& e = access.at(inst.address);
                for (const auto& read : e.reads)
                    if (read == name)
                        liveIn.insert(id);
                if (e.writes.contains(name) || e.barrier) {
                    defines.insert(id);
                    break;
                }
            }
        }
        std::deque<Address> demand(liveIn.begin(), liveIn.end());
        while (!demand.empty()) {
            const auto id = demand.front();
            demand.pop_front();
            for (auto [pred, _] : predecessors[id])
                if (!defines.contains(pred) && liveIn.insert(pred).second)
                    demand.push_back(pred);
        }
        std::deque<Address> todo(defines.begin(), defines.end());
        while (!todo.empty()) {
            const auto id = todo.front();
            todo.pop_front();
            for (auto join : frontier[id]) {
                if (liveIn.contains(join) && phis[join].insert(name).second && !defines.contains(join))
                    todo.push_back(join);
            }
        }
    }

    Ssa result;
    Bindings initial;
    for (const auto& name : names)
        initial[name] = {name, Origin::input, function.entry};
    std::map<Address, Bindings> outgoing;
    std::deque<Address> order{function.entry};
    while (!order.empty()) {
        const auto id = order.front();
        order.pop_front();
        auto& current = outgoing[id];
        current = id == function.entry ? initial : outgoing.at(cfg.idom.at(id));
        for (const auto& name : phis[id])
            current[name] = {name, Origin::phi, id};

        for (const auto& inst : function.blocks.at(id)) {
            const auto& e = access.at(inst.address);
            for (std::size_t i = 0; i < e.reads.size(); ++i) {
                if (!e.reads[i].empty())
                    result.uses[current.at(e.reads[i])].push_back({inst.address, i, false});
            }
            if (e.barrier) {
                for (auto& [name, definition] : current)
                    definition = {name, Origin::opaque, inst.address};
            }
            for (const auto& name : e.writes) {
                auto& dest = current.at(name);
                dest = {name, Origin::write, inst.address};
                result.uses.try_emplace(dest);
            }
        }
        order.insert(order.end(), children[id].begin(), children[id].end());
    }

    // Resolve phi operands after all backedges have their final definitions.
    // Keep each labelled incoming edge, including parallel edges.
    for (const auto& [id, variables] : phis) {
        for (const auto& name : variables) {
            const Definition phi{name, Origin::phi, id};
            auto& inputs = result.phis[phi];
            auto add = [&](std::optional<Address> pred, EdgeKind edge, const Definition& def) {
                result.uses[def].push_back({id, inputs.size(), true});
                inputs.push_back({pred, edge, def});
            };
            if (id == function.entry)
                add({}, EdgeKind::next, initial.at(name));
            for (auto [pred, edge] : predecessors[id])
                add(pred, edge, outgoing.at(pred).at(name));
        }
    }
    return result;
}

std::string describe(const Definition& def)
{
    const auto suffix = "@" + hex(def.address);
    switch (def.origin) {
    case Origin::input: return def.variable + "@input";
    case Origin::write: return def.variable + suffix;
    case Origin::opaque: return "?" + def.variable + suffix;
    case Origin::phi: return "φ(" + def.variable + ")" + suffix;
    }
    throw std::invalid_argument("Unknown definition");
}
} // namespace refract
