#!/usr/bin/env python3
"""Point historical Quartus slot 0 at this host's first real slot.

A checkout from before the host pool file, such as 92bd7e20 (before
#2568 added fes-gcp-burst), has no entry for this machine. It locks
``/tmp/fes-quartus-pro-0.lock`` and ``/tmp/fes-quartus-lite-0.lock``.
Pools that know the host lock ``fes-quartus-<edition>-1.lock`` and
never look at slot 0, so the old job sat outside the slot system.

``flock`` locks an inode. A symlink at slot 0 whose target is this
host's first real slot makes the old checkout take that slot. New code
sees the holder on the real path. Slot 0 is not an extra slot. An old
checkout still only knows that one path, so it can occupy one real slot,
not a private one beside the pool.

``/tmp`` does not survive reboot. Powerboat's ``/tmp`` is a tmpfs, and
fes-gcp-burst boots with a clean ``/tmp``. Run ``install`` once now (it
replaces an unheld regular file at slot 0) and install the tmpfiles
snippet so boot recreates the symlink while ``/tmp`` is empty. The ``L``
line does not replace an existing file; that is what ``install`` is for,
and it refuses while a process holds the file.

    cd sources/misteross
    python3 scripts/quartus_pool_compat.py install --dry-run
    python3 scripts/quartus_pool_compat.py install
    python3 scripts/quartus_pool_compat.py print-tmpfiles
    sudo python3 scripts/quartus_pool_compat.py install \\
        --write-tmpfiles /etc/tmpfiles.d/fes-quartus-pool.conf

The pool itself comes from the host file, then ``LEASE_POOLS``. See
docs/design/quartus-hosts.md.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from scripts import quartus_tools  # noqa: E402


def compat_links(slots: dict[str, tuple[str, ...]], directory: str | Path = "/tmp") -> list[tuple[Path, str]]:
    """``(slot 0 path, first real slot)`` for each edition that has a slot.

    No link when the first slot already is the historical path."""
    directory = Path(directory)
    links = []
    for edition in ("pro", "lite"):
        paths = slots.get(edition) or ()
        if not paths:
            continue
        link = directory / Path(quartus_tools.legacy_unlisted_lock(edition)).name
        target = paths[0]
        if str(link) == target:
            continue
        links.append((link, target))
    return links


def tmpfiles_snippet(links: list[tuple[Path, str]]) -> str:
    """systemd-tmpfiles lines. ``L`` creates a symlink only when the path is absent.

    It does not unlink a held lock. ``install`` is what replaces a regular
    file left behind by an old checkout, and only when nothing holds it.
    """
    lines = [
        "# Historical Quartus slot 0 is this host's first real slot, so a checkout",
        "# that predates the host pool file contends for a pool inode. /tmp is",
        "# cleared on boot; L creates the symlink when the path is missing.",
    ]
    for link, target in links:
        lines.append(f"L {link} - - - - {target}")
    return "\n".join(lines) + "\n"


def apply_link(link: Path, target: str, *, dry_run: bool = False) -> str:
    """Make ``link`` a symlink to ``target``. Refuse to unlink a held regular file."""
    if not link.parent.is_dir():
        raise quartus_tools.QuartusLeaseError(f"{link.parent} is not a directory")
    if link.is_symlink():
        current = os.readlink(link)
        if current == target:
            return f"keep {link} -> {target}"
        if dry_run:
            return f"replace symlink {link} -> {target} (was {current})"
        link.unlink()
        link.symlink_to(target)
        return f"replace symlink {link} -> {target}"
    if link.exists():
        if not link.is_file():
            raise quartus_tools.QuartusLeaseError(f"{link} exists and is not a file or a symlink")
        holders = quartus_tools.flock_holders(str(link))
        if holders:
            raise quartus_tools.QuartusLeaseError(
                f"{link} is a regular file held by pid {', '.join(str(pid) for pid in sorted(holders))}; "
                f"not replacing a held lock")
        if dry_run:
            return f"replace file {link} -> {target}"
        link.unlink()
        link.symlink_to(target)
        return f"replace file {link} -> {target}"
    if dry_run:
        return f"link {link} -> {target}"
    link.symlink_to(target)
    return f"link {link} -> {target}"


def install_links(links: list[tuple[Path, str]], *, dry_run: bool = False) -> list[str]:
    return [apply_link(link, target, dry_run=dry_run) for link, target in links]


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("action", choices=("install", "print-tmpfiles"))
    parser.add_argument("--dry-run", action="store_true", help="print the symlink changes and make none")
    parser.add_argument("--link-dir", default="/tmp", help="directory for the slot 0 symlinks (default /tmp)")
    parser.add_argument("--write-tmpfiles", metavar="PATH",
                        help="write the boot snippet to PATH (needs root for /etc/tmpfiles.d)")
    args = parser.parse_args(argv)
    try:
        links = compat_links(quartus_tools.resolve_pool().slots, args.link_dir)
        snippet = tmpfiles_snippet(links)
        if args.action == "print-tmpfiles":
            sys.stdout.write(snippet)
            return 0
        for message in install_links(links, dry_run=args.dry_run):
            print(message)
        if args.write_tmpfiles:
            if args.dry_run:
                print(f"would write {args.write_tmpfiles}")
            else:
                Path(args.write_tmpfiles).write_text(snippet)
                print(f"wrote {args.write_tmpfiles}")
        return 0
    except quartus_tools.QuartusLeaseError as error:
        print(f"quartus_pool_compat: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
