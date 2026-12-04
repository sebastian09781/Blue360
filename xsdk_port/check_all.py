#!/usr/bin/env python3
"""Run host compatibility regressions and optionally verify an xSDK binary."""
import argparse
import json
from pathlib import Path
import subprocess
import sys
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--xex', type=Path)
parser.add_argument('--elf', type=Path)
parser.add_argument('--nm')
parser.add_argument('--report', type=Path)
args = parser.parse_args()
if any([args.xex, args.elf, args.nm]) and not all([args.xex, args.elf, args.nm]):
    parser.error('--xex, --elf and --nm must be supplied together')
root = Path(__file__).resolve().parent.parent
checks = ['check_port_323', 'check_classic_links', 'check_reconnect', 'check_hid',
          'check_worker_policy', 'check_io', 'check_ui_cache', 'check_audio']
commands = [(name, [sys.executable, str(root/'xsdk_port'/(name+'.py'))]) for name in checks]
if args.xex:
    commands.append(('check_build', [sys.executable, str(root/'xsdk_port/check_build.py'),
        str(args.xex.resolve()), '--def-file', str(root/'src/bt360.def'),
        '--nm', args.nm, '--elf', str(args.elf.resolve())]))
results = []
for name, command in commands:
    started = time.monotonic()
    result = subprocess.run(command, cwd=root, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    results.append({'check': name, 'returncode': result.returncode,
                    'seconds': round(time.monotonic()-started, 3), 'output': result.stdout})
    print(name+(': PASS' if result.returncode == 0 else ': FAIL'), flush=True)
    if result.returncode:
        print(result.stdout, flush=True)
        break
passed = len(results) == len(commands) and all(r['returncode'] == 0 for r in results)
if args.report:
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps({'all_passed': passed, 'results': results}, indent=2)+'\n')
raise SystemExit(0 if passed else 1)
