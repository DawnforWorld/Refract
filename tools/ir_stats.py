"""Report observed IR coverage of a local PE without executing it."""
from argparse import ArgumentParser
from collections import Counter
import json
from pathlib import Path

import refract as rf


def measure(path):
    workspace = rf.Workspace.open(path.read_bytes(), path.name)
    module = workspace.module
    progress = module.scan(256)
    while progress.pending and not progress.limited:
        progress = module.scan(256)
    operations, unknown = Counter(), Counter()
    seen = set()
    skipped = 0
    for address in module.functions:
        try:
            function = module.open(address)
        except (ValueError, RuntimeError):
            skipped += 1
            continue
        for block in function.blocks.values():
            for inst in block:
                if inst.address in seen:
                    continue
                seen.add(inst.address)
                operations[inst.op.name] += 1
                if inst.op == rf.Operation.unknown:
                    unknown[inst.assembly.partition(" ")[0]] += 1
    return dict(file=path.name, scanned=progress.scanned, failed=progress.failed,
                truncated=progress.truncated, pending=progress.pending, limited=progress.limited,
                skipped=skipped, addresses=len(seen), operations=dict(operations.most_common()),
                unknown_mnemonics=dict(unknown.most_common()))


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("files", type=Path, nargs="+")
    args = parser.parse_args()
    print(json.dumps([measure(path) for path in args.files], ensure_ascii=False, indent=2))
