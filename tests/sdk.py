"""Exercise the same immutable history and validation as the desktop app."""

import json
import random
import sys
import unittest
from pathlib import Path

binary_dir = Path(sys.argv.pop(1))
sys.path.insert(0, str(binary_dir))
import refract as rf


class SdkTests(unittest.TestCase):
    def test_simulate(self):
        w = rf.Workspace.open((binary_dir / "module_fixture.dll").read_bytes())
        caller = next(a for a, s in w.module.functions.items() if s.name == "shipping_cost")
        w.navigate(caller)
        inputs = {"rcx": 7, "rdx": 4, "rsp": 0x100000, "rdi": 0}
        self.assertEqual(w.simulate(inputs).stop, "call")
        run = w.simulate(inputs, follow_calls=True)
        self.assertEqual(run.stop, "return")
        self.assertEqual(run.registers["rax"], 226)
        self.assertEqual(run.registers["rsp"], inputs["rsp"])
        self.assertEqual(max(step.depth for step in run.steps), 1)
        self.assertEqual(w.location[0], caller)
        rng = random.Random(1001)
        for x in [0, 1, 7, 0x7fffffff, 0x80000000, 0xffffffff] + [rng.randrange(1 << 32) for _ in range(250)]:
            result = w.simulate(dict(inputs, rcx=x, rdi=0x99), follow_calls=True)
            self.assertEqual(result.stop, "return")
            self.assertEqual(result.registers["rax"], (13 * x + 135) & 0xffffffff)
            self.assertEqual(result.registers["rsp"], inputs["rsp"])
            self.assertEqual(result.registers["rdi"], 0x99)
        target = next(ref.target for ref in w.module.outgoing(caller) if ref.kind == "call")
        w.navigate(target)
        f = w.session.current.function
        for a, b in [(0, 0), (7, 4), (0xffffffff, 20)]:
            run = rf.simulate(f, {"rcx": a, "rdx": b, "rsp": 1024, "rdi": 0})
            self.assertEqual(run.stop, "return")
            self.assertEqual(run.registers["rax"], (13 * a + 7 * b + 100) & 0xffffffff)
            self.assertIsNone(run.steps[-1].next)
        self.assertEqual(rf.simulate(f, {"rcx": 7, "rdx": 4, "rsp": 1024}, limit=1).stop, "step limit")

    def test_stack_observations(self):
        data = bytearray(rf.example_pe(rf.Architecture.x86))
        data[0x200:0x203] = b"\x53\x58\xc3"
        w = rf.Workspace.open(bytes(data))
        f = w.session.current.function
        load = {"memory": 996, "size": 4, "value": 99}
        push = dict(thread=1, seq=1, pc=2000, sp=1000, reads=[], writes=[load], bytes=[0x53])
        pop = dict(thread=1, seq=2, pc=2001, sp=996, reads=[load], writes=[])
        events = [push, pop, dict(pop, seq=3, bytes=[0x53]),
                  dict(pop, seq=4, sp=1000), dict(pop, seq=5, complete=False),
                  dict(pop, seq=6, reads=[dict(load, size=2)]),
                  dict(pop, seq=7, reads=[], writes=[load]),
                  dict(pop, seq=9, reads=[{"memory": 996, "size": 4}])]
        source = dict(traceVersion=1, run="test", module="example", codeVersion="1",
                      staticEntry=f.entry, runtimeEntry=2000, events=events)
        trace = rf.parse_trace(json.dumps(source), f)
        self.assertEqual(trace.events[0].sp, 1000)
        self.assertTrue(trace.events[0].memory[0].write)
        report = w.stack()
        report.attach_trace(trace)
        report.attach_trace(trace)
        store, read, _ = report.events
        self.assertEqual(store.value, "ebx")
        self.assertTrue(store.observations[0].bytes_match)
        self.assertEqual([o.id.sequence for o in read.observations], [2, 9])
        self.assertFalse(read.observations[0].bytes_match)
        self.assertEqual(read.observations[0].value, 99)
        self.assertIsNone(read.observations[1].value)
        self.assertTrue(read.observations[1].gap)
        events[0]["sp"] = 1 << 32
        with self.assertRaises(ValueError):
            rf.parse_trace(json.dumps(source), f)

    def test_stack(self):
        w = rf.Workspace.open((binary_dir / "module_fixture.dll").read_bytes())
        entry = next(a for a, s in w.module.functions.items() if s.name == "shipping_cost")
        w.navigate(entry)
        self.assertFalse(any(e.kind == "argument" for e in w.stack().events))
        report = w.stack(windows_abi=True)
        self.assertEqual(report.diagnostics, [])
        arg = next(e for e in report.events if e.kind == "argument" and e.role == "rdx")
        self.assertEqual(arg.value, "0x4")
        self.assertEqual(arg.producer.function, entry)
        self.assertLess(arg.producer.instruction, arg.site.instruction)

    def test_fields(self):
        data = bytearray(rf.example_pe(rf.Architecture.x64))
        data[0x200:0x207] = bytes.fromhex("8b410483f801c3")
        w = rf.Workspace.open(bytes(data))
        m = w.module
        self.assertEqual(m.field_accesses(w.session.current), [])
        layout = json.loads(m.layout_template())
        layout["source"] = "Inventory"
        layout["types"] = {"Item": [{"offset": 4, "name": "quantity", "bits": 32, "type": "unsigned"}]}
        layout["bindings"] = [{"id": "item", "structure": "Item", "input": "rcx", "functionRva": 4096}]
        m.set_layout(json.dumps(layout))
        field, = m.field_accesses(w.session.current)
        self.assertEqual(field.field, "quantity")
        self.assertEqual(field.consumers, [field.instruction + 3])
        self.assertEqual(json.loads(m.layout), layout)
        m.clear_layout()
        self.assertEqual(m.field_accesses(w.session.current), [])

    def test_signatures(self):
        reference = rf.Workspace.open((binary_dir / "sample_catalog.dll").read_bytes())
        source = reference.module
        entry = next(va for va, s in source.functions.items() if s.name == "weighted_total")
        symbol = rf.LibrarySymbol("weighted_total", "unsigned weighted_total(unsigned, unsigned)",
                                  "SampleMath", "1")
        source.add_signature(entry, symbol, "msvc")
        target = rf.Workspace.open((binary_dir / "module_fixture.dll").read_bytes())
        m = target.module
        m.scan(1000)
        m.import_signatures(source.export_signatures())
        matches = [va for va in m.functions if m.uses_signature(va)]
        self.assertEqual(len(matches), 1)
        self.assertEqual(m.candidates(matches[0])[0].prototype, symbol.prototype)
        self.assertEqual(m.name(matches[0]), "weighted_total")
        m.clear_signatures()
        self.assertTrue(m.name(matches[0]).startswith("sub_"))

    def test_workspace(self):
        image = (binary_dir / "module_fixture.dll").read_bytes()
        w = rf.Workspace.open(image, "module_fixture.dll")
        m = w.module
        status = m.scan(1000)
        self.assertFalse(status.limited)
        names = {s.name: va for va, s in m.functions.items()}
        caller, callee = names["check_result"], names["local_helper"]
        w.navigate(caller)
        call = next(ref for ref in m.incoming(callee) if ref.function == caller)
        w.focus(call.source)
        self.assertEqual(call.kind, "call")
        m.rename(callee, "辅助函数")
        m.bookmark(call.source, True)
        m.comment(call.source, "test")
        w.navigate(callee)
        plan = rf.native_profile()
        w.session.begin(0, plan, True)
        w.session.finish()
        self.assertTrue(w.back())
        self.assertEqual(w.location, (caller, call.source))
        restored = rf.Workspace.load(w.save())
        self.assertEqual(restored.location, w.location)
        self.assertEqual(restored.module.name(callee), "辅助函数")
        restored.navigate(callee)
        self.assertEqual(restored.session.cursor, 1 + len(plan.steps))
        self.assertTrue(restored.module.image.is_code(caller))
        self.assertIn(call.source, restored.module.bookmarks)
        self.assertEqual(restored.module.comments[call.source], "test")

    def test_trace(self):
        path = Path(__file__).parent / "data" / "diamond.trace.json"
        f = rf.decode(rf.example_pe(rf.Architecture.x86))
        trace = rf.parse_trace(path.read_text(encoding="utf-8"), f)
        self.assertIsNone(trace.find(7, 4))
        event = trace.events[trace.find(7, 5)]
        self.assertEqual(event.missing_before, 1)
        self.assertEqual(event.dependencies[0].certainty, rf.Certainty.missing)
        self.assertEqual(event.instruction, f.entry + 16)

    def test_pe_and_edges(self):
        pe = rf.example_pe(rf.Architecture.x64)
        f = rf.decode(pe)
        s = rf.Session(f, "菱形")
        a = f.entry
        self.assertEqual(f.blocks[a][-1].op, rf.Operation.branch)
        self.assertEqual(f.blocks[a][-1].condition, rf.Condition.je)
        self.assertEqual(f.blocks[a][-1].exits[0].kind, rf.EdgeKind.taken)
        phi = [d for d in s.current.analysis.definitions if d["inputs"]]
        self.assertEqual(len(phi), 1)
        self.assertEqual({p["predecessor"] for p in phi[0]["inputs"]}, {a + 4, a + 11})
        self.assertEqual(s.edit_target(0, a, rf.EdgeKind.taken, a + 11, a + 4), 1)
        self.assertNotIn(a + 11, s.current.analysis.reachable)
        self.assertEqual(s.current.analysis.idom[a + 16], a + 4)
        self.assertEqual(s.at(0).analysis.idom[a + 16], a)
        with self.assertRaises(ValueError):
            s.edit_target(1, a, rf.EdgeKind.taken, a + 4, a + 2)
        self.assertEqual(len(s), 2)
        s.select(0)
        self.assertEqual(s.replay(0, 1), 2)
        self.assertEqual(s.current.analysis.idom[a + 16], a + 4)
        self.assertEqual(rf.Session.load(s.save()).save(), s.save())

    def test_plugins(self):
        registry = rf.Registry.builtins()

        def describe(function):
            return f"blocks={len(function.blocks)}"

        def increment(function):
            tmp = rf.Session(function)
            tmp.edit_constant(0, 0, 0, 10, 11)
            return tmp.current.function, "increase seed"

        registry.register_pass("demo.count", "local", "1", True, describe)
        registry.register_pass("demo.increment", "local", "1", False, increment)
        s = rf.Session(rf.integer_example(), registry=registry)
        plans = rf.examples()
        self.assertEqual(registry.recommend(s.at(0).function, plans, True)[0], 0)
        for plan, expected in zip(plans, ["return 31", "return 11 + 20"]):
            plan.dependencies = {**plan.dependencies, "local": "1"}
            plan.steps = [rf.Step("count", "demo.count"), rf.Step("edit", "demo.increment")] + plan.steps
            self.assertFalse(registry.missing(plan))
            s.begin(0, rf.Profile.from_json(plan.to_json()))
            self.assertTrue(s.step())
            self.assertIn("blocks=1", s.current.detail)
            s.finish()
            result = s.current.function
            self.assertEqual(result.blocks[0][-1].render(result.arch), expected)
        self.assertEqual(s.at(0).function.blocks[0][0].args[0].value, 10)
        offline = rf.Session.load(s.save())
        self.assertEqual(offline.save(), s.save())
        with self.assertRaisesRegex(ValueError, "local@1"):
            offline.begin(0, plans[0])

    def test_failed_pass(self):
        registry = rf.Registry.builtins()

        def fail(function):
            raise RuntimeError("test failure")

        registry.register_pass("demo.fail", "local", "1", True, fail)
        s = rf.Session(rf.integer_example(), registry=registry)
        plan = rf.examples()[0]
        plan.dependencies = {**plan.dependencies, "local": "1"}
        plan.steps = [rf.Step("fail", "demo.fail")]
        s.begin(0, plan)
        before = s.save()
        with self.assertRaisesRegex(RuntimeError, "test failure"):
            s.step()
        self.assertEqual(s.save(), before)

    def test_callback_cannot_change_its_input_session(self):
        registry = rf.Registry.builtins()
        registry.register_pass("demo.navigate", "local", "1", True, lambda f: s.select(0))
        s = rf.Session(rf.integer_example(), registry=registry)
        plan = rf.examples()[0]
        plan.dependencies = {**plan.dependencies, "local": "1"}
        plan.steps = [rf.Step("navigate", "demo.navigate")]
        s.begin(0, plan)
        with self.assertRaisesRegex(RuntimeError, "Cannot navigate"):
            s.step()
        self.assertEqual(s.cursor, 1)
        s.select(0)


if __name__ == "__main__":
    unittest.main()
