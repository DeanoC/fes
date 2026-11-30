"""Shared GPU leases for Powerboat, the CUDA box and Apple silicon Macs.

One flock file per GPU. gpu-run keeps those descriptors in this process and
runs the command as a child that does not inherit them, so the lease ends
when that command exits even if it backgrounded other processes. The kernel
also drops the flock if gpu-run itself exits or crashes. This module never
terminates another process. Liveness of a waiter is read from /proc on Linux
and from libproc on macOS, checking both PID and start time. Tickets record
their eligible physical GPU ids and
vendor mask variable. FIFO applies to overlapping eligible GPU sets; later
tickets may backfill on disjoint GPUs. On grant, the mask value is rebuilt
from the exact GPU ids locked for that command.

gpu-run --phase-lease takes no GPU up front. Its command asks for a GPU on
GPU_LEASE_FD for each GPU phase, and each request waits through acquire(), so
a job on CPU holds no GPU. Requests from yielding owners (lander) wait in a
separate queue that is served only after every runnable main-queue ticket.
"""
import argparse
import getpass
import json
import os
from pathlib import Path
import shlex
import sys
import time

if __package__:
    from .gpu_lease_exec import (
        ACQUIRE_RE,
        EXPECTED_BACKEND,
        GPU_BACKEND_READY_RE,
        GPU_CPU_FALLBACK_MARKERS,
        GPU_MONITOR_INTERVAL,
        GpuRouteOutput,
        PHASE_REPLY_TIMEOUT,
        PHASE_REQUEST_LIMIT,
        PhaseConnection,
        YIELDING_OWNERS,
        acquire_job_slot,
        child_env,
        drain_route_output,
        exec_command,
        execute,
        execute_phase_lease,
        job_slot_directory,
        phase_child_env,
        route_status,
    )
    from .gpu_lease_platform import (
        APPLE_CLIENT_DISCOVERY_WINDOW,
        APPLE_CLIENT_POLL,
        CTL_KERN,
        DARWIN,
        DEFAULT_JOB_SLOTS,
        ID_RE,
        IOUSERCLIENT_CREATOR_RE,
        KERN_ARGMAX,
        KERN_PROCARGS2,
        KFD_NODES,
        MAXCOMLEN,
        MAXPATHLEN,
        MAX_JOB_SLOTS,
        MFSTYPENAMELEN,
        MNT_LOCAL,
        NVIDIA_RE,
        PROC_PIDTBSDINFO,
        PROC_PPID_ONLY,
        PROC_ROOT,
        ROCM_RE,
        VENDORS,
        _apple_accelerator_cache,
        _darwin_libc,
        apple_accelerators,
        apple_device_names,
        apple_gpu_clients,
        darwin_bsdinfo,
        darwin_child_pids,
        darwin_libc,
        darwin_process_args,
        darwin_process_starttime,
        darwin_statfs,
        detect_amd_ids,
        detect_apple_ids,
        detect_nvidia_ids,
        gpu_device_path,
        id_key,
        ids_from_kfd_nodes,
        ids_from_kfd_sysfs,
        job_slot_cap,
        metal_device_name,
        nextpnr_requires_gpu,
        owner_cap,
        parse_id_list,
        parse_ioreg_accelerators,
        parse_kfd_properties,
        parse_nvidia_smi_l,
        parse_rocm_smi,
        process_cmdline,
        process_cmdline_args,
        process_fd_targets,
        process_starttime,
        process_tree_fd_targets,
        process_tree_has_nextpnr,
        process_tree_nextpnr_fd_targets,
        process_tree_pids,
        process_tree_requires_gpu,
        process_tree_uses_gpu,
        render_nodes_from_kfd_nodes,
        render_nodes_from_kfd_sysfs,
        resolve_inventory,
        run_tool,
        unique,
        vendor_mask_variable,
    )
    from .gpu_lease_store import (
        COMMAND_ARGUMENT_COUNT,
        COMMAND_ARGUMENT_LIMIT,
        DEFAULT_LEASE_DIR,
        METADATA_LIMIT,
        POLL_INITIAL,
        POLL_MAX,
        PRIVATE_DIR_MODE,
        PRIVATE_FILE_MODE,
        QUEUE,
        REMOTE_FILESYSTEMS,
        SECRET_ARGUMENT,
        URL_USERINFO,
        YIELD_QUEUE,
        acquire,
        assert_local_filesystem,
        attempt,
        create_private_dir,
        earlier_ticket_gpu_ids,
        enqueue,
        ensure_lease_dir,
        ensure_private_subdir,
        existing_ancestor,
        held_by_owner,
        iter_tickets,
        job_report,
        known_gpu_ids,
        lease_path,
        lock_gpus,
        mode_of,
        mount_fstype,
        next_seq,
        open_private,
        public_held,
        public_ticket,
        quiet_unlink,
        read_fd_json,
        read_holder,
        read_json,
        read_lease_state,
        read_mounts,
        redact_command,
        release,
        report,
        restrict_path,
        slot_jobs,
        string_list,
        ticket_blocked_by_own_cap,
        ticket_cap,
        ticket_eligible_ids,
        ticket_live,
        try_lock,
        unescape_mount,
        valid_ticket,
        with_state_lock,
        write_atomic,
        write_fd_json,
    )
