#include <refract/model.hpp>
#include "ssa.hpp"

#include <boost/graph/adjacency_list.hpp>
#include <boost/graph/breadth_first_search.hpp>
#include <boost/graph/dominator_tree.hpp>

#include <format>
#include <stdexcept>

namespace refract {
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
    switch (inst.op) {
    case Operation::unknown: text = "unknown effects (" + inst.assembly + ")"; break;
    case Operation::nop: text = "nop"; break;
    case Operation::loop: text = "loop (counter = ?)"; break;
    case Operation::branch:
        if (inst.exits.size() == 2)
            text = inst.assembly.substr(0, inst.assembly.find(' '));
        break;
    case Operation::ret: text = inst.bytes.empty() ? "return" : "ret (stack effect unknown)"; break;
    default: break;
    }
    if (!inst.args.empty()) {
        auto expr = show(inst.args.front());
        if (inst.args.size() == 2)
            expr += symbol(inst.op) + show(inst.args[1]);
        if (inst.destination.empty()) {
            text = "return " + expr;
        } else {
            text = inst.destination + ":u32 = " + expr;
            if (!inst.bytes.empty() && arch == Architecture::x64)
                text += "  [zero upper 32]";
            if (inst.writesFlags)
                text += "  flags = ?";
        }
    }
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
            require(inst.op >= Operation::unknown && inst.op <= Operation::loop, "Invalid opcode");
            const bool binary = !symbol(inst.op).empty();
            const bool value = binary || inst.op == Operation::assign;
            require(inst.args.size() == (binary ? 2u : value ? 1u : 0u), "Invalid operand count");
            require(value || inst.destination.empty(), "Unexpected result");
            const bool returnsValue = value && inst.destination.empty();
            require(!returnsValue || inst.bytes.empty(), "Missing register destination");
            const bool last = &inst == &block.back();
            const bool returns = inst.op == Operation::ret || returnsValue;
            require(last == (returns || !inst.exits.empty()), "Invalid block terminator");
            if (returns)
                require(inst.exits.empty(), "Return with successors");
            else if (inst.op == Operation::branch || inst.op == Operation::loop) {
                require((inst.op == Operation::branch && inst.exits.size() == 1 && inst.exits[0].kind == EdgeKind::jump)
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
