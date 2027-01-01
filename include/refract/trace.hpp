#pragma once

#include <refract/model.hpp>

#include <string_view>

namespace refract {
struct EventId {
    std::uint32_t thread;
    std::uint64_t sequence;
    auto operator<=>(const EventId&) const = default;
};

enum class Certainty { observed, initialUnknown, missing };

struct Dependency {
    std::string location;
    std::optional<EventId> writer;
    Certainty certainty;
};

struct MemoryObservation {
    Address address;
    unsigned size;
    bool write;
    std::optional<Address> value;
};

struct Event {
    EventId id{};
    Address pc{};
    std::optional<Address> instruction;
    std::uint64_t missingBefore{};
    bool complete{};
    std::string mapping;
    std::vector<std::string> reads;
    std::vector<std::string> writes;
    std::vector<Dependency> dependencies;
    std::optional<Address> sp;
    std::vector<MemoryObservation> memory;
};

struct Trace {
    std::string run;
    std::string module;
    std::string version;
    std::vector<Event> events;
    std::map<EventId, std::size_t> positions;
    Address entry{};
    std::optional<std::size_t> find(EventId id) const;
};

Trace parseTrace(std::string_view text, const Function& input);
std::string describe(const EventId& id);
std::string describe(const Dependency& dependency);
} // namespace refract
