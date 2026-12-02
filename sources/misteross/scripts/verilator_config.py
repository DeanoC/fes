"""Verilator lint configuration files for the Verilator that is installed.

PROCASSINIT is a lint rule new in Verilator 5.054. A release that does not
know it rejects a configuration file that names it, so for such a release the
file is passed as a copy without those lines.
"""
from pathlib import Path
import functools
import subprocess


@functools.lru_cache(maxsize=None)
def knows_procassinit(verilator: str) -> bool:
    """Whether this Verilator recognizes the PROCASSINIT rule."""
    result = subprocess.run([verilator, '-Wno-PROCASSINIT', '--version'], stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, timeout=30, check=False)
    return result.returncode == 0


def config(verilator: str, path: Path, build: Path) -> str:
    """The configuration file to pass: path itself, or its copy in build
    without the PROCASSINIT controls this Verilator would reject."""
    path = Path(path)
    if knows_procassinit(verilator):
        return str(path)
    build.mkdir(parents=True, exist_ok=True)
    copy = build / f'{path.stem}.no-procassinit{path.suffix}'
    copy.write_text(''.join(line for line in path.read_text().splitlines(keepends=True)
                            if '-rule PROCASSINIT ' not in line))
    return str(copy)
