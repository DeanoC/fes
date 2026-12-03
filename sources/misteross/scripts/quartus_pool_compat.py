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
import fcntl
import os
from pathlib import Path
import stat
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


def _scratch_path(link: Path, suffix: str) -> Path:
    return link.with_name(f".{link.name}.{os.getpid()}.{os.urandom(6).hex()}.{suffix}")


def _temp_symlink(link: Path, target: str) -> Path:
    for _ in range(8):
        candidate = _scratch_path(link, "link")
        try:
            candidate.symlink_to(target)
            return candidate
        except FileExistsError:
            continue
    raise quartus_tools.QuartusLeaseError(f"cannot allocate a temporary symlink beside {link}")


def _same_inode(left, right) -> bool:
    return left.st_dev == right.st_dev and left.st_ino == right.st_ino


def _lock_file(path: Path, description: str):
    try:
        stream = open(path, "a")
    except OSError as error:
        raise quartus_tools.QuartusLeaseError(f"cannot guard {description} at {path}: {error}") from error
    try:
        fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError as error:
        holders = quartus_tools.flock_holders(str(path))
        stream.close()
        pids = ", ".join(str(pid) for pid in sorted(holders)) or "another process"
        raise quartus_tools.QuartusLeaseError(
            f"{description} at {path} is held by pid {pids}; not replacing it") from error
    except OSError as error:
        stream.close()
        raise quartus_tools.QuartusLeaseError(f"cannot guard {description} at {path}: {error}") from error
    return stream


def _open_inode_users(stream) -> set[int]:
    """Processes with another open descriptor for the guarded inode.

    A process can open slot 0 before this installer takes its flock, then
    acquire the lock after a pathname replacement. Checking descriptors while
    the installer holds the inode lock lets us roll the pathname back before
    that waiter can acquire a detached inode.
    """
    identity = os.fstat(stream.fileno())
    users = set()
    try:
        processes = list(Path("/proc").iterdir())
    except OSError as error:
        raise quartus_tools.QuartusLeaseError(f"cannot inspect /proc before replacing a lock: {error}") from error
    for process in processes:
        if not process.name.isdigit():
            continue
        pid = int(process.name)
        try:
            process_info = process.stat()
        except (FileNotFoundError, ProcessLookupError):
            continue
        except OSError as error:
            raise quartus_tools.QuartusLeaseError(f"cannot inspect pid {pid} before replacing a lock: {error}") from error
        # A mode-0644 slot file is writable only by its owner. Processes under
        # another uid cannot use the legacy flock command to claim this slot.
        if process_info.st_uid != identity.st_uid:
            continue
        fd_dir = process / "fd"
        try:
            descriptors = list(fd_dir.iterdir())
        except (FileNotFoundError, ProcessLookupError, PermissionError):
            # A non-dumpable process (ssh-agent) keeps /proc/<pid>/fd owned
            # by root even when the process itself is this user. Its
            # descriptors are not a Quartus slot, and this user cannot see
            # them. A normal checkout is dumpable, so its fds stay visible.
            continue
        except OSError as error:
            raise quartus_tools.QuartusLeaseError(
                f"cannot inspect pid {pid} file descriptors before replacing a lock: {error}") from error
        for descriptor_path in descriptors:
            try:
                descriptor = int(descriptor_path.name)
                if pid == os.getpid() and descriptor == stream.fileno():
                    continue
                # stat follows the descriptor to the open file. A same-user
                # process can hold an fd we cannot stat (a privileged stdin,
                # a pts). That fd is not this slot: the slot is a file we
                # just locked and can stat. Skipping it keeps the install
                # from aborting on an unrelated descriptor.
                opened = descriptor_path.stat()
            except (FileNotFoundError, ProcessLookupError, PermissionError, ValueError):
                continue
            except OSError as error:
                raise quartus_tools.QuartusLeaseError(
                    f"cannot inspect pid {pid} file descriptors before replacing a lock: {error}") from error
            if _same_inode(opened, identity):
                users.add(pid)
                break
    return users


