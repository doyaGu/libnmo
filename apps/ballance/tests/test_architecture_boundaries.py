"""Layering guards for the checkpoint harness slice of ballance.

The map toolchain lives in BallanceToolkit; what stays here is the closure of
the checkpoint and simulation-pool scripts, layered core < game < runtime <
autoplay < verify.
"""

from __future__ import annotations

import ast
import collections
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from ballance.core import project

PKG_ROOT = Path(__file__).resolve().parents[1] / 'ballance'


def _discover_modules() -> dict[str, Path]:
    modules: dict[str, Path] = {}
    for path in sorted(PKG_ROOT.rglob('*.py')):
        rel = path.relative_to(PKG_ROOT)
        mod = '.'.join(rel.with_suffix('').parts)
        if mod.endswith('.__init__'):
            mod = mod[:-9] or '__root__'
        modules[mod] = path
    return modules


def _resolve_target(
    rel: Path,
    level: int,
    mod: str,
    name: str | None,
    all_mods: dict[str, Path],
) -> tuple[str | None, str | None]:
    """Return (dst_pkg, dst_mod) resolving relative imports and submodule/subpackage names."""
    if level > 0:
        base_parts = list(rel.parts[:-1])
        up = level - 1
        if up > len(base_parts):
            return None, None
        target_parts = base_parts[: len(base_parts) - up] + (
            [part for part in mod.split('.') if part] if mod else []
        )
    elif mod.startswith('ballance'):
        rest = mod[len('ballance') :].lstrip('.')
        target_parts = rest.split('.') if rest else []
    else:
        return None, None

    if name and name != '*':
        candidate_parts = [*target_parts, name]
        candidate_mod = '.'.join(candidate_parts)
        if candidate_mod in all_mods:
            return candidate_parts[0], candidate_mod
    if not target_parts:
        return None, None
    return target_parts[0], '.'.join(target_parts)


def _collect_annotation_names(ann: ast.AST | None, used_names: set[str]) -> None:
    if ann is None:
        return
    for node in ast.walk(ann):
        if isinstance(node, ast.Name):
            used_names.add(node.id)
        elif isinstance(node, ast.Constant) and isinstance(node.value, str):
            cleaned = (
                node.value.replace('|', ' ')
                .replace('[', ' ')
                .replace(']', ' ')
                .replace(',', ' ')
                .replace('(', ' ')
                .replace(')', ' ')
            )
            for tok in cleaned.split():
                used_names.add(tok.split('.')[0])


def _scan_package_imports():
    """Return (pkg_edges, mod_edges, private_imports, private_attrs, unused_imports)."""
    all_mods = _discover_modules()
    pkg_edges: dict[str, set[tuple[str, str, str]]] = collections.defaultdict(set)
    mod_edges: dict[str, set[str]] = collections.defaultdict(set)
    private_imports: list[tuple[str, int, str, str]] = []
    private_attrs: list[tuple[str, int, str, str]] = []
    unused_imports: list[tuple[str, int, str]] = []

    for path in sorted(PKG_ROOT.rglob('*.py')):
        rel = path.relative_to(PKG_ROOT)
        src_pkg = rel.parts[0] if len(rel.parts) > 1 else '__root__'
        src_mod = '.'.join(rel.with_suffix('').parts)
        if src_mod.endswith('.__init__'):
            src_mod = src_mod[:-9] or '__root__'
        tree = ast.parse(path.read_text(encoding='utf-8'), filename=str(path))

        used_names: set[str] = set()
        exported_all: set[str] = set()
        for stmt in tree.body:
            if isinstance(stmt, ast.Assign):
                for tgt in stmt.targets:
                    if isinstance(tgt, ast.Name) and tgt.id == '__all__' and isinstance(
                        stmt.value, (ast.List, ast.Tuple)
                    ):
                        for elt in stmt.value.elts:
                            if isinstance(elt, ast.Constant) and isinstance(elt.value, str):
                                exported_all.add(elt.value)

        class _StrictUsageCollector(ast.NodeVisitor):
            def visit_Name(self, node: ast.Name) -> None:
                used_names.add(node.id)

            def visit_arg(self, node: ast.arg) -> None:
                _collect_annotation_names(node.annotation, used_names)
                self.generic_visit(node)

            def visit_FunctionDef(self, node: ast.FunctionDef) -> None:
                _collect_annotation_names(node.returns, used_names)
                self.generic_visit(node)

            def visit_AsyncFunctionDef(self, node: ast.AsyncFunctionDef) -> None:
                _collect_annotation_names(node.returns, used_names)
                self.generic_visit(node)

            def visit_AnnAssign(self, node: ast.AnnAssign) -> None:
                _collect_annotation_names(node.annotation, used_names)
                self.generic_visit(node)

        _StrictUsageCollector().visit(tree)

        if path.name != '__init__.py':
            for node in tree.body:
                if isinstance(node, ast.Import):
                    for alias in node.names:
                        bound = alias.asname or alias.name.split('.')[0]
                        if bound not in used_names and bound not in exported_all:
                            unused_imports.append((str(rel), node.lineno, bound))
                elif isinstance(node, ast.ImportFrom) and node.module != '__future__':
                    for alias in node.names:
                        if alias.name == '*':
                            continue
                        bound = alias.asname or alias.name
                        if bound not in used_names and bound not in exported_all:
                            unused_imports.append((str(rel), node.lineno, bound))

        mod_aliases: dict[str, str] = {}
        for node in ast.walk(tree):
            if isinstance(node, ast.Import):
                for alias in node.names:
                    if alias.name.startswith('ballance.'):
                        dst_mod = alias.name[len('ballance.') :]
                        dst_pkg = dst_mod.split('.')[0]
                        if dst_pkg != src_pkg:
                            pkg_edges[src_pkg].add((src_mod, dst_pkg, dst_mod))
                        if dst_mod != src_mod:
                            mod_edges[src_mod].add(dst_mod)
                        mod_aliases[alias.asname or alias.name] = dst_mod
            elif isinstance(node, ast.ImportFrom):
                mod = node.module or ''
                for alias in node.names:
                    dst_pkg, dst_mod = _resolve_target(rel, node.level, mod, alias.name, all_mods)
                    if dst_pkg is None or dst_mod is None:
                        continue
                    if dst_pkg != src_pkg:
                        pkg_edges[src_pkg].add((src_mod, dst_pkg, dst_mod))
                    if dst_mod != src_mod:
                        mod_edges[src_mod].add(dst_mod)
                    if dst_mod in all_mods and dst_mod != src_mod:
                        mod_aliases[alias.asname or alias.name] = dst_mod
                    if alias.name.startswith('_') and not (
                        alias.name.startswith('__') and alias.name.endswith('__')
                    ):
                        private_imports.append((src_mod, node.lineno, dst_mod, alias.name))

        for node in ast.walk(tree):
            if isinstance(node, ast.Attribute) and isinstance(node.value, ast.Name):
                target_mod = mod_aliases.get(node.value.id)
                if (
                    target_mod is not None
                    and node.attr.startswith('_')
                    and not (node.attr.startswith('__') and node.attr.endswith('__'))
                ):
                    private_attrs.append((src_mod, node.lineno, target_mod, node.attr))

    return pkg_edges, mod_edges, private_imports, private_attrs, unused_imports


