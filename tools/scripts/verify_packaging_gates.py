#!/usr/bin/env python3
"""Verify CMake packaging, CK2 bridge relocation, and parent embedding gates."""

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


def run_p1_engine_disabled(work_dir: Path, prefix: Path | None, generator: str,
                           cmake_args: list[str]) -> None:
    step("P1: Verify NMO_BUILD_ENGINE=OFF find_package(libnmo) component behavior")
    p1_dir = work_dir / "p1"
    clean_dir(p1_dir)
    lib_args, consumer_args = split_cmake_args(cmake_args)

    if prefix is None:
        build_dir = p1_dir / "build"
        prefix = p1_dir / "install"
        run("cmake", "-S", ROOT, "-B", build_dir, "-G", generator,
            "-DCMAKE_BUILD_TYPE=Release",
            "-DNMO_BUILD_ENGINE=OFF",
            "-DNMO_BUILD_TESTS=OFF",
            "-DNMO_BUILD_TOOLS=OFF",
            "-DNMO_BUILD_EXAMPLES=OFF",
            "-DNMO_USE_ISOCLINE=OFF",
            "-DNMO_VIEWER=OFF",
            "-DNMO_PLAYER=OFF",
            f"-DCMAKE_INSTALL_PREFIX={prefix.as_posix()}",
            *lib_args)
        run("cmake", "--build", build_dir, "--config", "Release")
        run("cmake", "--install", build_dir, "--config", "Release")

    # Nothing of the engine component is installed
    engine_files = ["include/nmo_engine.h", "include/engine", "include/bb", "include/render",
                    "include/region"]
    residue = [name for name in engine_files if (prefix / name).exists()]
    for pattern in ("libnmo-engine.pc", "libnmo-bb.pc", "*nmo_engine.*", "*nmo_bb_*"):
        residue += [path.relative_to(prefix).as_posix() for path in sorted(prefix.rglob(pattern))]
    if residue:
        raise GateError(f"NMO_BUILD_ENGINE=OFF installed engine files: {', '.join(residue)}")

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
    message(FATAL_ERROR "engine component unexpectedly FOUND when NMO_BUILD_ENGINE=OFF")
endif()
if(libnmo_bb_virtools_FOUND OR TARGET nmo::bb_virtools)
    message(FATAL_ERROR "bb_virtools component unexpectedly FOUND when NMO_BUILD_ENGINE=OFF")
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

    # 2. REQUIRED engine must fail when NMO_BUILD_ENGINE=OFF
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


