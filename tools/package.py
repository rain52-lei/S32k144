"""Generate initial J-Link image and slot-specific UDS update files."""
from pathlib import Path
import hashlib
import json
import struct
import zlib
import re

ROOT = Path(__file__).resolve().parents[1]
SLOTS = (0x10000, 0x44000)
SLOT_SIZE = 0x34000
CONFIG = (ROOT / 'include/app_config.h').read_text(encoding='utf-8')
VERSION = int(re.search(r'#define BCM_VERSION\s+(0x[0-9A-Fa-f]+)', CONFIG).group(1), 16)
VERSION_TEXT = re.search(r'#define BCM_VERSION_TEXT\s+"([^"]+)"', CONFIG).group(1)


def validate_image(data, base):
    if not 1024 <= len(data) <= SLOT_SIZE:
        raise ValueError('image exceeds slot or is too short')
    sp, pc = struct.unpack_from('<II', data)
    if not 0x1FFF8000 <= sp <= 0x20006F00 or sp % 8:
        raise ValueError('invalid stack pointer')
    if not pc & 1 or not base <= (pc & ~1) < base + len(data):
        raise ValueError('image linked for wrong slot')


def metadata(image):
    data = bytearray(b'\xff' * 128)
    data[:4] = b'BCBT'
    struct.pack_into('>I', data, 4, 1)
    data[8:12] = bytes([1, 0, 255, 0])
    struct.pack_into('>III', data, 16, len(image), zlib.crc32(image), VERSION)
    struct.pack_into('>III', data, 28, 0, 0, 0)
    struct.pack_into('>I', data, 112, zlib.crc32(data[:112]))
    data[120:] = b'COMMITOK'
    return data


def hex_line(address, kind, data):
    record = bytes([len(data), address >> 8, address & 255, kind]) + data
    return ':' + (record + bytes([-sum(record) & 255])).hex().upper()


def write_hex(path, regions):
    lines, previous = [], None
    end = 0
    for base, data in sorted(regions):
        if base < end:
            raise ValueError('overlapping image regions')
        end = base + len(data)
        for offset in range(0, len(data), 16):
            address = base + offset
            upper = address >> 16
            if previous != upper:
                lines.append(hex_line(0, 4, struct.pack('>H', upper)))
                previous = upper
            lines.append(hex_line(address & 0xffff, 0, data[offset:offset + 16]))
    lines.append(':00000001FF')
    path.write_text('\n'.join(lines) + '\n', encoding='ascii')


def main():
    out = ROOT / 'build/release'
    out.mkdir(parents=True, exist_ok=True)
    boot = (ROOT / 'build/boot/bcm_boot.bin').read_bytes()
    if len(boot) > 0x10000 or boot[0x40c] & 3 != 2:
        raise ValueError('boot slot overflow or unsafe Flash security configuration')
    manifest = {'schema': 1, 'board': 'JS-S32K144-0103-Q100',
                'version': VERSION, 'version_text': VERSION_TEXT,
                'slot_size': SLOT_SIZE, 'images': {}}
    images = []
    for slot, base in enumerate(SLOTS):
        name = 'bcm_app_' + ('a' if slot == 0 else 'b') + '.bin'
        data = (ROOT / ('build/app_a' if slot == 0 else 'build/app_b') / name).read_bytes()
        validate_image(data, base)
        (out / name).write_bytes(data)
        images.append(data)
        manifest['images'][str(base)] = {'file': name, 'size': len(data),
            'crc32': zlib.crc32(data), 'sha256': hashlib.sha256(data).hexdigest()}
    write_hex(out / 'bcm_factory.hex', [(0, boot), (SLOTS[0], images[0]),
                                      (0x78000, metadata(images[0]))])
    (out / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    (out / 'initial_flash.jlink').write_text(
        'ExitOnError 1\ndevice S32K144\nsi SWD\nspeed 1000\nconnect\nr\nh\n'
        'erase 0 0 noreset\nloadfile bcm_factory.hex 0 noreset\n'
        'verifybin ../boot/bcm_boot.bin 0x00000000\n'
        'verifybin bcm_app_a.bin 0x00010000\nr\ng\nexit\n', encoding='ascii')
    print('Packaged initial factory HEX and both upgrade slots: ' + str(out))


if __name__ == '__main__':
    main()
