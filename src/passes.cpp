#include <refract/session.hpp>

#include <algorithm>
#include <bit>
#include <format>
#include <stdexcept>

namespace refract {
namespace {
std::string review(Function& function)
{
    std::size_t total = 0, opaque = 0, unresolved = 0, calls = 0;
    for (const auto& [_, block] : function.blocks) {
        total += block.size();
        for (const auto& inst : block) {
            opaque += inst.op == Operation::unknown;
            calls += inst.op == Operation::call;
        }
        for (const auto& edge : block.back().exits)
            unresolved += !edge.target;
    }
    return std::format("{} blocks, {} instructions, {} opaque, {} calls, {} unresolved exits",
                       function.blocks.size(), total, opaque, calls, unresolved);
}

using Facts = std::map<std::string, std::uint64_t>;

std::size_t substitute(Instruction& inst, const Facts& known, Architecture arch)
{
    std::size_t replaced = 0;
    for (auto& arg : inst.args) {
        if (arg.name.empty())
            continue;
        if (const auto it = known.find(registerKey(arg.name, arch)); it != known.end()) {
            const auto value = it->second >> registerShift(arg.name);
            arg = {{}, truncateTo(value, inst.sourceWidth ? inst.sourceWidth : inst.width)};
            ++replaced;
        }
    }
    return replaced;
}

void update(Facts& known, const Instruction& inst, Architecture arch)
{
    if (inst.op == Operation::unknown || inst.op == Operation::call || inst.op == Operation::loop)
        known.clear();
    if (inst.op == Operation::push || inst.op == Operation::pop)
        known.erase(arch == Architecture::x64 ? "rsp" : "esp");
    if (inst.destination.empty())
        return;
    const auto key = registerKey(inst.destination, arch);
    if (inst.op != Operation::assign || !inst.args.front().name.empty()) {
        known.erase(key);
        return;
    }
    const auto value = inst.args.front().value;
    if (inst.width >= 32) {
        known[key] = value;
    } else if (auto it = known.find(key); it != known.end()) {
        // Partial writes preserve the other bits. Never invent an unknown upper half.
        const auto shift = registerShift(inst.destination);
        const auto mask = truncateTo(UINT64_MAX, inst.width) << shift;
        it->second = (it->second & ~mask) | (value << shift);
    }
}

std::string propagate(Function& function)
{
    std::size_t count = 0;
    for (auto& [_, block] : function.blocks) {
        Facts known;
        for (auto& inst : block) {
            count += substitute(inst, known, function.arch);
            update(known, inst, function.arch);
        }
    }
    return std::format("{} operand(s) replaced", count);
}

bool foldValue(Instruction& inst)
{
    if ((inst.op == Operation::zeroExtend || inst.op == Operation::signExtend)
        && !inst.memory && inst.args.front().name.empty()) {
        auto& value = inst.args.front().value;
        if (inst.op == Operation::signExtend && (value & (Address{1} << (inst.sourceWidth - 1))))
            value |= ~truncateTo(UINT64_MAX, inst.sourceWidth);
        value = truncateTo(value, inst.width);
        inst.sourceWidth = 0;
        inst.op = Operation::assign;
        return true;
    }
    if (inst.args.size() != 2 || !inst.args[0].name.empty() || !inst.args[1].name.empty())
        return false;
    const auto a = inst.args[0].value, b = inst.args[1].value;
    std::uint64_t result;
    switch (inst.op) {
    case Operation::add: result = a + b; break;
    case Operation::sub: result = a - b; break;
    case Operation::bitAnd: result = a & b; break;
    case Operation::bitOr: result = a | b; break;
    case Operation::bitXor: result = a ^ b; break;
    default: return false;
    }
    inst.args = {{{}, truncateTo(result, inst.width)}};
    inst.op = Operation::assign;
    return true;
}

std::string fold(Function& function)
{
    std::size_t count = 0;
    for (auto& [_, block] : function.blocks)
        for (auto& inst : block)
            count += foldValue(inst);
    return std::format("{} expression(s) folded", count);
}

std::string identities(Function& function)
{
    std::size_t count = 0;
    for (auto& [_, block] : function.blocks) {
        for (auto& inst : block) {
            if (inst.args.size() != 2 || inst.memory)
                continue;
            const auto& a = inst.args[0];
            const auto& b = inst.args[1];
            const bool zero = b.name.empty() && b.value == 0;
            const bool all = b.name.empty() && b.value == truncateTo(UINT64_MAX, inst.width);
            const auto op = inst.op;
            Operand result;
            if (((op == Operation::sub || op == Operation::bitXor) && a == b)
                || (op == Operation::bitAnd && zero))
                result = {{}, 0};
            else if (op == Operation::bitOr && all)
                result = b;
            else if (((op == Operation::add || op == Operation::sub || op == Operation::bitOr
                       || op == Operation::bitXor) && zero) || (op == Operation::bitAnd && all)
                     || ((op == Operation::bitOr || op == Operation::bitAnd) && a == b))
                result = a;
            else
                continue;
            inst.op = Operation::assign;
            inst.args = {result};
            ++count;
        }
    }
    return std::format("{} integer identities; flag writes retained", count);
}

// Evaluate a copy to advance facts. Folding the displayed IR remains a separate pass.
std::size_t transfer(std::vector<Instruction>& block, Facts& state, Architecture arch, bool publish)
{
    std::size_t replaced = 0;
    for (auto& inst : block) {
        auto value = inst;
        replaced += substitute(value, state, arch);
        if (publish)
            inst.args = value.args;
        foldValue(value);
        update(state, value, arch);
    }
    return replaced;
}

std::string globalConstants(Function& function)
{
    // Absent block = not visited. An empty map is reachable with no known registers.
    // Start the entry with unknown inputs, even when it also has back edges.
    std::map<Address, Facts> inputs{{function.entry, {}}};
    std::set<Address> pending{function.entry};
    std::size_t visits = 0, replaced = 0;
    while (!pending.empty()) {
        ++visits;
        const auto id = *pending.begin();
        pending.erase(pending.begin());
        auto output = inputs.at(id);
        auto& block = function.blocks.at(id);
        transfer(block, output, function.arch, false);
        for (const auto& edge : block.back().exits) {
            if (!edge.target)
                continue;
            const auto [it, first] = inputs.try_emplace(*edge.target, output);
            if (first || std::erase_if(it->second, [&](const auto& item) {
                    const auto other = output.find(item.first);
                    return other == output.end() || other->second != item.second;
                }))
                pending.insert(*edge.target);
        }
    }
    // No IR mutation until all joins (including loops) have converged.
    for (auto& [id, input] : inputs)
        replaced += transfer(function.blocks.at(id), input, function.arch, true);
    return std::format("{} operand(s) replaced, {} reachable blocks, {} visits",
                       replaced, inputs.size(), visits);
}

struct Flags {
    bool carry, zero, sign, overflow, parity;

