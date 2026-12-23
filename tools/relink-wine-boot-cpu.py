#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Incrementally relink proven boot inputs after rebuilding the native CPU provider.

Only objects declared by the CPU producer may differ. Every other input remains
hash-verified. Both strict links and SELF creation run before new hashes are
published; this does not claim Wine boot or console acceptance.
"""
from pathlib import Path
import datetime
import hashlib
import json
import os
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    work = ROOT/'build/wine-boot'
    report = work/'link-report.json'
    base = json.loads(report.read_text())
    cpu_path = ROOT/'out/wow64native-ps4/manifest.json'
    cpu = json.loads(cpu_path.read_text())
    if cpu['builder_sha256'] != sha(ROOT/'tools/build-wow64native-ps4.py'):
        raise SystemExit('CPU producer differs from its builder')
    changed = {name for name, digest in base['object_hashes'].items() if sha(ROOT/name) != digest}
    if not changed or not changed <= cpu['unix_objects'].keys():
        raise SystemExit('Expected only rebuilt CPU objects, got: '+repr(sorted(changed)))
    for name, digest in cpu['unix_objects'].items():
        if sha(ROOT/name) != digest:
            raise SystemExit('CPU object differs from its producer: '+name)
    for command in (base['command'], base['bootstrap_command']):
        if Path(command[0]).name != 'ld.lld' or '--no-undefined' not in command:
            raise SystemExit('Expected a strict existing linker recipe')
        target = Path(command[command.index('-o')+1])
        if not target.is_relative_to(work):
            raise SystemExit('Link output is outside the private boot directory')
    token = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
    evidence = work/('cpu-relink-'+token)
    evidence.mkdir(exist_ok=False)
    shutil.copy2(report, evidence/'previous-link-report.json')
    previous_hash = sha(report)
    for label, command in (('unix', base['command']), ('bootstrap', base['bootstrap_command'])):
        with (evidence/(label+'.log')).open('w') as output:
            subprocess.run(command, cwd=ROOT, stdout=output, stderr=subprocess.STDOUT, check=True)
    sdk = ROOT/'.deps/sdk/OpenOrbis/PS4Toolchain'
    subprocess.run([str(sdk/'bin/linux/create-fself'), '-in='+str(work/'bootstrap.elf'),
                    '-out='+str(work/'bootstrap.oelf'), '--eboot', str(work/'eboot.bin'),
                    '--paid', '0x3800000000000011'], check=True,
                   env=dict(os.environ, OO_PS4_TOOLCHAIN=str(sdk)))
    result = dict(base, status='linked-unvalidated', exit_code=0, bootstrap_exit_code=0,
                  undefined_symbols=[], Wine_booted=False, hardware_status='pending')
    result['object_hashes'] = {name: sha(ROOT/name) for name in base['object_hashes']}
    result['bootstrap_sha256'] = sha(work/'eboot.bin')
    result['incremental_cpu_relink'] = {
        'previous_report_sha256': previous_hash, 'cpu_manifest_sha256': sha(cpu_path),
        'changed_inputs': sorted(changed), 'tool_sha256': sha(Path(__file__)),
        'evidence': str(evidence.relative_to(ROOT)),
        'ntdll_sha256': sha(work/'ntdll.so'), 'bootstrap_elf_sha256': sha(work/'bootstrap.elf')}
    (evidence/'result.json').write_text(json.dumps(result, indent=2)+'\n')
    report.write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps(result['incremental_cpu_relink'], indent=2))


if __name__ == '__main__':
    main()
