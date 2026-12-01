"""Check linked addresses, RAM Flash command, bounds and UTF-8 delivery files."""
from pathlib import Path
import ast
import hashlib
import json
import os
import re
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[1]
ARM = Path(os.environ.get('S32K_GCC', 'G:/S32D/S32DS/build_tools/gcc_v6.3/gcc-6.3-arm32-eabi/bin/arm-none-eabi-gcc.exe'))
manifest = json.loads((ROOT / 'build/release/manifest.json').read_text(encoding='utf-8'))
report = {'board': manifest['board'], 'version': manifest['version_text'], 'images': {},
          'hardware_acceptance_complete': False}
for variant, base, limit in [('boot', 0, 0x10000), ('app_a', 0x10000, 0x34000), ('app_b', 0x44000, 0x34000)]:
    folder = ROOT / 'build' / variant
    data = (folder / ('bcm_' + variant + '.bin')).read_bytes()
    assert len(data) <= limit
    sp, pc = struct.unpack_from('<II', data)
    assert sp == 0x20006F00 and pc & 1 and base <= (pc & ~1) < base + len(data)
    report['images'][variant] = {'bytes': len(data), 'base': hex(base),
        'stack_pointer': hex(sp), 'reset_handler': hex(pc), 'crc32': hex(zlib.crc32(data)),
        'sha256': hashlib.sha256(data).hexdigest()}
    if variant == 'boot':
        symbols = subprocess.check_output([str(ARM.parent / 'arm-none-eabi-nm.exe'), '-an',
            str(folder / 'bcm_boot.elf')], text=True)
        match = re.search(r'^([0-9a-fA-F]+)\s+[tT]\s+FLASH_DRV_CommandSequence(?:\.[^\s]+)?$', symbols, re.M)
        assert match, 'RAM Flash command must not disappear or be inlined into Flash'
        address = int(match.group(1), 16)
        assert 0x1FFF8000 <= address < 0x20006F00
        report['flash_command_ram_address'] = hex(address)
        assert data[0x40c] & 3 == 2
count = 0
for name in ('src', 'include', 'Sources', 'host', 'tools', 'tests', 'examples', 'Documentation', 'network'):
    for path in (ROOT / name).rglob('*'):
        if path.suffix.lower() in ('.c', '.h', '.py', '.md', '.txt', '.ps1', '.dbc', '.ld'):
            content = path.read_text(encoding='utf-8', errors='strict')
            assert '\ufffd' not in content, 'Damaged Unicode in ' + str(path)
            if path.suffix == '.py':
                ast.parse(content, filename=str(path))
            count += 1
report['utf8_files_checked'] = count
evidence = ROOT / 'Documentation/hardware_evidence.json'
if evidence.exists():
    proof = json.loads(evidence.read_text(encoding='utf-8'))
    same_build = all(report['images'][name]['sha256'] == digest
                     for name, digest in proof['firmware_sha256'].items())
    report['hardware_evidence_matches_build'] = same_build
    if same_build:
        report['hardware_checks_passed'] = proof['passed']
(ROOT / 'build/release/artifact_checks.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
print('Artifact checks passed: 3 image bounds/vectors, RAM Flash command, UTF-8 files: ' + str(count))