else:
    from gpu_lease_exec import (
        ACQUIRE_RE,
        EXPECTED_BACKEND,
        GPU_BACKEND_READY_RE,
        GPU_CPU_FALLBACK_MARKERS,
        GPU_MONITOR_INTERVAL,
        GpuRouteOutput,
        PHASE_REPLY_TIMEOUT,
        PHASE_REQUEST_LIMIT,
        PhaseConnection,
        YIELDING_OWNERS,
        acquire_job_slot,
        child_env,
        drain_route_output,
        exec_command,
        execute,
        execute_phase_lease,
        job_slot_directory,
        phase_child_env,
        route_status,
    )
    from gpu_lease_platform import (
        APPLE_CLIENT_DISCOVERY_WINDOW,
        APPLE_CLIENT_POLL,
        CTL_KERN,
        DARWIN,
        DEFAULT_JOB_SLOTS,
        ID_RE,
        IOUSERCLIENT_CREATOR_RE,
        KERN_ARGMAX,
        KERN_PROCARGS2,
        KFD_NODES,
        MAXCOMLEN,
        MAXPATHLEN,
        MAX_JOB_SLOTS,
        MFSTYPENAMELEN,
        MNT_LOCAL,
        NVIDIA_RE,
        PROC_PIDTBSDINFO,
        PROC_PPID_ONLY,
        PROC_ROOT,
        ROCM_RE,
        VENDORS,
        _apple_accelerator_cache,
        _darwin_libc,
        apple_accelerators,
        apple_device_names,
        apple_gpu_clients,
        darwin_bsdinfo,
        darwin_child_pids,
        darwin_libc,
        darwin_process_args,
        darwin_process_starttime,
        darwin_statfs,
        detect_amd_ids,
        detect_apple_ids,
        detect_nvidia_ids,
        gpu_device_path,
        id_key,
        ids_from_kfd_nodes,
        ids_from_kfd_sysfs,
        job_slot_cap,
        metal_device_name,
        nextpnr_requires_gpu,
        owner_cap,
        parse_id_list,
        parse_ioreg_accelerators,
        parse_kfd_properties,
        parse_nvidia_smi_l,
        parse_rocm_smi,
        process_cmdline,
        process_cmdline_args,
        process_fd_targets,
        process_starttime,
        process_tree_fd_targets,
        process_tree_has_nextpnr,
        process_tree_nextpnr_fd_targets,
        process_tree_pids,
        process_tree_requires_gpu,
        process_tree_uses_gpu,
        render_nodes_from_kfd_nodes,
        render_nodes_from_kfd_sysfs,
        resolve_inventory,
        run_tool,
        unique,
        vendor_mask_variable,
    )
    from gpu_lease_store import (
        COMMAND_ARGUMENT_COUNT,
        COMMAND_ARGUMENT_LIMIT,
        DEFAULT_LEASE_DIR,
        METADATA_LIMIT,
        POLL_INITIAL,
        POLL_MAX,
        PRIVATE_DIR_MODE,
        PRIVATE_FILE_MODE,
        QUEUE,
        REMOTE_FILESYSTEMS,
        SECRET_ARGUMENT,
        URL_USERINFO,
        YIELD_QUEUE,
        acquire,
        assert_local_filesystem,
        attempt,
        create_private_dir,
        earlier_ticket_gpu_ids,
        enqueue,
        ensure_lease_dir,
        ensure_private_subdir,
        existing_ancestor,
        held_by_owner,
        iter_tickets,
        job_report,
        known_gpu_ids,
        lease_path,
        lock_gpus,
        mode_of,
        mount_fstype,
        next_seq,
        open_private,
        public_held,
        public_ticket,
        quiet_unlink,
        read_fd_json,
        read_holder,
        read_json,
        read_lease_state,
        read_mounts,
        redact_command,
        release,
        report,
        restrict_path,
        slot_jobs,
        string_list,
        ticket_blocked_by_own_cap,
        ticket_cap,
        ticket_eligible_ids,
        ticket_live,
        try_lock,
        unescape_mount,
        valid_ticket,
        with_state_lock,
        write_atomic,
        write_fd_json,
    )

