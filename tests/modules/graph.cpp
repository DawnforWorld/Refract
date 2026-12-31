#include <refract/graph.hpp>

#include "check.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace refract::graph;

constexpr EdgeLabel taken = 1;
constexpr EdgeLabel not_taken = 2;
constexpr EdgeLabel jump = 3;

template<class T>
void expect(const Result<std::vector<T>>& result, std::vector<T> expected)
{
    CHECK(result.ok());
    CHECK(result.value() == expected);
}

template<class T>
void expect_error(const Result<T>& result, ErrorCode code, BlockId block, std::string_view field)
{
    CHECK(!result.ok());
    CHECK(result.error().code == code);
    CHECK(result.error().block == block);
    CHECK(result.error().field == field);
    CHECK(!result.error().reason.empty());
}

Graph detached_graph(bool reverse)
{
    std::vector<BlockId> blocks{1, 2, 3};
    std::vector<Edge> edges{{1, 2, taken}, {1, 2, not_taken}, {2, 2, jump}};
    if (reverse) {
        std::reverse(blocks.begin(), blocks.end());
        std::reverse(edges.begin(), edges.end());
    }
    const auto built = Graph::build(blocks, edges);
    CHECK(built.ok());
    blocks.clear();
    edges.clear();
    return built.value(); // Copy the handle, then discard the result and input storage.
}

void queries()
{
    for (const bool reverse : {false, true}) {
        const auto graph = detached_graph(reverse);
        expect(graph.successors(1), {{1, 2, taken}, {1, 2, not_taken}});
        expect(graph.successors(2), {{2, 2, jump}});
        expect(graph.successors(3), {});
        expect(graph.reachable(1), {1, 2});
        expect(graph.reachable(2), {2});
        expect(graph.reachable(3), {3});
    }

    // Sort equal labels by target, retain even identical edges, and never index by ID.
    constexpr auto high = std::numeric_limits<BlockId>::max();
    const auto sparse = Graph::build({high, 0, 9}, {
        {high, 9, jump}, {high, 0, jump}, {high, 9, taken}, {high, 0, jump}, {0, high, 0}
    });
    CHECK(sparse.ok());
    expect(sparse.value().successors(high), {
        {high, 9, taken}, {high, 0, jump}, {high, 0, jump}, {high, 9, jump}
    });
    expect(sparse.value().reachable(high), {0, 9, high});
    expect(sparse.value().reachable(9), {9});
    expect(sparse.value().successors(0), {{0, high, 0}});
}

void errors()
{
    const auto graph = detached_graph(false);
    expect_error(graph.successors(4), ErrorCode::UnknownBlock, 4, "id");
    expect_error(graph.reachable(4), ErrorCode::UnknownBlock, 4, "start");
    expect_error(Graph::build({1, 2, 3, 1}, {}), ErrorCode::DuplicateBlock, 1, "blocks");
    expect_error(Graph::build({1, 2, 3}, {{1, 2, taken}, {1, 4, not_taken}}),
                 ErrorCode::UnknownBlock, 4, "target");
    expect_error(Graph::build({1}, {{0, 1, jump}}), ErrorCode::UnknownBlock, 0, "source");
    expect(graph.successors(1), {{1, 2, taken}, {1, 2, not_taken}});
    expect(graph.reachable(1), {1, 2});

    const auto empty = Graph::build({}, {});
    CHECK(empty.ok());
    expect_error(empty.value().successors(0), ErrorCode::UnknownBlock, 0, "id");
    expect_error(empty.value().reachable(0), ErrorCode::UnknownBlock, 0, "start");
    expect_error(Graph::build({}, {{0, 0, jump}}), ErrorCode::UnknownBlock, 0, "source");
}

void paths()
{
    // T05.1 and T05.2 start with explicit blocks and edges at this layer.
    const auto loop = Graph::build({0}, {{0, 0, jump}});
    CHECK(loop.ok());
    expect(loop.value().successors(0), {{0, 0, jump}});
    expect(loop.value().reachable(0), {0});

    const auto branch = Graph::build({1, 2}, {{1, 2, not_taken}, {1, 2, taken}});
    CHECK(branch.ok());
    expect(branch.value().successors(1), {{1, 2, taken}, {1, 2, not_taken}});
    expect(branch.value().successors(2), {});
    expect(branch.value().reachable(1), {1, 2});

    // A longer path enters a cycle. Its result survives the graph and excludes block 6.
    const auto retained = [] {
        const auto chain = Graph::build({6, 5, 4, 3, 2, 1}, {
            {5, 2, jump}, {2, 1, jump}, {1, 4, jump}, {4, 3, jump}, {3, 4, jump}
        });
        CHECK(chain.ok());
        return chain.value().reachable(5);
    }();
    expect(retained, {1, 2, 3, 4, 5});

    // For three vertices every reachable pair has a path of at most two edges.
    // Check all 2^9 directed graphs, including loops, without a traversal algorithm.
    for (unsigned mask = 0; mask < (1u << 9); ++mask) {
        const auto connected = [mask](unsigned from, unsigned to) {
            return (mask & (1u << (3 * from + to))) != 0;
        };
        std::vector<Edge> edges;
        for (unsigned i = 0; i < 9; ++i) {
            if (connected(i / 3, i % 3)) {
                edges.push_back({i / 3, i % 3, jump});
            }
        }
        const auto graph = Graph::build({2, 0, 1}, edges);
        CHECK(graph.ok());
        for (unsigned from = 0; from < 3; ++from) {
            std::vector<BlockId> expected;
            for (unsigned to = 0; to < 3; ++to) {
                bool reachable = from == to || connected(from, to);
                for (unsigned via = 0; via < 3; ++via) {
                    reachable |= connected(from, via) && connected(via, to);
                }
                if (reachable) {
                    expected.push_back(to);
                }
            }
            const auto actual = graph.value().reachable(from);
            if (!actual.ok() || actual.value() != expected) {
                throw std::runtime_error("reachability mismatch for mask " + std::to_string(mask) +
                                         ", start " + std::to_string(from));
            }
        }
    }
}

} // namespace

int main(int argc, char** argv)
{
    return run_test([&] {
        CHECK(argc == 2);
        const std::string_view name = argv[1];
        if (name == "queries") {
            queries();
        } else if (name == "errors") {
            errors();
        } else {
            CHECK(name == "paths");
            paths();
        }
    });
}
