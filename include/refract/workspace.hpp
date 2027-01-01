#pragma once

#include <refract/module.hpp>
#include <refract/session.hpp>

namespace refract {
struct Location {
    Address function;
    Address instruction;
    bool operator==(const Location&) const = default;
};

struct FunctionPage {
    Session session;
    Address instruction;
    SnapshotId baseline{};
    std::optional<Profile> draft;
    std::string trace;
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
