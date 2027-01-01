#pragma once

#include <refract/module.hpp>
#include <refract/session.hpp>
#include <refract/trace.hpp>
#include <refract/simulate.hpp>

namespace refract {
struct Location {
    Address function;
    Address instruction;
    auto operator<=>(const Location&) const = default;
};

struct StackPiece {
    unsigned first{}, size{}, writerOffset{};
    std::optional<Location> writer;
    std::string role;
};

struct StackObservation {
    EventId id;
    Address address;
    std::optional<Address> value;
    bool bytesMatch, gap;
};

// All offsets are signed byte displacements. spOffset uses the pre-instruction SP.
struct StackAccess {
    Location site;
    std::string kind, role, value;
    std::optional<std::int64_t> entryOffset, spOffset, rootOffset;
    unsigned bytes{};
    std::optional<Location> producer;
    std::vector<StackPiece> sources; // Previous bytes for a write.
    std::vector<Location> readers, overwrites;
    std::vector<StackObservation> observations;
};

struct StackReport {
    std::vector<Location> callers;
    std::vector<StackAccess> events;
    std::vector<std::string> diagnostics;
    bool windowsAbi{};
    void attachTrace(const Trace& trace);
};

struct FunctionPage {
    Session session;
    Address instruction;
    SnapshotId baseline{};
    std::optional<Profile> draft;
    std::string trace;
    std::vector<Location> callers;
};

class Workspace {
public:
    explicit Workspace(Session session);
    static Workspace open(Bytes file, std::string name, std::optional<std::uint32_t> rva = {},
                          Registry registry = Registry::builtins());
    Module* module() { return module_ ? &*module_ : nullptr; }
    const Module* module() const { return module_ ? &*module_ : nullptr; }
    FunctionPage& page() { return active_; }
    const FunctionPage& page() const { return active_; }
    Location location() const;
    StackReport stack(bool withCallers = true, bool windowsAbi = false) const;
    Simulation simulate(std::map<std::string, Address> registers = {},
                        std::map<Address, std::uint8_t> memory = {},
                        unsigned limit = 1024, bool followCalls = false) const;
    std::size_t visited() const { return others_.size() + 1; }
    void focus(Address instruction);
    void navigate(Address function, std::optional<Address> instruction = {});
    bool canBack() const { return !back_.empty(); }
    bool canForward() const { return !forward_.empty(); }
    bool back();
    bool forward();
    std::string save() const;
    static Workspace load(std::string_view input, Registry registry = Registry::builtins());

private:
    FunctionPage active_;
    std::optional<Module> module_;
    std::map<Address, FunctionPage> others_;
    std::vector<Location> back_, forward_;
    void visit(Location target);
    bool move(std::vector<Location>& from, std::vector<Location>& to);
};
} // namespace refract
