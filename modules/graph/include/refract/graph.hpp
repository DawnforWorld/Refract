#pragma once

#include <cstdint>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace refract::graph {

// IDs belong to one graph. Callers assign the meaning and ordering of labels.
using BlockId = std::uint64_t;
using EdgeLabel = std::uint32_t;

struct Edge {
    BlockId source;
    BlockId target;
    EdgeLabel label;

    friend constexpr bool operator==(Edge a, Edge b) noexcept
    {
        return a.source == b.source && a.target == b.target && a.label == b.label;
    }
    friend constexpr bool operator!=(Edge a, Edge b) noexcept { return !(a == b); }
};

enum class ErrorCode { DuplicateBlock, UnknownBlock };

struct Error {
    ErrorCode code;
    BlockId block;
    std::string_view field; // Both strings refer to literals with static lifetime.
    std::string_view reason;
};

// Check ok() first. Reading a temporary result transfers ownership.
template<class T>
class [[nodiscard]] Result {
public:
    Result(T value) : data_(std::move(value)) {}
    Result(Error error) : data_(error) {}

    [[nodiscard]] bool ok() const noexcept { return std::holds_alternative<T>(data_); }
    [[nodiscard]] const T& value() const & { return std::get<T>(data_); }
    [[nodiscard]] T value() && { return std::get<T>(std::move(data_)); }
    [[nodiscard]] const Error& error() const & { return std::get<Error>(data_); }
    [[nodiscard]] Error error() && { return std::get<Error>(data_); }

private:
    std::variant<T, Error> data_;
};

// Copies share immutable storage. Neither the graph nor query results borrow caller buffers.
class Graph {
public:
    // IDs must be unique and include both endpoints of every edge. Empty graphs are valid.
    static Result<Graph> build(std::vector<BlockId> blocks, const std::vector<Edge>& edges);

    // Preserve loops and parallel edges. Sort by label, then target.
    Result<std::vector<Edge>> successors(BlockId id) const;
    // Include start exactly once and return distinct IDs in ascending order.
    Result<std::vector<BlockId>> reachable(BlockId start) const;

private:
    struct State;
    explicit Graph(std::shared_ptr<const State> state) : state_(std::move(state)) {}
    std::shared_ptr<const State> state_;
};

} // namespace refract::graph