RUN_HELP = """\
Hold a shared GPU lease and exec a command.

Powerboat (AMD, HIP; GPU0 and GPU1) and chip-30x0-ai-dev (NVIDIA RTX 3070
and RTX 3090) share GPUs through this tool, as does an Apple silicon Mac
(one Metal GPU, id 0). One flock file per GPU lives in GPU_LEASE_DIR
(default /var/tmp/gpu-leases). The directory is created mode 0700 and the
files mode 0600, which is enough for the one Unix user these agents share.
The directory must be on a local filesystem; on macOS statfs(2) must mark
it local. gpu-run holds the flock itself and does not pass that descriptor
to CMD, so the lease ends when CMD exits even if CMD backgrounded other
processes, and also if gpu-run exits or crashes. This tool never terminates another process.

Device ids come from nvidia-smi -L or rocm-smi. If rocm-smi returns nothing,
AMD ids are the HIP order of GPU nodes in KFD topology (simd_count > 0).
DRM render minors are not HIP indices. On macOS the Metal GPU comes from
ioreg's IOAccelerator services; a Mac with exactly one (every Apple silicon
Mac) has id 0, the index nextpnr's Metal backend uses. A Mac with several
has no reliable Metal device order and needs GPU_LEASE_IDS.
GPU_LEASE_IDS overrides host inventory detection; it is not a per-job pin.
Queue tickets record this eligible id set and the vendor visibility
variable that the grant will set. A later waiter may backfill only on GPUs
disjoint from earlier eligible waiters, preserving FIFO for jobs that can
use the same GPU. On grant the visibility mask is
rebuilt from exactly the leased ids, overriding inherited CUDA/HIP masks.
GPU_LEASE_VENDOR=amd|nvidia|apple selects the variables exported to CMD:
  amd:     ROCR_VISIBLE_DEVICES, FES_GPU_IDS
  nvidia:  CUDA_VISIBLE_DEVICES, CUDA_DEVICE_ORDER=PCI_BUS_ID, FES_GPU_IDS
  apple:   FES_GPU_IDS (Metal has no visibility mask)
FES_GPU_IDS retains the physical leased ids. GPU_RUN_DEVICE is the index to
pass to nextpnr: 0 after masking on AMD and NVIDIA, the physical id on Apple,
where nothing is masked or renumbered. GPU_RUN_EXPECTED_DEVICE names the
selected device node, or metal:<registry id> on Apple, when it can be mapped.
NEXTPNR_REQUIRE_GPU=1 requests strict GPU routing from newer nextpnr builds.
For nextpnr GPU routes, this wrapper checks the process tree for the leased
device nodes and accepts nextpnr's backend-ready log when a short route closes
those nodes between polls. It rejects explicit CPU-reference fallback output.
CPU-only and help invocations do not require GPU access. If AMD KFD topology
cannot map a render node, the wrapper checks for /dev/kfd and an open DRM
render node. Metal has no device nodes: on Apple the wrapper instead looks
for a Metal user client that nextpnr opened on the leased GPU (ioreg's
IOUserClientCreator) or nextpnr's "backend metal:<registry id>:... ready"
line naming the leased GPU.

--wait (the default) queues first come, first served. A later waiter may
backfill on GPUs outside the eligible sets of earlier runnable tickets;
waiters competing for the same GPU keep strict FIFO. --no-wait exits 75 when
its requested GPUs are busy or it would cut ahead of an earlier waiter for
the same GPU. --timeout S stops waiting after S seconds and exits 75.

An owner holds at most GPU_LEASE_MAX_PER_OWNER GPUs at once (unset means
unlimited). That cap is recorded on the queue ticket and used only for that
waiter, so a capped waiter already at its allowance does not block anyone
else from taking a free GPU. Lander uses --owner lander and
GPU_LEASE_MAX_PER_OWNER=2.

--phase-lease holds no GPU up front. It first waits, first come first
served, for one of the owner's job slots: GPU_LEASE_MAX_JOBS_PER_OWNER
concurrent phase-lease jobs (default 4). A job holds no GPU while it waits
for a slot. CMD then runs with no GPU visibility mask and with GPU_LEASE_FD
naming its end of an AF_UNIX socketpair, the only descriptor gpu-run adds.
The protocol is one ASCII line per request, one request at a time:
  ACQUIRE 1  ->  GRANT <physical id> | ERR <msg>   (ERR already-held if held)
  RELEASE    ->  OK | ERR not-held
  other      ->  ERR unknown-command
ACQUIRE waits in the normal queue, so FIFO, backfill and the owner cap
apply to each GPU phase. GPU_LEASE_MAX_PER_OWNER then counts only GPUs held
by active phases. A grant is released when the socket closes (CMD exited or
crashed) and when gpu-run exits. On NVIDIA, CMD also gets
CUDA_DEVICE_ORDER=PCI_BUS_ID so CUDA device numbers match the granted
nvidia-smi ids. On Apple the granted id is the Metal device index.
Phase requests from owner lander wait in a separate queue: whenever a GPU
frees, every runnable ticket in the main queue (other owners and
whole-command leases) is served first. A phase in progress is never
interrupted. --phase-lease requires --gpus 1, decimal GPU ids, and waiting
without --timeout.
"""


