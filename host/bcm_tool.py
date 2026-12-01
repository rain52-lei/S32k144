"""Classic CAN BCM bench controller and ISO-TP/UDS programmer. UTF-8."""
import argparse
from collections import deque
import hashlib
import json
from pathlib import Path
import struct
import sys
import threading
import time
import zlib

RX_ID, TX_ID = 0x7E8, 0x7E0


def crc8(data):
    value = 255
    for byte in data:
        value ^= byte
        for _ in range(8):
            value = ((value << 1) ^ (0x1d if value & 128 else 0)) & 255
    return value ^ 255


def protected(payload, counter):
    if len(payload) != 6:
        raise ValueError('BCM payload must contain exactly six application bytes')
    data = bytes(payload) + bytes([counter & 255])
    return data + bytes([crc8(data)])


def teaching_key(seed):
    value = seed ^ 0x5A32BC14
    return ((value << 7) | (value >> 25)) & 0xffffffff


class UdsError(RuntimeError):
    pass


class IsoTp:
    """Normal addressing, Classic CAN, <=256 bytes, one outstanding request."""
    def __init__(self, bus, can_module, log=None, tx_id=TX_ID, rx_id=RX_ID):
        self.bus, self.can, self.log = bus, can_module, log
        self.tx_id, self.rx_id = tx_id, rx_id
        self.messages = deque(maxlen=256)

    def send_frame(self, data):
        data = bytes(data).ljust(8, b'\0')
        self.bus.send(self.can.Message(arbitration_id=self.tx_id, data=data,
                                        is_extended_id=False), timeout=1)
        self.record('TX', self.tx_id, data)

    def record(self, direction, identifier, data):
        if self.log:
            self.log.write(json.dumps({'t': time.monotonic(), 'direction': direction,
                'id': identifier, 'data': bytes(data).hex()}) + '\n')
            self.log.flush()

    def recv_frame(self, deadline):
        while time.monotonic() < deadline:
            msg = self.bus.recv(min(0.05, max(0, deadline - time.monotonic())))
            if msg is None:
                continue
            if msg.is_error_frame or msg.is_extended_id or msg.is_remote_frame or msg.is_fd:
                continue
            data = bytes(msg.data)
            if not 1 <= len(data) <= 8:
                continue
            self.record('RX', msg.arbitration_id, data)
            if msg.arbitration_id == self.rx_id:
                return data
            self.messages.append((msg.arbitration_id, data))
        raise TimeoutError('等待 ECU 超时：请核对运行镜像和 500 kbit/s 设置')

    def flow(self, deadline):
        waits = 0
        while True:
            p = self.recv_frame(deadline)
            if len(p) < 3 or p[0] >> 4 != 3:
                raise UdsError('Expected ISO-TP Flow Control')
            status = p[0] & 15
            if status == 1:
                waits += 1
                if waits > 3:
                    raise UdsError('ISO-TP WAIT limit exceeded')
                continue
            if status != 0:
                raise UdsError('ECU rejected ISO-TP transfer')
            st = p[2]
            if st <= 127:
                delay = st / 1000
            elif 0xf1 <= st <= 0xf9:
                delay = (st - 0xf0) / 10000
            else:
                raise UdsError('Reserved STmin')
            # Extra 1 ms also accommodates USB scheduling and single ECU RX mailbox.
            return p[1], max(0.001, delay + 0.001)

    def send(self, payload):
        if not 1 <= len(payload) <= 256:
            raise ValueError('UDS payload must contain 1..256 bytes')
        if len(payload) <= 7:
            self.send_frame(bytes([len(payload)]) + payload)
            return
        self.send_frame(bytes([0x10 | len(payload) >> 8, len(payload) & 255]) + payload[:6])
        pos, sequence, count = 6, 1, 0
        block, delay = self.flow(time.monotonic() + 2)
        while pos < len(payload):
            time.sleep(delay)
            self.send_frame(bytes([0x20 | sequence]) + payload[pos:pos + 7])
            pos += 7
            sequence = (sequence + 1) & 15
            count += 1
            if pos < len(payload) and block and count == block:
                block, delay = self.flow(time.monotonic() + 2)
                count = 0

    def receive(self, timeout=2):
        deadline = time.monotonic() + timeout
        p = self.recv_frame(deadline)
        if not p:
            raise UdsError('Empty ISO-TP frame')
        kind = p[0] >> 4
        if kind == 0:
            size = p[0] & 15
            if not 1 <= size <= 7 or len(p) < size + 1:
                raise UdsError('Invalid Single Frame')
            return p[1:size + 1]
        if kind != 1 or len(p) != 8:
            raise UdsError('Expected First Frame')
        size = (p[0] & 15) << 8 | p[1]
        if not 7 < size <= 256:
            self.send_frame(b'\x32\x00\x00')
            raise UdsError('ISO-TP receive capacity exceeded')
        data, sequence, block = bytearray(p[2:]), 1, 0
        self.send_frame(b'\x30\x08\x05')
        while len(data) < size:
            p = self.recv_frame(min(deadline, time.monotonic() + 2))
            needed = min(7, size - len(data))
            if len(p) < needed + 1 or p[0] != 0x20 | sequence:
                raise UdsError('ISO-TP CF sequence/length error')
            data.extend(p[1:needed + 1])
            sequence = (sequence + 1) & 15
            block += 1
            if block == 8 and len(data) < size:
                self.send_frame(b'\x30\x08\x05')
                block = 0
        return bytes(data)

    def request(self, payload, timeout=3, overall=30):
        payload = bytes(payload)
        self.send(payload)
        deadline = time.monotonic() + overall
        while time.monotonic() < deadline:
            result = self.receive(min(timeout, max(0.01, deadline - time.monotonic())))
            if result[:2] == bytes([0x7f, payload[0]]):
                if len(result) != 3:
                    raise UdsError('Malformed Negative Response')
                if result[2] == 0x78:
                    continue
                raise UdsError('UDS SID 0x%02X NRC 0x%02X' % (payload[0], result[2]))
            if not result or result[0] != (payload[0] + 0x40):
                raise UdsError('Unexpected UDS response: ' + result.hex(' '))
            # SID相同并不代表属于本次请求：核对DID、子功能、例程或块序号。
            echo_length = {0x10: 1, 0x11: 1, 0x19: 1, 0x22: 2, 0x2e: 2,
                           0x27: 1, 0x31: 3, 0x36: 1, 0x3e: 1}.get(payload[0], 0)
            if echo_length:
                expected = bytearray(payload[1:1 + echo_length])
                if expected and payload[0] in (0x10, 0x11, 0x19, 0x27, 0x31, 0x3e):
                    expected[0] &= 0x7f
                if len(expected) != echo_length or result[1:1 + echo_length] != expected:
                    raise UdsError('UDS response does not match this request: ' + result.hex(' '))
            return result
        raise TimeoutError('UDS response pending 超过总等待时间')

    def unlock(self):
        seed = self.request(b'\x27\x01')
        if len(seed) != 6 or seed[:2] != b'\x67\x01':
            raise UdsError('Invalid security seed response')
        key = teaching_key(int.from_bytes(seed[2:], 'big'))
        self.request(b'\x27\x02' + key.to_bytes(4, 'big'))


