#!/usr/bin/env python3
"""check_fit.py MODEL: Stage B's check fit for one RAM tester model, then its read-window report.

Run from sources/misteross as one Quartus Pro lease job (quartus_jobs.py run or
remote). Builds the model with build_ramtest_package --compile-only into
build/s3b/check-MODEL, then runs read_window.tcl with quartus_sta on that fit's
project, writing build/s3b/window-MODEL.tsv. The DE25 vendor package is taken
from whichever of the build hosts' locations holds it.
"""
import os
import subprocess
import sys
from pathlib import Path

QUARTUS = Path('/data/altera_pro/26.3/quartus')
VENDOR = [Path('/data/fes-vendor/de25/DE25-Nano_revB_v.1.0.0_ResourcePackage.zip'),
          Path('/data/fes-de25-1297-9b36e4729/DE25-Nano_revB_v.1.0.0_ResourcePackage.zip')]
LICENSE = Path.home() / '.altera.quartus/quartus2_lic.dat'
HERE = Path(__file__).resolve().parent


def main():
    model = sys.argv[1]
    vendor = next(path for path in VENDOR if path.is_file())
    output = Path('build/s3b') / ('check-' + model)
    env = dict(os.environ, QUARTUS_ROOTDIR=str(QUARTUS), LM_LICENSE_FILE=str(LICENSE))
    fit = subprocess.run([sys.executable, '-m', 'boards.de25nano.producers.build_ramtest_package',
                          '--quartus-root', str(QUARTUS), '--vendor-archive', str(vendor),
                          '--license-file', str(LICENSE), '--model', model, '--compile-only',
                          '--output', str(output)], env=env)
    print('FIT EXIT', fit.returncode, flush=True)
    project = output / 'signoff/combined/hps/project'
    window = Path('build/s3b') / ('window-' + model + '.tsv')
    sta = subprocess.run([str(QUARTUS / 'bin/quartus_sta'), '-t', str(HERE / 'read_window.tcl'),
                          str(project.resolve()), 'golden_top', str(window.resolve())], env=env)
    print('STA EXIT', sta.returncode, flush=True)
    return fit.returncode or sta.returncode


if __name__ == '__main__':
    sys.exit(main())
