#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <refract/session.hpp>
#include <refract/trace.hpp>
#include <refract/simulate.hpp>

namespace py = pybind11;
using namespace pybind11::literals;
using namespace refract;

namespace {
// Callbacks see detached values, never a reference to a work buffer or a
// published snapshot. A transform must return a new function and a diagnostic.
void registerPass(Registry& registry, const std::string& name, const std::string& capability,
                  const std::string& version, bool readOnly, py::function callback)
{
    if (name.empty() || capability.empty() || version.empty() || registry.passes.contains(name))
        throw std::invalid_argument("Invalid or duplicate pass");
    if (registry.installed.contains(capability) && registry.installed.at(capability) != version)
        throw std::invalid_argument("Capability version conflict");
    registry.installed[capability] = version;
    registry.passes.emplace(name, Pass{capability, readOnly,
        [callback = std::move(callback), readOnly](Function& work) {
            auto output = callback(py::cast(Function(work)));
            if (readOnly)
                return output.cast<std::string>();
            auto [next, message] = output.cast<std::pair<Function, std::string>>();
            work = std::move(next);
            return message;
        }});
}

py::list definitions(const Analysis& analysis)
{
    py::list rows;
    const auto& ssa = analysis.ssa;
    for (const auto& [def, refs] : ssa.uses) {
        py::list uses, inputs;
        for (const auto& ref : refs)
            uses.append(py::dict("address"_a=ref.address, "operand"_a=ref.operand, "phi"_a=ref.phi));
        if (const auto it = ssa.phis.find(def); it != ssa.phis.end())
            for (const auto& arg : it->second)
                inputs.append(py::dict("predecessor"_a=arg.predecessor, "edge"_a=arg.edge,
                                       "value"_a=describe(arg.value)));
        rows.append(py::dict("name"_a=describe(def), "variable"_a=def.variable,
            "address"_a=def.address, "uses"_a=uses, "inputs"_a=inputs));
    }
    return rows;
}
} // namespace

void bindWorkspace(py::module_&);