class Publisher:
    """Keep all four request channels alive at 100 ms; no receive thread."""
    def __init__(self, bus, can_module, ignition=0, turn=0, head=0, brightness=70,
                 auto=0, lock=0, window=0, target=0, wiper=0, interval=20):
        self.bus, self.can = bus, can_module
        self.payloads = {
            0x100: [ignition, 0, 120, 0, 0, 0],
            0x110: [turn, head, brightness, auto, 0, 0],
            0x120: [lock, window, target, int(time.time()) & 255, 0, 0],
            0x130: [wiper, interval, 0, 0, 0, 0]}
        self.stop_event = threading.Event()
        self.error = None
        self.thread = threading.Thread(target=self.run, daemon=True)

    def run(self):
        counters = {key: 0 for key in self.payloads}
        try:
            while not self.stop_event.is_set():
                for identifier, payload in self.payloads.items():
                    self.bus.send(self.can.Message(arbitration_id=identifier,
                        data=protected(payload, counters[identifier]), is_extended_id=False), timeout=1)
                    counters[identifier] = (counters[identifier] + 1) & 255
                self.stop_event.wait(0.1)
        except Exception as error:
            self.error = error
            self.stop_event.set()

    def __enter__(self):
        self.thread.start()
        try:
            # 新进程counter从0开始，留出500ms旧基线过期和一个100ms发送周期。
            time.sleep(0.65)
            if self.error:
                raise self.error
        except BaseException:
            self.stop_event.set()
            self.thread.join(timeout=2)
            raise
        return self

    def __exit__(self, *args):
        self.stop_event.set()
        self.thread.join(timeout=2)
        if self.error and not any(args):
            raise self.error


