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
    output.edit.reset();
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

namespace {
auto& instructionAt(auto& function, Address address)
{
    for (auto& [_, block] : function.blocks)
        for (auto& inst : block)
            if (inst.address == address)
                return inst;
    throw std::invalid_argument("Instruction not found at " + hex(address));
}

std::string applyChange(Function& work, const ConstantEdit& change)
{
    auto& inst = instructionAt(work, change.instruction);
    const auto bits = inst.sourceWidth ? inst.sourceWidth : inst.width;
    if (change.after != truncateTo(change.after, bits))
        throw std::invalid_argument(std::format("Out of range for u{}", bits));
    if (change.operand >= inst.args.size() || !inst.args[change.operand].name.empty()
        || inst.args[change.operand].value != change.before)
        throw std::invalid_argument("Expected original literal at " + hex(change.instruction));
    inst.args[change.operand].value = change.after;
    return std::format("{} arg{}: {} → {}", hex(change.instruction), change.operand + 1,
                       change.before, change.after);
}

std::string applyChange(Function& work, const TargetEdit& change)
{
    for (auto& edge : work.blocks.at(change.block).back().exits) {
        if (edge.kind != change.kind || edge.target != change.before)
            continue;
        edge.target = change.after;
        return std::format("{} {}: {} → {}", hex(change.block), edgeName(change.kind),
                           hex(change.before), hex(change.after));
    }
    throw std::invalid_argument("Original edge not found at " + hex(change.block));
}
} // namespace

SnapshotId Session::commitEdit(SnapshotId base, const Edit& edit, std::optional<SnapshotId> source)
{
    const auto& src = at(base);
    if (cursor_ != base)
        throw std::invalid_argument("Snapshot changed since edit started");
    Function function = *src.function;
    auto detail = std::visit([&](const auto& op) { return applyChange(function, op); }, edit);
    if (source)
        detail = std::format("Replay #{} · {}", *source, detail);
    if (*src.function == function)
        throw std::invalid_argument("No change");
    Snapshot result;
    result.parent = base;
    result.action = "Edit";
    result.edit = edit;
    result.detail = std::move(detail);
    result.plan = src.plan;
    result.next = src.next;
    result.changed = true;
    result.analysis = std::make_shared<const Analysis>(analyze(function));
    result.function = std::make_shared<const Function>(std::move(function));
    return publish(std::move(result));
}

SnapshotId Session::edit(SnapshotId base, const Edit& change)
{
    return commitEdit(base, change, {});
}

SnapshotId Session::replay(SnapshotId base, SnapshotId source)
{
    const auto& original = at(source);
    if (!original.edit || !original.parent)
        throw std::invalid_argument("请选择一条有编辑记录的用户假设作为对比基准");
    if (const auto* op = std::get_if<ConstantEdit>(&*original.edit)) {
        const auto& previous = instructionAt(*at(*original.parent).function, op->instruction);
        const auto& target = instructionAt(*at(base).function, op->instruction);
        if (target.op != previous.op || target.destination != previous.destination || target.width != previous.width
            || target.sourceWidth != previous.sourceWidth)
            throw std::invalid_argument("IR changed at " + hex(op->instruction));
    }
    return commitEdit(base, *original.edit, source);
}
} // namespace refract
