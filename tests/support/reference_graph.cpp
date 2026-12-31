// Test-only implementation of the public contract using an ordered adjacency list.
#include <refract/graph.hpp>

#include <algorithm>
#include <map>
#include <set>

namespace refract::graph {

struct Graph::State {
    using Outgoing = std::multiset<std::pair<EdgeLabel, BlockId>>;
    std::map<BlockId, Outgoing> adjacency;
};

Result<Graph> Graph::build(std::vector<BlockId> blocks, const std::vector<Edge>& edges)
{
    auto state = std::make_shared<State>();
    auto& adjacency = state->adjacency;
    std::sort(blocks.begin(), blocks.end());
    for (const BlockId id : blocks) {
        if (!adjacency.try_emplace(id).second) {
            return Error{ErrorCode::DuplicateBlock, id, "blocks", "repeated block"};
        }
    }
    for (const auto& edge : edges) {
        auto source = adjacency.find(edge.source);
        if (source == adjacency.end()) {
            return Error{ErrorCode::UnknownBlock, edge.source, "source", "source missing"};
        }
        if (!adjacency.count(edge.target)) {
            return Error{ErrorCode::UnknownBlock, edge.target, "target", "destination missing"};
        }
        source->second.emplace(edge.label, edge.target);
    }
    return Graph{std::move(state)};
}

Result<std::vector<Edge>> Graph::successors(BlockId id) const
{
    const auto found = state_->adjacency.find(id);
    if (found == state_->adjacency.end()) {
        return Error{ErrorCode::UnknownBlock, id, "id", "block missing"};
    }
    std::vector<Edge> result;
    for (const auto& [label, target] : found->second) {
        result.push_back({id, target, label});
    }
    return result;
}

Result<std::vector<BlockId>> Graph::reachable(BlockId start) const
{
    if (!state_->adjacency.count(start)) {
        return Error{ErrorCode::UnknownBlock, start, "start", "start missing"};
    }
    std::set<BlockId> visited{start};
    std::vector<BlockId> pending{start};
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        for (const auto& edge : state_->adjacency.at(id)) {
            if (visited.insert(edge.second).second) {
                pending.push_back(edge.second);
            }
        }
    }
    return std::vector<BlockId>(visited.begin(), visited.end());
}

} // namespace refract::graph
