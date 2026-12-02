#!/usr/bin/env python3
"""Boot the P5 on the DE25 AT machine and DDR window in host simulation."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

CORE = Path(__file__).resolve().parents[1]
ROOT = CORE.parents[1]
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(CORE))
import at_machine
from boards.de25nano.pc386 import build, sim as board
from boards.de25nano.pcp5 import clocks, lean

sim = board.sim


def sources(output):
    # Select the motherboard without adding a 486 execution engine or read cache.
    swap = board.derived_sources(output)
    selected = {path.name: dest.read_bytes() for path, dest in swap.items()}
    rtc = sim.CORE / 'rtl/pc386_rtc.sv'
    swap[rtc] = output / rtc.name
    selected[rtc.name] = rtc.read_bytes()
    selected = lean.configure(selected)
    selected['pc386_system.sv'] = at_machine.connect(selected['pc386_system.sv'], at_machine.CONNECTION.read_bytes())
    for original, derived in swap.items():
        derived.write_bytes(selected[original.name])
    guard = output / board.COMMON_GUARD.name
    guard.write_bytes(board.derive.retarget_window_guard(board.COMMON_GUARD.read_bytes())[0])
    shared = ROOT / 'cores/fes-common/rtl/i386'
    packages = [shared/'fes_i386_pkg.sv', shared/'fes_i386_tlb.sv', *(shared/f'fes_x87_{part}.sv'
                for part in ('pkg', 'fast', 'slow', 'core', 'round', 'trans_pkg', 'trans_rom', 'trans'))]
    motherboard = [swap.get(p,p) for p in sim.SYSTEM_RTL if p not in sim.CPU_RTL]
    return (*packages, *sorted((CORE/'rtl').glob('*.sv')), *motherboard, *board.DE25_RTL, guard)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--disk', type=Path, help='read-only partitioned DOS image, defaults to the locked FreeDOS disk')
    parser.add_argument('--build-only', action='store_true')
    parser.add_argument('--download', action='store_true', help='provision the locked firmware/disk if missing')
    parser.add_argument('--jobs', type=int, default=4)
    parser.add_argument('--clock', choices=clocks.PROFILES, default=clocks.DEFAULT_PROFILE, help='machine PLL and AT device rates')
    args = parser.parse_args()
    sim.OUTPUT = ROOT / 'build/sim/fes-pcp5'
    rom = ROOT / 'build/firmware/pc386/pc386-rom.hex'
    if not rom.exists():
        sim.firmware.write_rom_hex(sim.firmware.images(args.download,args.jobs))
    build.sealer.check_rom(ROOT)
    selected = sources(sim.OUTPUT/'machine-src/rtl')
    with clocks.select(build, args.clock) as selected_clock:
        parameters = {**build.machine_parameters('486dx'), 'ROM_HEX': f'"{rom}"', 'I486': "1'b1"}
    # Empty optional debug outputs are intentional on this simulation top.
    verilator = os.environ.get('VERILATOR', 'verilator')
    board_lint = (str(CORE/'sim/at_board_5054.vlt'),) if sim.verilator_supports_procassinit(verilator) else ()
    sim.verilate(verilator, 'machine', 'pc386_de25_sim', selected,
                 sim.CORE/'sim/system_tb.cpp', [], args.jobs, parameters,
                 include=(board.HERE/'generated',),
                 flags=(*board_lint, '-Wno-TIMESCALEMOD', '-Wno-PINCONNECTEMPTY', '--prefix','Vpc386_system',
                        '-CFLAGS','-DFES_PC386_DE25'), defines=('FES_PC386_DE25',))
    if args.build_only:
        return 0
    disk = args.disk.resolve() if args.disk else sim.freedos.image(args.download,args.jobs)
    command = [sim.OUTPUT/'machine/obj/Vpc386_system','--disk',disk,'--clock-hz',str(selected_clock['hz'])]
    return subprocess.call(command, cwd=ROOT)


if __name__ == '__main__':
    sys.exit(main())