def _replace_regular_file(link: Path, target: str) -> str:
    stream = _lock_file(link, "regular slot file")
    backup = None
    replacement = None
    replaced = False
    try:
        identity = os.fstat(stream.fileno())
        try:
            current = link.lstat()
        except FileNotFoundError as error:
            raise quartus_tools.QuartusLeaseError(f"{link} changed while installing the compatibility link") from error
        if not stat.S_ISREG(current.st_mode) or not _same_inode(current, identity):
            raise quartus_tools.QuartusLeaseError(f"{link} changed while installing the compatibility link")

        for _ in range(8):
            candidate = _scratch_path(link, "backup")
            try:
                os.link(link, candidate)
                backup = candidate
                break
            except FileExistsError:
                continue
        if backup is None:
            raise quartus_tools.QuartusLeaseError(f"cannot preserve the original slot inode for {link}")
        if not _same_inode(backup.stat(), identity):
            raise quartus_tools.QuartusLeaseError(f"{link} changed while preserving its original inode")
        replacement = _temp_symlink(link, target)
        if not _same_inode(link.lstat(), identity):
            raise quartus_tools.QuartusLeaseError(f"{link} changed while installing the compatibility link")
        os.replace(replacement, link)
        replacement = None
        replaced = True

        users = _open_inode_users(stream)
        if users:
            raise quartus_tools.QuartusLeaseError(
                f"{link} has its original inode open in pid {', '.join(str(pid) for pid in sorted(users))}; "
                "not replacing it")
        backup.unlink()
        backup = None
        return f"replace file {link} -> {target}"
    finally:
        if replaced and backup is not None:
            # Restore the same inode before releasing our lock. Any old
            # checkout waiting on it then acquires the inode still named by
            # slot 0, rather than a detached lock.
            os.replace(backup, link)
            backup = None
        if replacement is not None:
            replacement.unlink(missing_ok=True)
        if backup is not None:
            backup.unlink(missing_ok=True)
        stream.close()


def _replace_symlink(link: Path, old_target: str, target: str) -> str:
    guarded_path = Path(os.path.realpath(link))
    stream = _lock_file(guarded_path, "old compatibility target")
    backup = None
    replacement = None
    replaced = False
    try:
        backup = _temp_symlink(link, old_target)
        replacement = _temp_symlink(link, target)
        if not link.is_symlink() or os.readlink(link) != old_target:
            raise quartus_tools.QuartusLeaseError(f"{link} changed while installing the compatibility link")
        os.replace(replacement, link)
        replacement = None
        replaced = True
        users = _open_inode_users(stream)
        if users:
            raise quartus_tools.QuartusLeaseError(
                f"{link} has its old target open in pid {', '.join(str(pid) for pid in sorted(users))}; "
                "not replacing it")
        backup.unlink()
        backup = None
        return f"replace symlink {link} -> {target}"
    finally:
        if replaced and backup is not None:
            os.replace(backup, link)
            backup = None
        if replacement is not None:
            replacement.unlink(missing_ok=True)
        if backup is not None:
            backup.unlink(missing_ok=True)
        stream.close()


def apply_link(link: Path, target: str, *, dry_run: bool = False) -> str:
    """Make ``link`` a symlink to ``target`` without detaching an active lock."""
    if not link.parent.is_dir():
        raise quartus_tools.QuartusLeaseError(f"{link.parent} is not a directory")
    for _ in range(8):
        if link.is_symlink():
            current = os.readlink(link)
            if current == target:
                return f"keep {link} -> {target}"
            if dry_run:
                return f"replace symlink {link} -> {target} (was {current})"
            return _replace_symlink(link, current, target)
        if link.exists():
            if not link.is_file():
                raise quartus_tools.QuartusLeaseError(f"{link} exists and is not a file or a symlink")
            if dry_run:
                holders = quartus_tools.flock_holders(str(link))
                if holders:
                    raise quartus_tools.QuartusLeaseError(
                        f"{link} is a regular file held by pid {', '.join(str(pid) for pid in sorted(holders))}; "
                        "not replacing a held lock")
                return f"replace file {link} -> {target}"
            return _replace_regular_file(link, target)
        if dry_run:
            return f"link {link} -> {target}"
        try:
            # symlink(2) is atomic and never replaces an old checkout's file.
            # If it wins the create race, the old checkout follows the link;
            # if it loses, the next pass guards that regular inode.
            link.symlink_to(target)
            return f"link {link} -> {target}"
        except FileExistsError:
            continue
    raise quartus_tools.QuartusLeaseError(f"{link} kept changing while installing the compatibility link")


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