def write_synthetic_ck2_sdk(sdk_src: Path, sdk_lib_bld: Path, generator: str,
                            consumer_args: list[str], marker: int) -> None:
    vx_inc = sdk_src / "Source" / "VxMath" / "include"
    ck_inc = sdk_src / "Source" / "CK2" / "include"
    vx_inc.mkdir(parents=True, exist_ok=True)
    ck_inc.mkdir(parents=True, exist_ok=True)

    (vx_inc / "VxMath.h").write_text(
        """#ifndef SYNTH_VXMATH_H
#define SYNTH_VXMATH_H
int VxSynthPing(void);
#endif
""",
        encoding="utf-8",
    )
    (ck_inc / "CKAll.h").write_text(
        """#ifndef SYNTH_CKALL_H
#define SYNTH_CKALL_H
#include "VxMath.h"

typedef int CKERROR;
typedef unsigned int CK_ID;

#define CK_OK 0
#define CKERR_OUTOFMEMORY -1
#define CKERR_ALREADYPRESENT -2
#define CKERR_INVALIDPLUGIN -3

#define CKCID_LEVEL 1
#define CKCID_BEHAVIOR 2
#define CKCID_DATAARRAY 3

#define CKARRAYTYPE_INT 1
#define CKARRAYTYPE_FLOAT 2

struct CKObject {
    CK_ID GetID() const { return 1u; }
};

struct CKLevel : CKObject {};

struct CKDataArray : CKObject {
    int GetRowCount() const { return 1; }
    int GetColumnCount() const { return 1; }
    int GetColumnType(int col) const { (void)col; return CKARRAYTYPE_INT; }
    bool SetElementValue(int r, int c, void *val) { (void)r; (void)c; (void)val; return true; }
    bool GetElementValue(int r, int c, void *val) {
        (void)r; (void)c;
        if (val) *static_cast<int *>(val) = 42;
        return true;
    }
};

struct CKObjectArray {
    void Reset() {}
    bool EndOfList() const { return true; }
    void Next() {}
    CKObject *GetData(struct CKContext *) { return nullptr; }
};

struct BehaviorBlockData {
    void (*m_Function)();
    void (*m_Callback)();
};

struct CKBehavior : CKObject {
    void SetFunction(void *fn) { (void)fn; }
    void SetCallbackFunction(void *cb) { (void)cb; }
protected:
    const BehaviorBlockData *m_BlockData = nullptr;
};

struct CKContext {
    CKObject *CreateObject(int cid);
    void SetCurrentLevel(CKLevel *lvl);
    CKLevel *GetCurrentLevel();
    CKERROR Reset();
    CKERROR Play();
    CKERROR Process();
    int GetObjectsCountByClassID(int cid);
    const CK_ID *GetObjectsListByClassID(int cid);
    CKObject *GetObject(CK_ID id);
    CKObject *GetObjectByNameAndParentClass(char *name, int cid, CKObject *after);
};

struct CKFile {
    explicit CKFile(CKContext *ctx) { (void)ctx; }
    CKERROR Load(char *path, CKObjectArray *objs) { (void)path; (void)objs; return CK_OK; }
};

struct CKPluginDll {
    void *m_DllInstance = nullptr;
    int m_Static = 0;
    void *GetFunctionPtr(char *name) { (void)name; return nullptr; }
};

struct CKPluginManager {
    int RegisterPlugin(char *path);
    int GetCategoryCount();
    CKPluginDll *GetPluginDllInfo(char *path, int *idx);
    CKERROR UnLoadPluginDll(int idx);
};

CKERROR CKStartUp();
CKERROR CKCreateContext(CKContext **ctx, void *win, int a, int b);
CKERROR CKCloseContext(CKContext *ctx);
CKERROR CKShutdown();
CKContext *GetCKContext(int index);
CKPluginManager *CKGetPluginManager();
bool CKIsChildClassOf(CKObject *obj, int cid);
#endif
""",
        encoding="utf-8",
    )
    (sdk_src / "vxmath.cpp").write_text(
        f"""#include "VxMath.h"
int VxSynthPing(void) {{ return {marker}; }}
""",
        encoding="utf-8",
    )
    (sdk_src / "ck2.cpp").write_text(
        f"""#include "CKAll.h"
namespace {{
CKContext *g_ctx = nullptr;
CKLevel g_level;
CKPluginManager g_plugins;
int g_cats = 0;
}}
CKObject *CKContext::CreateObject(int cid) {{ (void)cid; (void)VxSynthPing(); return &g_level; }}
void CKContext::SetCurrentLevel(CKLevel *) {{}}
CKLevel *CKContext::GetCurrentLevel() {{ return &g_level; }}
CKERROR CKContext::Reset() {{ return CK_OK; }}
CKERROR CKContext::Play() {{ return CK_OK; }}
CKERROR CKContext::Process() {{ return CK_OK; }}
int CKContext::GetObjectsCountByClassID(int) {{ return 0; }}
const CK_ID *CKContext::GetObjectsListByClassID(int) {{ return nullptr; }}
CKObject *CKContext::GetObject(CK_ID) {{ return nullptr; }}
CKObject *CKContext::GetObjectByNameAndParentClass(char *, int, CKObject *) {{ return nullptr; }}
int CKPluginManager::RegisterPlugin(char *) {{ return CK_OK; }}
int CKPluginManager::GetCategoryCount() {{ return g_cats; }}
CKPluginDll *CKPluginManager::GetPluginDllInfo(char *, int *idx) {{
    if (idx) *idx = -1;
    return nullptr;
}}
CKERROR CKPluginManager::UnLoadPluginDll(int) {{ return CK_OK; }}
CKERROR CKStartUp() {{ g_cats = {marker}; return CK_OK; }}
CKERROR CKCreateContext(CKContext **ctx, void *, int, int) {{
    g_ctx = new CKContext();
    *ctx = g_ctx;
    return CK_OK;
}}
CKERROR CKCloseContext(CKContext *ctx) {{
    delete ctx;
    if (ctx == g_ctx) g_ctx = nullptr;
    return CK_OK;
}}
CKERROR CKShutdown() {{ g_cats = 0; return CK_OK; }}
CKContext *GetCKContext(int idx) {{ return idx == 0 ? g_ctx : nullptr; }}
CKPluginManager *CKGetPluginManager() {{ return &g_plugins; }}
bool CKIsChildClassOf(CKObject *, int) {{ return false; }}
""",
        encoding="utf-8",
    )
    (sdk_src / "CMakeLists.txt").write_text(
        """cmake_minimum_required(VERSION 3.15...3.31)
project(synth_ck2_sdk LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
add_library(VxMath SHARED vxmath.cpp)
target_include_directories(VxMath PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Source/VxMath/include")
add_library(CK2 SHARED ck2.cpp)
target_include_directories(CK2 PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Source/CK2/include")
target_link_libraries(CK2 PRIVATE VxMath)
""",
        encoding="utf-8",
    )
    run("cmake", "-S", sdk_src, "-B", sdk_lib_bld, "-G", generator,
        "-DCMAKE_BUILD_TYPE=Release", *consumer_args)
    run("cmake", "--build", sdk_lib_bld, "--config", "Release")


