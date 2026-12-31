#include <refract/graph.hpp>

#include <iostream>
#include <vector>

int main()
{
    using namespace refract::graph;
    constexpr EdgeLabel taken = 1;
    constexpr EdgeLabel not_taken = 2;
    constexpr EdgeLabel jump = 3;

    const auto graph = Graph::build({1, 2, 3}, {{1, 2, not_taken}, {1, 2, taken}, {2, 2, jump}});
    if (!graph.ok()) {
        std::cerr << graph.error().reason << '\n';
        return 1;
    }

    const auto edges = graph.value().successors(1);
    const auto ids = graph.value().reachable(1);
    if (!edges.ok() || edges.value() != std::vector<Edge>{{1, 2, taken}, {1, 2, not_taken}} ||
        !ids.ok() || ids.value() != std::vector<BlockId>{1, 2}) {
        return 2;
    }
    for (const auto& edge : edges.value()) {
        std::cout << edge.source << " -> " << edge.target
                  << (edge.label == taken ? " (taken)" : " (not taken)") << '\n';
    }
    std::cout << "reachable(1) =";
    for (const auto id : ids.value()) {
        std::cout << ' ' << id;
    }
    std::cout << '\n';
    return 0;
}