class LeaseError(Exception):
    """Permanent configuration or usage failure."""


def die_text(value, name, limit, allow_empty=False):
    if not isinstance(value, str) or any(ord(ch) < 32 or ord(ch) == 127 for ch in value):
        raise LeaseError(name + ' contains control characters')
    if len(value) > limit or (not allow_empty and value == ''):
        raise LeaseError(name + ' is empty or too long')
    return value


def default_owner():
    for key in ('USER', 'LOGNAME'):
        value = os.environ.get(key, '').strip()
        if value:
            return value
    try:
        return getpass.getuser()
    except (OSError, KeyError):
        return 'unknown'


def lease_directory():
    raw = os.environ.get('GPU_LEASE_DIR', DEFAULT_LEASE_DIR)
    if not raw or not raw.strip():
        raise LeaseError('GPU_LEASE_DIR is empty')
    return Path(raw)


def iso(timestamp):
    return time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(timestamp))


def format_age(seconds):
    if seconds is None:
        return '-'
    seconds = max(0, int(seconds))
    if seconds < 60:
        return '%ds' % seconds
    minutes, seconds = divmod(seconds, 60)
    if minutes < 60:
        return '%dm%ds' % (minutes, seconds)
    hours, minutes = divmod(minutes, 60)
    return '%dh%dm' % (hours, minutes)


def format_status(payload):
    lines = []
    for gpu in payload['gpus']:
        if gpu['state'] == 'free':
            lines.append('GPU %s  free' % gpu['id'])
            continue
        command = shlex.join(gpu['command']) if gpu.get('command') else '-'
        lines.append('GPU %s  held  owner=%s label=%s pid=%s host=%s age=%s command=%s' % (
            gpu['id'], gpu.get('owner') or '-', gpu.get('label') or '-',
            gpu.get('pid') if gpu.get('pid') is not None else '-',
            gpu.get('host') or '-', format_age(gpu.get('age_seconds')), command))
    if not payload['queue']:
        lines.append('queue empty')
    for item in payload['queue']:
        command = shlex.join(item['command']) if item.get('command') else '-'
        eligible = ','.join(item['eligible_ids']) if item.get('eligible_ids') else '?'
        mask = item.get('vendor_mask') or ('none' if item.get('vendor') == 'apple' else '?')
        lines.append('waiting %s  owner=%s%s gpus=%s eligible=%s mask=%s label=%s owner_pid=%s host=%s age=%s command=%s' % (
            item['ticket'], item['owner'], ' yields' if item.get('yields') else '', item['gpus'], eligible,
            mask, item.get('label') or '-', item['pid'], item['host'],
            format_age(item.get('age_seconds')), command))
    for job in payload.get('jobs', ()):
        command = shlex.join(job['command']) if job.get('command') else '-'
        if job['state'] == 'running':
            lines.append('phase job running  owner=%s slot=%s label=%s pid=%s host=%s age=%s command=%s' % (
                job.get('owner') or '-', job['slot'], job.get('label') or '-',
                job.get('pid') if job.get('pid') is not None else '-', job.get('host') or '-',
                format_age(job.get('age_seconds')), command))
        else:
            lines.append('phase job waiting %s  owner=%s label=%s owner_pid=%s host=%s age=%s command=%s' % (
                job['ticket'], job['owner'], job.get('label') or '-', job['pid'], job['host'],
                format_age(job.get('age_seconds')), command))
    return '\n'.join(lines) + '\n'