def decode(identifier, data):
    if len(data) != 8 or crc8(data[:7]) != data[7]:
        return None
    if identifier == 0x200:
        return {'left': bool(data[0] & 1), 'right': bool(data[0] & 2),
                'low': bool(data[0] & 4), 'high': bool(data[0] & 8), 'brightness': data[1]}
    if identifier == 0x210:
        return {'locked_estimated': data[0], 'window_percent': data[1], 'direction': data[2],
                'LIN_online': bool(data[5] & 1), 'simulated_position': bool(data[5] & 2)}
    if identifier == 0x220:
        return {'active_faults': hex(data[0]), 'stored_faults': hex(data[2]), 'nv_loaded': data[5]}
    if identifier == 0x300:
        return {'uptime_ms': int.from_bytes(data[:4], 'big'), 'major': data[4],
                'slot': data[5] & 1, 'bootloader': bool(data[5] & 128)}
    return None


def monitor(bus, duration, log=None):
    end = time.monotonic() + duration
    while time.monotonic() < end:
        msg = bus.recv(0.1)
        if msg is None or msg.is_extended_id or msg.is_error_frame:
            continue
        result = decode(msg.arbitration_id, bytes(msg.data))
        if result is not None:
            print('%03X %s' % (msg.arbitration_id, json.dumps(result, ensure_ascii=False)))
        if log:
            log.write(json.dumps({'id': msg.arbitration_id, 'data': bytes(msg.data).hex()}) + '\n')


def load_bundle(manifest_path):
    manifest_path = Path(manifest_path).resolve()
    manifest = json.loads(manifest_path.read_text(encoding='utf-8'))
    if manifest.get('schema') != 1 or manifest.get('board') != 'JS-S32K144-0103-Q100':
        raise ValueError('升级包硬件型号或格式不匹配')
    if (type(manifest.get('version')) is not int or not 0 <= manifest['version'] <= 0xffffffff or
            not isinstance(manifest.get('version_text'), str) or not manifest['version_text']):
        raise ValueError('升级包缺少有效版本信息')
    verified = {}
    for address in (0x10000, 0x44000):
        descriptor = manifest.get('images', {}).get(str(address))
        if not isinstance(descriptor, dict) or not isinstance(descriptor.get('file'), str):
            raise ValueError('升级包须包含A/B两个槽位的镜像')
        name = Path(descriptor['file'])
        if name.name != str(name):
            raise ValueError('Invalid image filename')
        path = manifest_path.parent / name
        if not 1024 <= path.stat().st_size <= 0x34000:
            raise ValueError('镜像大小超出槽位')
        image = path.read_bytes()
        if (len(image) != descriptor.get('size') or zlib.crc32(image) != descriptor.get('crc32') or
                hashlib.sha256(image).hexdigest() != descriptor.get('sha256')):
            raise ValueError('升级包文件大小/CRC/SHA256 校验失败')
        sp, pc = struct.unpack_from('<II', image)
        if (not 0x1fff8000 <= sp <= 0x20006f00 or sp % 8 or not pc & 1 or
                not address <= (pc & ~1) < address + len(image)):
            raise ValueError('镜像链接地址/复位向量错误')
        verified[address] = descriptor, image
    return manifest, verified


