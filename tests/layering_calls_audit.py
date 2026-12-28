#!/usr/bin/env python3
"""Fail when a source file uses a function defined in a higher layer.

layering_audit.cmake checks includes, but a header can pull in declarations of
other layers transitively, so a file can call upward without an upward include
of its own. This audit works on the functions themselves: every function with
external linkage defined in src/<layer>/ belongs to that layer, and no file of
a lower layer may name it (a call, or taking its address).

The layer order is read from layering_audit.cmake, so both audits use the same
stack. So is the order of the engine's modules (src/engine/<module>/): a module
may not use a function of a module after it. The kernel is outside that order.

The engine-wide headers (src/engine/engine_<name>.h) are named for the part
whose functions they declare: engine_<module>.h and engine_<module>_<x>.h hold
only functions defined in src/engine/<module>/, every other one only functions
of the kernel; engine_internal.h is the composition's (src/engine/modules.c).
Each one's include guard is ENG_<NAME>_H.

The kernel's layers (kernel_layers in layering_audit.cmake) call no later
layer; what the lower layers ask of the lifecycle layer goes through the
services it hands them (eng_lifecycle_services_t).

The kernel names no module: it reaches them through the managers and object
kinds that src/engine/modules.c, the engine's composition, adds.

The engine component as a whole (engine_component there) is optional and uses
libnmo's public API only: nothing outside it uses its functions, whatever the
layer order allows, and it uses no libnmo function that include/ does not
declare.

Usage: layering_calls_audit.py [SOURCE_DIR]
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

# Comments, string literals and character literals, matched in one pass so that
# "//" inside a string is not taken for a comment.
NOISE_RE = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
# A definition starts at column 0 (statements inside a body are indented), has
# a return type (possibly on its own line), a name, a parameter list and then
# the body.
DEFINITION_RE = re.compile(
    r"^(static\s+)?[A-Za-z_][\w \t\n\*]*?\b([A-Za-z_]\w*)\s*\([^;{}()]*(?:\([^;{}]*\)[^;{}()]*)*\)\s*\{",
    re.M,
)
IDENTIFIER_RE = re.compile(r"\b[A-Za-z_]\w*\b")
MACRO_RE = re.compile(r"^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)\(([^)]*)\)((?:[^\n]*\\\n)*[^\n]*)", re.M)
INVOCATION_RE = re.compile(r"^([A-Za-z_]\w*)\s*\(", re.M)
MAX_EXPANSION_DEPTH = 8
KEYWORDS = {"if", "for", "while", "switch", "return", "sizeof", "do", "else"}
# The files directly in src/engine/: the engine's composition
COMPOSITION = "composition"


def read_list(source_dir: Path, name: str) -> list[str]:
    """The items of a set(<name> ...) in layering_audit.cmake."""
    text = (source_dir / "tests" / "layering_audit.cmake").read_text(encoding="utf-8")
    match = re.search(rf"^set\({name} ([\w./ ]+)\)", text, re.M)
    if not match:
        raise SystemExit(f"layering_calls_audit: {name} not found in layering_audit.cmake")
    return match.group(1).split()


def kernel_layer(relative: str) -> str | None:
    parts = relative.split("/")
    return parts[3] if len(parts) > 4 and parts[:3] == ["src", "engine", "kernel"] else None


def engine_module(relative: str) -> str | None:
    """The engine part a source file is in: "kernel", a module's name
    (src/engine/<group>/<module>/), or None for the composition at src/engine/."""
    parts = relative.split("/")
    if len(parts) < 4 or parts[:2] != ["src", "engine"]:
        return None
    if parts[2] == "kernel":
        return "kernel"
    return parts[3] if len(parts) > 4 else None


def header_declarations(text: str) -> list[str]:
    """Names of the functions a header declares at file scope (not static, not typedefs)."""
    text = re.sub(r"^[ \t]*#(?:[^\n]*\\\n)*[^\n]*", "", strip_code(text), flags=re.M)
    text = re.sub(r'\bextern\s*""\s*\{', "", text)  # its closing brace is ignored below
    names, depth, statement = [], 0, []
    for char in text:
        if char == "{":
            depth += 1
        elif char == "}":
            depth = max(0, depth - 1)
            if depth == 0 and "(" in "".join(statement):
                statement = []  # the body of an inline function
        elif depth == 0 and char == ";":
            declaration = " ".join("".join(statement).split())
            statement = []
            if declaration.startswith(("typedef", "static", "extern \"C\"")):
                continue
            # A macro invocation without a semicolon can precede the declaration
            # and an attribute macro follow it: take every name before a list.
            while (flat := re.sub(r"\([^()]*\)", "\0", declaration)) != declaration:
                declaration = flat
            names += [name for name in re.findall(r"[\s*]([A-Za-z_]\w*)\s*\0", " " + declaration)
                      if name not in KEYWORDS]
        elif depth == 0:
            statement.append(char)
    return names


def audit_engine_includes(source_dir: Path) -> list[str]:
    """Follow private includes from engine_internal.h through the kernel."""
    engine = source_dir.resolve() / "src" / "engine"
    todo = [(engine / "engine_internal.h", ["engine_internal.h"])]
    seen = set()
    violations = []
    while todo:
        path, chain = todo.pop()
        if path in seen:
            continue
        seen.add(path)
        text = path.read_text(encoding="utf-8")
        for include in re.findall(r'^\s*#\s*include\s*"([^"]+)"', text, re.M):
            target = (path.parent / include).resolve()
            if not target.is_file() or engine not in target.parents:
                continue
            relative = target.relative_to(engine).as_posix()
            trace = chain + [relative]
            if target.parent != engine and not relative.startswith("kernel/"):
                violations.append(" -> ".join(trace))
            else:
                todo.append((target, trace))
    return violations


def audit_engine_headers(source_dir: Path, owner: dict[str, str]) -> list[str]:
    """Each header declares only its part's functions (src/engine/engine_internal.h, at the root,
    the kernel's and the composition's), and its guard is ENG_<its path under src/engine>_H."""
    violations = []
    engine_dir = source_dir / "src" / "engine"
    for path in sorted(engine_dir.rglob("*.h")):
        relative = path.relative_to(source_dir).as_posix()
        under = path.relative_to(engine_dir).as_posix()
        text = path.read_text(encoding="utf-8", errors="replace")
        guard = "ENG_" + re.sub(r"[^A-Za-z0-9]", "_", under[:-len(".h")]).upper() + "_H"
        if not re.search(rf"^#ifndef {guard}\n#define {guard}$", text, re.M):
            violations.append(f"{relative}: its include guard is not {guard}")
        part = engine_module(relative)
        allowed = {part} if part is not None else {"kernel", COMPOSITION}
        for name in header_declarations(text):
            defining_file = owner.get(name)
            if defining_file is None:
                continue
            defining_part = engine_module(defining_file) or COMPOSITION
            if defining_part not in allowed:
                violations.append(f"{relative} (the {part or 'root'}'s) declares {name}, defined in {defining_file}")
    return violations


def audit_engine_component(source_dir: Path, files: dict[str, tuple[str, str]], owner: dict[str, str],
                           local: dict[str, set[str]]) -> list[str]:
    """The engine component (engine_component in layering_audit.cmake) is optional and uses
    libnmo's public API only: no file outside it uses its functions, and it uses no function
    of the rest of libnmo that no public header outside it declares."""
    component = set(read_list(source_dir, "engine_component"))
    platform_files = set(read_list(source_dir, "engine_platform_files"))

    def in_component(relative: str) -> bool:
        return relative.split("/")[1] in component or relative in platform_files

    public: set[str] = set()
    include_dir = source_dir / "include"
    for path in include_dir.rglob("*.h"):
        relative = path.relative_to(include_dir).as_posix()
        if relative.split("/")[0] not in component | {"nmo_engine.h"}:
            public.update(header_declarations(path.read_text(encoding="utf-8", errors="replace")))

    users = {relative: text for relative, (_, text) in files.items()}
    for name in component:  # C++ files and the directories outside the layer order
        for path in (source_dir / "src" / name).rglob("*.c*"):
            relative = path.relative_to(source_dir).as_posix()
            if relative not in users:
                users[relative] = strip_code(path.read_text(encoding="utf-8", errors="replace"))

    violations = []
    for relative, text in sorted(users.items()):
        for name in sorted(set(IDENTIFIER_RE.findall(text)) - local.get(relative, set())):
            defining_file = owner.get(name)
            if defining_file is None or in_component(defining_file) == in_component(relative):
                continue
            if not in_component(relative):
                violations.append(f"{relative} uses {name}, defined in {defining_file}: the engine is optional")
            elif name not in public:
                violations.append(f"{relative} uses {name}, defined in {defining_file}: "
                                  f"no public libnmo header declares it")
    return violations


def strip_code(text: str) -> str:
    def blank(match: re.Match[str]) -> str:
        token = match.group(0)
        if token.startswith(("/*", "//")):
            # Keep the line structure so column-0 definitions stay at column 0.
            return re.sub(r"[^\n]", " ", token)
        return '""'

    return NOISE_RE.sub(blank, text)


def read_macros(paths: list[Path]) -> dict[str, tuple[list[str], str]]:
    """Function-like macros: name -> (parameters, body with its lines dedented)."""
    macros: dict[str, tuple[list[str], str]] = {}
    for path in paths:
        text = strip_code(path.read_text(encoding="utf-8", errors="replace"))
        for match in MACRO_RE.finditer(text):
            params = [param.strip() for param in match.group(2).split(",") if param.strip()]
            lines = [line.rstrip().rstrip("\\").rstrip() for line in match.group(3).split("\n")]
            indents = [len(line) - len(line.lstrip()) for line in lines if line.strip()]
            indent = min(indents, default=0)
            body = "\n".join(line[indent:] for line in lines)
            macros.setdefault(match.group(1), (params, body))
    return macros


def split_arguments(text: str, start: int) -> list[str] | None:
    """Arguments of an invocation whose "(" ends just before start."""
    args, depth, current = [], 0, start
    for index in range(start, len(text)):
        char = text[index]
        if char == "(":
            depth += 1
        elif char == ")":
            if depth == 0:
                args.append(text[current:index].strip())
                return args
            depth -= 1
        elif char == "," and depth == 0:
            args.append(text[current:index].strip())
            current = index + 1
    return None


def substitute(macro: tuple[list[str], str], args: list[str]) -> str:
    params, body = macro
    values = dict(zip(params, args))
    if params and params[-1] == "...":
        values["__VA_ARGS__"] = ", ".join(args[len(params) - 1:])
    body = re.sub(r"(?<![#\w])#(?!#)\s*\w+", '""', body)  # stringizing
    body = IDENTIFIER_RE.sub(lambda match: values.get(match.group(0), match.group(0)), body)
    return re.sub(r"\s*##\s*", "", body)


def expand_file_scope(text: str, macros: dict[str, tuple[list[str], str]], depth: int = 0) -> str:
    """Expansions of the macros invoked at the start of a line, recursively."""
    if depth > MAX_EXPANSION_DEPTH:
        return ""
    pieces = []
    for match in INVOCATION_RE.finditer(text):
        macro = macros.get(match.group(1))
        if macro is None:
            continue
        args = split_arguments(text, match.end())
        if args is None:
            continue
        body = substitute(macro, args)
        pieces.append(body)
        pieces.append(expand_file_scope(body, macros, depth + 1))
    return "\n".join(pieces)


def main() -> int:
    source_dir = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parents[1])
    layers = read_list(source_dir, "layers")
    rank = {layer: index for index, layer in enumerate(layers)}
    module_rank = {module: index for index, module in enumerate(read_list(source_dir, "engine_modules"))}
    layer_rank = {layer: index for index, layer in enumerate(read_list(source_dir, "kernel_layers"))}

    macros = read_macros(sorted((source_dir / "src").rglob("*.[ch]"))
                         + sorted((source_dir / "include").rglob("*.h")))

    files: dict[str, tuple[str, str]] = {}
    for path in sorted((source_dir / "src").rglob("*.c")):
        layer = path.relative_to(source_dir / "src").parts[0]
        if layer in rank:
            relative = path.relative_to(source_dir).as_posix()
            text = strip_code(path.read_text(encoding="utf-8", errors="replace"))
            files[relative] = (layer, text + "\n" + expand_file_scope(text, macros) + "\n")

    owner: dict[str, str] = {}  # function -> defining file
    local: dict[str, set[str]] = {}  # file -> its static functions
    for relative, (_, text) in files.items():
        local[relative] = set()
        for match in DEFINITION_RE.finditer(text):
            name = match.group(2)
            if name in KEYWORDS:
                continue
            if match.group(1):
                local[relative].add(name)
            else:
                owner.setdefault(name, relative)

    violations = []
    for relative, (layer, text) in files.items():
        for name in sorted(set(IDENTIFIER_RE.findall(text)) - local[relative]):
            defining_file = owner.get(name)
            if defining_file is None:
                continue
            defining_layer = files[defining_file][0]
            if rank[defining_layer] > rank[layer]:
                violations.append(
                    f"{relative} ({layer}) uses {name}, defined in {defining_file} ({defining_layer})"
                )
                continue
            user_module, defining_module = engine_module(relative), engine_module(defining_file)
            if user_module == "kernel" and defining_module in module_rank:
                violations.append(f"{relative} (kernel) uses {name}, defined in {defining_file}: add a "
                                  f"manager hook or object kind instead, or let src/engine/modules.c pass it in")
            user_layer, defining_layer_k = kernel_layer(relative), kernel_layer(defining_file)
            if (user_layer in layer_rank and defining_layer_k in layer_rank
                    and layer_rank[defining_layer_k] > layer_rank[user_layer]):
                violations.append(f"{relative} (kernel layer {user_layer}) uses {name}, defined in "
                                  f"{defining_file} (kernel layer {defining_layer_k}, later in kernel_layers)")
            if (user_module in module_rank and defining_module in module_rank
                    and module_rank[defining_module] > module_rank[user_module]):
                violations.append(
                    f"{relative} (engine module {user_module}) uses {name}, defined in "
                    f"{defining_file} (engine module {defining_module}, later in engine_modules)"
                )

    include_violations = audit_engine_includes(source_dir)
    if include_violations:
        print("Engine-wide header reaches a domain header:")
        for chain in include_violations:
            print("  " + chain)
    header_violations = audit_engine_headers(source_dir, owner)
    if header_violations:
        print("Layering audit failed: an engine-wide header declares another part's functions")
        for line in header_violations:
            print("  " + line)
        print("Declare the function in a header of the part that defines it.")
    component_violations = audit_engine_component(source_dir, files, owner, local)
    if component_violations:
        print("Layering audit failed: a function used across the engine component's boundary")
        for line in component_violations:
            print("  " + line)
        print("The engine uses libnmo's public API, and nothing outside the engine uses it.")
    if violations:
        print("Layering audit failed: a function used against the layer, engine module or kernel rules")
        for line in violations:
            print("  " + line)
        print("Move the function down the stack, or let the higher layer pass it in "
              "(a callback or an interface struct).")
        return 1
    if header_violations or include_violations or component_violations:
        return 1
    print(f"Layering calls audit passed ({len(owner)} functions, {len(files)} files)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
