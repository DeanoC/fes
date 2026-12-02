"""Verilator lint configuration files for the Verilator that is installed.

A Verilator rejects a configuration file that names a lint rule it does not
know. The PC/XT files name PROCASSINIT, new in 5.054, and SIMILARNAME, which
5.032 lacks too. For a release that lacks a rule the file names, the file is
passed as a copy without that rule's lines.
"""
from pathlib import Path
import functools
import re
import subprocess

RULE = re.compile(r'^\s*lint_(?:off|on)\s+-rule\s+(\w+)')


@functools.lru_cache(maxsize=None)
def knows(verilator: str, rule: str) -> bool:
    """Whether this Verilator recognizes the lint rule."""
    result = subprocess.run([verilator, f'-Wno-{rule}', '--version'], stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL, timeout=30, check=False)
    return result.returncode == 0


def config(verilator: str, path: Path, build: Path) -> str:
    """The configuration file to pass: path itself, or its copy in build
    without the controls of rules this Verilator would reject."""
    path = Path(path)
    lines = path.read_text().splitlines(keepends=True)
    kept = [line for line in lines if not (match := RULE.match(line)) or knows(verilator, match.group(1))]
    if kept == lines:
        return str(path)
    build = Path(build)
    build.mkdir(parents=True, exist_ok=True)
    copy = build / f'{path.stem}.filtered{path.suffix}'
    copy.write_text(''.join(kept))
    return str(copy)
