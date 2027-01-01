#include <refract/model.hpp>
#include "ssa.hpp"

#include <boost/graph/adjacency_list.hpp>
#include <boost/graph/breadth_first_search.hpp>
#include <boost/graph/dominator_tree.hpp>

#include <format>
#include <stdexcept>

namespace refract {
std::uint64_t truncateTo(std::uint64_t value, unsigned width)
{
    if (width == 64)
        return value;
    if (width != 32 && width != 16 && width != 8)
        throw std::invalid_argument("Unsupported scalar width");
    return value & ((Address{1} << width) - 1);
}

unsigned registerShift(const std::string& name)
{
    return name == "ah" || name == "bh" || name == "ch" || name == "dh" ? 8u : 0u;
}

std::string registerKey(const std::string& name, Architecture arch)
{
    if (name.empty())
        return name;
    static const std::map<std::string, std::string> aliases = {
        {"al","ax"}, {"ah","ax"}, {"ax","ax"}, {"eax","ax"},
        {"bl","bx"}, {"bh","bx"}, {"bx","bx"}, {"ebx","bx"},
        {"cl","cx"}, {"ch","cx"}, {"cx","cx"}, {"ecx","cx"},
        {"dl","dx"}, {"dh","dx"}, {"dx","dx"}, {"edx","dx"},
        {"sil","si"}, {"si","si"}, {"esi","si"}, {"dil","di"}, {"di","di"}, {"edi","di"},
        {"bpl","bp"}, {"bp","bp"}, {"ebp","bp"}, {"spl","sp"}, {"sp","sp"}, {"esp","sp"}};
    if (const auto it = aliases.find(name); it != aliases.end())
        return (arch == Architecture::x64 ? "r" : "e") + it->second;
    if (arch == Architecture::x64 && name.size() >= 3 && name[0] == 'r'
        && name[1] >= '0' && name[1] <= '9' && std::string_view("dbw").find(name.back()) != std::string_view::npos)
        return name.substr(0, name.size() - 1);
    return name;
}

std::string hex(Address address)
{
    return std::format("0x{:X}", address);
}

std::string edgeName(EdgeKind kind)
{
    switch (kind) {
    case EdgeKind::taken: return "T";
    case EdgeKind::fallthrough: return "F";
    case EdgeKind::jump: return "jmp";
    case EdgeKind::next: return "next";
    }
    throw std::invalid_argument("Invalid edge kind");
}

std::string describe(const Edge& edge)
{
    return edgeName(edge.kind) + " → " + (edge.target ? hex(*edge.target) : "? " + edge.unresolved);
}

std::string describe(const Memory& memory)
{
    auto text = memory.base;
    if (!memory.index.empty()) {
        if (!text.empty())
            text += " + ";
        text += memory.index;
        if (memory.scale > 1)
            text += "*" + std::to_string(memory.scale);
    }
    const auto displacement = static_cast<Address>(memory.displacement);
    if (text.empty())
        text = hex(memory.addressBits == 64 ? displacement
            : displacement & ((Address{1} << memory.addressBits) - 1));
    else if (memory.displacement)
        text += memory.displacement > 0 ? " + " + hex(displacement) : " - " + hex(0 - displacement);
    return (memory.segment.empty() ? "" : memory.segment + ":") + "[" + text + "]";
}

namespace {
std::string symbol(Operation op)
{
    switch (op) {
    case Operation::add: return " + ";
    case Operation::sub: return " - ";
    case Operation::bitAnd: return " & ";
    case Operation::bitOr: return " | ";
    case Operation::bitXor: return " ^ ";
    default: return {};
    }
}

std::string show(const Operand& arg)
{
    return arg.name.empty() ? std::to_string(arg.value) : arg.name;
}
} // namespace

std::string render(const Instruction& inst, Architecture arch)
{
    std::string text;
    const auto width = std::to_string(inst.width);
    const auto mem = inst.memory ? describe(*inst.memory) : std::string{};
    const auto sp = arch == Architecture::x64 ? "rsp" : "esp";
    switch (inst.op) {
    case Operation::unknown: text = "unknown effects (" + inst.assembly + ")"; break;
    case Operation::nop: text = "nop"; break;
    case Operation::loop: text = "loop (counter = ?)"; break;
    case Operation::branch:
        if (inst.exits.size() == 2 || inst.condition != Condition::none)
            text = inst.assembly.substr(0, inst.assembly.find(' '));
        if (inst.condition != Condition::none && inst.exits.size() == 1)
            text += " [selected]";
        break;
    case Operation::ret: text = inst.bytes.empty() ? "return" : "ret (stack effect unknown)"; break;
    case Operation::load: text = inst.destination + " = load" + width + mem; break;
    case Operation::store: text = "store" + width + mem + " = " + show(inst.args.at(0)); break;
    case Operation::lea: text = inst.destination + ":u" + width + " = addr" + mem; break;
    case Operation::push:
        text = std::format("push{}({}, {})", width, sp, show(inst.args.at(0)));
        break;
    case Operation::pop: text = std::format("{} = pop{}({})", inst.destination, width, sp); break;
    case Operation::call:
        text = "call " + (inst.memory ? "load" + width + mem : inst.args.at(0).name.empty()
            ? hex(inst.args.at(0).value) : inst.args.at(0).name) + "  [effects ?]";
        break;
    case Operation::zeroExtend:
    case Operation::signExtend:
        text = std::format("{}:u{} = {}{}({})", inst.destination, width,
            inst.op == Operation::zeroExtend ? "zext" : "sext", inst.sourceWidth,
            inst.memory ? "load" + std::to_string(inst.sourceWidth) + mem : show(inst.args.at(0)));
        break;
    case Operation::compare:
    case Operation::test:
        text = std::format("flags = {}{}({}, {})", inst.op == Operation::compare ? "cmp" : "test",
            width, inst.memory && !inst.memoryRhs ? "load" + width + mem : show(inst.args.at(0)),
            inst.memory ? inst.memoryRhs ? "load" + width + mem : show(inst.args.at(0)) : show(inst.args.at(1)));
        break;
    default: {
        auto expr = show(inst.args.front());
        if (inst.args.size() == 2)
            expr += symbol(inst.op) + show(inst.args[1]);
        if (inst.destination.empty()) {
            text = "return " + expr;
        } else {
            text = inst.destination + ":u" + width + " = " + expr;
            if (inst.writesFlags)
                text += "  flags = ?";
        }
        break;
    }
    }
    if (!inst.destination.empty() && !inst.bytes.empty() && arch == Architecture::x64 && inst.width == 32)
        text += "  [zero upper 32]";
    for (const auto& edge : inst.exits)
        text += (text.empty() ? "" : "  ") + describe(edge);
    return text;
}

Function integerExample()
{
    return {Architecture::x86, 0, {{0, {
        {0, {}, "t = 10", Operation::assign, "t", {{"", 10}}, {}},
        {1, {}, "return t + 20", Operation::add, {}, {{"t"}, {"", 20}}, {}}
    }}}};
}

void validate(const Function& function)
{
    const auto require = [](bool ok, const char* message) {
        if (!ok)
            throw std::invalid_argument(message);
    };
    require(function.arch == Architecture::x86 || function.arch == Architecture::x64, "Invalid architecture");
    require(function.blocks.contains(function.entry), "Missing entry");
    require(function.blocks.size() <= 512, "Block limit exceeded");
    std::set<Address> ids;
    for (const auto& [id, block] : function.blocks) {
        require(!block.empty() && block.front().address == id, "Invalid block start");
        for (const auto& inst : block) {
            require(ids.insert(inst.address).second && ids.size() <= 4096, "Invalid instruction ID/count");
            require(inst.bytes.size() <= 15, "Invalid instruction size");
            require(inst.op >= Operation::unknown && inst.op <= Operation::signExtend, "Invalid opcode");
            const bool conditional = inst.condition != Condition::none;
            require(!conditional || (inst.condition >= Condition::jo && inst.condition <= Condition::jg
                    && inst.op == Operation::branch && inst.readsFlags), "Invalid condition");
            require(inst.width == 8 || inst.width == 16 || inst.width == 32
                    || (inst.width == 64 && function.arch == Architecture::x64),
                    "Unsupported operand width");
            const bool extends = inst.op == Operation::zeroExtend || inst.op == Operation::signExtend;
            require(extends ? inst.sourceWidth && inst.sourceWidth < inst.width : !inst.sourceWidth,
                    "Invalid source width");
            if (extends)
                require(inst.sourceWidth == 8 || inst.sourceWidth == 16 || inst.sourceWidth == 32, "Invalid extension");
            for (const auto& arg : inst.args)
                require(arg.value == truncateTo(arg.value, extends ? inst.sourceWidth : inst.width),
                        "Literal exceeds operand width");
            const bool binary = !symbol(inst.op).empty();
            const bool value = binary || inst.op == Operation::assign;
            const bool compare = inst.op == Operation::compare || inst.op == Operation::test;
            const bool memory = inst.op == Operation::load || inst.op == Operation::lea || inst.op == Operation::store;
            const bool unary = inst.op == Operation::store || inst.op == Operation::push
                || ((inst.op == Operation::call || extends) && !inst.memory) || (compare && inst.memory);
            const bool assigns = extends || inst.op == Operation::load || inst.op == Operation::lea || inst.op == Operation::pop;
            require(inst.args.size() == (binary || (compare && !inst.memory) ? 2u : value || unary ? 1u : 0u),
                    "Invalid operand count");
            require(value || assigns == !inst.destination.empty(), "Invalid result");
            require(extends || compare || inst.op == Operation::call || inst.memory.has_value() == memory,
                    "Invalid memory operand");
            require(!inst.memoryRhs || (inst.memory && compare), "Invalid memory side");
            if (inst.memory) {
                const auto& m = *inst.memory;
                require(m.addressBits == 16 || m.addressBits == 32 || m.addressBits == 64, "Invalid address width");
                require(m.scale == 1 || m.scale == 2 || m.scale == 4 || m.scale == 8, "Invalid memory scale");
            }
            const bool returnsValue = value && inst.destination.empty();
            require(!returnsValue || inst.bytes.empty(), "Missing register destination");
            const bool last = &inst == &block.back();
            const bool returns = inst.op == Operation::ret || returnsValue;
            require(last == (returns || !inst.exits.empty()), "Invalid block terminator");
            if (returns)
                require(inst.exits.empty(), "Return with successors");
            else if (inst.op == Operation::branch || inst.op == Operation::loop) {
                require((inst.op == Operation::branch && inst.exits.size() == 1
                        && (conditional ? (inst.exits[0].kind == EdgeKind::taken || inst.exits[0].kind == EdgeKind::fallthrough)
                                        : inst.exits[0].kind == EdgeKind::jump))
                        || (inst.exits.size() == 2 && inst.exits[0].kind == EdgeKind::taken
                            && inst.exits[1].kind == EdgeKind::fallthrough), "Invalid branch");
            } else if (last)
                require(inst.exits.size() == 1 && inst.exits[0].kind == EdgeKind::next, "Invalid continuation");
            for (const auto& edge : inst.exits) {
                require(edge.target.has_value() == edge.unresolved.empty(), "Ambiguous exit");
                require(!edge.target || function.blocks.contains(*edge.target), "Missing target block");
            }
        }
    }
}

Analysis analyze(const Function& function)
{
    validate(function);
    using Graph = boost::adjacency_list<boost::vecS, boost::vecS, boost::bidirectionalS>;
    using Vertex = boost::graph_traits<Graph>::vertex_descriptor;
    Graph graph(function.blocks.size());
    std::map<Address, Vertex> index;
    std::vector<Address> ids;
    for (const auto& [id, _] : function.blocks) {
        index.emplace(id, ids.size());
        ids.push_back(id);
    }
    for (const auto& [id, block] : function.blocks)
        for (const auto& edge : block.back().exits)
            if (edge.target)
                boost::add_edge(index.at(id), index.at(*edge.target), graph);

    const auto entry = index.at(function.entry);
    std::vector<boost::default_color_type> colors(ids.size());
    boost::breadth_first_search(graph, entry, boost::color_map(
        boost::make_iterator_property_map(colors.begin(), boost::get(boost::vertex_index, graph))));
    Analysis result;
    // Remove edges from unreachable predecessors before computing dominance.
    for (Vertex v = 0; v < ids.size(); ++v) {
        if (colors[v] == boost::white_color)
            boost::clear_vertex(v, graph);
        else
            result.reachable.insert(ids[v]);
    }
    std::vector<Vertex> parents(ids.size(), boost::graph_traits<Graph>::null_vertex());
    boost::lengauer_tarjan_dominator_tree(graph, entry,
        boost::make_iterator_property_map(parents.begin(), boost::get(boost::vertex_index, graph)));
    for (const auto id : result.reachable)
        if (id != function.entry)
            result.idom.emplace(id, ids.at(parents.at(index.at(id))));
    result.ssa = buildSsa(function, result);
    return result;
}
} // namespace refract