def find_built_shared_lib(lib_dir: Path, base: str) -> Path:
    names = [
        f"lib{base}.so", f"lib{base}.dylib", f"{base}.lib", f"lib{base}.dll.a", f"{base}.dll"
    ]
    for folder in (lib_dir, lib_dir / "Release"):
        for name in names:
            cand = folder / name
            if cand.is_file():
                return cand
    raise GateError(f"built library {base} not found in {lib_dir}")


def run_p2_ck2_bridge_relocation(work_dir: Path, generator: str, cmake_args: list[str]) -> None:
    step("P2: Verify relocated static nmo::ck2_bridge without producer SDK")
    p2_dir = work_dir / "p2"
    clean_dir(p2_dir)
    lib_args, consumer_args = split_cmake_args(cmake_args)

    prod_sdk_src = p2_dir / "producer-sdk"
    prod_sdk_bld = p2_dir / "producer-sdk-lib"
    write_synthetic_ck2_sdk(prod_sdk_src, prod_sdk_bld, generator, consumer_args, marker=101)
    prod_lib_search = prod_sdk_bld / "Release" if (prod_sdk_bld / "Release").is_dir() else prod_sdk_bld

    nmo_bld = p2_dir / "nmo-build"
    orig_prefix = p2_dir / "install-orig"
    reloc_prefix = p2_dir / "install-relocated"

    run("cmake", "-S", ROOT, "-B", nmo_bld, "-G", generator,
        "-DCMAKE_BUILD_TYPE=Release",
        "-DNMO_BUILD_SHARED=OFF",
        "-DNMO_BUILD_TESTS=OFF",
        "-DNMO_BUILD_TOOLS=OFF",
        "-DNMO_BUILD_EXAMPLES=OFF",
        "-DNMO_RENDER=OFF",
        "-DNMO_VIEWER=OFF",
        "-DNMO_PLAYER=OFF",
        "-DNMO_USE_ISOCLINE=OFF",
        f"-DNMO_CK2_SOURCE_DIR={prod_sdk_src.as_posix()}",
        f"-DNMO_CK2_LIBRARY_DIR={prod_lib_search.as_posix()}",
        f"-DCMAKE_INSTALL_PREFIX={orig_prefix.as_posix()}",
        *lib_args)
    run("cmake", "--build", nmo_bld, "--config", "Release")
    run("cmake", "--install", nmo_bld, "--config", "Release")

    # Relocate install prefix and destroy the entire producer SDK + build tree.
    shutil.move(str(orig_prefix), str(reloc_prefix))
    shutil.rmtree(prod_sdk_src)
    shutil.rmtree(prod_sdk_bld)
    shutil.rmtree(nmo_bld)

    cmake_cfg_dir = reloc_prefix / "lib" / "cmake" / "libnmo"
    for cmake_file in sorted(cmake_cfg_dir.glob("*.cmake")):
        text = cmake_file.read_text(encoding="utf-8")
        for forbidden in ("producer-sdk", "install-orig"):
            if forbidden in text:
                raise GateError(f"non-relocatable reference '{forbidden}' found in {cmake_file}")

    # Build a completely separate consumer SDK and pure C17 external consumer.
    cons_sdk_src = p2_dir / "consumer-sdk"
    cons_sdk_bld = p2_dir / "consumer-sdk-lib"
    write_synthetic_ck2_sdk(cons_sdk_src, cons_sdk_bld, generator, consumer_args, marker=202)
    ck2_imp = find_built_shared_lib(cons_sdk_bld, "CK2")
    vx_imp = find_built_shared_lib(cons_sdk_bld, "VxMath")

    cons_src = p2_dir / "consumer-app-src"
    cons_bld = p2_dir / "consumer-app-bld"
    cons_src.mkdir(parents=True, exist_ok=True)
    (cons_src / "CMakeLists.txt").write_text(
        f"""cmake_minimum_required(VERSION 3.15...3.31)
project(p2_relocated_ck2_consumer LANGUAGES C)
add_library(VxMath SHARED IMPORTED)
set_target_properties(VxMath PROPERTIES IMPORTED_LOCATION "{vx_imp.as_posix()}" IMPORTED_IMPLIB "{vx_imp.as_posix()}")
add_library(CK2 SHARED IMPORTED)
set_target_properties(CK2 PROPERTIES IMPORTED_LOCATION "{ck2_imp.as_posix()}" IMPORTED_IMPLIB "{ck2_imp.as_posix()}")

find_package(libnmo 0.3 CONFIG REQUIRED COMPONENTS engine ck2_bridge)

add_executable(p2_consumer main.c)
target_link_libraries(p2_consumer PRIVATE nmo::ck2_bridge)
set_target_properties(p2_consumer PROPERTIES
    C_STANDARD 17
    C_STANDARD_REQUIRED ON
    BUILD_RPATH "{cons_sdk_bld.as_posix()};{(cons_sdk_bld / 'Release').as_posix()}")
""",
        encoding="utf-8",
    )
    (cons_src / "main.c").write_text(
        """#include "engine/nmo_ck2_bridge.h"
#include <stdio.h>
int main(void) {
    nmo_ck2_bridge_options_t opts = {0};
    nmo_ck2_bridge_t *bridge = NULL;
    if (nmo_ck2_bridge_open(&opts, &bridge) != NMO_OK || bridge == NULL) {
        fprintf(stderr, "nmo_ck2_bridge_open failed\\n");
        return 1;
    }
    if (nmo_ck2_bridge_step(bridge) != NMO_OK) {
        fprintf(stderr, "nmo_ck2_bridge_step failed\\n");
        return 1;
    }
    if (nmo_ck2_bridge_close(bridge) != NMO_OK) {
        fprintf(stderr, "nmo_ck2_bridge_close failed\\n");
        return 1;
    }
    printf("p2 relocated ck2_bridge ok\\n");
    return 0;
}
""",
        encoding="utf-8",
    )
    run("cmake", "-S", cons_src, "-B", cons_bld, "-G", generator,
        "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_PREFIX_PATH={reloc_prefix.as_posix()}",
        *consumer_args)
    run("cmake", "--build", cons_bld, "--config", "Release")
    exe_name = "p2_consumer.exe" if os.name == "nt" else "p2_consumer"
    exe = cons_bld / exe_name if (cons_bld / exe_name).is_file() else cons_bld / "Release" / exe_name
    env = os.environ.copy()
    if os.name == "nt":
        env["PATH"] = f"{cons_sdk_bld};{cons_sdk_bld / 'Release'};{env.get('PATH', '')}"
    run(exe, env=env)


