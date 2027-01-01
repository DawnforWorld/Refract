#include <refract/module.hpp>
#include <refract/session.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <stdexcept>

namespace refract {
struct Layout {
    struct Member {
        std::string name, type;
        unsigned bits;
    };
    struct Binding {
        std::string object, structure;
    };
    std::string json, source;
    std::map<std::string, std::map<std::uint32_t, Member>> types;
    std::map<std::pair<Address, std::string>, Binding> inputs;
    std::optional<Binding> thread;
};

namespace {
using Json = nlohmann::json;
using Sources = std::map<Definition, const Layout::Binding*>;

std::string label(const Json& data)
{
    auto text = data.get<std::string>();
    if (text.size() > 128 || text.find_first_not_of(' ') == std::string::npos
        || std::ranges::any_of(text, [](unsigned char c) { return c < 32 || c == 127; }))
        throw std::invalid_argument("Invalid layout label");
    return text;
}

std::uint32_t number(const Json& value)
{
    if (!value.is_number_unsigned() || value.get<Address>() > UINT32_MAX)
        throw std::invalid_argument("Expected unsigned 32-bit integer in layout");
    return value.get<std::uint32_t>();
}

bool inputRegister(const std::string& name, bool wide)
{
    static const std::set<std::string> x64{"rax","rbx","rcx","rdx","rsi","rdi","rbp","rsp",
                                         "r8","r9","r10","r11","r12","r13","r14","r15"};
    static const std::set<std::string> x86{"eax","ebx","ecx","edx","esi","edi","ebp","esp"};
    return (wide ? x64 : x86).contains(name);
}

using Reads = std::map<std::pair<Address, std::string>, Definition>;
Sources sources(const Function& f, const Ssa& ssa, const Layout& layout, Reads& reads)
{
    Sources known;
    std::deque<Definition> todo;
    const auto bind = [&](const Definition& def, const Layout::Binding* source) {
        if (known.emplace(def, source).second)
            todo.push_back(def);
    };
    std::map<Address, const Instruction*> copies;
    for (const auto& [_, block] : f.blocks)
        for (const auto& inst : block)
            if (inst.op == Operation::assign && !inst.destination.empty()
                && inst.width == (f.arch == Architecture::x64 ? 64u : 32u)
                && !inst.args.front().name.empty())
                copies[inst.address] = &inst;
    for (const auto& [def, uses] : ssa.uses) {
        if (def.origin == Origin::input) {
            const auto it = layout.inputs.find({f.entry, def.variable});
            if (it != layout.inputs.end())
                bind(def, &it->second);
        }
        for (const auto& use : uses)
            if (!use.phi)
                reads.emplace(std::pair{use.address, def.variable}, def);
    }
    // Propagate only exact native-width copies. A join needs the same
    // binding on every input, including the original input on entry loops.
    while (!todo.empty()) {
        const auto def = todo.front();
        todo.pop_front();
        const auto* origin = known.at(def);
        const auto it = ssa.uses.find(def);
        if (it == ssa.uses.end())
            continue;
        for (const auto& use : it->second) {
            if (use.phi) {
                const Definition phi{def.variable, Origin::phi, use.address};
                const auto& inputs = ssa.phis.at(phi);
                if (std::ranges::all_of(inputs, [&](const PhiInput& arg) {
                        const auto source = known.find(arg.value);
                        return source != known.end() && source->second == origin;
                    }))
                    bind(phi, origin);
            } else if (use.operand == 0 && copies.contains(use.address)) {
                const auto& inst = *copies.at(use.address);
                bind({registerKey(inst.destination, f.arch), Origin::write, inst.address}, origin);
            }
        }
    }
    return known;
}

std::string access(const Instruction& inst)
{
    if (memoryUpdate(inst)) return "read/write";
    if (inst.op == Operation::store) return "write";
    if (inst.op == Operation::lea) return "address";
    return "read";
}
} // namespace

std::string Module::layout() const
{
    return layout_ ? layout_->json : std::string{};
}

std::string Module::layoutTemplate() const
{
    const bool wide = image_.arch == Architecture::x64;
    return Json{{"schemaVersion", 1}, {"platform", "windows"}, {"arch", wide ? "x64" : "x86"},
        {"mode", "user"}, {"source", "Windows user thread"}, {"version", "1"},
        {"types", {{"TEB", Json::array()}}},
        {"bindings", Json::array({{{"id", "thread"}, {"structure", "TEB"}, {"segment", wide ? "gs" : "fs"}}})}
    }.dump(2);
}

void Module::setLayout(std::string_view json)
{
    if (json.size() > 1024 * 1024)
        throw std::invalid_argument("Layout exceeds 1 MiB");
    const auto data = Json::parse(json);
    const bool wide = image_.arch == Architecture::x64;
    if (number(data.at("schemaVersion")) != 1 || data.at("platform") != "windows"
        || data.at("arch") != (wide ? "x64" : "x86")
        || (data.at("mode") != "user" && data.at("mode") != "unknown"))
        throw std::invalid_argument("Layout schema, platform, mode or architecture mismatch");
    auto next = std::make_shared<Layout>();
    next->json = data.dump();
    next->source = label(data.at("source")) + "@" + label(data.at("version"));
    const auto& types = data.at("types");
    if (!types.is_object() || types.empty() || types.size() > 256)
        throw std::invalid_argument("Invalid layout types");
    for (const auto& [name, members] : types.items()) {
        if (!members.is_array() || members.size() > 4096)
            throw std::invalid_argument("Invalid field count");
        auto& target = next->types[label(name)];
        std::set<std::string> names;
        for (const auto& row : members) {
            Layout::Member member{label(row.at("name")), label(row.at("type")), number(row.at("bits"))};
            if (member.bits != 8 && member.bits != 16 && member.bits != 32 && member.bits != 64)
                throw std::invalid_argument("Invalid field width");
            const auto offset = number(row.at("offset"));
            if (!names.insert(member.name).second || !target.emplace(offset, member).second)
                throw std::invalid_argument("Duplicate field name or offset");
        }
        Address end = 0;
        for (const auto& [offset, member] : target) {
            if (offset < end)
                throw std::invalid_argument("Overlapping fields");
            end = Address{offset} + member.bits / 8;
        }
    }
    const auto& bindings = data.at("bindings");
    if (!bindings.is_array() || bindings.empty() || bindings.size() > 4096)
        throw std::invalid_argument("Invalid layout bindings");
    std::set<std::string> ids;
    for (const auto& row : bindings) {
        Layout::Binding binding{label(row.at("id")), label(row.at("structure"))};
        if (!ids.insert(binding.object).second || !next->types.contains(binding.structure))
            throw std::invalid_argument("Repeated object or unknown type");
        if (row.contains("segment")) {
            if (next->thread || row.contains("input") || row.contains("functionRva")
                || data.at("mode") != "user" || row.at("segment") != (wide ? "gs" : "fs"))
                throw std::invalid_argument("Invalid thread context for this target");
            next->thread = binding;
        } else {
            const auto rva = number(row.at("functionRva"));
            const auto reg = label(row.at("input"));
            if (rva >= image_.imageSize || !image_.isCode(image_.base + rva) || !inputRegister(reg, wide)
                || !next->inputs.emplace(std::pair{image_.base + rva, reg}, binding).second)
                throw std::invalid_argument("Invalid or duplicate function input");
        }
    }
    layout_ = std::move(next);
}

std::vector<FieldAccess> Module::fieldAccesses(const Snapshot& snapshot) const
{
    if (!snapshot.function || !snapshot.analysis)
        throw std::invalid_argument("No function snapshot");
    const auto& f = *snapshot.function;
    const auto& analysis = *snapshot.analysis;
    if (f.arch != image_.arch || !image_.isCode(f.entry))
        throw std::invalid_argument("Snapshot does not belong to the module");
    const bool wide = f.arch == Architecture::x64;
    const auto native = wide ? 64u : 32u;
    Reads reads;
    const auto known = layout_ && !layout_->inputs.empty()
        ? sources(f, analysis.ssa, *layout_, reads) : Sources{};
    std::vector<FieldAccess> result;
    for (const auto block : analysis.reachable) {
        for (const auto& inst : f.blocks.at(block)) {
            if (!inst.memory)
                continue;
            const auto loc = image_.offset(inst.address, inst.bytes.size());
            if (!loc || inst.bytes.empty() || !std::equal(inst.bytes.begin(), inst.bytes.end(), file_.begin() + *loc))
                throw std::invalid_argument("Memory instruction differs from module");
            const auto& m = *inst.memory;
            if (!m.index.empty() || m.addressBits != native)
                continue;
            const auto bits = inst.op == Operation::lea ? 0u : inst.sourceWidth ? inst.sourceWidth : inst.width;
            FieldAccess item{inst.address, access(inst), {}, {}, {}, {}, {}, m.displacement, bits, {}};
            const Layout::Binding* binding = nullptr;
            if (!m.segment.empty()) {
                if (layout_ && layout_->thread && m.base.empty() && m.segment == (wide ? "gs" : "fs"))
                    binding = &*layout_->thread;
            } else if (m.base.empty() || m.base == "rip") {
                auto target = static_cast<Address>(m.displacement);
                if (!m.base.empty())
                    target += inst.address + inst.bytes.size();
                const auto offset = image_.offset(truncateTo(target, native));
                if (!offset || *offset >= image_.headerSize)
                    continue;
                for (const auto& field : fields_) {
                    const auto width = field.type == "WORD" ? 16u : field.type == "ULONGLONG" ? 64u : 32u;
                    if (field.offset != *offset || (bits && width != bits))
                        continue;
                    const auto dot = field.name.find('.');
                    item.object = "image";
                    item.structure = field.name.substr(0, dot);
                    item.field = field.name.substr(dot + 1);
                    item.type = field.type;
                    item.offset = static_cast<std::int64_t>(*offset);
                    item.source = "PE header · file " + hex(*offset);
                    break;
                }
            } else if (layout_) {
                const auto it = reads.find({inst.address, m.base});
                if (it != reads.end() && known.contains(it->second)) {
                    binding = known.at(it->second);
                    item.source = " · " + describe(it->second);
                }
            }
            if (binding) {
                item.object = binding->object;
                item.structure = binding->structure;
                item.source = layout_->source + item.source + " · " + describe(m);
                const auto& type = layout_->types.at(binding->structure);
                if (m.displacement >= 0 && m.displacement <= UINT32_MAX) {
                    const auto it = type.find(static_cast<std::uint32_t>(m.displacement));
                    if (it != type.end() && (!bits || bits == it->second.bits)) {
                        item.field = it->second.name;
                        item.type = it->second.type;
                    }
                }
            }
            if (item.object.empty())
                continue;
            if (inst.width >= 32 && !inst.destination.empty()) {
                const Definition def{registerKey(inst.destination, f.arch), Origin::write, inst.address};
                const auto it = analysis.ssa.uses.find(def);
                if (it != analysis.ssa.uses.end())
                    for (const auto& use : it->second)
                        if (!use.phi && (item.consumers.empty() || item.consumers.back() != use.address))
                            item.consumers.push_back(use.address);
            }
            result.push_back(std::move(item));
        }
    }
    return result;
}
} // namespace refract