def _find_sccs(edges: dict[str, set[str]]) -> list[list[str]]:
    index = 0
    indices: dict[str, int] = {}
    lowlink: dict[str, int] = {}
    stack: list[str] = []
    on_stack: set[str] = set()
    sccs: list[list[str]] = []
    nodes = sorted(set(edges.keys()) | {d for ds in edges.values() for d in ds})

    def strongconnect(v: str) -> None:
        nonlocal index
        indices[v] = lowlink[v] = index
        index += 1
        stack.append(v)
        on_stack.add(v)
        for w in sorted(edges.get(v, ())):
            if w not in indices:
                strongconnect(w)
                lowlink[v] = min(lowlink[v], lowlink[w])
            elif w in on_stack:
                lowlink[v] = min(lowlink[v], indices[w])
        if lowlink[v] == indices[v]:
            scc: list[str] = []
            while True:
                w = stack.pop()
                on_stack.remove(w)
                scc.append(w)
                if w == v:
                    break
            if len(scc) > 1:
                sccs.append(sorted(scc))

    for n in nodes:
        if n not in indices:
            strongconnect(n)
    return sccs


class ArchitectureBoundaryTests(unittest.TestCase):
    def test_zero_cross_module_private_imports_and_attr_accesses(self) -> None:
        _, _, private_imports, private_attrs, _ = _scan_package_imports()
        self.assertEqual(
            private_imports,
            [],
            f'Cross-module private imports must be promoted to public APIs: {private_imports}',
        )
        self.assertEqual(
            private_attrs,
            [],
            f'Cross-module private attribute calls must be promoted to public APIs: {private_attrs}',
        )

    def test_zero_unused_top_level_imports(self) -> None:
        _, _, _, _, unused_imports = _scan_package_imports()
        self.assertEqual(unused_imports, [], f'Unused top-level imports found: {unused_imports}')

    def test_strict_layer_dependencies(self) -> None:
        pkg_edges, _, _, _, _ = _scan_package_imports()
        allowed_pkg_deps = {
            'core': set(),
            'game': {'core'},
            'runtime': {'core', 'game'},
            'autoplay': {'core', 'game', 'runtime'},
            'verify': {'core', 'game', 'runtime', 'autoplay'},
        }
        violations = [
            (src_mod, dst_pkg, dst_mod)
            for src_pkg, edges in sorted(pkg_edges.items())
            if src_pkg != '__root__'
            for src_mod, dst_pkg, dst_mod in sorted(edges)
            if dst_pkg not in allowed_pkg_deps[src_pkg]
        ]
        self.assertEqual(violations, [], f'Upward or forbidden cross-package imports: {violations}')

    def test_packages_are_the_checkpoint_slice(self) -> None:
        packages = {path.name for path in PKG_ROOT.iterdir() if (path / '__init__.py').is_file()}
        self.assertEqual(packages, {'core', 'game', 'runtime', 'autoplay', 'verify'})

    def test_acyclic_modules(self) -> None:
        _, mod_edges, _, _, _ = _scan_package_imports()
        cycles = [scc for scc in _find_sccs(mod_edges) if len(scc) > 1]
        self.assertEqual(cycles, [], f'Unexpected cyclic module group(s): {cycles}')


class ToolsIdentityTests(unittest.TestCase):
    def test_tools_identity_covers_specs_and_resource_catalog(self) -> None:
        ident = project.tools_identity()
        for name in (
            'ballance/specs/game_rules.json',
            'ballance/specs/physics_calibration.json',
            'ballance/specs/script_rules.json',
            'data/resource_catalog.json',
        ):
            self.assertIn(name, ident)


if __name__ == '__main__':
    unittest.main()