def run_p3_ivp_parent_embed(work_dir: Path, generator: str, cmake_args: list[str]) -> None:
    step("P3: Verify parent add_subdirectory() preserves IVP and NeMoFlow options")
    p3_dir = work_dir / "p3"
    clean_dir(p3_dir)
    lib_args, _ = split_cmake_args(cmake_args)

    fake_ivp = p3_dir / "fake-libivp"
    (fake_ivp / "include" / "ivp" / "dynamics").mkdir(parents=True, exist_ok=True)
    (fake_ivp / "include" / "ivp" / "dynamics" / "ivp_phantom.h").write_text(
        """#ifndef FAKE_IVP_PHANTOM_H
#define FAKE_IVP_PHANTOM_H
struct ivp_object;
void ivp_object_rollback_phantom_conversion(struct ivp_object *obj);
#endif
""",
        encoding="utf-8",
    )
    (fake_ivp / "ivp_dummy.c").write_text("int ivp_dummy_symbol(void) { return 0; }\n", encoding="utf-8")
    (fake_ivp / "CMakeLists.txt").write_text(
        """cmake_minimum_required(VERSION 3.15...3.31)
project(fake_ivp LANGUAGES C)
option(IVP_BUILD_TESTS "Fake IVP tests" OFF)
option(IVP_BUILD_BENCHMARKS "Fake IVP benchmarks" OFF)
file(WRITE "${CMAKE_BINARY_DIR}/ivp_observed.txt"
     "IVP_BUILD_TESTS=${IVP_BUILD_TESTS}\\nIVP_BUILD_BENCHMARKS=${IVP_BUILD_BENCHMARKS}\\n")
add_library(ivp STATIC ivp_dummy.c)
""",
        encoding="utf-8",
    )

    fake_flow = p3_dir / "fake-nemoflow"
    fake_flow.mkdir()
    (fake_flow / "CMakeLists.txt").write_text(
        """cmake_minimum_required(VERSION 3.15...3.31)
project(fake_flow LANGUAGES C)
option(NMF_WITH_LIBNMO "Binding" OFF)
option(NMF_BUILD_TESTS "Tests" ON)
option(NMF_BUILD_CLI "CLI" ON)
option(NMF_INSTALL "Install" ON)
if(NOT NMF_WITH_LIBNMO OR NMF_BUILD_TESTS OR NMF_BUILD_CLI OR NMF_INSTALL)
    message(FATAL_ERROR "Unexpected embedded NeMoFlow options")
endif()
add_library(nmf::libnmo INTERFACE IMPORTED GLOBAL)
""",
        encoding="utf-8",
    )
    parent_options = {"NMF_WITH_LIBNMO": "OFF", "NMF_BUILD_CLI": "ON",
                      "NMF_BUILD_TESTS": "ON", "NMF_INSTALL": "ON"}

    def configure_parent(name: str, preset_on: bool, expected: str) -> None:
        psrc = p3_dir / f"{name}-src"
        pbld = p3_dir / f"{name}-bld"
        psrc.mkdir(parents=True, exist_ok=True)
        preset_block = (
            'set(IVP_BUILD_TESTS ON CACHE BOOL "Parent override")\n'
            'set(IVP_BUILD_BENCHMARKS ON CACHE BOOL "Parent override")\n'
            if preset_on else ""
        )
        if preset_on:
            preset_block += "".join(f'set({key} {value} CACHE BOOL "Parent override")\n'
                                    for key, value in parent_options.items())
        (psrc / "CMakeLists.txt").write_text(
            f"""cmake_minimum_required(VERSION 3.15...3.31)
project({name} LANGUAGES C)
{preset_block}set(NMO_IVP_SOURCE_DIR "{fake_ivp.as_posix()}" CACHE PATH "")
set(NMO_NEMOFLOW_SOURCE_DIR "{fake_flow.as_posix()}" CACHE PATH "")
set(NMO_BUILD_TESTS OFF CACHE BOOL "")
set(NMO_BUILD_TOOLS OFF CACHE BOOL "")
set(NMO_RENDER OFF CACHE BOOL "")
set(NMO_VIEWER OFF CACHE BOOL "")
set(NMO_PLAYER OFF CACHE BOOL "")
set(NMO_USE_ISOCLINE OFF CACHE BOOL "")
add_subdirectory("{ROOT.as_posix()}" libnmo)
""",
            encoding="utf-8",
        )
        run("cmake", "-S", psrc, "-B", pbld, "-G", generator,
            "-DCMAKE_BUILD_TYPE=Release", *lib_args)
        observed = (pbld / "ivp_observed.txt").read_text(encoding="utf-8")
        expected_text = f"IVP_BUILD_TESTS={expected}\nIVP_BUILD_BENCHMARKS={expected}\n"
        if observed != expected_text:
            raise GateError(f"{name}: expected\n{expected_text}got\n{observed}")
        cache_text = (pbld / "CMakeCache.txt").read_text(encoding="utf-8")
        for key, value in parent_options.items():
            entries = [line for line in cache_text.splitlines() if line.startswith(f"{key}:")]
            if entries != ([f"{key}:BOOL={value}"] if preset_on else []):
                raise GateError(f"{name}: embedded NeMoFlow changed {key}: {entries}")
        for var in ("IVP_BUILD_TESTS:BOOL=", "IVP_BUILD_BENCHMARKS:BOOL="):
            if f"{var}{expected}" not in cache_text:
                raise GateError(f"{name}: CMakeCache.txt missing {var}{expected}")

    configure_parent("parent_override_on", preset_on=True, expected="ON")
    configure_parent("parent_default_off", preset_on=False, expected="OFF")


def main(argv: list[str]) -> int:
    if "--" in argv:
        split = argv.index("--")
        argv, cmake_args = argv[:split], argv[split + 1:]
    else:
        cmake_args = []

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--gate",
        choices=("engine-disabled", "ck2-bridge-relocation", "ivp-parent-embed", "all"),
        default="all",
    )
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--prefix", type=Path, default=None,
                        help="Optional pre-installed NMO_BUILD_ENGINE=OFF prefix for engine-disabled")
    parser.add_argument("--generator", default="Ninja")
    args = parser.parse_args(argv)

    work_dir = args.work_dir.resolve()
    work_dir.mkdir(parents=True, exist_ok=True)
    prefix = args.prefix.resolve() if args.prefix is not None else None

    try:
        if args.gate in ("engine-disabled", "all"):
            run_p1_engine_disabled(work_dir, prefix, args.generator, cmake_args)
        if args.gate in ("ck2-bridge-relocation", "all"):
            run_p2_ck2_bridge_relocation(work_dir, args.generator, cmake_args)
        if args.gate in ("ivp-parent-embed", "all"):
            run_p3_ivp_parent_embed(work_dir, args.generator, cmake_args)
    except GateError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1
    print("All requested packaging gates passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
