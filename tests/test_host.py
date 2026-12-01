import importlib.util
import json
from pathlib import Path
import struct
import subprocess
import shutil
import sys
import threading
import unittest
from unittest.mock import patch
from unittest.mock import Mock
import uuid
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'host'))
sys.path.insert(0, str(ROOT / 'tools'))
import bcm_tool as tool
import package
import can


class HostTests(unittest.TestCase):
    def test_first_install_never_resets_erased_security_field(self):
        commands = (ROOT / 'build/release/initial_flash.jlink').read_text().lower().splitlines()
        self.assertEqual(commands[0], 'exitonerror 1')
        erase = next(i for i, command in enumerate(commands) if command.startswith('erase'))
        load = next(i for i, command in enumerate(commands) if command.startswith('loadfile'))
        self.assertLess(erase, load)
        self.assertTrue(commands[erase].endswith('noreset'))
        self.assertTrue(commands[load].endswith('noreset'))
        self.assertNotIn('r', commands[erase:load])
        self.assertTrue(any(command.startswith('verifybin') for command in commands[load + 1:]))

    def test_crc_and_frames(self):
        self.assertEqual(tool.crc8(b'123456789'), 0x4b)
        self.assertEqual(zlib.crc32(b'123456789'), 0xcbf43926)
        for counter in range(256):
            frame = tool.protected([1, 0, 120, 0, 0, 0], counter)
            self.assertEqual(frame[6], counter)
            self.assertEqual(tool.crc8(frame[:7]), frame[7])
        self.assertEqual(tool.teaching_key(0x12345678), 0x03753624)

    def test_real_virtual_can_segmented_round_trip(self):
        name = str(uuid.uuid4())
        a, b = can.Bus(interface='virtual', channel=name), can.Bus(interface='virtual', channel=name)
        client = tool.IsoTp(a, can)
        server = tool.IsoTp(b, can, tx_id=tool.RX_ID, rx_id=tool.TX_ID)
        query, answer = bytes([0x36, 1]) + bytes(range(128)), bytes([0x76, 1]) + bytes(range(254))
        errors = []

        def run():
            try:
                self.assertEqual(server.receive(), query)
                server.send(b'\x7f\x36\x78')
                server.send(answer)
            except BaseException as error:
                errors.append(error)
        worker = threading.Thread(target=run)
        worker.start()
        try:
            self.assertEqual(client.request(query), answer)
            worker.join(5)
            self.assertFalse(worker.is_alive())
            self.assertFalse(errors, errors)
        finally:
            a.shutdown(); b.shutdown()

    def test_udsupgrade_bundle_and_slot_selection(self):
        version_text = json.loads((ROOT / 'build/release/manifest.json').read_text())['version_text']
        class Ecu:
            def __init__(self):
                self.content = bytearray()
                self.erased = self.reset = False
                self.sequence = 0
            def unlock(self):
                pass
            def request(self, q, **kwargs):
                if q[0] == 0x10:
                    return b'\x50\x02\0\x32\x01\xf4'
                if q == b'\x22\xf1\xb0':
                    return b'\x62\xf1\xb0' + bytes([int(self.reset), 255]) + struct.pack('>III', 0x44000, 0x34000, 0x20000)
                if q == b'\x31\x01\xff\x00':
                    self.erased = True
                    return b'\x71\x01\xff\x00'
                if q[0] == 0x34:
                    self_test.assertTrue(self.erased)
                    self.address, self.size = struct.unpack('>II', q[3:])
                    return b'\x74\x20\0\x82'
                if q[0] == 0x36:
                    self.sequence = (self.sequence + 1) & 255
                    self_test.assertEqual(q[1], self.sequence)
                    self.content.extend(q[2:])
                    return bytes([0x76, q[1]])
                if q == b'\x37':
                    self_test.assertEqual(len(self.content), self.size)
                    return b'\x77'
                if q[:4] == b'\x31\x01\xff\x01':
                    self_test.assertEqual(int.from_bytes(q[4:8], 'big'), zlib.crc32(self.content))
                    return b'\x71\x01\xff\x01'
                if q == b'\x11\x01':
                    self.reset = True
                    return b'\x51\x01'
                if q == b'\x22\xf1\x80':
                    return b'\x62\xf1\x80' + version_text.encode('ascii')
                raise AssertionError(q)
        self_test, ecu = self, Ecu()
        with patch.object(tool.time, 'sleep'), patch('builtins.print'):
            tool.program(ecu, ROOT / 'build/release/manifest.json')
        expected = (ROOT / 'build/release/bcm_app_b.bin').read_bytes()
        self.assertEqual(ecu.address, 0x44000)
        self.assertEqual(ecu.content, expected)
        self.assertTrue(ecu.reset)
        # More than 256 blocks exercises UDS block sequence rollover.
        self.assertGreater(len(expected), 128 * 256)

    def test_factory_layout_and_security(self):
        memory, upper = {}, 0
        for line in (ROOT / 'build/release/bcm_factory.hex').read_text().splitlines():
            record = bytes.fromhex(line[1:])
            self.assertEqual(sum(record) & 255, 0)
            length, address, kind = record[0], int.from_bytes(record[1:3], 'big'), record[3]
            if kind == 4:
                upper = int.from_bytes(record[4:6], 'big') << 16
            elif kind == 0:
                for offset, byte in enumerate(record[4:4 + length]):
                    self.assertNotIn(upper + address + offset, memory)
                    memory[upper + address + offset] = byte
        self.assertEqual(memory[0x40c] & 3, 2)
        self.assertEqual(bytes(memory[x] for x in range(0x78000, 0x78004)), b'BCBT')
        self.assertNotIn(0x44000, memory)
        meta = bytes(memory[x] for x in range(0x78000, 0x78080))
        self.assertEqual(meta[120:], b'COMMITOK')
        self.assertEqual(zlib.crc32(meta[:112]), int.from_bytes(meta[112:116], 'big'))

    def test_response_must_echo_this_request(self):
        cases = [
            (b'\x22\xf1\x80', b'\x62\xf1\x90old-data'),
            (b'\x10\x02', b'\x50\x03\0\x32\x01\xf4'),
            (b'\x36\x01\x55', b'\x76\x02'),
            (b'\x31\x01\xff\x00', b'\x71\x01\xff\x01')]
        for query, stale in cases:
            with self.subTest(query=query.hex()):
                client = tool.IsoTp(None, can)
                with patch.object(client, 'send'), patch.object(client, 'receive', return_value=stale):
                    with self.assertRaises(tool.UdsError):
                        client.request(query)

    def test_bad_bundle_is_rejected_before_touching_ecu(self):
        folder = ROOT / 'build/host' / ('bad_bundle_' + uuid.uuid4().hex)
        folder.mkdir(parents=True)
        manifest = json.loads((ROOT / 'build/release/manifest.json').read_text())
        for descriptor in manifest['images'].values():
            shutil.copyfile(ROOT / 'build/release' / descriptor['file'], folder / descriptor['file'])
        broken = folder / manifest['images'][str(0x44000)]['file']
        data = bytearray(broken.read_bytes()); data[100] ^= 1; broken.write_bytes(data)
        (folder / 'manifest.json').write_text(json.dumps(manifest), encoding='utf-8')
        client = Mock()
        client.request.side_effect = [b'\x50\x02', b'\x50\x02',
            b'\x62\xf1\xb0\x00\xff' + struct.pack('>III', 0x44000, 0x34000, manifest['version'])]
        with patch.object(tool.time, 'sleep'), patch('builtins.print'):
            with self.assertRaises(ValueError):
                tool.program(client, folder / 'manifest.json')
        client.request.assert_not_called()

    def test_fragmented_response_respects_whole_message_deadline(self):
        clock = [0.0]
        arrivals = iter([(0.0, b'\x10\x14' + bytes(range(6))),
                         (1.5, b'\x21' + bytes(range(6, 13))),
                         (3.0, b'\x22' + bytes(range(13, 20)))])
        def receive(deadline):
            arrival, frame = next(arrivals)
            if arrival >= deadline:
                clock[0] = deadline
                raise TimeoutError('simulated response deadline')
            clock[0] = arrival
            return frame
        client = tool.IsoTp(None, can)
        with patch.object(tool.time, 'monotonic', side_effect=lambda: clock[0]), \
             patch.object(client, 'recv_frame', side_effect=receive), patch.object(client, 'send_frame'):
            with self.assertRaises(TimeoutError):
                client.receive(timeout=2)

    def test_restarted_publisher_settles_against_real_bcm_receiver(self):
        peer = subprocess.Popen([str(ROOT / 'build/host/can_freshness_peer.exe')],
                                stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        clock, counters, ignition = [0], {}, [True]
        class PeerBus:
            def send(self, message, timeout=1):
                peer.stdin.write('%d %x %s\n' % (clock[0], message.arbitration_id,
                                                 bytes(message.data).hex()))
                peer.stdin.flush()
                accepted, current_ignition = map(int, peer.stdout.readline().split())
                ignition[0] = bool(current_ignition)
                return accepted
        bus = PeerBus()
        try:
            # 上一次电脑进程刚发过counter120、点火ON，新进程从counter0开始。
            bus.send(can.Message(arbitration_id=0x100,
                     data=tool.protected([1, 0, 120, 0, 0, 0], 120)))
            publisher = tool.Publisher(bus, can, ignition=0)
            def publish():
                for identifier, payload in publisher.payloads.items():
                    counter = counters.get(identifier, 0)
                    bus.send(can.Message(arbitration_id=identifier, data=tool.protected(payload, counter)))
                    counters[identifier] = (counter + 1) & 255
            def advance(seconds):
                for _ in range(int(seconds * 1000) // 100):
                    clock[0] += 100
                    publish()
            publisher.thread = Mock()
            publisher.thread.start.side_effect = publish
            with patch.object(tool.time, 'sleep', side_effect=advance):
                publisher.__enter__()
            self.assertFalse(ignition[0], 'programming precondition must use accepted ignition-OFF state')
            publisher.__exit__(None, None, None)
        finally:
            peer.stdin.close()
            peer.wait(timeout=2)
            peer.stdout.close()


if __name__ == '__main__':
    unittest.main(verbosity=2)
