#include <refract/session.hpp>

#include <nlohmann/json.hpp>

#include <limits>
#include <stdexcept>

namespace refract {
namespace {
using Json = nlohmann::json;

template<class T>
T number(const Json& value)
{
    if (!value.is_number_unsigned()
        || value.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<T>::max()))
        throw std::invalid_argument("Invalid unsigned integer in JSON");
    return value.get<T>();
}

Json encodeProfile(const Profile& profile)
{
    auto steps = Json::array();
    for (const auto& step : profile.steps)
        steps.push_back({{"id", step.id}, {"pass", step.pass}, {"enabled", step.enabled}});
    return {{"schemaVersion", 1}, {"id", profile.id}, {"version", profile.version},
            {"targets", {{"os", "windows"}, {"architectures", {"x86", "x64"}}}},
            {"requires", profile.dependencies}, {"rules", {profile.rule}}, {"steps", steps},
            {"outputs", {"findings", "ir.diff"}}};
}

Profile readProfile(const Json& json)
{
    const auto& rules = json.at("rules");
    const auto& steps = json.at("steps");
    const auto& targets = json.at("targets");
    if (json.at("schemaVersion") != 1 || targets.at("os") != "windows"
        || targets.at("architectures") != Json::array({"x86", "x64"})
        || !rules.is_array() || rules.size() != 1 || !steps.is_array() || steps.size() > 128)
        throw std::invalid_argument("Unsupported profile schema, targets or rules");
    Profile profile{json.at("id").get<std::string>(), json.at("version").get<std::string>(),
                    json.at("requires").get<Versions>(), rules.at(0).get<std::string>(), {}};
    std::set<std::string> ids;
    for (const auto& step : steps) {
        const auto id = step.at("id").get<std::string>();
        if (id.empty() || !ids.insert(id).second || step.size() != (step.contains("enabled") ? 3u : 2u))
            throw std::invalid_argument("Invalid step ID or unsupported step options");
        profile.steps.push_back({id, step.at("pass").get<std::string>(), step.value("enabled", true)});
    }
    return profile;
}

Json encodeEdit(const Edit& edit)
{
    if (const auto* op = std::get_if<ConstantEdit>(&edit))
        return {{"instruction", op->instruction}, {"operand", op->operand},
                {"before", op->before}, {"after", op->after}};
    const auto& op = std::get<TargetEdit>(edit);
    return {{"block", op.block}, {"edge", static_cast<int>(op.kind)},
            {"before", op.before}, {"after", op.after}};
}

Edit readEdit(const Json& json)
{
    if (json.contains("instruction"))
        return ConstantEdit{number<Address>(json.at("instruction")), number<std::size_t>(json.at("operand")),
                            number<Address>(json.at("before")), number<Address>(json.at("after"))};
    return TargetEdit{number<Address>(json.at("block")), static_cast<EdgeKind>(number<int>(json.at("edge"))),
                      number<Address>(json.at("before")), number<Address>(json.at("after"))};
}

Json encodeFunction(const Function& function)
{
    auto blocks = Json::array();
    for (const auto& [_, block] : function.blocks) {
        auto rows = Json::array();
        for (const auto& inst : block) {
            auto args = Json::array(), exits = Json::array();
            for (const auto& arg : inst.args)
                args.push_back(Json::array({arg.name, arg.value}));
            for (const auto& edge : inst.exits)
                exits.push_back(Json::array({static_cast<int>(edge.kind),
                    edge.target ? Json(*edge.target) : Json(nullptr), edge.unresolved}));
            rows.push_back({{"va", inst.address}, {"bytes", inst.bytes}, {"asm", inst.assembly},
                {"op", static_cast<int>(inst.op)}, {"dest", inst.destination}, {"args", args},
                {"exits", exits}, {"flags", inst.writesFlags}, {"bits", inst.width}, {"readsFlags", inst.readsFlags}});
            if (inst.sourceWidth)
                rows.back()["sourceBits"] = inst.sourceWidth;
            if (inst.memoryRhs)
                rows.back()["memoryRhs"] = true;
            if (inst.condition != Condition::none)
                rows.back()["condition"] = static_cast<int>(inst.condition);
            if (inst.memory) {
                const auto& m = *inst.memory;
                rows.back()["mem"] = {{"segment", m.segment}, {"base", m.base}, {"index", m.index},
                    {"disp", m.displacement}, {"scale", m.scale}, {"bits", m.addressBits}};
            }
        }
        blocks.push_back(std::move(rows));
    }
    return {{"arch", static_cast<int>(function.arch)}, {"entry", function.entry}, {"blocks", blocks}};
}

Function readFunction(const Json& json)
{
    Function f{static_cast<Architecture>(number<int>(json.at("arch"))),
               number<Address>(json.at("entry")), {}};
    for (const auto& rows : json.at("blocks")) {
        auto& block = f.blocks[number<Address>(rows.at(0).at("va"))];
        if (!block.empty())
            throw std::invalid_argument("Duplicate block");
        for (const auto& row : rows) {
            auto& inst = block.emplace_back();
            inst.address = number<Address>(row.at("va"));
            for (const auto& byte : row.at("bytes"))
                inst.bytes.push_back(number<std::uint8_t>(byte));
            inst.assembly = row.at("asm").get<std::string>();
            inst.op = static_cast<Operation>(number<int>(row.at("op")));
            inst.destination = row.at("dest").get<std::string>();
            inst.writesFlags = row.at("flags").get<bool>();
            inst.readsFlags = row.value("readsFlags", false);
            inst.width = row.contains("bits") ? number<unsigned>(row.at("bits")) : 32u;
            inst.sourceWidth = row.contains("sourceBits") ? number<unsigned>(row.at("sourceBits")) : 0u;
            inst.memoryRhs = row.value("memoryRhs", false);
            if (row.contains("condition"))
                inst.condition = static_cast<Condition>(number<int>(row.at("condition")));
            if (row.contains("mem")) {
                const auto& m = row.at("mem");
                const auto& disp = m.at("disp");
                if (!disp.is_number_integer() || (disp.is_number_unsigned() && disp.get<Address>() > INT64_MAX))
                    throw std::invalid_argument("Invalid memory displacement");
                inst.memory = Memory{m.at("segment").get<std::string>(), m.at("base").get<std::string>(),
                    m.at("index").get<std::string>(), disp.get<std::int64_t>(),
                    number<unsigned>(m.at("scale")), number<unsigned>(m.at("bits"))};
            }
            for (const auto& arg : row.at("args"))
                inst.args.push_back({arg.at(0).get<std::string>(), number<Address>(arg.at(1))});
            for (const auto& e : row.at("exits")) {
                Edge edge{static_cast<EdgeKind>(number<int>(e.at(0))), {}, e.at(2).get<std::string>()};
                if (!e.at(1).is_null())
                    edge.target = number<Address>(e.at(1));
                inst.exits.push_back(std::move(edge));
            }
        }
    }
    validate(f);
    return f;
}
} // namespace

