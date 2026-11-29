"""Prepare one isolated integer-path experiment on the historical C28 source."""
import argparse
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('checkout', type=Path)
parser.add_argument('variant', choices=['forwarding', 'l1d', 'l1i'])
args = parser.parse_args()
root = args.checkout.resolve()
assert subprocess.check_output(['git', '-C', root, 'rev-parse', 'HEAD'], text=True).strip() == '35b061f58bfb2c97eb143a00fdb35818e0a67594'
assert not subprocess.check_output(['git', '-C', root, 'status', '--porcelain', '-uno'])
dx = root / 'sources/misteross/boards/de25nano/pc386/i486dx'
if args.variant == 'forwarding':
    path = dx / 'derive.py'
    source = path.read_text()
    anchor = '    (LDFWD_BEFORE, LDFWD_AFTER, 1),\n'
    assert source.count(anchor) == 1
    path.write_text(source.replace(anchor, ''))
else:
    module = 'fes_i386_' + args.variant
    upstream = root / 'sources/misteross/cores/fes-common/rtl/i386' / (module + '.sv')
    target = module.replace('i386', 'i486dx')
    source = upstream.read_text()
    assert source.count('module ' + module + ' ') == 1
    (dx / (target + '.sv')).write_text(source.replace('module ' + module + ' ', 'module ' + target + ' '))
