"""Generate DBC from the project's fixed byte layout (no OEM messages)."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MESSAGES = [
    (0x100, 'VehicleRequest', 'STM32', [('Ignition', 0, 1), ('Speed', 8, 8), ('Battery_dV', 16, 8)]),
    (0x110, 'LightRequest', 'STM32', [('TurnMode', 0, 8), ('HeadBits', 8, 8), ('Brightness', 16, 8), ('AutoLight', 24, 8)]),
    (0x120, 'BodyRequest', 'STM32', [('LockAction', 0, 8), ('WindowDirection', 8, 8), ('WindowTarget', 16, 8), ('LockToken', 24, 8)]),
    (0x130, 'WiperRequest', 'STM32', [('WiperMode', 0, 8), ('Interval_100ms', 8, 8)]),
    (0x200, 'LightStatus', 'BCM', [('Left', 0, 1), ('Right', 1, 1), ('Low', 2, 1), ('High', 3, 1), ('LocalHazard', 4, 1), ('Brightness', 8, 8), ('TurnRequest', 16, 8), ('HeadRequest', 24, 8), ('AmbientPercent', 32, 8)]),
    (0x210, 'BodyStatus', 'BCM', [('LockedEstimated', 0, 8), ('WindowPosition', 8, 8), ('WindowDirection', 16, 8), ('WiperRequest', 24, 8), ('LockPulse', 32, 1), ('UnlockPulse', 33, 1), ('WiperLow', 34, 1), ('WiperHigh', 35, 1), ('LinOnline', 40, 1), ('SimulatedPosition', 41, 1)]),
    (0x220, 'FaultStatus', 'BCM', [('ActiveFaults', 0, 8), ('StoredFaults', 16, 8), ('DtcCount', 32, 8), ('NvLoaded', 40, 8)]),
    (0x300, 'Heartbeat', 'BCM', [('VersionMajor', 32, 8), ('Slot', 40, 1), ('BootMode', 47, 1)]),
]
lines = ['VERSION "BCM JS-S32K144 2.0.0"', '', 'NS_ :', '    CM_', '    VAL_', '', 'BS_:', '', 'BU_: BCM STM32 Tester', '']
for identifier, name, sender, signals in MESSAGES:
    receiver = 'STM32' if sender == 'BCM' else 'BCM'
    lines.append(f'BO_ {identifier} {name}: 8 {sender}')
    for signal, start, width in signals + [('Counter', 48, 8), ('Crc8', 56, 8)]:
        lines.append(f' SG_ {signal} : {start}|{width}@1+ (1,0) [0|{2**width-1}] "" {receiver}')
    if identifier == 0x300:
        lines.append(' SG_ UptimeMs : 7|32@0+ (1,0) [0|4294967295] "ms" STM32')
    lines.append('')
for identifier, name, sender in [(0x7e0, 'DiagRequest', 'Tester'), (0x7e8, 'DiagResponse', 'BCM')]:
    lines.append(f'BO_ {identifier} {name}: 8 {sender}')
    for index in range(8):
        lines.append(f' SG_ Byte{index} : {index*8}|8@1+ (1,0) [0|255] "" BCM,Tester')
for identifier, *_ in MESSAGES:
    lines.append(f'CM_ BO_ {identifier} "Bytes0..6 CRC8 SAE-J1850 poly1D initFF xorFF; CRC at byte7. Counter byte6. Reserved request bytes must be zero.";')
lines += [
    'VAL_ 272 TurnMode 0 "Off" 1 "Left" 2 "Right" 3 "Hazard";',
    'VAL_ 288 WindowDirection 0 "Stop" 1 "Up" 2 "Down";',
    'VAL_ 304 WiperMode 0 "Off" 1 "Intermittent" 2 "Low" 3 "High";',
]
folder = ROOT / 'network'; folder.mkdir(exist_ok=True)
(folder / 'bcm.dbc').write_text('\n'.join(lines) + '\n', encoding='utf-8')
print('Generated ' + str(folder / 'bcm.dbc'))
