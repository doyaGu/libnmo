#!/usr/bin/env python3
"""Build, verify and archive a release package of libnmo or a project on it.

The package is the CMake install tree of a static Release build: libnmo with
its headers, the CMake package and pkg-config files, runtime data, and the
licenses of libnmo and its bundled dependencies. A project on libnmo packages
itself by calling main() with its own source directory and checks, as nmo-cli's
script does.

Before archiving, the package is checked from the outside:
tests/package_consumer builds against it with find_package(libnmo) and its
tests pass, and the project's own checks run. The archive is a .zip for Windows platforms and a
.tar.gz elsewhere, written next to a .sha256 file.

Extra CMake arguments after "--" go to both the libnmo and the consumer
configure step, e.g. "-- -DCMAKE_OSX_ARCHITECTURES=arm64;x86_64", except
libnmo's own -DNMO_* options, which only the libnmo step gets.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile
from collections.abc import Callable
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
DATA_FILE = Path("share") / "libnmo" / "data" / "virtools_plugins.json"


class PackageError(Exception):
    pass


def step(name: str) -> None:
    print(f"==> {name}", flush=True)


def run(*command: str | Path, cwd: Path = ROOT, env: dict[str, str] | None = None,
        capture: bool = False) -> str:
    args = [str(part) for part in command]
    result = subprocess.run(args, cwd=cwd, env=env, text=True,
                            stdout=subprocess.PIPE if capture else None)
    if result.returncode != 0:
        raise PackageError(f"command failed ({result.returncode}): {' '.join(args)}")
    return result.stdout if capture else ""


def read_version(source_dir: Path) -> str:
    text = (source_dir / "CMakeLists.txt").read_text(encoding="utf-8")
    match = re.search(r"^project\([\w-]+\s+VERSION\s+(\d+\.\d+\.\d+)", text, re.M)
    if not match:
        raise PackageError(f"project() in {source_dir / 'CMakeLists.txt'} has no version")
    return match.group(1)


def remove_tree(path: Path, parent: Path) -> None:
    """Delete path, refusing anything that is not strictly inside parent."""
    if not path.exists():
        return
    if parent.resolve() not in path.resolve().parents:
        raise PackageError(f"refusing to delete {path} outside {parent}")
    if path.is_dir():
        shutil.rmtree(path)
    else:
        path.unlink()


def configure_build_test(args: argparse.Namespace, build_dir: Path) -> None:
    step("Configure Release build")
    run("cmake", "-S", args.source_dir, "-B", build_dir, "-G", args.generator,
        "-DCMAKE_BUILD_TYPE=Release",
        f"-DNMO_BUILD_TESTS={'OFF' if args.skip_tests else 'ON'}",
        "-DNMO_BUILD_EXAMPLES=OFF",
        "-DNMO_BUILD_SHARED=OFF",
        f"-DPython3_EXECUTABLE={Path(sys.executable).as_posix()}",
        *args.cmake_args)

    step("Build")
    run("cmake", "--build", build_dir, "--config", "Release", "--parallel")

    if not args.skip_tests:
        step("Run tests")
        run("ctest", "--test-dir", build_dir, "--build-config", "Release",
            "--output-on-failure", "--parallel", str(os.cpu_count() or 2),
            "--label-exclude", "performance")


def install(build_dir: Path, package_root: Path, dist_dir: Path) -> None:
    step("Install package tree")
    remove_tree(package_root, dist_dir)
    run("cmake", "--install", build_dir, "--config", "Release", "--prefix", package_root)
    files = sorted(path.relative_to(package_root).as_posix()
                   for path in package_root.rglob("*") if path.is_file())
    (package_root / "MANIFEST.txt").write_text("\n".join(files) + "\n", encoding="utf-8",
                                               newline="\n")


def verify_consumer(args: argparse.Namespace, package_root: Path, build_dir: Path) -> None:
    step("Build consumer against the package")
    consumer_dir = build_dir / "_package_consumer"
    remove_tree(consumer_dir, build_dir)
    # libnmo's own options mean nothing to the consumer, and CMake warns about them
    consumer_args = [arg for arg in args.cmake_args if not arg.startswith("-DNMO_")]
    run("cmake", "-S", args.source_dir / "tests" / "package_consumer", "-B", consumer_dir, "-G", args.generator,
        "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_PREFIX_PATH={package_root.as_posix()}",
        *consumer_args)
    run("cmake", "--build", consumer_dir, "--config", "Release")
    run("ctest", "--test-dir", consumer_dir, "--build-config", "Release",
        "--output-on-failure", "--no-tests=error")


def archive(package_root: Path, dist_dir: Path, use_zip: bool) -> Path:
    step("Create archive")
    suffix = ".zip" if use_zip else ".tar.gz"
    archive_path = dist_dir / f"{package_root.name}{suffix}"
    remove_tree(archive_path, dist_dir)
    files = sorted(path for path in package_root.rglob("*") if path.is_file())
    if use_zip:
        with zipfile.ZipFile(archive_path, "w", zipfile.ZIP_DEFLATED) as out:
            for path in files:
                out.write(path, path.relative_to(dist_dir).as_posix())
    else:
        with tarfile.open(archive_path, "w:gz") as out:
            for path in files:
                out.add(path, path.relative_to(dist_dir).as_posix(), recursive=False)

    digest = hashlib.sha256(archive_path.read_bytes()).hexdigest()
    checksum = archive_path.with_name(archive_path.name + ".sha256")
    checksum.write_text(f"{digest}  {archive_path.name}\n", encoding="utf-8", newline="\n")
    return archive_path


def main(argv: list[str], *, source_dir: Path = ROOT, name: str = "libnmo", description: str | None = None,
         add_arguments: Callable[[argparse.ArgumentParser], None] | None = None,
         verify: Callable[[argparse.Namespace, Path], None] | None = None) -> int:
    """Package the project in source_dir. verify(args, package_root) checks the
    installed tree before it is archived; add_arguments adds the options it reads."""
    if "--" in argv:
        split = argv.index("--")
        argv, cmake_args = argv[:split], argv[split + 1:]
    else:
        cmake_args = []

    parser = argparse.ArgumentParser(description=description or __doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--platform", required=True,
                        help="platform label in the package name, e.g. linux-x64")
    parser.add_argument("--build-dir", type=Path, help="build directory (default: build-package in the source tree)")
    parser.add_argument("--dist-dir", type=Path, help="output directory (default: dist in the source tree)")
    parser.add_argument("--generator", default="Ninja", help="CMake generator (default: Ninja)")
    parser.add_argument("--skip-tests", action="store_true", help="do not build or run tests")
    if add_arguments is not None:
        add_arguments(parser)
    args = parser.parse_args(argv)
    args.cmake_args = cmake_args
    args.source_dir = source_dir.resolve()
    build_dir = (args.build_dir or args.source_dir / "build-package").resolve()
    dist_dir = (args.dist_dir or args.source_dir / "dist").resolve()
    try:
        version = read_version(args.source_dir)
        package_root = dist_dir / f"{name}-{version}-{args.platform}"
        dist_dir.mkdir(parents=True, exist_ok=True)
        configure_build_test(args, build_dir)
        install(build_dir, package_root, dist_dir)
        if not (package_root / DATA_FILE).is_file():
            raise PackageError(f"missing {DATA_FILE.as_posix()}")
        if verify is not None:
            verify(args, package_root)
        verify_consumer(args, package_root, build_dir)
        archive_path = archive(package_root, dist_dir, args.platform.startswith("windows"))
    except PackageError as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    print(f"Package created: {archive_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
