#include <refract/session.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <stdexcept>

namespace refract {
namespace {
struct PassScope {
    bool& active;
    explicit PassScope(bool& flag) : active(flag)
    {
        if (active)
            throw std::logic_error("Cannot run nested passes on the same session");
        active = true;
    }
    ~PassScope() { active = false; }
};

void checkPlan(const Registry& registry, const Profile& plan)
{
    if (auto issue = registry.missing(plan); !issue.empty())
        throw std::invalid_argument(issue);
}

void checkSource(const Function& before, const Function& after)
{
    if (before.entry != after.entry || before.arch != after.arch || before.blocks.size() != after.blocks.size())
        throw std::invalid_argument("Input identity changed");
    for (const auto& [id, block] : before.blocks) {
        const auto& other = after.blocks.at(id);
        if (other.size() != block.size())
            throw std::invalid_argument("Instruction count changed");
        for (std::size_t i = 0; i < block.size(); ++i)
            if (block[i].bytes != other[i].bytes || block[i].address != other[i].address
                || block[i].assembly != other[i].assembly)
                throw std::invalid_argument("Original instruction changed");
    }
}
} // namespace

Session::Session(Function input, std::string name, Registry registry)
    : name_(std::move(name)), registry_(std::move(registry))
{
    Snapshot root;
    root.action = "Base";
    root.detail = name_;
    root.analysis = std::make_shared<const Analysis>(analyze(input));
    root.function = std::make_shared<const Function>(std::move(input));
    publish(std::move(root));
}

void Session::select(SnapshotId id)
{
    if (inPass_)
        throw std::logic_error("Cannot navigate while a pass is running");
    if (id >= size())
        throw std::out_of_range("Unknown snapshot");
    cursor_ = id;
}

SnapshotId Session::publish(Snapshot snapshot)
{
    if (inPass_)
        throw std::logic_error("Cannot publish while a pass is running");
    if (!history_.empty()) {
        const auto& parent = at(snapshot.parent.value());
        if (snapshot.function != parent.function)
            checkSource(*parent.function, *snapshot.function);
    }
    history_.push_back(std::move(snapshot));
    cursor_ = history_.size() - 1;
    return cursor_;
}

SnapshotId Session::begin(SnapshotId source, const Profile& plan, bool automatic)
{
    checkPlan(registry_, plan);
    const auto& base = at(source);
    const auto evidence = registry_.rules.at(plan.rule)(*base.function);
    if (automatic && !evidence.matches)
        throw std::invalid_argument("Rule does not match input");
    Snapshot start;
    start.parent = source;
    start.function = base.function;
    start.analysis = base.analysis;
    start.plan = plan;
    start.action = automatic ? "Auto" : "Manual";
    start.detail = plan.rule + (evidence.matches ? " ✓ " : " × ") + evidence.reason;
    return publish(std::move(start));
}

bool Session::step(bool useCache)
{
    const auto& src = current();
    if (!src.plan || src.next >= src.plan->steps.size())
        return false;
    const auto start = std::chrono::steady_clock::now();
    const auto& plan = *src.plan;
    checkPlan(registry_, plan);
    const auto& spec = plan.steps[src.next];
    const auto& pass = registry_.passes.at(spec.pass);
    Snapshot output = src;
    output.parent = cursor_;
    output.next++;
    output.action = spec.id;
    output.changed = output.cached = false;
    output.detail = spec.pass + " disabled";
    if (useCache && spec.enabled) {
        const auto [first, last] = cache_.equal_range(src.function.get());
        for (auto it = first; it != last; ++it) {
            const auto& hit = at(it->second);
            if (hit.plan == src.plan && hit.next == output.next) {
                output.function = hit.function;
                output.analysis = hit.analysis;
                output.detail = hit.detail;
                output.changed = hit.changed;
                output.cached = true;
                break;
            }
        }
    }
    if (spec.enabled && !output.cached) {
        Function work = *src.function;
        {
            PassScope guard(inPass_);
            output.detail = spec.pass + " · " + pass.apply(work);
        }
        output.changed = work != *src.function;
        if (pass.readOnly && output.changed)
            throw std::logic_error("Read-only pass attempted a mutation");
        if (output.changed || !useCache)
            output.analysis = std::make_shared<const Analysis>(analyze(work));
        if (output.changed)
            output.function = std::make_shared<const Function>(std::move(work));
    }
    output.elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - start).count();
    const auto id = publish(std::move(output));
    if (spec.enabled && !at(id).cached && useCache)
        cache_.emplace(src.function.get(), id);
    return true;
}

void Session::finish(bool useCache)
{
    while (step(useCache)) {}
}

SnapshotId Session::commitEdit(SnapshotId base, Function function, std::string detail)
{
    const auto& src = at(base);
    if (cursor_ != base)
        throw std::invalid_argument("Snapshot changed since edit started");
    if (*src.function == function)
        throw std::invalid_argument("No change");
    Snapshot result;
    result.parent = base;
    result.action = "Edit";
    result.detail = std::move(detail);
    result.plan = src.plan;
    result.next = src.next;
    result.changed = true;
    result.analysis = std::make_shared<const Analysis>(analyze(function));
    result.function = std::make_shared<const Function>(std::move(function));
    return publish(std::move(result));
}

SnapshotId Session::edit(SnapshotId base, const ConstantEdit& change)
{
    if (change.after > UINT32_MAX)
        throw std::invalid_argument("Out of range for u32");
    Function work = *at(base).function;
    for (auto& [_, block] : work.blocks) {
        for (auto& inst : block) {
            if (inst.address != change.instruction)
                continue;
            auto& arg = inst.args.at(change.operand);
            if (!arg.name.empty() || arg.value != change.before)
                throw std::invalid_argument("Expected original literal at " + hex(change.instruction));
            arg.value = static_cast<std::uint32_t>(change.after);
            return commitEdit(base, std::move(work), std::format("{} arg{}: {} → {}",
                hex(change.instruction), change.operand, change.before, change.after));
        }
    }
    throw std::invalid_argument("Instruction not found");
}

SnapshotId Session::edit(SnapshotId base, const TargetEdit& change)
{
    Function work = *at(base).function;
    for (auto& edge : work.blocks.at(change.block).back().exits) {
        if (edge.kind != change.kind || edge.target != change.before)
            continue;
        edge.target = change.after;
        return commitEdit(base, std::move(work), std::format("{} {}: {} → {}",
            hex(change.block), edgeName(change.kind), hex(change.before), hex(change.after)));
    }
    throw std::invalid_argument("Original edge not found");
}
} // namespace refract