PYBIND11_MODULE(refract, m)
{
    m.doc() = "Refract function snapshots, data flow and analysis profiles";
    py::enum_<Architecture>(m, "Architecture")
        .value("x86", Architecture::x86).value("x64", Architecture::x64);
    py::enum_<EdgeKind>(m, "EdgeKind")
        .value("taken", EdgeKind::taken).value("fallthrough", EdgeKind::fallthrough)
        .value("jump", EdgeKind::jump).value("next", EdgeKind::next);
    py::class_<Edge>(m, "Edge")
        .def_readonly("kind", &Edge::kind).def_readonly("target", &Edge::target)
        .def_readonly("unresolved", &Edge::unresolved);
    py::class_<Operand>(m, "Operand")
        .def_readonly("name", &Operand::name).def_readonly("value", &Operand::value);
    py::class_<Memory>(m, "Memory")
        .def_readonly("segment", &Memory::segment).def_readonly("base", &Memory::base)
        .def_readonly("index", &Memory::index).def_readonly("scale", &Memory::scale)
        .def_readonly("displacement", &Memory::displacement).def_readonly("address_bits", &Memory::addressBits);
    py::enum_<Condition>(m, "Condition")
        .value("none", Condition::none)
        .value("jo", Condition::jo)
        .value("jno", Condition::jno)
        .value("jb", Condition::jb)
        .value("jae", Condition::jae)
        .value("je", Condition::je)
        .value("jne", Condition::jne)
        .value("jbe", Condition::jbe)
        .value("ja", Condition::ja)
        .value("js", Condition::js)
        .value("jns", Condition::jns)
        .value("jp", Condition::jp)
        .value("jnp", Condition::jnp)
        .value("jl", Condition::jl)
        .value("jge", Condition::jge)
        .value("jle", Condition::jle)
        .value("jg", Condition::jg);
    py::enum_<Operation>(m, "Operation")
        .value("unknown", Operation::unknown).value("assign", Operation::assign)
        .value("add", Operation::add).value("sub", Operation::sub)
        .value("bit_and", Operation::bitAnd).value("bit_or", Operation::bitOr)
        .value("bit_xor", Operation::bitXor).value("branch", Operation::branch)
        .value("ret", Operation::ret).value("nop", Operation::nop).value("loop", Operation::loop)
        .value("load", Operation::load).value("store", Operation::store).value("lea", Operation::lea)
        .value("push", Operation::push).value("pop", Operation::pop).value("call", Operation::call)
        .value("compare", Operation::compare).value("test", Operation::test)
        .value("zero_extend", Operation::zeroExtend).value("sign_extend", Operation::signExtend)
        .value("push_flags", Operation::pushFlags).value("pop_flags", Operation::popFlags)
        .value("leave", Operation::leave).value("bit_not", Operation::bitNot)
        .value("shl", Operation::shl).value("shr", Operation::shr).value("sar", Operation::sar)
        .value("multiply", Operation::multiply);
    py::class_<Instruction>(m, "Instruction")
        .def_readonly("op", &Instruction::op)
        .def_readonly("condition", &Instruction::condition)
        .def_readonly("address", &Instruction::address).def_readonly("assembly", &Instruction::assembly)
        .def_readonly("bytes", &Instruction::bytes).def_readonly("args", &Instruction::args)
        .def_readonly("destination", &Instruction::destination).def_readonly("exits", &Instruction::exits)
        .def_readonly("writes_flags", &Instruction::writesFlags)
        .def_readonly("reads_flags", &Instruction::readsFlags)
        .def_readonly("width", &Instruction::width).def_readonly("memory", &Instruction::memory)
        .def_readonly("source_width", &Instruction::sourceWidth).def_readonly("memory_rhs", &Instruction::memoryRhs)
        .def("render", &render);
    py::class_<Function>(m, "Function")
        .def_readonly("arch", &Function::arch).def_readonly("entry", &Function::entry)
        .def_readonly("blocks", &Function::blocks);
    py::class_<Analysis>(m, "Analysis")
        .def_readonly("reachable", &Analysis::reachable).def_readonly("idom", &Analysis::idom)
        .def_property_readonly("definitions", &definitions);
    py::class_<Step>(m, "Step")
        .def(py::init<std::string, std::string, bool>(), "id"_a, "name"_a, "enabled"_a=true)
        .def_readwrite("id", &Step::id).def_readwrite("name", &Step::pass)
        .def_readwrite("enabled", &Step::enabled);
    py::class_<Profile>(m, "Profile")
        .def_readwrite("id", &Profile::id).def_readwrite("version", &Profile::version)
        .def_readwrite("dependencies", &Profile::dependencies)
        .def_readwrite("rule", &Profile::rule).def_readwrite("steps", &Profile::steps)
        .def("to_json", &exportProfile)
        .def_static("from_json", &importProfile);
    py::class_<Registry>(m, "Registry")
        .def_static("builtins", &Registry::builtins)
        .def("register_pass", &registerPass, "name"_a, "capability"_a, "version"_a,
             "read_only"_a, "callback"_a)
        .def("missing", &Registry::missing)
        .def("recommend", [](const Registry& r, const Function& f, const std::vector<Profile>& plans, bool run) {
            auto result = r.recommend(f, plans, run);
            py::list rows;
            for (auto& e : result.evidence)
                rows.append(py::make_tuple(e.matches, e.reason));
            return py::make_tuple(result.run, rows);
        }, "input"_a, "profiles"_a, "auto_run"_a=false);
    py::class_<Snapshot>(m, "Snapshot")
        .def_readonly("parent", &Snapshot::parent).def_readonly("plan", &Snapshot::plan)
        .def_readonly("next", &Snapshot::next).def_readonly("action", &Snapshot::action)
        .def_readonly("detail", &Snapshot::detail).def_readonly("changed", &Snapshot::changed)
        .def_readonly("cached", &Snapshot::cached).def_readonly("elapsed_us", &Snapshot::elapsedUs)
        .def_property_readonly("function", [](const Snapshot& s) { return *s.function; })
        .def_property_readonly("analysis", [](const Snapshot& s) { return *s.analysis; });
    py::class_<Session>(m, "Session")
        .def(py::init<Function, std::string, Registry>(), "input"_a, "name"_a="",
             "registry"_a=Registry::builtins())
        .def("at", &Session::at, py::return_value_policy::copy)
        .def_property_readonly("current", &Session::current, py::return_value_policy::copy)
        .def_property_readonly("cursor", &Session::cursor)
        .def_property_readonly("name", &Session::name)
        .def("__len__", &Session::size)
        .def("select", &Session::select)
        .def("replay", &Session::replay, "base"_a, "source"_a)
        .def("begin", &Session::begin, "source"_a, "profile"_a, "automatic"_a=false)
        .def("step", &Session::step, "use_cache"_a=true)
        .def("finish", &Session::finish, "use_cache"_a=true)
        .def("edit_constant", [](Session& s, SnapshotId id, Address addr, std::size_t index,
                                 std::uint64_t before, std::uint64_t after) {
            return s.edit(id, ConstantEdit{addr, index, before, after});
        }, "base"_a, "address"_a, "index"_a, "before"_a, "after"_a)
        .def("edit_target", [](Session& s, SnapshotId id, Address block, EdgeKind kind,
                               Address before, Address after) {
            return s.edit(id, TargetEdit{block, kind, before, after});
        }, "base"_a, "block"_a, "kind"_a, "before"_a, "after"_a)
        .def("save", &Session::save)
        .def_static("load", &Session::load, "text"_a, "registry"_a=Registry::builtins());
    m.def("integer_example", &integerExample);
    m.def("examples", &examples);
    m.def("native_profile", &nativeProfile);
    m.def("example_pe", [](Architecture arch) {
        const auto bytes = examplePe(arch);
        return py::bytes(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    });
    m.def("decode", [](const py::bytes& input, std::optional<std::uint32_t> rva) {
        const auto data = input.cast<std::string_view>();
        return decode({reinterpret_cast<const std::uint8_t*>(data.data()), data.size()}, rva);
    }, "input"_a, "rva"_a=py::none());
    m.def("analyze", &analyze);
    py::class_<EventId>(m, "EventId")
        .def_readonly("thread", &EventId::thread).def_readonly("sequence", &EventId::sequence);
    py::enum_<Certainty>(m, "Certainty")
        .value("observed", Certainty::observed).value("initial_unknown", Certainty::initialUnknown)
        .value("missing", Certainty::missing);
    py::class_<Dependency>(m, "Dependency")
        .def_readonly("location", &Dependency::location).def_readonly("writer", &Dependency::writer)
        .def_readonly("certainty", &Dependency::certainty);
    py::class_<MemoryObservation>(m, "MemoryObservation")
        .def_readonly("address", &MemoryObservation::address)
        .def_readonly("size", &MemoryObservation::size)
        .def_readonly("write", &MemoryObservation::write)
        .def_readonly("value", &MemoryObservation::value);
    py::class_<Event>(m, "Event")
        .def_readonly("sp", &Event::sp).def_readonly("memory", &Event::memory)
        .def_readonly("id", &Event::id).def_readonly("pc", &Event::pc)
        .def_readonly("instruction", &Event::instruction).def_readonly("mapping", &Event::mapping)
        .def_readonly("complete", &Event::complete).def_readonly("missing_before", &Event::missingBefore)
        .def_readonly("reads", &Event::reads).def_readonly("writes", &Event::writes)
        .def_readonly("dependencies", &Event::dependencies);
    py::class_<Trace>(m, "Trace")
        .def_readonly("entry", &Trace::entry)
        .def_readonly("run", &Trace::run).def_readonly("module", &Trace::module)
        .def_readonly("version", &Trace::version).def_readonly("events", &Trace::events)
        .def("find", [](const Trace& t, std::uint32_t tid, std::uint64_t seq) {
            return t.find({tid, seq});
        });
    m.def("parse_trace", &parseTrace);
    py::class_<SimAccess>(m, "SimAccess")
        .def_readonly("name", &SimAccess::name).def_readonly("address", &SimAccess::address)
        .def_readonly("bits", &SimAccess::bits).def_readonly("value", &SimAccess::value);
    py::class_<SimStep>(m, "SimStep")
        .def_readonly("function", &SimStep::function).def_readonly("depth", &SimStep::depth)
        .def_readonly("instruction", &SimStep::instruction)
        .def_readonly("reads", &SimStep::reads).def_readonly("writes", &SimStep::writes)
        .def_readonly("next", &SimStep::next).def_readonly("flags", &SimStep::flags);
    py::class_<Simulation>(m, "Simulation")
        .def_readonly("function", &Simulation::function).def_readonly("listing", &Simulation::listing)
        .def_readonly("registers", &Simulation::registers).def_readonly("memory", &Simulation::memory)
        .def_readonly("steps", &Simulation::steps).def_readonly("stop", &Simulation::stop)
        .def_readonly("pc", &Simulation::pc);
    m.def("simulate", &simulate, py::arg("function"), py::arg("registers")=py::dict(),
          py::arg("memory")=py::dict(), py::arg("limit")=1024);
    bindWorkspace(m);
}