std::string exportProfile(const Profile& profile)
{
    return encodeProfile(profile).dump(2);
}

Profile importProfile(std::string_view json)
{
    return readProfile(Json::parse(json));
}

std::string Session::save() const
{
    auto states = Json::array();
    auto history = Json::array();
    std::map<const Function*, std::size_t> ids;
    for (const auto& snap : history_) {
        const auto [it, added] = ids.emplace(snap.function.get(), states.size());
        if (added)
            states.push_back(encodeFunction(*snap.function));
        history.push_back({{"state", it->second}, {"parent", snap.parent ? Json(*snap.parent) : Json(nullptr)},
            {"plan", snap.plan ? encodeProfile(*snap.plan) : Json(nullptr)}, {"next", snap.next},
            {"action", snap.action}, {"detail", snap.detail}, {"changed", snap.changed},
            {"cached", snap.cached}, {"us", snap.elapsedUs}});
        if (snap.edit)
            history.back()["edit"] = encodeEdit(*snap.edit);
    }
    return Json{{"refract", 1}, {"name", name_}, {"cursor", cursor_},
                {"states", std::move(states)}, {"history", std::move(history)}}.dump();
}

Session Session::load(std::string_view text, Registry registry)
{
    // Snapshots are materialized data. Reading never executes a saved step or restores a cache entry.
    const auto json = Json::parse(text);
    const auto& history = json.at("history");
    const auto& states = json.at("states");
    if (json.at("refract") != 1 || !history.is_array() || !states.is_array()
        || !history.at(0).at("parent").is_null() || history.at(0).at("state") != 0
        || !history.at(0).at("plan").is_null() || history.at(0).at("next") != 0)
        throw std::invalid_argument("Invalid project header");
    Session session(readFunction(states.at(0)), json.at("name").get<std::string>(), std::move(registry));
    std::vector<SnapshotId> owners{0};
    for (std::size_t i = 1; i < history.size(); ++i) {
        const auto& row = history.at(i);
        Snapshot snap;
        snap.parent = number<SnapshotId>(row.at("parent"));
        const auto state = number<std::size_t>(row.at("state"));
        if (state == owners.size()) {
            snap.function = std::make_shared<const Function>(readFunction(states.at(state)));
            snap.analysis = std::make_shared<const Analysis>(analyze(*snap.function));
            owners.push_back(i);
        } else {
            const auto& owner = session.at(owners.at(state));
            snap.function = owner.function;
            snap.analysis = owner.analysis;
        }
        if (!row.at("plan").is_null())
            snap.plan = readProfile(row.at("plan"));
        snap.next = number<std::size_t>(row.at("next"));
        if (snap.next > (snap.plan ? snap.plan->steps.size() : 0))
            throw std::invalid_argument("Invalid step cursor");
        snap.action = row.at("action").get<std::string>();
        snap.detail = row.at("detail").get<std::string>();
        snap.changed = row.at("changed").get<bool>();
        snap.cached = row.at("cached").get<bool>();
        snap.elapsedUs = number<std::int64_t>(row.at("us"));
        if (row.contains("edit")) {
            session.select(*snap.parent);
            session.edit(*snap.parent, readEdit(row.at("edit")));
            const auto& restored = session.current();
            if (restored.plan != snap.plan || restored.next != snap.next || snap.action != "Edit"
                || *restored.function != *snap.function)
                throw std::invalid_argument("Stored edit does not match its snapshot");
            session.history_.back().detail = std::move(snap.detail);
        } else
            session.publish(std::move(snap));
    }
    session.select(number<SnapshotId>(json.at("cursor")));
    return session;
}
} // namespace refract
