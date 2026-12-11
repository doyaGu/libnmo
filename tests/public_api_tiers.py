"""Check the public header tree (source or installed) and its family tiers."""

import re
import sys
from pathlib import Path

KIND = re.compile(r"^#define\s+(\w+_PUBLIC_HEADER_KIND)\s+NMO_PUBLIC_HEADER_KIND_(\w+)", re.M)
TIER = re.compile(r"^#define\s+(\w+_API_TIER)\s+NMO_API_TIER_(\w+)", re.M)
TIERS = {"ADVANCED_C", "STABLE_CONSUMER", "PUBLIC_PROTOCOL"}


def audit(root: Path) -> list[str]:
    errors = []
    owners = {}
    for path in sorted(root.rglob("*.h")):
        name = path.relative_to(root).as_posix()
        if name.startswith("lua/") and not path.name.startswith("nmo_"):
            continue  # Installed upstream Lua headers.
        text = path.read_text(encoding="utf-8")
        kinds, tiers = KIND.findall(text), TIER.findall(text)
        if len(kinds) != 1:
            errors.append(f"{name}: expected exactly one public header kind")
            continue
        macro, kind = kinds[0]
        values = {tier for _, tier in tiers}
        if kind not in {"EXCLUDED", "SINGLE_TIER", "MIXED_TIER"} or values - TIERS:
            errors.append(f"{name}: unknown kind or family tier")
        if kind == "SINGLE_TIER" and len(values) != 1:
            errors.append(f"{name}: expected one distinct tier")
        if kind == "MIXED_TIER" and "_UMBRELLA_" not in macro and len(values) < 2:
            errors.append(f"{name}: expected multiple family tiers")
        for key, _ in kinds + tiers:
            if key in owners:
                errors.append(f"{name}: {key} also defined in {owners[key]}")
            owners[key] = name
    if not owners:
        errors.append(f"{root}: no public headers found")
    return errors


if __name__ == "__main__":
    problems = audit(Path(sys.argv[1]))
    if problems:
        sys.exit("\n".join(problems))
