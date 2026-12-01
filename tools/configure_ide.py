from pathlib import Path
import xml.etree.ElementTree as ET

root = Path(__file__).resolve().parents[1]
folder = root / 'Project_Settings/Debugger'
folder.mkdir(parents=True, exist_ok=True)
template_file = root / 'tools/segger_template.launch'
if not template_file.exists():
    template_file.write_bytes((folder / 'ThermoGuard_SDK_Debug_FLASH_Segger.launch').read_bytes())
template = template_file.read_text(encoding='utf-8').replace('ThermoGuard_SDK', 'BCM_S32K144')
for variant in ('boot', 'app_a', 'app_b'):
    document = ET.fromstring(template)
    for child in document:
        key = child.get('key', '')
        if key == 'org.eclipse.cdt.launch.PROGRAM_NAME':
            child.set('value', f'build/{variant}/bcm_{variant}.elf')
        if key == 'org.eclipse.cdt.debug.gdbjtag.core.loadImage':
            child.set('value', 'false')
        if key == 'org.eclipse.cdt.debug.gdbjtag.core.useProjBinaryForImage':
            child.set('value', 'false')
    ET.ElementTree(document).write(folder / f'BCM_{variant}_symbols.launch', encoding='utf-8', xml_declaration=True)
for path in folder.glob('ThermoGuard_SDK_*.launch'):
    path.unlink()  # 仅删除新BCM工程复制过来的旧名称配置，原工程保持原样。
path = root / '.cproject'
document = ET.parse(path)
settings = document.getroot().find("storageModule[@moduleId='org.eclipse.cdt.core.settings']")
for config in list(settings):
    names = [x.get('name', '') for x in config.findall('storageModule')]
    if any(name.endswith('_RAM') for name in names):
        settings.remove(config)
document.write(path, encoding='utf-8', xml_declaration=True)
path = root / '.project'
document = ET.parse(path)
build = document.getroot().find('buildSpec')
for node in list(build):
    if 'processorexpert' in (node.findtext('name') or ''):
        build.remove(node)
natures = document.getroot().find('natures')
for node in list(natures):
    if 'processorexpert' in (node.text or ''):
        natures.remove(node)
ET.indent(document, space='    ')
document.write(path, encoding='utf-8', xml_declaration=True)
path = root / '.settings/org.eclipse.core.resources.prefs'
path.write_text('eclipse.preferences.version=1\nencoding/<project>=UTF-8\n', encoding='utf-8')
print('Configured UTF-8 project and symbol-only debugger profiles (no implicit reflashing)')