def program(tp, manifest_path):
    # 先在本地校验整包，再改变ECU会话；坏文件不会把正常APP留在Boot中。
    manifest, verified = load_bundle(manifest_path)
    # Enter application programming mode, wait for reset, then establish Boot session again.
    print('进入编程会话（IGN OFF / 速度0）')
    tp.request(b'\x10\x02')
    time.sleep(2.5)
    tp.request(b'\x10\x02')
    tp.unlock()
    info = tp.request(b'\x22\xf1\xb0')
    if len(info) != 17 or info[4] != 255:
        raise UdsError('ECU 元数据异常或已有待确认镜像，请先正常重启完成确认/回退')
    address = int.from_bytes(info[5:9], 'big')
    if address not in verified:
        raise ValueError('升级包缺少 ECU 当前非活动槽的镜像')
    descriptor, image = verified[address]
    if not 1024 <= len(image) <= min(0x34000, int.from_bytes(info[9:13], 'big')):
        raise ValueError('镜像超出 ECU 槽位')
    print('擦除非活动槽 0x%08X，保留旧镜像' % address)
    tp.request(b'\x31\x01\xff\x00', overall=60)
    reply = tp.request(b'\x34\x00\x44' + struct.pack('>II', address, len(image)))
    if reply != b'\x74\x20\x00\x82':
        raise UdsError('Unexpected maximum transfer block size')
    for index, offset in enumerate(range(0, len(image), 128)):
        sequence = (index + 1) & 255
        query = bytes([0x36, sequence]) + image[offset:offset + 128]
        # Repeat a block only for a missing response; ECU deduplicates completed block writes.
        try:
            reply = tp.request(query)
        except TimeoutError:
            reply = tp.request(query)
        if reply != bytes([0x76, sequence]):
            raise UdsError('Transfer block acknowledgement mismatch')
        if index % 32 == 0:
            print('下载 %d / %d 字节' % (min(offset + 128, len(image)), len(image)))
    tp.request(b'\x37')
    tp.request(b'\x31\x01\xff\x01' + struct.pack('>II', descriptor['crc32'], manifest['version']))
    print('CRC通过，重启并等待新 APP 自检确认')
    tp.request(b'\x11\x01')
    time.sleep(3)
    version = tp.request(b'\x22\xf1\x80')[3:].decode('ascii')
    info = tp.request(b'\x22\xf1\xb0')
    if info[3] != (address == 0x44000) or version != manifest['version_text']:
        raise UdsError('新 APP 未确认启动，可能已回退；当前版本：' + version)
    print('升级并确认成功：%s，槽 %s' % (version, 'B' if info[3] else 'A'))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--interface', default='pcan', help='python-can backend: pcan/slcan/canalystii/socketcan/...')
    parser.add_argument('--channel', default='PCAN_USBBUS1')
    parser.add_argument('--log', help='JSONL log file; prefer a G: path')
    sub = parser.add_subparsers(dest='command', required=True)
    body = sub.add_parser('body', help='Send protected commands at 100 ms and print status')
    body.add_argument('--ignition', type=int, choices=[0, 1], default=1)
    body.add_argument('--turn', type=int, choices=range(4), default=0)
    body.add_argument('--head', type=int, choices=range(4), default=0)
    body.add_argument('--brightness', type=int, choices=range(101), default=70)
    body.add_argument('--auto', type=int, choices=[0, 1], default=0)
    body.add_argument('--lock', type=int, choices=range(3), default=0)
    body.add_argument('--window', type=int, choices=range(3), default=0)
    body.add_argument('--target', type=int, choices=range(101), default=0)
    body.add_argument('--wiper', type=int, choices=range(4), default=0)
    body.add_argument('--interval', type=int, choices=range(5, 101), default=20)
    body.add_argument('--seconds', type=float, default=20)
    status = sub.add_parser('status'); status.add_argument('--seconds', type=float, default=10)
    uds = sub.add_parser('uds'); uds.add_argument('hex_payload')
    sub.add_parser('smoke', help='Read VIN/version/status in extended session')
    flash = sub.add_parser('flash'); flash.add_argument('manifest')
    options = parser.parse_args(argv)
    try:
        import can
    except ImportError:
        parser.error('缺少 python-can。按 README 安装到 G 盘虚拟环境后运行。')
    bus = can.Bus(interface=options.interface, channel=options.channel, bitrate=500000)
    log = None
    try:
        if options.log:
            path = Path(options.log); path.parent.mkdir(parents=True, exist_ok=True)
            log = path.open('a', encoding='utf-8')
        tp = IsoTp(bus, can, log)
        if options.command == 'body':
            keys = ('ignition', 'turn', 'head', 'brightness', 'auto', 'lock', 'window', 'target', 'wiper', 'interval')
            with Publisher(bus, can, **{k: getattr(options, k) for k in keys}):
                monitor(bus, options.seconds, log)
        elif options.command == 'status':
            monitor(bus, options.seconds, log)
        elif options.command == 'uds':
            print(tp.request(bytes.fromhex(options.hex_payload)).hex(' ').upper())
        elif options.command == 'smoke':
            tp.request(b'\x10\x03')
            for query in ('22 F1 80', '22 F1 90', '22 F1 A0', '19 02 FF'):
                print(query + ' -> ' + tp.request(bytes.fromhex(query)).hex(' ').upper())
        elif options.command == 'flash':
            with Publisher(bus, can, ignition=0):
                program(tp, options.manifest)
    finally:
        bus.shutdown()
        if log:
            log.close()


if __name__ == '__main__':
    try:
        main()
    except (UdsError, TimeoutError, ValueError, OSError) as error:
        print('失败：' + str(error), file=sys.stderr)
        sys.exit(1)
