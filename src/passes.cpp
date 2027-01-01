#include <refract/session.hpp>

#include <algorithm>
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

std::string fold(Function& function)
{
    std::size_t count = 0;
    for (auto& [_, block] : function.blocks) {
        for (auto& inst : block) {
            if ((inst.op == Operation::zeroExtend || inst.op == Operation::signExtend)
                && !inst.memory && inst.args.front().name.empty()) {
                auto& value = inst.args.front().value;
                if (inst.op == Operation::signExtend && (value & (Address{1} << (inst.sourceWidth - 1))))
                    value |= ~truncateTo(UINT64_MAX, inst.sourceWidth);
                value = truncateTo(value, inst.width);
                inst.sourceWidth = 0;
                inst.op = Operation::assign;
                ++count;
                continue;
            }
            if (inst.op == Operation::test || inst.op == Operation::compare || inst.args.size() != 2
                || !inst.args[0].name.empty() || !inst.args[1].name.empty())
                continue;
            const auto a = inst.args[0].value, b = inst.args[1].value;
            std::uint64_t result;
            switch (inst.op) {
            case Operation::add: result = a + b; break;
            case Operation::sub: result = a - b; break;
            case Operation::bitAnd: result = a & b; break;
            case Operation::bitOr: result = a | b; break;
            case Operation::bitXor: result = a ^ b; break;
            default: throw std::logic_error("Invalid scalar expression");
            }
            inst.args = {{{}, truncateTo(result, inst.width)}};
            inst.op = Operation::assign;
            ++count;
        }
    }
    return std::format("{} expression(s) folded", count);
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

Registry Registry::builtins()
{
    return {
        {{"core.ir", "1.0.0"}, {"demo.review", "1.0.0"}},
        {{"demo.review.describe", {"demo.review", true, review}},
         {"core.ir.constant-propagation", {"core.ir", false, propagate}},
         {"core.ir.constant-folding", {"core.ir", false, fold}}},
        {{"demo.integer-sample@1.0.0", integerRule},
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
