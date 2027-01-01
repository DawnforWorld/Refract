#pragma once

#include <refract/model.hpp>

#include <deque>
#include <functional>
#include <memory>
#include <string_view>
#include <variant>

namespace refract {
using Versions = std::map<std::string, std::string>;
using SnapshotId = std::size_t;

struct Step {
    std::string id;
    std::string pass;
    bool enabled = true;
    bool operator==(const Step&) const = default;
};

struct Profile {
    std::string id;
    std::string version;
    Versions dependencies;
    std::string rule;
    std::vector<Step> steps;
    bool operator==(const Profile&) const = default;
};

std::vector<Profile> examples();
Profile nativeProfile();
std::string exportProfile(const Profile& profile);
Profile importProfile(std::string_view json);

struct Evidence {
    bool matches;
    std::string reason;
};
struct Recommendation {
    std::vector<Evidence> evidence;
    std::optional<std::size_t> run;
};

struct Pass {
    std::string capability;
    bool readOnly;
    std::function<std::string(Function&)> apply;
};

struct Registry {
    Versions installed;
    std::map<std::string, Pass> passes;
    std::map<std::string, std::function<Evidence(const Function&)>> rules;

    static Registry builtins();
    std::string missing(const Profile& profile) const;
    Recommendation recommend(const Function& input, const std::vector<Profile>& choices,
                             bool autoRun) const;
};

struct ConstantEdit {
    Address instruction;
    std::size_t operand;
    std::uint64_t before;
    std::uint64_t after;
};
struct TargetEdit {
    Address block;
    EdgeKind kind;
    Address before;
    Address after;
};
using Edit = std::variant<ConstantEdit, TargetEdit>;

struct Snapshot {
    std::optional<SnapshotId> parent;
    std::shared_ptr<const Function> function;
    std::shared_ptr<const Analysis> analysis;
    std::optional<Profile> plan;
    std::size_t next{};
    std::string action;
    std::string detail;
    bool changed{};
    bool cached{};
    std::int64_t elapsedUs{};
    std::optional<Edit> edit;
};

class Session {
public:
    explicit Session(Function input, std::string name = {}, Registry registry = Registry::builtins());
    const std::string& name() const { return name_; }
    const Registry& registry() const { return registry_; }
    const Snapshot& at(SnapshotId id) const { return history_.at(id); }
    const Snapshot& current() const { return at(cursor_); }
    SnapshotId cursor() const { return cursor_; }
    std::size_t size() const { return history_.size(); }
    bool running() const { return inPass_; }
    void select(SnapshotId id);
    SnapshotId begin(SnapshotId source, const Profile& plan, bool automatic = false);
    bool step(bool useCache = true);
    void finish(bool useCache = true);
    SnapshotId edit(SnapshotId base, const Edit& edit);
    SnapshotId replay(SnapshotId base, SnapshotId source);
    std::string save() const;
    static Session load(std::string_view text, Registry registry = Registry::builtins());

private:
    std::string name_;
    Registry registry_;
    std::deque<Snapshot> history_;
    SnapshotId cursor_{};
    bool inPass_{};
    // A cached pass is valid only for the exact immutable input and profile.
    std::multimap<const Function*, SnapshotId> cache_;
    SnapshotId publish(Snapshot snapshot);
    SnapshotId commitEdit(SnapshotId base, const Edit& edit, std::optional<SnapshotId> source);
};
} // namespace refract
