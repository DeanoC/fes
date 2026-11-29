"""Build and run one C28 Quake timedemo arm with the board's CPU identity."""
import argparse
import os
from pathlib import Path
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
for name in ('source', 'output', 'drives', 'cache-root'):
    parser.add_argument('--' + name, type=Path, required=True)
args = parser.parse_args()
root = args.source.resolve() / 'sources/misteross'
out = args.output.resolve()
out.mkdir(parents=True)
sys.path[:0] = [str(root.parent.parent / 'docs/validation/2026-11-25-de25-486dx-clock'), str(root)]
import sim_games as g
from boards.de25nano.pc386 import build
from boards.de25nano.pc386.i486dx import derive
from scripts import fes_i486_oracle as oracle, i386_verilator, sim_fes_pc386 as sim

disk = (args.drives / 'bench.img').resolve()
assert g.sha(disk) == g.DRIVES['bench']
board = build.machine_parameters('486dx')
assert board['I486'] == board['X87_PRESENT'] == 1
clock, rates = build.model_clock('486dx')['clock'], build.guest_rates('486dx')
machine, presenter = g.machine_sources(sim.MACHINE_RTL, root, out,
    build.record_parameters(root, '486dx').get('loaded_rearm_cycles'))
media = g.ata_only_media(root, machine)
sim.OUTPUT = out / 'build'
v = i386_verilator.locate(args.cache_root.resolve())
os.environ.pop('VERILATOR_ROOT', None)
bench = g.adapt_bench(sim.CORE / 'sim', out, clock, rates, media)
markers = Path(__file__).with_name('board_quake_markers.inc').read_text()
anchor = '            if (prof) prof->retire('
assert bench.read_text().count(anchor) == 1
bench.write_text(bench.read_text().replace(anchor, markers + anchor))
images = sim.firmware.images(True, 3)
linked = oracle.link_inputs(3, True)
audio = sim.verilate(str(v.path), 'audio', 'pc386_audio', sim.AUDIO_RTL, None, [], 3,
                     {k: rates[k] for k in ('US_N', 'US_D', 'OPL2_N', 'OPL2_D')})
rtl = derive.sim_sources(out / 'derived', root)
cpu = sim.verilate(str(v.path), 'dx', 'fes_i386_cpu', rtl + (sim.CORE / 'sim/cpu_profile.vlt',),
                   None, [], 3, {'I486': "1'b1"})
sim.write_cpu_profile_layout(cpu.parent)
machine_rates = {k: rates[k] for k in ('ATA_RESET_CLOCKS', *(
    f'{dev}_{part}' for dev in g.MACHINE_RATES for part in ('N', 'D')))}
binary = sim.verilate(str(v.path), 'dx', 'pc386_machine', machine, bench,
    [*linked, cpu, audio, sim.NUKED / 'opl3.c'], 3, machine_rates, (audio.parent, cpu.parent))
g.save(out / 'inputs.json', dict(source=subprocess.check_output(['git','-C',root,'rev-parse','HEAD'],
       text=True).strip(), cpu_archive=g.sha(cpu), machine_binary=g.sha(binary), bench=g.sha(bench),
       clock_hz=str(clock), board=board, oracle=oracle.build_record(linked), verilator=v.record(),
       firmware={k:g.sha(p) for k,p in images.items()}, disk=g.sha(disk)))
g.replay('quake', 'dx', binary, images, disk, out, media)
from scripts import pc386_cpu_profile
assert g.analyze_workload('quake', 'dx', out, pc386_cpu_profile)['pass']
