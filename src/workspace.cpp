#include <refract/workspace.hpp>
#include <refract/trace.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <stdexcept>

namespace refract {
namespace {
using Json = nlohmann::json;
constexpr std::string_view signature = "RFW2\r\n\x1a\n";
constexpr std::size_t maxFile = 128 * 1024 * 1024;
constexpr std::size_t maxProject = 256 * 1024 * 1024;
constexpr std::size_t maxCallers = 8;

bool hasInstruction(const Session& session, Address address)
{
    const auto& blocks = session.at(0).function->blocks;
    auto block = blocks.upper_bound(address);
    if (block == blocks.begin())
        return false;
    const auto& items = std::prev(block)->second;
    return std::ranges::any_of(items, [=](const auto& i) { return i.address == address; });
}

Address number(const Json& value)
{
    if (!value.is_number_unsigned())
        throw std::invalid_argument("Expected unsigned project address");
    return value.get<Address>();
}

Json encodePage(const FunctionPage& page)
{
    Json result{{"session", Json::parse(page.session.save())}, {"instruction", page.instruction},
            {"baseline", page.baseline}, {"trace", page.trace},
            {"draft", page.draft ? Json::parse(exportProfile(*page.draft)) : Json(nullptr)}};
    for (auto site : page.callers)
        result["callers"].push_back({site.function, site.instruction});
    return result;
}

FunctionPage loadPage(const Json& data, const Registry& registry, Module* module)
{
    auto session = Session::load(data.at("session").dump(), registry);
    const auto& input = *session.at(0).function;
    if (module) {
        // Reconcile persisted evidence with the embedded image before using
        // any instruction in the module's navigation and annotation space.
        if (input.arch != module->image().arch || !module->image().isCode(input.entry))
            throw std::invalid_argument("Project entry does not belong to the image");
        for (const auto& [_, block] : input.blocks)
            for (const auto& inst : block) {
                const auto at = module->image().offset(inst.address, inst.bytes.size());
                if (!at || !module->image().isCode(inst.address)
                    || !std::equal(inst.bytes.begin(), inst.bytes.end(), module->bytes().begin() + *at))
                    throw std::invalid_argument("Image differs from original bytes at " + hex(inst.address));
            }
        module->open(input.entry);
    }
    const auto cursor = number(data.at("instruction")), baseline = number(data.at("baseline"));
    if (!hasInstruction(session, cursor) || baseline >= session.size())
        throw std::invalid_argument("Invalid project view position");
    auto trace = data.at("trace").get<std::string>();
    if (!trace.empty())
        parseTrace(trace, input);
    FunctionPage page{std::move(session), cursor, baseline, {}, std::move(trace), {}};
    if (data.contains("callers")) {
        const auto& callers = data.at("callers");
        if (!callers.is_array() || callers.size() > maxCallers)
            throw std::invalid_argument("Invalid caller list");
        std::set<Address> visited{page.session.current().function->entry};
        for (const auto& item : callers) {
            Location site{number(item.at(0)), number(item.at(1))};
            if (!visited.insert(site.function).second)
                throw std::invalid_argument("Recursive caller context");
            page.callers.push_back(site);
        }
    }
    if (!data.at("draft").is_null())
        page.draft = importProfile(data.at("draft").dump());
    return page;
}
} // namespace

Workspace::Workspace(Session session)
    : active_{std::move(session), 0, 0, {}, {}, {}}
{
    active_.instruction = active_.session.at(0).function->entry;
}

Workspace Workspace::open(Bytes file, std::string name, std::optional<std::uint32_t> rva, Registry registry)
{
    if (file.size() > maxFile)
        throw std::invalid_argument("PE exceeds 128 MiB");
    Module module(std::move(file));
    const auto& image = module.image();
    if (rva && *rva >= image.imageSize)
        throw std::invalid_argument("RVA outside image");
    auto entry = rva ? image.base + *rva : image.entry;
    if (!rva && !image.isCode(entry) && !module.functions().empty())
        entry = module.functions().begin()->first;
    auto input = module.open(entry);
    Workspace workspace(Session(std::move(input), std::move(name), std::move(registry)));
    workspace.module_ = std::move(module);
    return workspace;
}

Location Workspace::location() const
{
    return {active_.session.at(0).function->entry, active_.instruction};
}

void Workspace::focus(Address instruction)
{
    if (!hasInstruction(active_.session, instruction))
        throw std::invalid_argument("Not an instruction boundary: " + hex(instruction));
    active_.instruction = instruction;
}

void Workspace::visit(Location target)
{
    if (active_.session.running())
        throw std::logic_error("Cannot navigate while a pass is running");
    const auto previous = location().function;
    if (target.function == previous) {
        focus(target.instruction);
        return;
    }
    if (!module_)
        throw std::invalid_argument("No embedded module for navigation");
    auto it = others_.find(target.function);
    if (it == others_.end()) {
        Session next(module_->open(target.function), active_.session.name(), active_.session.registry());
        if (!hasInstruction(next, target.instruction))
            throw std::invalid_argument("Not an instruction boundary: " + hex(target.instruction));
        it = others_.emplace(target.function, FunctionPage{std::move(next), target.instruction, 0, {}, {}, {}}).first;
    } else if (!hasInstruction(it->second.session, target.instruction)) {
        throw std::invalid_argument("Unknown instruction: " + hex(target.instruction));
    }
    others_.emplace(previous, std::move(active_));
    active_ = std::move(it->second);
    others_.erase(it);
    active_.instruction = target.instruction;
}

void Workspace::navigate(Address function, std::optional<Address> instruction)
{
    const auto previous = location();
    const Location target{function, instruction.value_or(function)};
    if (target == previous)
        return;
    std::vector<Location> chain;
    if (previous.function != function && target.instruction == function) {
        const auto& blocks = active_.session.current().function->blocks;
        const auto next = blocks.upper_bound(previous.instruction);
        if (next != blocks.begin())
            for (const auto& inst : std::prev(next)->second)
                if (inst.address == previous.instruction && inst.op == Operation::call
                    && inst.args.size() == 1 && inst.args[0] == Operand{"", function}) {
                    chain = active_.callers;
                    if (std::ranges::find(chain, function, &Location::function) != chain.end())
                        chain.clear();
                    if (chain.size() == maxCallers)
                        chain.erase(chain.begin());
                    chain.push_back(previous);
                    break;
                }
    }
    visit(target);
    if (!chain.empty())
        active_.callers = std::move(chain);
    back_.push_back(previous);
    forward_.clear();
}

bool Workspace::move(std::vector<Location>& from, std::vector<Location>& to)
{
    if (from.empty())
        return false;
    const auto previous = location();
    visit(from.back());
    from.pop_back();
    to.push_back(previous);
    return true;
}

bool Workspace::back() { return move(back_, forward_); }
bool Workspace::forward() { return move(forward_, back_); }

std::string Workspace::save() const
{
    if (!module_ && !active_.draft && active_.trace.empty() && !active_.baseline
        && location().function == active_.instruction)
        return active_.session.save();

    std::string result(signature);
    const auto size = module_ ? module_->bytes().size() : 0u;
    for (unsigned i = 0; i < 4; ++i)
        result.push_back(static_cast<char>((size >> (i * 8)) & 0xff));
    Json manifest;
    if (module_) {
        result.append(reinterpret_cast<const char*>(module_->bytes().data()), size);
        manifest["names"] = module_->names();
        manifest["comments"] = module_->comments();
        manifest["bookmarks"] = module_->bookmarks();
        if (module_->signatureCount())
            manifest["signatures"] = Json::parse(module_->exportSignatures());
        if (auto layout = module_->layout(); !layout.empty())
            manifest["layout"] = Json::parse(layout);
    }
    auto pages = Json::array();
    pages.push_back(encodePage(active_));
    for (const auto& [_, page] : others_)
        pages.push_back(encodePage(page));
    manifest["pages"] = std::move(pages);
    result += manifest.dump();
    if (result.size() > maxProject)
        throw std::invalid_argument("Project exceeds 256 MiB");
    return result;
}

Workspace Workspace::load(std::string_view input, Registry registry)
{
    if (input.size() > maxProject)
        throw std::invalid_argument("Project exceeds 256 MiB");
    if (!input.starts_with(signature))
        return Workspace(Session::load(input, std::move(registry)));
    input.remove_prefix(signature.size());
    if (input.size() < 4)
        throw std::invalid_argument("Missing project image size");
    std::size_t length = 0;
    for (unsigned i = 0; i < 4; ++i)
        length |= std::size_t{static_cast<unsigned char>(input[i])} << (8 * i);
    input.remove_prefix(4);
    if (length > maxFile || length >= input.size())
        throw std::invalid_argument("Invalid project image bounds");
    const auto json = Json::parse(input.substr(length));
    std::optional<Module> module;
    if (length) {
        const auto* data = reinterpret_cast<const std::uint8_t*>(input.data());
        module.emplace(Bytes(data, data + length));
        if (json.contains("signatures"))
            module->importSignatures(json.at("signatures").dump());
        if (json.contains("layout"))
            module->setLayout(json.at("layout").dump());
        for (const auto& pair : json.at("names"))
            module->rename(number(pair.at(0)), pair.at(1).get<std::string>());
        for (const auto& pair : json.at("comments"))
            module->comment(number(pair.at(0)), pair.at(1).get<std::string>());
        for (const auto& va : json.at("bookmarks"))
            module->bookmark(number(va), true);
    }
    const auto& pages = json.at("pages");
    if (!pages.is_array() || pages.empty() || (!module && pages.size() != 1))
        throw std::invalid_argument("Invalid workspace pages");
    auto first = loadPage(pages.at(0), registry, module ? &*module : nullptr);
    Workspace workspace(std::move(first.session));
    workspace.module_ = std::move(module);
    workspace.active_.instruction = first.instruction;
    workspace.active_.baseline = first.baseline;
    workspace.active_.trace = std::move(first.trace);
    workspace.active_.draft = std::move(first.draft);
    workspace.active_.callers = std::move(first.callers);
    for (std::size_t i = 1; i < pages.size(); ++i) {
        auto page = loadPage(pages.at(i), registry, workspace.module());
        const auto entry = page.session.at(0).function->entry;
        if (entry == workspace.location().function || !workspace.others_.emplace(entry, std::move(page)).second)
            throw std::invalid_argument("Duplicate function page");
    }
    return workspace;
}
} // namespace refract
