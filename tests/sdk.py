"""Exercise the same immutable history and validation as the desktop app."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, sys.argv.pop(1))
import refract as rf


class SdkTests(unittest.TestCase):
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
