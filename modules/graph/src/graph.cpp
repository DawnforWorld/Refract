#include <refract/graph.hpp>

#include <boost/graph/adjacency_list.hpp>
#include <boost/graph/breadth_first_search.hpp>

#include <algorithm>
#include <cstddef>
#include <optional>
#include <tuple>

namespace refract::graph {

struct Graph::State {
    using Storage = boost::adjacency_list<boost::vecS, boost::vecS, boost::directedS,
                                          boost::no_property, EdgeLabel>;
    using Vertex = Storage::vertex_descriptor;

    explicit State(std::vector<BlockId> blocks) : ids(std::move(blocks)), graph(ids.size()) {}

    // Only dense indices enter Boost. Even the largest BlockId needs just one vertex.
    std::optional<Vertex> vertex(BlockId id) const
    {
        const auto it = std::lower_bound(ids.begin(), ids.end(), id);
        if (it == ids.end() || *it != id) {
            return std::nullopt;
        }
        return static_cast<Vertex>(it - ids.begin());
    }

    std::vector<BlockId> ids;
    Storage graph;
};

Result<Graph> Graph::build(std::vector<BlockId> blocks, const std::vector<Edge>& edges)
{
    std::sort(blocks.begin(), blocks.end());
    const auto duplicate = std::adjacent_find(blocks.begin(), blocks.end());
    if (duplicate != blocks.end()) {
        return Error{ErrorCode::DuplicateBlock, *duplicate, "blocks", "duplicate block ID"};
    }

    auto state = std::make_shared<State>(std::move(blocks));
    for (const auto& edge : edges) {
        const auto source = state->vertex(edge.source);
        if (!source) {
            return Error{ErrorCode::UnknownBlock, edge.source, "source", "unknown edge source"};
        }
        const auto target = state->vertex(edge.target);
        if (!target) {
            return Error{ErrorCode::UnknownBlock, edge.target, "target", "unknown edge target"};
        }
        boost::add_edge(*source, *target, edge.label, state->graph);
    }
    return Graph{std::move(state)};
}

Result<std::vector<Edge>> Graph::successors(BlockId id) const
{
    const auto source = state_->vertex(id);
    if (!source) {
        return Error{ErrorCode::UnknownBlock, id, "id", "unknown block ID"};
    }

    const auto& graph = state_->graph;
    std::vector<Edge> result;
    result.reserve(boost::out_degree(*source, graph));
    auto [it, end] = boost::out_edges(*source, graph);
    for (; it != end; ++it) {
        result.push_back({id, state_->ids[boost::target(*it, graph)], graph[*it]});
    }
    std::sort(result.begin(), result.end(), [](const Edge& a, const Edge& b) {
        return std::tie(a.label, a.target) < std::tie(b.label, b.target);
    });
    return result;
}

Result<std::vector<BlockId>> Graph::reachable(BlockId start) const
{
    const auto root = state_->vertex(start);
    if (!root) {
        return Error{ErrorCode::UnknownBlock, start, "start", "unknown start block"};
    }

    // Visit marks belong to this query. Scanning them in vertex order yields sorted IDs.
    const auto& graph = state_->graph;
    std::vector<boost::default_color_type> colors(state_->ids.size());
    const auto marks = boost::make_iterator_property_map(
        colors.begin(), boost::get(boost::vertex_index, graph));
    boost::breadth_first_search(graph, *root, boost::color_map(marks));

    std::vector<BlockId> result;
    for (std::size_t i = 0; i < colors.size(); ++i) {
        if (colors[i] != boost::white_color) {
            result.push_back(state_->ids[i]);
        }
    }
    return result;
}

} // namespace refract::graph