    bool evaluate(Condition condition) const
    {
        switch (condition) {
        case Condition::jo: return overflow;
        case Condition::jno: return !overflow;
        case Condition::jb: return carry;
        case Condition::jae: return !carry;
        case Condition::je: return zero;
        case Condition::jne: return !zero;
        case Condition::jbe: return carry || zero;
        case Condition::ja: return !carry && !zero;
        case Condition::js: return sign;
        case Condition::jns: return !sign;
        case Condition::jp: return parity;
        case Condition::jnp: return !parity;
        case Condition::jl: return sign != overflow;
        case Condition::jge: return sign == overflow;
        case Condition::jle: return zero || sign != overflow;
        case Condition::jg: return !zero && sign == overflow;
        default: throw std::logic_error("Unknown condition");
        }
    }
};

std::optional<Flags> compareFlags(const Instruction& inst)
{
    if (inst.memory || (inst.op != Operation::compare && inst.op != Operation::test))
        return {};
    const bool cmp = inst.op == Operation::compare;
    const auto& left = inst.args[0];
    const auto& right = inst.args[1];
    if (!left.name.empty() || !right.name.empty()) {
        if (cmp && left == right)
            return Flags{false, true, false, false, true};
        return {};
    }
    const auto a = left.value, b = right.value;
    const auto sign = Address{1} << (inst.width - 1);
    const auto result = truncateTo(cmp ? a - b : a & b, inst.width);
    return Flags{cmp && a < b, result == 0, (sign & result) != 0,
                 cmp && ((a ^ b) & (a ^ result) & sign) != 0, std::popcount(result & 255) % 2 == 0};
}

std::string branches(Function& function)
{
    std::size_t count = 0;
    std::string evidence;
    for (auto& [_, block] : function.blocks) {
        auto& term = block.back();
        if (term.condition == Condition::none || term.exits.size() != 2)
            continue;
        for (auto it = block.rbegin() + 1; it != block.rend(); ++it) {
            if (it->op == Operation::unknown || it->op == Operation::call)
                break;
            if (!it->writesFlags)
                continue;
            if (const auto flags = compareFlags(*it)) {
                const auto selected = term.exits[flags->evaluate(term.condition) ? 0 : 1];
                term.exits = {selected};
                if (++count <= 12)
                    evidence += std::format("\n{} → {}  {}", hex(it->address), hex(term.address), describe(selected));
            }
            break;
        }
    }
    return std::format("{} determined branch(es){}{}", count, evidence, count > 12 ? "\n…" : "");
}

Evidence integerRule(const Function& function)
{
    const auto& entry = function.blocks.at(function.entry);
    const bool match = entry.size() == 2 && entry[0].op == Operation::assign
        && entry[1].op == Operation::add && entry[1].destination.empty()
        && entry[1].args[0].name == entry[0].destination;
    return {match, match ? "u32 assignment followed by return-add" : "no return-add pattern"};
}

Evidence diamondRule(const Function& function)
{
    const auto& exits = function.blocks.at(function.entry).back().exits;
    if (exits.size() == 2 && exits[0].target && exits[1].target && exits[0].target != exits[1].target) {
        const auto& a = function.blocks.at(*exits[0].target).back().exits;
        const auto& b = function.blocks.at(*exits[1].target).back().exits;
        if (a.size() == 1 && b.size() == 1 && a[0].target && a[0].target == b[0].target)
            return {true, "two entry arms join at " + hex(*a[0].target)};
    }
    return {false, "no entry diamond"};
}
} // namespace

std::vector<Profile> examples()
{
    Profile a{"A", "1.0.0", {{"core.ir", "1.0.0"}, {"demo.review", "1.0.0"}},
              "demo.integer-sample@1.0.0",
              {{"observe", "demo.review.describe"}, {"propagate", "core.ir.constant-propagation"},
               {"fold", "core.ir.constant-folding"}}};
    auto b = a;
    b.id = "B";
    b.rule = "demo.diamond@1.0.0";
    std::swap(b.steps[1], b.steps[2]);
    return {a, b};
}

Profile nativeProfile()
{
    return {"PE", "1.0.0", {{"core.ir", "1.0.0"}, {"core.native", "1.0.0"}}, "core.native.code@1.0.0",
            {{"inspect", "core.native.inspect"}, {"identities", "core.native.identities"},
             {"flow", "core.native.propagate"}, {"branches", "core.native.branches"},
             {"refine", "core.native.propagate"}, {"fold", "core.ir.constant-folding"}}};
}

Registry Registry::builtins()
{
    return {
        {{"core.ir", "1.0.0"}, {"core.native", "1.0.0"}, {"demo.review", "1.0.0"}},
        {{"demo.review.describe", {"demo.review", true, review}},
         {"core.native.inspect", {"core.native", true, review}},
         {"core.native.identities", {"core.native", false, identities}},
         {"core.native.propagate", {"core.native", false, globalConstants}},
         {"core.native.branches", {"core.native", false, branches}},
         {"core.ir.constant-propagation", {"core.ir", false, propagate}},
         {"core.ir.constant-folding", {"core.ir", false, fold}}},
        {{"core.native.code@1.0.0", [](const Function& f) {
             const bool native = !f.blocks.at(f.entry).front().bytes.empty();
             return Evidence{native, native ? std::string(f.arch == Architecture::x64 ? "x64 " : "x86 ")
                 + "machine code at " + hex(f.entry) : "no machine code at entry"};
         }},
         {"demo.integer-sample@1.0.0", integerRule},
         {"demo.integer-sample@2.0.0", [](const Function& f) {
             const bool match = integerRule(f).matches
                 && f.blocks.at(f.entry).front().args.front() == Operand{{}, 10};
             return Evidence{match, match ? "return-add with seed 10" : "requires return-add with seed 10"};
         }},
         {"demo.diamond@1.0.0", diamondRule}}
    };
}

std::string Registry::missing(const Profile& profile) const
{
    if (profile.id.empty() || profile.version.empty() || profile.steps.size() > 128)
        return "Invalid profile ID, version or step count";
    for (const auto& [name, version] : profile.dependencies) {
        const auto it = installed.find(name);
        if (it == installed.end() || it->second != version)
            return name + "@" + version + " required, installed: "
                + (it == installed.end() ? "none" : it->second);
    }
    if (!rules.contains(profile.rule))
        return "Missing rule: " + profile.rule;
    std::set<std::string> ids;
    for (const auto& step : profile.steps) {
        if (step.id.empty() || !ids.insert(step.id).second)
            return "Missing or duplicate step ID: " + step.id;
        const auto it = passes.find(step.pass);
        if (it == passes.end())
            return "Missing pass: " + step.pass;
        if (!profile.dependencies.contains(it->second.capability))
            return "Unversioned dependency: " + it->second.capability;
    }
    return {};
}

Recommendation Registry::recommend(const Function& input, const std::vector<Profile>& choices,
                                   bool autoRun) const
{
    Recommendation result;
    std::vector<std::size_t> hits;
    for (const auto& choice : choices) {
        const auto issue = missing(choice);
        const auto evidence = issue.empty() ? rules.at(choice.rule)(input) : Evidence{false, issue};
        if (evidence.matches)
            hits.push_back(result.evidence.size());
        result.evidence.push_back(evidence);
    }
    if (autoRun && hits.size() == 1)
        result.run = hits.front();
    return result;
}
} // namespace refract