def parse_timeout(value):
    try:
        timeout = float(value)
    except ValueError as error:
        raise argparse.ArgumentTypeError('timeout must be a number of seconds') from error
    if timeout < 0 or timeout != timeout or timeout == float('inf'):
        raise argparse.ArgumentTypeError('timeout must be a non-negative number of seconds')
    return timeout


def parse_run(argv):
    parser = argparse.ArgumentParser(prog='gpu-run', description=RUN_HELP,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--gpus', type=int, default=1, help='how many GPUs to hold (default 1)')
    parser.add_argument('--owner', default=None, help='lease owner (default $USER)')
    parser.add_argument('--label', default='', help='short description stored in the lease')
    parser.add_argument('--wait', action='store_true', help='queue until the GPUs are free (default)')
    parser.add_argument('--no-wait', action='store_true', help='exit 75 instead of queueing')
    parser.add_argument('--timeout', type=parse_timeout, help='seconds to wait before exiting 75')
    parser.add_argument('--phase-lease', action='store_true',
                        help='take no GPU up front; serve GPU phase requests on GPU_LEASE_FD')
    parser.add_argument('cmd', nargs=argparse.REMAINDER, help='command to exec, after --')
    args = parser.parse_args(argv)
    if args.wait and args.no_wait:
        parser.error('--wait and --no-wait are mutually exclusive')
    if args.no_wait and args.timeout is not None:
        parser.error('--timeout applies only when waiting')
    if args.gpus < 1:
        parser.error('--gpus must be at least 1')
    if args.phase_lease and (args.no_wait or args.timeout is not None):
        parser.error('--phase-lease always waits; --no-wait and --timeout do not apply')
    if args.phase_lease and args.gpus != 1:
        parser.error('--phase-lease grants one GPU per phase; use --gpus 1')
    command = list(args.cmd)
    if command and command[0] == '--':
        command = command[1:]
    if not command:
        parser.error('command is required after --')
    args.cmd = command
    args.wait_for_lease = not args.no_wait
    return args


def main_run(argv=None):
    try:
        args = parse_run(sys.argv[1:] if argv is None else argv)
        vendor, ids = resolve_inventory()
        if args.gpus > len(ids):
            raise LeaseError('requested %d GPUs but only %d are visible' % (args.gpus, len(ids)))
        cap = owner_cap()
        if cap is not None and args.gpus > cap:
            raise LeaseError('requested %d GPUs but GPU_LEASE_MAX_PER_OWNER is %d' % (args.gpus, cap))
        owner = die_text(args.owner if args.owner is not None else default_owner(), 'owner', 64)
        label = die_text(args.label, 'label', 200, allow_empty=True)
        if args.phase_lease:
            slots = job_slot_cap()
            if not all(gpu_id.isdigit() for gpu_id in ids):
                raise LeaseError('--phase-lease grants decimal GPU ids; the inventory has another id')
        directory = ensure_lease_dir(lease_directory())
        if args.phase_lease:
            slot = acquire_job_slot(directory, vendor, owner, label, args.cmd, slots)
            return execute_phase_lease(directory, ids, vendor, owner, label, args.cmd, cap, slot)
        chosen = acquire(directory, ids, args.gpus, vendor, owner, label, args.cmd, cap,
                         args.wait_for_lease, args.timeout)
        if chosen is None:
            if args.wait_for_lease:
                print('gpu-run: timed out waiting for a GPU lease', file=sys.stderr)
            else:
                print('gpu-run: GPU lease unavailable', file=sys.stderr)
            return 75
        return execute(vendor, chosen, args.cmd)
    except LeaseError as error:
        print('gpu-run: %s' % error, file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        print('gpu-run: interrupted', file=sys.stderr)
        return 130


def main_status(argv=None):
    try:
        parser = argparse.ArgumentParser(prog='gpu-status',
                                         description='Show GPU lease holders, ages, the waiting queue, '
                                                     'and phase-lease jobs.')
        parser.add_argument('--json', action='store_true', help='print a JSON object')
        args = parser.parse_args(sys.argv[1:] if argv is None else argv)
        vendor, ids = resolve_inventory()
        payload = report(lease_directory(), vendor, ids)
        if args.json:
            sys.stdout.write(json.dumps(payload, indent=2) + '\n')
        else:
            sys.stdout.write(format_status(payload))
        return 0
    except LeaseError as error:
        print('gpu-status: %s' % error, file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        print('gpu-status: interrupted', file=sys.stderr)
        return 130
