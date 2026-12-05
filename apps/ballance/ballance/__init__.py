"""Checkpoint and simulation-pool harness for libnmo's Ballance engine tests.

This is the slice of the Ballance toolchain that libnmo's checkpoint
validation runs; the map toolchain, editor and autoplay solver live in
BallanceToolkit. Layers, lower never depending on higher:

- specs (`ballance/specs/*.json`): retail game rules, measured IVP physics
  calibration and script rules;
- core: types, spec registries, the nmo CLI wrapper and in-process bridge,
  behavior scripts and project identity;
- game: retail facts (`measures`, `resources`, `death_zone_timing`);
- runtime: harness level writing, control sessions and run input;
- autoplay: the control-pool connection, simulator and steering points;
- verify: checkpoint verification, node benchmarks and pool checks.
"""
