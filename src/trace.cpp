#include <refract/trace.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <stdexcept>

namespace refract {
namespace {
using Json = nlohmann::json;

std::uint64_t number(const Json& value)
{
    if (!value.is_number_unsigned())
        throw std::invalid_argument("Expected unsigned trace integer");
    return value.get<std::uint64_t>();
}

std::string label(const Json& value)
{
    const auto name = value.get<std::string>();
    if (name.empty() || name.size() > 128)
        throw std::invalid_argument("Invalid trace identifier");
    return name;
}

struct Access {
    std::string description;
    std::vector<std::string> locations;
    std::optional<MemoryObservation> memory;
};

Access access(const Json& row, bool write)
{
    Access a;
    if (row.contains("reg") == row.contains("memory"))
        throw std::invalid_argument("Expected either reg or memory");
    std::uint64_t size = 8;
    if (row.contains("reg")) {
        a.description = label(row.at("reg"));
        a.locations.push_back(a.description);
    } else {
        const auto address = number(row.at("memory"));
        size = number(row.at("size"));
        if (!size || size > 8 || address > UINT64_MAX - (size - 1))
            throw std::invalid_argument("Invalid trace memory access");
        a.description = std::format("[{} / {} B]", hex(address), size);
        a.memory = MemoryObservation{address, static_cast<unsigned>(size), write, {}};
        for (std::uint64_t i = 0; i < size; ++i)
            a.locations.push_back("[" + hex(address + i) + "]");
    }
    if (row.contains("value")) {
        const auto value = number(row.at("value"));
        if (size < 8 && value >= (1ULL << (8 * size)))
            throw std::invalid_argument("Value exceeds trace access width");
        a.description += "=" + hex(value);
        if (a.memory)
            a.memory->value = value;
    }
    return a;
}

struct Writer {
    EventId id;
    Certainty certainty;
};

struct State {
    std::map<std::string, Writer> writers;
    bool interrupted{};
    void invalidate()
    {
        writers.clear();
        interrupted = true;
    }
};

struct ThreadState {
    std::uint64_t last{};
    State registers;
};

void bindInstruction(Event& event, const Json& row, Address runtimeEntry, const Function& f,
          const std::map<Address, const Instruction*>& index)
{
    event.mapping = "unmapped";
    const bool ahead = event.pc >= runtimeEntry;
    const auto delta = ahead ? event.pc - runtimeEntry : runtimeEntry - event.pc;
    if (delta > (ahead ? UINT64_MAX - f.entry : f.entry))
        return;
    const auto va = ahead ? f.entry + delta : f.entry - delta;
    const auto it = index.find(va);
    if (it == index.end())
        return;
    if (row.contains("bytes")) {
        const auto& bytes = row.at("bytes");
        const auto& original = it->second->bytes;
        if (!bytes.is_array() || bytes.empty() || bytes.size() > 15)
            throw std::invalid_argument("Invalid trace instruction bytes");
        if (original.size() != bytes.size()
            || !std::equal(original.begin(), original.end(), bytes.begin(),
                [](auto b, const Json& value) { return b == number(value); })) {
            event.mapping = "code mismatch";
            return;
        }
        event.mapping = "bytes match";
    } else
        event.mapping = "address only";
    event.instruction = va;
}

void dataflow(Event& event, const Json& row, State& registers, State& memory)
{
    event.complete = row.contains("reads") && row.contains("writes") && row.value("complete", true);
    if (!event.complete || event.missingBefore) {
        registers.invalidate();
        // A missed write could alias any subsequent read on another thread.
        memory.invalidate();
    }
    if (!event.complete)
        return;
    const auto& reads = row.at("reads");
    const auto& writes = row.at("writes");
    if (!reads.is_array() || !writes.is_array() || reads.size() > 32 || writes.size() > 32)
        throw std::invalid_argument("Invalid trace access list");

    // Reads precede all writes in the record. Conservatively treat each
    // output as depending on all inputs and carry uncertainty downstream.
    Certainty effect = Certainty::observed;
    for (const auto& read : reads) {
        const auto a = access(read, false);
        if (a.memory)
            event.memory.push_back(*a.memory);
        event.reads.push_back(a.description);
        const auto& state = a.memory ? memory : registers;
        for (const auto& key : a.locations) {
            const auto it = state.writers.find(key);
            if (it == state.writers.end()) {
                event.dependencies.push_back({key, {}, state.interrupted
                    ? Certainty::missing : Certainty::initialUnknown});
            } else {
                event.dependencies.push_back({key, it->second.id, it->second.certainty});
            }
            effect = std::max(effect, event.dependencies.back().certainty);
        }
    }
    for (const auto& write : writes) {
        const auto a = access(write, true);
        if (a.memory)
            event.memory.push_back(*a.memory);
        event.writes.push_back(a.description);
        auto& state = a.memory ? memory : registers;
        for (const auto& key : a.locations)
            state.writers[key] = {event.id, effect};
    }
}
} // namespace

Trace parseTrace(std::string_view text, const Function& input)
{
    const auto json = Json::parse(text);
    const auto& rows = json.at("events");
    if (json.at("traceVersion") != 1 || !rows.is_array() || rows.empty() || rows.size() > 50000)
        throw std::invalid_argument("Expected Trace v1 with 1..50000 events");
    if (number(json.at("staticEntry")) != input.entry)
        throw std::invalid_argument("Trace entry differs from current function");
    const auto runtimeEntry = number(json.at("runtimeEntry"));
    Trace trace;
    trace.entry = input.entry;
    trace.run = label(json.at("run"));
    trace.module = label(json.at("module"));
    trace.version = label(json.at("codeVersion"));
    std::map<Address, const Instruction*> index;
    for (const auto& [_, block] : input.blocks)
        for (const auto& inst : block)
            index.emplace(inst.address, &inst);
    std::map<std::uint32_t, ThreadState> threads;
    State memory;
    for (const auto& row : rows) {
        Event event;
        const auto tid = number(row.at("thread"));
        if (tid > UINT32_MAX)
            throw std::invalid_argument("Invalid thread identifier");
        event.id = {static_cast<std::uint32_t>(tid), number(row.at("seq"))};
        event.pc = number(row.at("pc"));
        if (row.contains("sp")) {
            event.sp = number(row.at("sp"));
            if (input.arch == Architecture::x86 && *event.sp > UINT32_MAX)
                throw std::invalid_argument("SP exceeds x86 address width");
        }
        auto& thread = threads[event.id.thread];
        if (event.id.sequence <= thread.last)
            throw std::invalid_argument("Thread sequences must start at 1 or later and strictly increase");
        event.missingBefore = event.id.sequence - thread.last - 1;
        thread.last = event.id.sequence;
        bindInstruction(event, row, runtimeEntry, input, index);
        dataflow(event, row, thread.registers, memory);
        trace.positions.emplace(event.id, trace.events.size());
        trace.events.push_back(std::move(event));
    }
    return trace;
}

std::optional<std::size_t> Trace::find(EventId id) const
{
    if (auto it = positions.find(id); it != positions.end())
        return it->second;
    return {};
}

std::string describe(const EventId& id)
{
    return std::format("T{} #{}", id.thread, id.sequence);
}

std::string describe(const Dependency& dependency)
{
    auto text = dependency.location + " ← " + (dependency.writer ? describe(*dependency.writer) : "?");
    if (dependency.certainty == Certainty::missing)
        text += " [gap]";
    else if (dependency.certainty == Certainty::initialUnknown)
        text += " [initial?]";
    return text;
}
} // namespace refract
