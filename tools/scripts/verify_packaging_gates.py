#!/usr/bin/env python3
"""Check the components of an installed libnmo package.

libnmo installs nothing of the engine or the block packs. Its package finds
edit, lua and project, reports the engine and the packs as absent while
nmo-engine and nmo-bb are not installed, and refuses unknown components.
"""

from __future__ import annotations

import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class GateError(Exception):
    pass


def step(title: str) -> None:
    print(f"==> {title}", flush=True)


def run(*cmd: str | Path, cwd: Path = ROOT, env: dict[str, str] | None = None,
        expect_fail: bool = False) -> subprocess.CompletedProcess[str]:
    text_cmd = [str(part) for part in cmd]
    print("+", " ".join(text_cmd), flush=True)
    proc = subprocess.run(text_cmd, cwd=cwd, env=env, text=True,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if proc.stdout:
        print(proc.stdout, end="" if proc.stdout.endswith("\n") else "\n")
    if expect_fail:
        if proc.returncode == 0:
            raise GateError(f"command unexpectedly succeeded: {' '.join(text_cmd)}")
    elif proc.returncode != 0:
        raise GateError(f"command failed ({proc.returncode}): {' '.join(text_cmd)}")
    return proc


def clean_dir(path: Path) -> None:
    if path.exists():
        shutil.rmtree(path)
    path.mkdir(parents=True, exist_ok=True)


def split_cmake_args(cmake_args: list[str]) -> tuple[list[str], list[str]]:
    """Return (libnmo_args, external_consumer_args)."""
    consumer_args = [a for a in cmake_args if not a.startswith("-DNMO_")]
    return list(cmake_args), consumer_args


def run_components(work_dir: Path, prefix: Path | None, generator: str,
                           cmake_args: list[str]) -> None:
    step("Verify find_package(libnmo) components without the engine")
    p1_dir = work_dir / "p1"
    clean_dir(p1_dir)
    lib_args, consumer_args = split_cmake_args(cmake_args)

    if prefix is None:
        build_dir = p1_dir / "build"
        prefix = p1_dir / "install"
        run("cmake", "-S", ROOT, "-B", build_dir, "-G", generator,
            "-DCMAKE_BUILD_TYPE=Release",
            "-DNMO_BUILD_TESTS=OFF",
            "-DNMO_BUILD_EXAMPLES=OFF",
            f"-DCMAKE_INSTALL_PREFIX={prefix.as_posix()}",
            *lib_args)
        run("cmake", "--build", build_dir, "--config", "Release")
        run("cmake", "--install", build_dir, "--config", "Release")

    # Nothing of the engine component is installed
    engine_files = ["include/nmo_engine.h", "include/engine", "include/bb", "include/render",
                    "include/region", "include/run_host", "include/sim_pool"]
    residue = [name for name in engine_files if (prefix / name).exists()]
    for pattern in ("nmo-engine.pc", "nmo-bb.pc", "*nmo_engine.*", "*nmo_bb_*",
                    "*nmo_run_host.*", "*nmo_sim_pool.*"):
        residue += [path.relative_to(prefix).as_posix() for path in sorted(prefix.rglob(pattern))]
    if residue:
        raise GateError(f"libnmo installed engine files: {', '.join(residue)}")

    # 1. Valid core/edit/project components + OPTIONAL engine/bb_virtools + build & run
    ok_src = p1_dir / "consumer_ok_src"
    ok_bld = p1_dir / "consumer_ok_bld"
    ok_src.mkdir(parents=True, exist_ok=True)
    (ok_src / "CMakeLists.txt").write_text(
        """cmake_minimum_required(VERSION 3.15...3.31)
project(p1_ok_consumer LANGUAGES C)
find_package(libnmo 0.3 CONFIG REQUIRED
    COMPONENTS nmo edit lua project
    OPTIONAL_COMPONENTS engine bb_virtools)
if(NOT libnmo_edit_FOUND OR NOT libnmo_lua_FOUND OR NOT libnmo_project_FOUND)
    message(FATAL_ERROR "Expected core/edit/lua/project components to be FOUND")
endif()
if(libnmo_engine_FOUND OR TARGET nmo::engine)
    message(FATAL_ERROR "engine component unexpectedly FOUND without its package")
endif()
if(libnmo_bb_virtools_FOUND OR TARGET nmo::bb_virtools)
    message(FATAL_ERROR "bb_virtools component unexpectedly FOUND without its package")
endif()
add_executable(p1_ok main.c)
target_link_libraries(p1_ok PRIVATE nmo::project nmo::lua nmo::edit nmo::nmo)
set_target_properties(p1_ok PROPERTIES C_STANDARD 17 C_STANDARD_REQUIRED ON)
""",
        encoding="utf-8",
    )
    (ok_src / "main.c").write_text(
        """#include "nmo.h"
#include "nmo_edit.h"
#include "nmo_lua.h"
#include "nmo_project.h"
#include <stdio.h>
int main(void) {
    nmo_context_t *ctx = nmo_context_create(NULL);
    if (!ctx) return 1;
    nmo_lua_runtime_t *rt = nmo_lua_runtime_create();
    if (!rt) return 1;
    nmo_lua_runtime_destroy(rt);
    nmo_project_plan_t *plan = NULL;
    if (nmo_project_plan_create(&plan) != NMO_OK || !plan) return 1;
    nmo_project_plan_destroy(plan);
    nmo_context_release(ctx);
    printf("p1_ok %s\\n", nmo_version());
    return 0;
}
""",
        encoding="utf-8",
    )
    run("cmake", "-S", ok_src, "-B", ok_bld, "-G", generator,
        "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_PREFIX_PATH={prefix.as_posix()}",
        *consumer_args)
    run("cmake", "--build", ok_bld, "--config", "Release")
    exe_name = "p1_ok.exe" if os.name == "nt" else "p1_ok"
    exe = ok_bld / exe_name if (ok_bld / exe_name).is_file() else ok_bld / "Release" / exe_name
    run(exe)

    # 2. REQUIRED engine must fail without nmo-engine
    eng_fail_src = p1_dir / "consumer_req_engine_src"
    eng_fail_bld = p1_dir / "consumer_req_engine_bld"
    eng_fail_src.mkdir(parents=True, exist_ok=True)
    (eng_fail_src / "CMakeLists.txt").write_text(
        """cmake_minimum_required(VERSION 3.15...3.31)
project(p1_req_engine LANGUAGES C)
find_package(libnmo 0.3 CONFIG REQUIRED COMPONENTS engine)
""",
        encoding="utf-8",
    )
    run("cmake", "-S", eng_fail_src, "-B", eng_fail_bld, "-G", generator,
        f"-DCMAKE_PREFIX_PATH={prefix.as_posix()}", *consumer_args, expect_fail=True)

    # 3. REQUIRED unknown component must fail
    bad_src = p1_dir / "consumer_bad_comp_src"
    bad_bld = p1_dir / "consumer_bad_comp_bld"
    bad_src.mkdir(parents=True, exist_ok=True)
    (bad_src / "CMakeLists.txt").write_text(
        """cmake_minimum_required(VERSION 3.15...3.31)
project(p1_bad_comp LANGUAGES C)
find_package(libnmo 0.3 CONFIG REQUIRED COMPONENTS nonexistent_component)
""",
        encoding="utf-8",
    )
    run("cmake", "-S", bad_src, "-B", bad_bld, "-G", generator,
        f"-DCMAKE_PREFIX_PATH={prefix.as_posix()}", *consumer_args, expect_fail=True)

    # 4. Component-less find_package succeeds and leaves libnmo_engine_FOUND FALSE
    bare_src = p1_dir / "consumer_bare_src"
    bare_bld = p1_dir / "consumer_bare_bld"
    bare_src.mkdir(parents=True, exist_ok=True)
    (bare_src / "CMakeLists.txt").write_text(
        """cmake_minimum_required(VERSION 3.15...3.31)
project(p1_bare LANGUAGES C)
find_package(libnmo 0.3 CONFIG REQUIRED)
if(libnmo_engine_FOUND OR NOT libnmo_edit_FOUND OR NOT TARGET nmo::edit)
    message(FATAL_ERROR "Unexpected component flags for component-less find_package")
endif()
""",
        encoding="utf-8",
    )
    run("cmake", "-S", bare_src, "-B", bare_bld, "-G", generator,
        f"-DCMAKE_PREFIX_PATH={prefix.as_posix()}", *consumer_args)


def main(argv: list[str]) -> int:
    if "--" in argv:
        split = argv.index("--")
        argv, cmake_args = argv[:split], argv[split + 1:]
    else:
        cmake_args = []

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--prefix", type=Path, default=None,
                        help="Installed libnmo to check (default: build and install one)")
    parser.add_argument("--generator", default="Ninja")
    args = parser.parse_args(argv)

    work_dir = args.work_dir.resolve()
    work_dir.mkdir(parents=True, exist_ok=True)
    prefix = args.prefix.resolve() if args.prefix is not None else None

    try:
        run_components(work_dir, prefix, args.generator, cmake_args)
    except GateError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print("The package components are as expected.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
